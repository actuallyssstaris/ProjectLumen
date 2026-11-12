#include "table/table.hpp"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace memdbg {
namespace {

const char *const kTypeNames[] = {"i8", "u8", "i16", "u16", "i32", "u32", "i64",
                                  "u64", "f32", "f64", "bytes", "utf8", "utf16"};
const char *const kModeNames[] = {"exact", "neverDecrease", "neverIncrease"};
const char kFormatName[] = "memdbg-table";
constexpr int kFormatVersion = 1;

template <size_t N> int index_of(const char *const (&names)[N], std::string_view name) {
  for (size_t i = 0; i < N; i++)
    if (name == names[i]) return static_cast<int>(i);
  return -1;
}

size_t entry_size(const TableEntry &entry) {
  const size_t fixed = value_size(entry.type);
  return fixed ? fixed : entry.length;
}

bool fail(std::string *error, const char *text) {
  if (error) *error = text;
  return false;
}

bool validate(TableEntry &entry, std::string *error) {
  if (static_cast<size_t>(entry.type) >= std::size(kTypeNames)) return fail(error, "unknown type");
  if (static_cast<size_t>(entry.mode) >= std::size(kModeNames)) return fail(error, "unknown freeze mode");
  if (entry.label.size() > kTableMaxLabel || !table_valid_utf8(entry.label))
    return fail(error, "bad label");
  if (value_size(entry.type)) {
    entry.length = 0;
  } else if (entry.length == 0 || entry.length > kTableMaxValueLength ||
             (entry.type == ValueType::Utf16 && entry.length % 2)) {
    return fail(error, "bad length");
  }
  if (entry.pointer) {
    if (entry.pointer->offsets.size() > kTableMaxOffsets) return fail(error, "too many offsets");
    if (entry.pointer->module.size() > kTableMaxLabel || !table_valid_utf8(entry.pointer->module))
      return fail(error, "bad module name");
  }
  std::vector<uint8_t> bytes;
  if (entry.frozen_value &&
      !table_parse_value(entry.type, entry.length, *entry.frozen_value, bytes))
    return fail(error, "frozen value does not fit the type");
  return true;
}

/* ---- JSON: a small writer and a strict reader. cJSON is not linked by the
 * memdbg Makefile and keeps a global error pointer. ---- */

void append_quoted(std::string &out, std::string_view text) {
  out += '"';
  for (char c : text) {
    if (c == '"' || c == '\\') {
      out += '\\';
      out += c;
    } else if (static_cast<uint8_t>(c) < 0x20) {
      char escape[8];
      std::snprintf(escape, sizeof(escape), "\\u%04x", static_cast<unsigned>(c));
      out += escape;
    } else {
      out += c;
    }
  }
  out += '"';
}

std::string hex(uint64_t value) {
  char text[24];
  std::snprintf(text, sizeof(text), "0x%llx", static_cast<unsigned long long>(value));
  return text;
}

std::string signed_hex(int64_t value) {
  return value < 0 ? "-" + hex(0 - static_cast<uint64_t>(value)) : hex(static_cast<uint64_t>(value));
}

struct Json {
  enum class Kind { Null, Bool, Number, String, Array, Object } kind = Kind::Null;
  double number = 0;
  std::string text;
  std::vector<std::string> keys; /* objects: keys[i] names items[i] */
  std::vector<Json> items;

