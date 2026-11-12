/* What the API needs from the other parts, as narrow interfaces. The lead
 * writes one adapter per interface over core/, table/, search/ and view/;
 * server/fakes.hpp has in-memory ones for the tests.
 *
 * Rules every adapter can rely on:
 * - One object per session, made by Backend for that session's MemoryAccess
 *   and destroyed before it.
 * - The server never calls two methods of one object at the same time, and
 *   calls nothing on an object while one of its job methods (those taking a
 *   JobControl) runs. Different objects of one session are called in parallel.
 * - Job methods block on a server thread until the work ends. They poll
 *   control.cancelled() often, return soon after it turns true, and report
 *   progress. After a cancelled or failed job the object holds what it held
 *   before (a first scan: nothing).
 * - Values cross as the bytes found in memory (little endian; Utf16 as
 *   UTF-16LE). The server parses and prints them. */
#pragma once

#include "memdbg/types.hpp"

#include <atomic>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace memdbg::api {

class JobControl {
public:
  bool cancelled() const { return cancel_.load(std::memory_order_relaxed); }
  /* fraction 0..1 of the memory walked, and the hits so far. */
  void report(double fraction, uint64_t found) {
    progress_.store(fraction, std::memory_order_relaxed);
    found_.store(found, std::memory_order_relaxed);
  }

  void cancel() { cancel_.store(true, std::memory_order_relaxed); }
  double progress() const { return progress_.load(std::memory_order_relaxed); }
  uint64_t found() const { return found_.load(std::memory_order_relaxed); }

private:
  std::atomic<bool> cancel_{false};
  std::atomic<double> progress_{0};
  std::atomic<uint64_t> found_{0};
};

struct JobResult {
  bool ok = true;
  std::string error; /* shown to the user when !ok */
};

enum class Compare : uint8_t {
  Exact, Not, Greater, Less, Between, Unknown,
  Changed, Unchanged, Increased, Decreased, IncreasedBy, DecreasedBy
};

/* Which regions a scan or search walks; unset flags mean "either". */
struct RegionFilter {
  std::optional<bool> writable;
  std::optional<bool> executable;
  std::optional<bool> graphics; /* the kGraphics bit */
  bool system = true;           /* false: leave out the console's own mappings, told by name */
  Address start = 0;
  Address end = UINT64_MAX; /* exclusive */
};

struct ScanRequest {
  ValueType type = ValueType::I32;
  Compare compare = Compare::Exact;
  std::vector<uint8_t> value;  /* empty when the compare takes none */
  std::vector<uint8_t> value2; /* Between: the upper bound */
  uint32_t alignment = 1;      /* candidate addresses are multiples of it */
  /* Floats: an explicit tolerance, else match rounded to `decimals` digits
   * after the point as the user typed them (Cheat Engine's default). */
  std::optional<double> tolerance;
  int decimals = 0;
  RegionFilter regions;
};

struct ScanHit {
  Address address = 0;
  std::vector<uint8_t> previous; /* the value at the last scan */
};

class ScanService {
public:
  virtual ~ScanService() = default;
  virtual JobResult first(const ScanRequest &request, JobControl &control) = 0;
  /* Narrows the current result set; type and alignment are the first scan's. */
  virtual JobResult next(const ScanRequest &request, JobControl &control) = 0;
  /* Back to the set before the last next(); false when there is none. */
  virtual bool undo() = 0;
  virtual void reset() = 0;
  virtual uint64_t count() = 0;
  virtual bool truncated() = 0; /* more hits existed than are kept */
  virtual std::vector<ScanHit> results(uint64_t offset, size_t limit) = 0;
};

/* How a frozen entry holds its value: always, or only against a drop or a rise
 * (health that may go up, a timer that may go down). */
enum class FreezeMode : uint8_t { Exact, NeverDecrease, NeverIncrease };

