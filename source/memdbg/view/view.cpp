#include "view/view.hpp"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <mutex>
#include <cinttypes>
#include <cstdio>
#include <cstring>

namespace memdbg {
namespace {

/* 4 KiB divides the console's 16 KiB page, so a page-wise retry is safe on both. */
constexpr size_t kPage = 0x1000;
constexpr size_t kInspectBytes = 64;
constexpr int kMaxNesting = 16;

std::string lower(std::string_view text) {
  std::string out(text);
  for (char &c : out)
    if (c >= 'A' && c <= 'Z') c = char(c - 'A' + 'a');
  return out;
}

std::string base_name(const std::string &name) {
  const size_t slash = name.rfind('/');
  return lower(slash == std::string::npos ? name : name.substr(slash + 1));
}

bool ends_with(const std::string &text, std::string_view tail) {
  return text.size() >= tail.size() && text.compare(text.size() - tail.size(), tail.size(), tail) == 0;
}

std::string hex(uint64_t value) {
  char buffer[24];
  std::snprintf(buffer, sizeof buffer, "0x%" PRIx64, value);
  return buffer;
}

const Region *region_at(const std::vector<Region> &regions, Address address) {
  auto it = std::partition_point(regions.begin(), regions.end(),
                                 [address](const Region &r) { return r.end <= address; });
  return it != regions.end() && it->start <= address ? &*it : nullptr;
}

bool is_module(RegionKind kind) { return kind == RegionKind::Executable || kind == RegionKind::Library; }

/* Lowest mapping whose name is `wanted` (lower case), with or without its extension. */
bool module_base(const std::vector<Region> &regions, std::string wanted, Address &base) {
  if (wanted == "eboot.bin" || wanted == "eboot") wanted = "executable";
  for (const Region &region : regions) {
    if (!is_module(region_kind(region))) continue;
    const std::string name = base_name(region.name);
    if (name == wanted || name.substr(0, name.rfind('.')) == wanted) {
      base = region.start;
      return true;
    }
  }
  return false;
}

void add_span(ViewWindow &window, size_t offset, size_t length, bool readable, int region) {
  if (!window.spans.empty()) {
    ViewSpan &last = window.spans.back();
    if (last.readable == readable && last.region == region) {
      last.length += length;
      return;
    }
  }
  window.spans.push_back({offset, length, readable, region});
}

void append_utf8(std::string &out, uint32_t code) {
  if (code < 0x20 || code == 0x7f) {
    out += '.'; /* control characters would break the row of the inspector */
  } else if (code < 0x80) {
    out += char(code);
  } else if (code < 0x800) {
    out += char(0xc0 | (code >> 6));
    out += char(0x80 | (code & 0x3f));
  } else if (code < 0x10000) {
    out += char(0xe0 | (code >> 12));
    out += char(0x80 | ((code >> 6) & 0x3f));
    out += char(0x80 | (code & 0x3f));
  } else {
    out += char(0xf0 | (code >> 18));
    out += char(0x80 | ((code >> 12) & 0x3f));
    out += char(0x80 | ((code >> 6) & 0x3f));
    out += char(0x80 | (code & 0x3f));
  }
}

/* Length of the well-formed sequence at p (no overlongs, no surrogates), 0 when malformed. */
size_t utf8_sequence(const uint8_t *p, size_t available) {
  const uint8_t c = p[0];
  if (c < 0x80) return 1;
  const size_t length = c >= 0xf0 ? 4 : c >= 0xe0 ? 3 : c >= 0xc2 ? 2 : 0;
  if (!length || c > 0xf4 || available < length) return 0;
  for (size_t i = 1; i < length; i++)
    if ((p[i] & 0xc0) != 0x80) return 0;
  if ((c == 0xe0 && p[1] < 0xa0) || (c == 0xed && p[1] >= 0xa0) || (c == 0xf0 && p[1] < 0x90) ||
      (c == 0xf4 && p[1] >= 0x90))
    return 0;
  return length;
}

InspectField utf8_field(const uint8_t *bytes, size_t available) {
  InspectField field{"utf8", "", "", true};
  size_t i = 0;
  while (i < kInspectTextBytes) {
    if (i >= available) {
      field.readable = false;
      break;
    }
    if (!bytes[i]) break;
    const size_t length = utf8_sequence(bytes + i, available - i);
    if (!length) {
      /* A sequence cut by the end of readable memory is a short read, not bad text. */
      if (available < kInspectBytes && i + 4 > available && bytes[i] >= 0xc2 && bytes[i] <= 0xf4) {
        bool cut = true;
        for (size_t k = i + 1; k < available; k++) cut = cut && (bytes[k] & 0xc0) == 0x80;
        if (cut) {
          field.readable = false;
          break;
        }
      }
      field.text += "\xEF\xBF\xBD";
      field.detail = "invalid UTF-8 (replaced)";
      i++;
      continue;
    }
    if (length == 1)
      append_utf8(field.text, bytes[i]);
    else
      field.text.append(reinterpret_cast<const char *>(bytes + i), length);
    i += length;
  }
  return field;
}

InspectField utf16_field(const uint8_t *bytes, size_t available) {
  InspectField field{"utf16", "", "", true};
  auto unit = [bytes](size_t i) { return uint32_t(bytes[i] | (bytes[i + 1] << 8)); };
  for (size_t i = 0; i < kInspectTextBytes; i += 2) {
    if (i + 2 > available) {
      field.readable = false;
      break;
    }
    uint32_t code = unit(i);
    if (!code) break;
    if (code >= 0xd800 && code <= 0xdbff) {
      if (i + 4 > available && available < kInspectBytes) {
        field.readable = false;
        break;
      }
      const uint32_t low = i + 4 <= available ? unit(i + 2) : 0;
      if (low >= 0xdc00 && low <= 0xdfff) {
        code = 0x10000 + ((code - 0xd800) << 10) + (low - 0xdc00);
        i += 2;
      } else {
        code = 0xfffd;
        field.detail = "invalid UTF-16 (replaced)";
      }
    } else if (code >= 0xdc00 && code <= 0xdfff) {
      code = 0xfffd;
      field.detail = "invalid UTF-16 (replaced)";
    }
    append_utf8(field.text, code);
  }
  return field;
}

/* Recursive descent over the go-to expression; the first error wins. */
struct Parser {
  std::string_view text;
  MemoryAccess &memory;
  size_t at = 0;
  std::string error;
  std::vector<Region> regions;
  bool have_regions = false;