  const Json *find(std::string_view key, Kind wanted) const {
    for (size_t i = 0; i < keys.size(); i++)
      if (keys[i] == key) return items[i].kind == wanted ? &items[i] : nullptr;
    return nullptr;
  }
  bool has(std::string_view key) const {
    return std::find(keys.begin(), keys.end(), key) != keys.end();
  }
};

class JsonReader {
public:
  explicit JsonReader(std::string_view text) : text_(text) {}
  bool document(Json &out) {
    if (!value(out, 0)) return false;
    space();
    return at_ == text_.size();
  }

private:
  void space() {
    while (at_ < text_.size() && std::strchr(" \t\r\n", text_[at_])) at_++;
  }
  bool take(char c) {
    if (at_ >= text_.size() || text_[at_] != c) return false;
    at_++;
    return true;
  }
  bool word(std::string_view expected) {
    if (text_.substr(at_, expected.size()) != expected) return false;
    at_ += expected.size();
    return true;
  }
  bool hex4(uint32_t &out) {
    if (at_ + 4 > text_.size()) return false;
    out = 0;
    for (int i = 0; i < 4; i++) {
      const char c = text_[at_++];
      const int digit = c >= '0' && c <= '9' ? c - '0' : (c | 0x20) >= 'a' && (c | 0x20) <= 'f' ? (c | 0x20) - 'a' + 10 : -1;
      if (digit < 0) return false;
      out = out << 4 | static_cast<uint32_t>(digit);
    }
    return true;
  }
  bool string(std::string &out) {
    if (!take('"')) return false;
    while (at_ < text_.size()) {
      const char c = text_[at_++];
      if (c == '"') return table_valid_utf8(out);
      if (static_cast<uint8_t>(c) < 0x20) return false;
      if (c != '\\') {
        out += c;
        continue;
      }
      if (at_ >= text_.size()) return false;
      const char escape = text_[at_++];
      if (escape == 'u') {
        uint32_t cp, low;
        if (!hex4(cp)) return false;
        if (cp >= 0xd800 && cp <= 0xdbff) {
          if (!word("\\u") || !hex4(low) || low < 0xdc00 || low > 0xdfff) return false;
          cp = 0x10000 + ((cp - 0xd800) << 10) + (low - 0xdc00);
        } else if (cp >= 0xdc00 && cp <= 0xdfff) {
          return false;
        }
        table_append_utf8(out, cp);
      } else {
        switch (escape) {
        case '"': case '\\': case '/': out += escape; break;
        case 'b': out += '\b'; break;
        case 'f': out += '\f'; break;
        case 'n': out += '\n'; break;
        case 'r': out += '\r'; break;
        case 't': out += '\t'; break;
        default: return false;
        }
      }
    }
    return false;
  }
  bool digits() {
    const size_t start = at_;
    while (at_ < text_.size() && text_[at_] >= '0' && text_[at_] <= '9') at_++;
    return at_ > start;
  }
  bool number(double &out) {
    const size_t start = at_;
    take('-');
    if (!take('0') && !digits()) return false;
    if (take('.') && !digits()) return false;
    if (take('e') || take('E')) {
      if (!take('+')) take('-');
      if (!digits()) return false;
    }
    out = std::strtod(std::string(text_.substr(start, at_ - start)).c_str(), nullptr);
    return true;
  }
  bool value(Json &out, int depth) {
    if (depth > 16) return false;
    space();
    if (at_ >= text_.size()) return false;
    const char c = text_[at_];
    if (c == '"') {
      out.kind = Json::Kind::String;
      return string(out.text);
    }
    if (c == '{' || c == '[') {
      const bool object = c == '{';
      const char close = object ? '}' : ']';
      out.kind = object ? Json::Kind::Object : Json::Kind::Array;
      at_++;
      space();
      if (take(close)) return true;
      for (;;) {
        if (object) {
          space();
          if (!string(out.keys.emplace_back())) return false;
          space();
          if (!take(':')) return false;
        }
        if (!value(out.items.emplace_back(), depth + 1)) return false;
        space();
        if (take(close)) return true;
        if (!take(',')) return false;
      }
    }
    if (word("true") || word("false")) {
      out.kind = Json::Kind::Bool;
      return true;
    }
    if (word("null")) return true;
    out.kind = Json::Kind::Number;
    return number(out.number);
  }