struct TableEntry {
  uint64_t id = 0; /* given by the table, never 0 */
  std::string label;
  bool has_pointer = false;
  std::string module;           /* has_pointer: base counts from this module's lowest region; empty: absolute */
  Address base = 0;             /* has_pointer: [[base] + offsets[0]] + ... */
  std::vector<int64_t> offsets; /* may be empty with a module: an address inside it */
  Address address = 0;          /* the fixed address, or the path resolved now */
  bool resolved = true;         /* false: the pointer path cannot be followed now */
  ValueType type = ValueType::I32;
  uint32_t length = 0;          /* bytes, for Bytes/Utf8/Utf16 only */
  bool frozen = false;
  std::vector<uint8_t> frozen_value;
  FreezeMode freeze_mode = FreezeMode::Exact;
};

struct TablePatch {
  std::optional<std::string> label;
  std::optional<ValueType> type;
  std::optional<uint32_t> length;
  std::optional<bool> frozen;
  std::optional<std::vector<uint8_t>> frozen_value;
  std::optional<FreezeMode> freeze_mode;
};

/* Saved addresses. Reading and writing live values is the server's job; the
 * table resolves pointer paths and keeps frozen entries written. */
class TableService {
public:
  virtual ~TableService() = default;
  virtual std::vector<TableEntry> list() = 0;
  /* Takes label, pointer or address, type, length; 0 with `error` on failure. */
  virtual uint64_t add(const TableEntry &entry, std::string &error) = 0;
  /* false: no such id. */
  virtual bool update(uint64_t id, const TablePatch &patch) = 0;
  virtual bool remove(uint64_t id) = 0;
};

struct SearchHit {
  Address address = 0;
  Address value = 0; /* pointer search: the pointer stored there */
  /* path search: target == [...[[address] + offsets[0]] + offsets[1]...] + offsets.back(), and
   * address == the module's lowest region + module_offset */
  std::string module;
  uint64_t module_offset = 0;
  std::vector<uint32_t> offsets;
};

class SearchService {
public:
  virtual ~SearchService() = default;
  /* mask bit set = that bit of `bytes` must match (0x00: wildcard byte). */
  virtual JobResult pattern(const std::vector<uint8_t> &bytes, const std::vector<uint8_t> &mask,
                            const RegionFilter &regions, JobControl &control) = 0;
  /* `text` is UTF-8; utf16 looks for its UTF-16LE form. */
  virtual JobResult text(const std::string &text, bool utf16, bool case_sensitive,
                         const RegionFilter &regions, JobControl &control) = 0;
  /* Aligned pointers whose value lies in [target - max_offset, target]. */
  virtual JobResult pointers(Address target, uint64_t max_offset, const RegionFilter &regions,
                             JobControl &control) = 0;
  /* Chains of up to `depth` pointers from the executable or a library to the target, the
   * shortest first: still right after the game is started again. */
  virtual JobResult paths(Address target, uint64_t max_offset, int depth, const RegionFilter &regions,
                          JobControl &control) = 0;
  virtual void reset() = 0;
  virtual uint64_t count() = 0;
  virtual bool truncated() = 0;
  virtual std::vector<SearchHit> results(uint64_t offset, size_t limit) = 0;
};

struct ByteRange {
  uint32_t offset = 0;
  uint32_t length = 0;
};

struct MemoryWindow {
  std::vector<uint8_t> bytes;      /* always `size` long, zero where unreadable */
  std::vector<ByteRange> readable; /* sorted, not overlapping */
};

struct WindowChanges {
  MemoryWindow window;
  std::vector<ByteRange> changed; /* against the previous call for this window */
  bool first = false;             /* nothing to compare with yet */
};

class ViewService {
public:
  virtual ~ViewService() = default;
  /* Reads across unreadable pages instead of failing as a whole. */
  virtual MemoryWindow read(Address address, uint32_t size) = 0;
  virtual WindowChanges changes(Address address, uint32_t size) = 0;
};

class Backend {
public:
  virtual ~Backend() = default;
  virtual std::unique_ptr<ScanService> make_scan(MemoryAccess &memory) = 0;
  virtual std::unique_ptr<TableService> make_table(MemoryAccess &memory) = 0;
  virtual std::unique_ptr<SearchService> make_search(MemoryAccess &memory) = 0;
  virtual std::unique_ptr<ViewService> make_view(MemoryAccess &memory) = 0;
};

} // namespace memdbg::api
