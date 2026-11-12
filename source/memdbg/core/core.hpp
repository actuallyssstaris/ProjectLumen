/* Memory Debugger: the value scan engine. A first scan walks the memory map,
 * next scans narrow the previous hits. Bytes/text searches live in search/.
 *
 * Memory bounds (ScanLimits): a result set is runs of consecutive hits (8 bytes
 * per run) plus the value bytes of every hit. In RAM one result set never grows
 * past max_ram_bytes nor max_hits; the scan then stops and says `truncated`.
 * With spill_path the value bytes go to "<spill_path>.<n>" files instead (removed
 * when the set is dropped), so an unknown-initial-value scan of a whole game
 * costs disk, not RAM: only the runs count against max_ram_bytes. At most two
 * result sets are alive (current + the one undo can restore), plus two chunk
 * buffers. A Scanner is not thread-safe: one call at a time. */
#pragma once

#include "memdbg/types.hpp"

#include <array>
#include <atomic>
#include <cstdio>
#include <deque>
#include <optional>
#include <string_view>

namespace memdbg {

/* The bytes of one numeric value, in memory order; only value_size(type) are used. */
using ValueBytes = std::array<uint8_t, 8>;

/* Up to Unknown: allowed in a first scan. All but Unknown: allowed in a next scan. */
enum class Compare : uint8_t {
  Exact, Not, Greater, Less, Between, Unknown,
  Changed, Unchanged, Increased, Decreased, IncreasedBy, DecreasedBy
};
/* The API names: "exact", "increased_by"... */
std::optional<Compare> parse_compare(std::string_view name);

struct ParsedValue {
  ValueBytes bytes{};
  double rounded_tolerance = 0; /* floats: half a unit of the last decimal typed ("1.5" -> 0.05) */
};
/* "42", "-7", "0xff", "1.5", "-2e3". Fails on junk, overflow, a negative for an
 * unsigned type, inf/nan. Hex for a signed type is the bit pattern (0xff = -1 as i8). */
std::optional<ParsedValue> parse_value(ValueType type, std::string_view text);
/* Decimal text; floats with the fewest digits that read back the same. */
std::string format_value(ValueType type, const uint8_t *bytes);

struct ScanQuery {
  Compare compare = Compare::Exact;
  ValueBytes value{};   /* Between: the lower bound; IncreasedBy/DecreasedBy: the difference */
  ValueBytes value2{};  /* Between: the upper bound (inclusive) */
  double tolerance = 0; /* floats, Exact/Not/IncreasedBy/DecreasedBy: |x - value| <= tolerance.
                           The "rounded" default is ParsedValue::rounded_tolerance. */
};

enum class Want : uint8_t { Any, Yes, No };

/* Unreadable regions are always left out. */
struct RegionFilter {
  Want writable = Want::Yes;
  Want executable = Want::Any;
  Address start = 0;
  Address end = ~Address{0}; /* addresses from 2^48 up are never scanned */
  Want graphics = Want::Any;                 /* the kGraphics bit */
  bool (*exclude)(const Region &) = nullptr; /* a rule by name from the caller, such as "system mappings" */
};

struct FirstScan {
  ValueType type = ValueType::I32;
  ScanQuery query;
  size_t alignment = 0; /* 0 = the value size; addresses scanned are multiples of it */
  RegionFilter regions;
};

struct ScanLimits {
  uint64_t max_hits = 10'000'000;
  uint64_t max_ram_bytes = 128ull << 20; /* per result set */
  size_t chunk_size = 4u << 20;          /* one read() per chunk; at least one page */
  std::string spill_path;                /* empty: value bytes stay in RAM */
};

/* Shared with the thread that polls: set cancel, read the rest. */
struct ScanControl {
  std::atomic<bool> cancel{false};
  std::atomic<float> progress{0}; /* 0..1 */
  std::atomic<uint64_t> hits{0};
};

/* Invalid: wrong compare or type for this scan, or no result set to narrow.
 * Failed: the spill file could not be opened or read. */
enum class ScanStatus : uint8_t { Done, Cancelled, Invalid, Failed };

struct Hit {
  Address address = 0;
  ValueBytes previous{}; /* the value seen by the last scan */
};

class Scanner {
public:
  explicit Scanner(MemoryAccess &memory, ScanLimits limits = {})
      : memory_(memory), limits_(std::move(limits)) {}

  /* Drops every earlier result. Cancelled leaves no results. When the hits no longer fit (truncated()),
   * the scan ends there and control.progress keeps the part of the memory that was walked. */
  ScanStatus first_scan(const FirstScan &scan, ScanControl &control);
  /* Hits whose memory is gone are dropped. Cancelled or Failed keeps the result
   * set as it was, but the undo generation is already given up. */
  ScanStatus next_scan(const ScanQuery &query, ScanControl &control);
  /* Back to the result set before the last next scan; false when there is none. */
  bool undo();
  void reset();

  bool has_results() const { return current_ != nullptr; }
  uint64_t count() const { return current_ ? current_->count : 0; }
  bool truncated() const { return current_ && current_->truncated; }
  ValueType type() const { return type_; }
  /* Hits [offset, offset + limit) in address order; the caller bounds limit. */
  std::vector<Hit> page(uint64_t offset, size_t limit);
  /* RAM held by the result sets right now. */
  uint64_t ram_bytes() const;

private:
  class Store {
  public:
    Store() = default;
    Store(const Store &) = delete;
    Store &operator=(const Store &) = delete;
    ~Store();
    bool open(const std::string &path);
    bool append(const uint8_t *data, size_t size);
    bool read(uint64_t offset, uint8_t *out, size_t size);
    bool on_file() const { return file_ != nullptr; }
    uint64_t ram_bytes() const { return ram_.size(); }

  private:
    std::deque<uint8_t> ram_; /* a deque grows by blocks: no doubling, no copy of the whole set */
    std::FILE *file_ = nullptr;
    std::string path_;
  };
  struct Generation {
    std::deque<uint64_t> runs; /* address in the low 48 bits, hits in the run above */
    Store values;              /* value_size bytes per hit, in address order */
    uint64_t count = 0;
    Address next = 0; /* where a hit must be to extend the last run */
    bool truncated = false;
  };
  struct Span { size_t offset, size; };
  struct Segment { Address address; uint64_t count; };

  std::unique_ptr<Generation> make_generation();
  bool emit(Generation &out, Address address, const uint8_t *values, uint64_t hits);
  void read_span(Address address, size_t size);
  void read_split(Address address, size_t size, size_t offset);
  template <class T>
  bool scan_values(Generation &out, const ScanQuery &query, Address address, const uint8_t *now,
                   const uint8_t *before, uint64_t count);
  bool scan_typed(Generation &out, const ScanQuery &query, Address address, const uint8_t *now,
                  const uint8_t *before, uint64_t count);

  MemoryAccess &memory_;
  ScanLimits limits_;
  ValueType type_ = ValueType::I32;
  size_t stride_ = 4;
  unsigned serial_ = 0;
  std::unique_ptr<Generation> current_, previous_;
  std::vector<uint8_t> buffer_, before_;
  std::vector<Span> spans_; /* the readable parts of buffer_ */
  std::vector<Segment> segments_;
};

} // namespace memdbg