  std::string_view text_;
  size_t at_ = 0;
};

bool parse_u64(const Json *node, uint64_t &out, ValueType as = ValueType::U64) {
  std::vector<uint8_t> bytes;
  if (!node || !table_parse_value(as, 0, node->text, bytes)) return false;
  std::memcpy(&out, bytes.data(), 8);
  return true;
}

/* nullptr when the entry is fine, else why it is skipped. */
const char *entry_from_json(const Json &node, TableEntry &entry) {
  using Kind = Json::Kind;
  if (node.kind != Kind::Object) return "not an object";
  if (const Json *label = node.find("label", Kind::String)) entry.label = label->text;
  else if (node.has("label")) return "label is not a string";

  const Json *type = node.find("type", Kind::String);
  const int type_index = type ? index_of(kTypeNames, type->text) : -1;
  if (type_index < 0) return "unknown type";
  entry.type = static_cast<ValueType>(type_index);

  if (!value_size(entry.type)) {
    const Json *length = node.find("length", Kind::Number);
    if (!length || !(length->number >= 1 && length->number <= kTableMaxValueLength) ||
        length->number != static_cast<uint32_t>(length->number))
      return "bad length";
    entry.length = static_cast<uint32_t>(length->number);
  }

  if (const Json *pointer = node.find("pointer", Kind::Object)) {
    PointerPath path;
    if (const Json *module = pointer->find("module", Kind::String)) path.module = module->text;
    else if (pointer->has("module")) return "pointer module is not a string";
    if (!parse_u64(pointer->find("base", Kind::String), path.base)) return "bad pointer base";
    const Json *offsets = pointer->find("offsets", Kind::Array);
    if (!offsets) return "pointer without offsets";
    for (const Json &item : offsets->items) {
      uint64_t offset;
      if (item.kind != Kind::String || !parse_u64(&item, offset, ValueType::I64))
        return "bad pointer offset";
      path.offsets.push_back(static_cast<int64_t>(offset));
    }
    entry.pointer = std::move(path);
  } else if (node.has("pointer")) {
    return "pointer is not an object";
  } else if (!parse_u64(node.find("address", Kind::String), entry.address)) {
    return "bad address";
  }

  if (const Json *frozen = node.find("frozenValue", Kind::String)) entry.frozen_value = frozen->text;
  else if (node.has("frozenValue")) return "frozenValue is not a string";
  if (node.has("freezeMode")) {
    const Json *mode = node.find("freezeMode", Kind::String);
    const int mode_index = mode ? index_of(kModeNames, mode->text) : -1;
    if (mode_index < 0) return "unknown freezeMode";
    entry.mode = static_cast<FreezeMode>(mode_index);
  }
  return nullptr;
}

} // namespace

struct AddressTable::Read {
  LiveValue live;
  std::vector<uint8_t> bytes; /* empty when not readable */
};

/* A module that is there is asked for again after 30 s, one that is missing after 5 s. */
bool AddressTable::module_start(const std::string &name, Address &start) {
  const int64_t now = std::chrono::duration_cast<std::chrono::milliseconds>(
                          std::chrono::steady_clock::now().time_since_epoch()).count();
  if (module_starts_.size() > 64 && !module_starts_.count(name)) module_starts_.clear(); /* names of edited entries */
  ModuleStart &kept = module_starts_[name];
  if (kept.asked_ms == 0 || now - kept.asked_ms > (kept.found ? 30000 : 5000)) {
    kept.found = false;
    for (const Region &region : memory_->regions())
      if (region.name == name) { /* sorted: the first region of a name is the module's lowest */
        kept.start = region.start;
        kept.found = true;
        break;
      }
    kept.asked_ms = now ? now : 1;
  }
  start = kept.start;
  return kept.found;
}

AddressTable::Read AddressTable::read_entry(const TableEntry &entry) {
  Read read;
  read.live.id = entry.id;
  read.live.text = "??";
  if (!memory_) return read;
  Address address = entry.address;
  if (entry.pointer) {
    address = entry.pointer->base;
    if (!entry.pointer->module.empty()) {
      Address start = 0;
      if (!module_start(entry.pointer->module, start)) {
        read.live.broken_step = 0;
        return read;
      }
      address += start;
    }
    for (size_t i = 0; i < entry.pointer->offsets.size(); i++) {
      uint64_t pointer = 0;
      if (!memory_->read(address, &pointer, sizeof(pointer))) {
        read.live.broken_step = static_cast<int>(i) + 1;
        return read;
      }
      address = pointer + static_cast<uint64_t>(entry.pointer->offsets[i]);
    }
  }
  read.live.address = address;
  read.bytes.resize(entry_size(entry));
  if (!memory_->read(address, read.bytes.data(), read.bytes.size())) {
    read.bytes.clear();
    return read;
  }
  read.live.readable = true;
  read.live.text = table_format_value(entry.type, read.bytes.data(), read.bytes.size());
  return read;
}

TableEntry *AddressTable::find(uint32_t id) {
  for (TableEntry &entry : entries_)
    if (entry.id == id) return &entry;
  return nullptr;
}