  bool fail(const std::string &message, size_t column) {
    if (error.empty()) error = message + " (column " + std::to_string(column + 1) + ")";
    return false;
  }
  void skip() {
    while (at < text.size() && (text[at] == ' ' || text[at] == '\t')) at++;
  }
  bool expression(Address &out, int depth) {
    if (!term(out, depth)) return false;
    for (;;) {
      skip();
      if (at >= text.size() || (text[at] != '+' && text[at] != '-')) return true;
      const char op = text[at++];
      Address right = 0;
      if (!term(right, depth)) return false;
      out = op == '+' ? out + right : out - right;
    }
  }
  bool term(Address &out, int depth) {
    skip();
    const size_t begin = at;
    if (at >= text.size()) return fail("an address is missing", at);
    if (text[at] == '[') {
      if (depth >= kMaxNesting) return fail("too many nested brackets", at);
      at++;
      Address pointer = 0;
      if (!expression(pointer, depth + 1)) return false;
      skip();
      if (at >= text.size() || text[at] != ']') return fail("a closing ] is missing", at);
      at++;
      uint64_t value = 0;
      if (!memory.read(pointer, &value, sizeof value))
        return fail("cannot read the pointer at " + hex(pointer), begin);
      out = value;
      return true;
    }
    std::string token;
    bool quoted = false;
    if (text[at] == '"') {
      const size_t close = text.find('"', at + 1);
      if (close == std::string_view::npos) return fail("a closing quote is missing", at);
      token = text.substr(at + 1, close - at - 1);
      at = close + 1;
      quoted = true;
    } else {
      while (at < text.size() && (std::isalnum(static_cast<unsigned char>(text[at])) ||
                                  text[at] == '_' || text[at] == '.' || text[at] == ':'))
        at++;
      token = text.substr(begin, at - begin);
    }
    if (token.empty()) return fail(std::string("unexpected '") + text[begin] + "'", begin);
    if (!quoted && token[0] >= '0' && token[0] <= '9') return number(token, out, begin);
    if (!have_regions) {
      regions = memory.regions();
      have_regions = true;
    }
    if (!module_base(regions, lower(token), out))
      return fail("no module named '" + token + "' (a hex number needs 0x)", begin);
    return true;
  }
  bool number(const std::string &token, Address &out, size_t begin) {
    const bool is_hex = token.size() > 2 && token[0] == '0' && (token[1] == 'x' || token[1] == 'X');
    const unsigned base = is_hex ? 16 : 10;
    uint64_t value = 0;
    for (size_t i = is_hex ? 2 : 0; i < token.size(); i++) {
      const char c = token[i];
      const unsigned digit = c >= '0' && c <= '9'   ? unsigned(c - '0')
                             : c >= 'a' && c <= 'f' ? unsigned(c - 'a' + 10)
                             : c >= 'A' && c <= 'F' ? unsigned(c - 'A' + 10)
                                                    : 99u;
      if (digit >= base) return fail("'" + token + "' is not a number", begin);
      if (value > (UINT64_MAX - digit) / base) return fail("'" + token + "' does not fit 64 bits", begin);
      value = value * base + digit;
    }
    out = value;
    return true;
  }
};

} // namespace

ViewWindow read_window(MemoryAccess &memory, Address address, size_t size) {
  ViewWindow window;
  window.address = address;
  if (size > kViewMaxWindow) {
    size = kViewMaxWindow;
    window.truncated = true;
  }
  if (address && size > 0 - address) {
    size = size_t(0 - address);
    window.truncated = true;
  }
  window.bytes.assign(size, 0);
  const std::vector<Region> regions = memory.regions();
  size_t offset = 0;
  while (offset < size) {
    const Address at = address + offset;
    const size_t rest = size - offset;
    auto next = std::partition_point(regions.begin(), regions.end(),
                                     [at](const Region &r) { return r.end <= at; });
    if (next == regions.end() || next->start > at) {
      const size_t gap = next == regions.end() ? rest : size_t(std::min<uint64_t>(rest, next->start - at));
      add_span(window, offset, gap, false, -1);
      offset += gap;
      continue;
    }
    if (window.regions.empty() || window.regions.back().start != next->start) window.regions.push_back(*next);
    const int index = int(window.regions.size()) - 1;
    const size_t piece = size_t(std::min<uint64_t>(rest, next->end - at));
    uint8_t *out = window.bytes.data() + offset;
    if (memory.read(at, out, piece)) {
      add_span(window, offset, piece, true, index);
    } else {
      /* Part of the region may be gone: keep the pages that still answer. */
      for (size_t done = 0; done < piece;) {
        const size_t chunk = std::min<size_t>(piece - done, kPage - size_t((at + done) % kPage));
        const bool ok = chunk < piece && memory.read(at + done, out + done, chunk);
        if (!ok) std::memset(out + done, 0, chunk);
        add_span(window, offset + done, chunk, ok, index);
        done += chunk;
      }
    }
    offset += piece;
  }
  return window;
}

ChangeReport ChangeWatcher::poll(MemoryAccess &memory, Address address, size_t size) {
  ChangeReport report;
  report.window = read_window(memory, address, size);
  const std::vector<uint8_t> &bytes = report.window.bytes;
  const size_t count = bytes.size();
  std::vector<uint8_t> known(count, 0);
  for (const ViewSpan &span : report.window.spans)
    if (span.readable) std::fill_n(known.begin() + ptrdiff_t(span.offset), span.length, uint8_t(1));
  report.ages.assign(count, 0);
  for (size_t i = 0; i < count; i++) {
    const uint64_t old = address + i - address_; /* wraps to a huge value when not in the old window */
    if (old >= previous_.size()) continue;
    uint8_t age = ages_[old];
    if (age) age = age >= fade_ ? 0 : uint8_t(age + 1);
    if (known_[old] && known[i] && previous_[old] != bytes[i]) age = 1;
    report.ages[i] = age;
    if (age != 1) continue;
    if (!report.changed.empty() && report.changed.back().offset + report.changed.back().length == i)
      report.changed.back().length++;
    else
      report.changed.push_back({i, 1});
  }
  address_ = address;
  previous_ = bytes;
  known_ = std::move(known);
  ages_ = report.ages;
  return report;
}

void ChangeWatcher::reset() {
  previous_.clear();
  known_.clear();
  ages_.clear();
}

Inspection inspect(MemoryAccess &memory, Address address) {
  Inspection result;
  result.address = address;
  const ViewWindow window = read_window(memory, address, kInspectBytes);
  if (!window.spans.empty() && window.spans[0].readable) result.available = window.spans[0].length;
  const uint8_t *bytes = window.bytes.data();
  const size_t available = result.available;
  char buffer[40];

  auto number = [&](const char *name, size_t size, auto format) {
    InspectField field{name, "??", "", available >= size};
    if (field.readable) {
      format();
      field.text = buffer;
    }
    result.fields.push_back(std::move(field));
  };
  auto load = [bytes](auto &value) { std::memcpy(&value, bytes, sizeof value); };
#define MEMDBG_INSPECT(name, type, wide, spec)                                                     \
  number(name, sizeof(type), [&] {                                                                 \
    type value;                                                                                    \
    load(value);                                                                                   \
    std::snprintf(buffer, sizeof buffer, spec, static_cast<wide>(value));                          \
  })
  MEMDBG_INSPECT("i8", int8_t, int64_t, "%" PRId64);
  MEMDBG_INSPECT("u8", uint8_t, uint64_t, "%" PRIu64);
  MEMDBG_INSPECT("i16", int16_t, int64_t, "%" PRId64);
  MEMDBG_INSPECT("u16", uint16_t, uint64_t, "%" PRIu64);
  MEMDBG_INSPECT("i32", int32_t, int64_t, "%" PRId64);
  MEMDBG_INSPECT("u32", uint32_t, uint64_t, "%" PRIu64);
  MEMDBG_INSPECT("i64", int64_t, int64_t, "%" PRId64);
  MEMDBG_INSPECT("u64", uint64_t, uint64_t, "%" PRIu64);
  MEMDBG_INSPECT("f32", float, double, "%.9g");
  MEMDBG_INSPECT("f64", double, double, "%.17g");
  MEMDBG_INSPECT("pointer", uint64_t, uint64_t, "0x%" PRIx64);
#undef MEMDBG_INSPECT
  if (result.fields.back().readable) {
    uint64_t target;
    load(target);
    result.fields.back().detail = describe_address(memory.regions(), target);
  }

  result.fields.push_back(utf8_field(bytes, available));
  result.fields.push_back(utf16_field(bytes, available));

  InspectField preview{"hex", "", "", available >= kInspectHexBytes};
  for (size_t i = 0; i < kInspectHexBytes; i++) {
    if (i < available)
      std::snprintf(buffer, sizeof buffer, "%s%02x", i ? " " : "", bytes[i]);
    else
      std::snprintf(buffer, sizeof buffer, "%s??", i ? " " : "");
    preview.text += buffer;
  }
  result.fields.push_back(std::move(preview));
  return result;
}

RegionKind region_kind(const Region &region) {
  const std::string name = base_name(region.name);
  if (name.empty() || name.rfind("anon:", 0) == 0) return RegionKind::Heap;
  if (name == "executable" || name == "eboot.bin") return RegionKind::Executable;
  if (ends_with(name, ".prx") || ends_with(name, ".sprx") || ends_with(name, ".so")) return RegionKind::Library;
  if (name.find("stack") != std::string::npos) return RegionKind::Stack;
  return RegionKind::Other;
}

RegionSummary summarize_regions(const std::vector<Region> &regions) {
  RegionSummary summary;
  for (size_t i = 0; i < regions.size(); i++) {
    const Region &region = regions[i];
    const uint64_t size = region.end > region.start ? region.end - region.start : 0;
    summary.total_bytes += size;
    if (region.protection & kRead) summary.readable_bytes += size;
    if (region.protection & kWrite) summary.writable_bytes += size;

    const RegionKind kind = region_kind(region);
    const std::string name = kind == RegionKind::Executable ? "executable"
                             : kind == RegionKind::Library  ? base_name(region.name)
                             : kind == RegionKind::Heap     ? "anonymous"
                             : kind == RegionKind::Stack    ? "stacks"
                                                            : "other";
    auto group = std::find_if(summary.groups.begin(), summary.groups.end(),
                              [&](const RegionGroup &g) { return g.kind == kind && g.name == name; });
    if (group == summary.groups.end()) {
      summary.groups.push_back({kind, name, region.start, region.end, 0, 0, {}});
      group = summary.groups.end() - 1;
    }
    group->start = std::min(group->start, region.start);
    group->end = std::max(group->end, region.end);
    group->size += size;
    group->protection |= region.protection;
    group->members.push_back(uint32_t(i));
  }
  std::stable_sort(summary.groups.begin(), summary.groups.end(),
                   [](const RegionGroup &a, const RegionGroup &b) { return a.kind < b.kind; });
  return summary;
}

namespace {

class MapCache final : public MemoryAccess {
public:
  MapCache(MemoryAccess &memory, int fresh_ms, int retry_ms) : memory_(memory), fresh_ms_(fresh_ms), retry_ms_(retry_ms) {}

