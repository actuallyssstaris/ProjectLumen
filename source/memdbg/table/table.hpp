/* Memory Debugger: the address table (kept entries, live values, freezing,
 * pointer paths, JSON export/import). File format: table/FORMAT.md. */
#pragma once

#include "memdbg/types.hpp"

#include <functional>
#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace memdbg {

constexpr size_t kTableMaxEntries = 1024;
constexpr size_t kTableMaxValueLength = 4096; /* bytes of one Bytes/Utf8/Utf16 value */
constexpr size_t kTableMaxOffsets = 16;
constexpr size_t kTableMaxLabel = 256;
constexpr size_t kTableMaxDocument = 4u << 20;

/* Value text <-> bytes. Free functions so a later pass can swap the number
 * part for the scan engine's. `length` is the entry's byte length for the
 * variable kinds (ignored for numbers).
 * Text forms: integers decimal or 0x hex; floats as strtod reads them; Bytes
 * "DE AD BE EF" (exactly `length` bytes); Utf8/Utf16 the text itself, zero
 * padded to `length` on write and cut at the first NUL on read. */
bool table_parse_value(ValueType type, size_t length, std::string_view text,
                       std::vector<uint8_t> &out);
std::string table_format_value(ValueType type, const uint8_t *data, size_t size);
/* -1, 0, 1 for numbers; 0 for the other kinds and for NaN. */
int table_compare_values(ValueType type, const uint8_t *a, const uint8_t *b);
bool table_valid_utf8(std::string_view text);
void table_append_utf8(std::string &out, uint32_t code_point);

enum class FreezeMode : uint8_t { Exact, NeverDecrease, NeverIncrease };

/* address = module start + base (or base alone when module is empty), then for
 * every offset: address = read64(address) + offset. */
struct PointerPath {
  std::string module;
  Address base = 0;
  std::vector<int64_t> offsets;
};

struct TableEntry {
  uint32_t id = 0; /* given by add(); never reused */
  std::string label;
  ValueType type = ValueType::I32;
  uint32_t length = 0; /* bytes, Bytes/Utf8/Utf16 only (Utf16: even) */
  Address address = 0; /* used when there is no pointer path */
  std::optional<PointerPath> pointer;
  bool active = false; /* frozen: tick() keeps the value */
  /* Empty while active: tick() captures the live value at its first good read. */
  std::optional<std::string> frozen_value;
  FreezeMode mode = FreezeMode::Exact; /* the Never* modes act as Exact on non-numbers */
};

struct LiveValue {
  uint32_t id = 0;
  Address address = 0; /* resolved; 0 when the path broke */
  bool readable = false;
  /* -1: path fine. 0: the base (module not found). k: the pointer read for offsets[k-1] failed. */
  int broken_step = -1;
  std::string text; /* "??" when not readable */
};

struct TickReport {
  size_t writes = 0;
  std::vector<uint32_t> failed; /* active entries that could not be read or written */
};

struct ImportReport {
  bool ok = false;   /* false: the document itself was rejected, nothing changed */
  std::string error;
  std::string title_id, game_version; /* from the document: the caller decides if they fit */
  size_t imported = 0;
  std::vector<std::string> skipped; /* "entry 3: unknown type" */
};

/* Thread-safe: one mutex, also held across the memory calls of tick().
 * shortcut: an edit waits for a running tick, fine for a table of this size; split the lock if ticks get slow. */
class AddressTable {
public:
  /* nullptr = not attached. The memory must outlive the table or be detached first. */
  void set_memory(MemoryAccess *memory);

  /* 0 and *error on a bad entry or a full table. */
  uint32_t add(TableEntry entry, std::string *error = nullptr);
  /* Applies `change` to a copy under the lock, validates, commits. */
  bool edit(uint32_t id, const std::function<void(TableEntry &)> &change,
            std::string *error = nullptr);
  bool remove(uint32_t id);
  bool move(uint32_t id, size_t index);
  std::vector<TableEntry> entries() const;
  std::optional<TableEntry> get(uint32_t id) const;

  std::vector<LiveValue> read_all();
  /* Also moves the frozen value of an active entry, so the freeze keeps the new value. */
  bool write(uint32_t id, std::string_view text, std::string *error = nullptr);

  /* One pass, no retries: rewrites frozen entries whose live value differs. */
  TickReport tick();

  std::string export_json(std::string_view title_id, std::string_view game_version) const;
  /* Imported entries are never active: nothing is written until the user freezes. */
  ImportReport import_json(std::string_view document, bool replace = true);

private:
  struct Read;
  Read read_entry(const TableEntry &entry);
  bool module_start(const std::string &name, Address &start);
  TableEntry *find(uint32_t id);

  /* Where a module starts, kept: the freeze loop asks every tick and the map of a big game takes
   * half a second to read. A module stays where it is while the process lives. */
  struct ModuleStart {
    Address start = 0;
    bool found = false;
    int64_t asked_ms = 0;
  };
  std::map<std::string, ModuleStart> module_starts_;

  mutable std::mutex mutex_;
  MemoryAccess *memory_ = nullptr;
  std::vector<TableEntry> entries_;
  uint32_t next_id_ = 1;
};

} // namespace memdbg