void AddressTable::set_memory(MemoryAccess *memory) {
  std::lock_guard<std::mutex> lock(mutex_);
  memory_ = memory;
  module_starts_.clear();
}

uint32_t AddressTable::add(TableEntry entry, std::string *error) {
  if (!validate(entry, error)) return 0;
  std::lock_guard<std::mutex> lock(mutex_);
  if (entries_.size() >= kTableMaxEntries) {
    fail(error, "table full");
    return 0;
  }
  entry.id = next_id_++;
  entries_.push_back(std::move(entry));
  return entries_.back().id;
}

bool AddressTable::edit(uint32_t id, const std::function<void(TableEntry &)> &change,
                        std::string *error) {
  std::lock_guard<std::mutex> lock(mutex_);
  TableEntry *entry = find(id);
  if (!entry) return fail(error, "no such entry");
  TableEntry copy = *entry;
  change(copy);
  copy.id = id;
  if (!validate(copy, error)) return false;
  *entry = std::move(copy);
  return true;
}

bool AddressTable::remove(uint32_t id) {
  std::lock_guard<std::mutex> lock(mutex_);
  return std::erase_if(entries_, [id](const TableEntry &entry) { return entry.id == id; }) > 0;
}

bool AddressTable::move(uint32_t id, size_t index) {
  std::lock_guard<std::mutex> lock(mutex_);
  TableEntry *entry = find(id);
  if (!entry) return false;
  TableEntry moved = std::move(*entry);
  entries_.erase(entries_.begin() + (entry - entries_.data()));
  entries_.insert(entries_.begin() + std::min(index, entries_.size()), std::move(moved));
  return true;
}

std::vector<TableEntry> AddressTable::entries() const {
  std::lock_guard<std::mutex> lock(mutex_);
  return entries_;
}

std::optional<TableEntry> AddressTable::get(uint32_t id) const {
  std::lock_guard<std::mutex> lock(mutex_);
  for (const TableEntry &entry : entries_)
    if (entry.id == id) return entry;
  return std::nullopt;
}

std::vector<LiveValue> AddressTable::read_all() {
  std::lock_guard<std::mutex> lock(mutex_);
  std::vector<LiveValue> out;
  out.reserve(entries_.size());
  for (const TableEntry &entry : entries_) out.push_back(read_entry(entry).live);
  return out;
}

bool AddressTable::write(uint32_t id, std::string_view text, std::string *error) {
  std::lock_guard<std::mutex> lock(mutex_);
  TableEntry *entry = find(id);
  if (!entry) return fail(error, "no such entry");
  std::vector<uint8_t> bytes;
  if (!table_parse_value(entry->type, entry->length, text, bytes))
    return fail(error, "value does not fit the type");
  if (!memory_) return fail(error, "not attached");
  const Read read = read_entry(*entry);
  /* An unreadable target is refused too: a path that resolves to garbage must not be written. */
  if (!read.live.readable) return fail(error, "address is not readable");
  if (!memory_->write(read.live.address, bytes.data(), bytes.size()))
    return fail(error, "write failed");
  if (entry->active) entry->frozen_value = table_format_value(entry->type, bytes.data(), bytes.size());
  return true;
}

TickReport AddressTable::tick() {
  std::lock_guard<std::mutex> lock(mutex_);
  TickReport report;
  for (TableEntry &entry : entries_) {
    if (!entry.active) continue;
    const Read read = read_entry(entry);
    if (!read.live.readable) {
      report.failed.push_back(entry.id);
      continue;
    }
    if (!entry.frozen_value) {
      entry.frozen_value = read.live.text;
      continue;
    }
    std::vector<uint8_t> wanted;
    if (!table_parse_value(entry.type, entry.length, *entry.frozen_value, wanted)) {
      report.failed.push_back(entry.id);
      continue;
    }
    if (wanted == read.bytes) continue;
    const int order = table_compare_values(entry.type, read.bytes.data(), wanted.data());
    if ((entry.mode == FreezeMode::NeverDecrease && order > 0) ||
        (entry.mode == FreezeMode::NeverIncrease && order < 0)) {
      entry.frozen_value = read.live.text; /* the allowed direction moves the floor/ceiling */
      continue;
    }
    if (memory_->write(read.live.address, wanted.data(), wanted.size())) report.writes++;
    else report.failed.push_back(entry.id);
  }
  return report;
}