  bool read(Address address, void *out, size_t size) override {
    if (memory_.read(address, out, size)) return true;
    std::lock_guard<std::mutex> lock(mutex_);
    failed_ = true;
    return false;
  }
  bool write(Address address, const void *data, size_t size) override { return memory_.write(address, data, size); }
  std::vector<Region> regions() override {
    std::lock_guard<std::mutex> lock(mutex_);
    const auto now = std::chrono::steady_clock::now();
    const auto age = std::chrono::duration_cast<std::chrono::milliseconds>(now - read_at_).count();
    if (!known_ || age >= fresh_ms_ || (failed_ && age >= retry_ms_)) {
      map_ = memory_.regions();
      read_at_ = now;
      known_ = true;
      failed_ = false;
    }
    return map_;
  }

private:
  MemoryAccess &memory_;
  const int fresh_ms_, retry_ms_;
  std::mutex mutex_;
  std::vector<Region> map_;
  std::chrono::steady_clock::time_point read_at_;
  bool known_ = false, failed_ = false;
};

} // namespace

std::unique_ptr<MemoryAccess> make_map_cache(MemoryAccess &memory, int fresh_ms, int retry_ms) {
  return std::make_unique<MapCache>(memory, fresh_ms, retry_ms);
}

ModuleMap map_modules(const std::vector<Region> &regions) {
  ModuleMap map;
  for (const Region &region : regions) {
    const RegionKind kind = region_kind(region);
    if (!is_module(kind) || region.end <= region.start) continue;
    uint32_t index = 0;
    while (index < map.modules.size() && map.modules[index].name != region.name) index++;
    if (index == map.modules.size()) map.modules.push_back({region.name, kind, region.start, region.end, 0, 0, 0});
    Module &module = map.modules[index];
    module.base = std::min(module.base, region.start);
    module.end = std::max(module.end, region.end);
    module.size += region.end - region.start;
    module.protection |= region.protection & (kRead | kWrite | kExecute);
    module.regions++;
    map.pieces.push_back({region.start, region.end, index});
  }
  /* the regions come sorted, so the modules already are by base; the pieces are sorted for the lookup */
  std::sort(map.pieces.begin(), map.pieces.end(),
            [](const ModuleMap::Piece &a, const ModuleMap::Piece &b) { return a.start < b.start; });
  return map;
}

const Module *module_at(const ModuleMap &map, Address address) {
  auto it = std::partition_point(map.pieces.begin(), map.pieces.end(),
                                 [address](const ModuleMap::Piece &piece) { return piece.end <= address; });
  return it != map.pieces.end() && it->start <= address ? &map.modules[it->module] : nullptr;
}

std::string module_relative(const ModuleMap &map, Address address) {
  const Module *module = module_at(map, address);
  return module ? module->name + "+" + hex(address - module->base) : "";
}

const Module *find_module(const ModuleMap &map, std::string_view name) {
  if (name == "eboot.bin" || name == "eboot") name = "executable";
  for (const Module &module : map.modules)
    if (module.name == name) return &module;
  return nullptr;
}

bool is_system_region(const Region &region) {
  const std::string_view name = region.name[0] == '/' ? std::string_view(region.name).substr(1) : region.name;
  if (region.name == "stack guard") return true;
  return name.rfind("Sce", 0) == 0 && name.find("Heap") == std::string_view::npos &&
         name.find("Tls") == std::string_view::npos;
}

bool in_preset(const Region &region, ScanPreset preset) {
  const uint32_t p = region.protection;
  if (!(p & kRead)) return false;
  if (preset == ScanPreset::Readable) return true;
  if (preset == ScanPreset::Code) return p & kExecute;
  if (!(p & kWrite) || (p & kGraphics)) return false;
  if (preset == ScanPreset::Writable) return true;
  return !(p & kExecute) && !is_system_region(region);
}

std::vector<Region> preset_regions(const std::vector<Region> &regions, ScanPreset preset) {
  std::vector<Region> out;
  for (const Region &region : regions)
    if (in_preset(region, preset)) out.push_back(region);
  return out;
}

std::string describe_address(const std::vector<Region> &regions, Address address) {
  const Region *region = region_at(regions, address);
  if (!region) return "";
  Address base = region->start;
  if (is_module(region_kind(*region)) && module_base(regions, base_name(region->name), base) && base <= address)
    return base_name(region->name) + "+" + hex(address - base);
  return hex(region->start) + "+" + hex(address - region->start);
}

AddressResult parse_address(std::string_view text, MemoryAccess &memory) {
  Parser parser{text, memory, 0, {}, {}, false};
  AddressResult result;
  result.ok = parser.expression(result.address, 0);
  parser.skip();
  if (result.ok && parser.at < text.size())
    result.ok = parser.fail(std::string("unexpected '") + text[parser.at] + "'", parser.at);
  if (!result.ok) {
    result.address = 0;
    result.error = parser.error;
  }
  return result;
}

} // namespace memdbg