std::string AddressTable::export_json(std::string_view title_id,
                                      std::string_view game_version) const {
  const std::vector<TableEntry> snapshot = entries();
  std::string out = "{\"format\":\"";
  out += kFormatName;
  out += "\",\"version\":" + std::to_string(kFormatVersion) + ",\"titleId\":";
  append_quoted(out, table_valid_utf8(title_id) ? title_id : "");
  out += ",\"gameVersion\":";
  append_quoted(out, table_valid_utf8(game_version) ? game_version : "");
  out += ",\"entries\":[";
  for (size_t i = 0; i < snapshot.size(); i++) {
    const TableEntry &entry = snapshot[i];
    out += i ? ",\n{\"label\":" : "\n{\"label\":";
    append_quoted(out, entry.label);
    out += ",\"type\":\"";
    out += kTypeNames[static_cast<size_t>(entry.type)];
    out += '"';
    if (entry.length) out += ",\"length\":" + std::to_string(entry.length);
    if (entry.pointer) {
      out += ",\"pointer\":{";
      if (!entry.pointer->module.empty()) {
        out += "\"module\":";
        append_quoted(out, entry.pointer->module);
        out += ',';
      }
      out += "\"base\":\"" + hex(entry.pointer->base) + "\",\"offsets\":[";
      for (size_t k = 0; k < entry.pointer->offsets.size(); k++)
        out += (k ? ",\"" : "\"") + signed_hex(entry.pointer->offsets[k]) + "\"";
      out += "]}";
    } else {
      out += ",\"address\":\"" + hex(entry.address) + "\"";
    }
    if (entry.frozen_value) {
      out += ",\"frozenValue\":";
      append_quoted(out, *entry.frozen_value);
    }
    if (entry.mode != FreezeMode::Exact) {
      out += ",\"freezeMode\":\"";
      out += kModeNames[static_cast<size_t>(entry.mode)];
      out += '"';
    }
    out += '}';
  }
  out += "\n]}\n";
  return out;
}

ImportReport AddressTable::import_json(std::string_view document, bool replace) {
  using Kind = Json::Kind;
  ImportReport report;
  Json root;
  if (document.size() > kTableMaxDocument) {
    report.error = "document too large";
  } else if (!JsonReader(document).document(root) || root.kind != Kind::Object) {
    report.error = "not a JSON object";
  } else if (const Json *format = root.find("format", Kind::String);
             !format || format->text != kFormatName) {
    report.error = "not a memdbg table";
  } else if (const Json *version = root.find("version", Kind::Number);
             !version || version->number != kFormatVersion) {
    report.error = version && version->number > kFormatVersion ? "table format is newer than this build"
                                                                : "bad format version";
  } else if (!root.find("entries", Kind::Array)) {
    report.error = "no entries";
  }
  if (!report.error.empty()) return report;

  if (const Json *title = root.find("titleId", Kind::String)) report.title_id = title->text;
  if (const Json *game = root.find("gameVersion", Kind::String)) report.game_version = game->text;
  std::vector<TableEntry> accepted;
  const std::vector<Json> &items = root.find("entries", Kind::Array)->items;
  for (size_t i = 0; i < items.size(); i++) {
    TableEntry entry;
    std::string why;
    const char *problem = entry_from_json(items[i], entry);
    if (!problem && !validate(entry, &why)) problem = why.c_str();
    if (!problem && accepted.size() >= kTableMaxEntries) problem = "table full";
    if (problem) {
      /* shortcut: at most 64 reasons kept, the count stays exact through items.size() - imported. */
      if (report.skipped.size() < 64)
        report.skipped.push_back("entry " + std::to_string(i) + ": " + problem);
      continue;
    }
    accepted.push_back(std::move(entry));
  }

  std::lock_guard<std::mutex> lock(mutex_);
  if (replace) entries_.clear();
  for (TableEntry &entry : accepted) {
    if (entries_.size() >= kTableMaxEntries) {
      if (report.skipped.size() < 64) report.skipped.push_back("table full");
      break;
    }
    entry.id = next_id_++;
    entries_.push_back(std::move(entry));
    report.imported++;
  }
  report.ok = true;
  return report;
}

} // namespace memdbg
