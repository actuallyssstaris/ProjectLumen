#include "search/search.hpp"

#include "view/view.hpp"

#include <algorithm>
#include <cstring>

namespace memdbg {
namespace {

constexpr size_t kPage = 16 * 1024;

/* Reads the regions piece by piece and calls piece(region index, address, data,
 * size); `headroom` bytes before data are writable for the caller's carry.
 * Returns false when cancelled or when piece() asked to stop. */
template <class Piece>
bool walk(MemoryAccess &memory, const std::vector<Region> &regions, size_t chunk_size,
          size_t headroom, SearchControl &control, float progress_base, float progress_span,
          Piece &&piece) {
  const size_t chunk = std::max(kPage, chunk_size / kPage * kPage);
  uint64_t total = 0, done = 0;
  for (const Region &region : regions) total += region.end - region.start;
  std::vector<uint8_t> buffer(headroom + chunk);
  uint8_t *data = buffer.data() + headroom;
  for (size_t index = 0; index < regions.size(); index++) {
    const Region &region = regions[index];
    for (Address at = region.start; at < region.end;) {
      if (control.cancel) return false;
      const size_t size = static_cast<size_t>(std::min<uint64_t>(chunk, region.end - at));
      const Address limit = at + size;
      if (memory.read(at, data, size)) {
        if (!piece(index, at, data, size)) return false;
      } else {
        for (Address page = at; page < limit;) {
          if (control.cancel) return false;
          Address next = page - page % kPage + kPage;
          if (next > limit || next < page) next = limit;
          const size_t part = static_cast<size_t>(next - page);
          if (memory.read(page, data, part) && !piece(index, page, data, part)) return false;
          page = next;
        }
      }
      at = limit;
      done += size;
      control.progress = progress_base + progress_span * static_cast<float>(done) /
                                             static_cast<float>(total); /* total > 0 here */
    }
  }
  control.progress = progress_base + progress_span;
  return true;
}

/* Measured on the host (64 MB, -O2): memchr on one fixed byte ran at ~15 GB/s
 * whatever the pattern length, Boyer-Moore-Horspool at 1.4-13 GB/s (only close
 * at 32 fixed bytes). memchr collapses (167 MB/s) when the anchor is a byte
 * that fills the memory, so the anchor avoids 00 and FF. */
int pick_anchor(const BytePattern &pattern) {
  for (size_t i = 0; i < pattern.bytes.size(); i++)
    if (pattern.mask[i] == 0xFF && pattern.bytes[i] != 0x00 && pattern.bytes[i] != 0xFF)
      return static_cast<int>(i);
  /* shortcut: no usable anchor (case-folded letters, only 00/FF, half bytes) scans byte by byte, ~1 GB/s; add a two-byte memchr if text search feels slow */
  return -1;
}

bool matches_at(const uint8_t *data, const BytePattern &pattern) {
  for (size_t i = 0; i < pattern.bytes.size(); i++)
    if ((data[i] & pattern.mask[i]) != pattern.bytes[i]) return false;
  return true;
}

/* `lead`: NUL bytes required before a match (or the start of a readable run). */
SearchResult run_pattern(MemoryAccess &memory, const BytePattern &pattern, size_t lead,
                         const SearchOptions &options, SearchControl &control) {
  SearchResult result;
  const size_t length = pattern.bytes.size();
  if (length == 0 || length != pattern.mask.size() || length + lead > kMaxPatternBytes) {
    result.error = "pattern is empty or longer than 1024 bytes";
    return result;
  }
  const int anchor = pick_anchor(pattern);
  const size_t keep = length - 1 + lead;
  std::vector<uint8_t> carry(keep + 1); /* never empty: memcpy wants a real pointer */
  size_t carried = 0;
  Address previous_end = 0;
  const std::vector<Region> regions = filter_regions(memory.regions(), options.filter);
  const bool finished = walk(
      memory, regions, options.chunk_size, keep, control, 0, 1,
      [&](size_t, Address address, uint8_t *data, size_t size) {
        const size_t have = address == previous_end ? carried : 0;
        std::memcpy(data - have, carry.data(), have);
        const uint8_t *base = data - have;
        const size_t total = have + size;
        /* matches that end inside the carry were reported with the last piece */
        size_t at = have > length - 1 ? have - (length - 1) : 0;
        bool more = true;
        while (more && at + length <= total) {
          if (anchor >= 0) {
            const void *found =
                std::memchr(base + at + anchor, pattern.bytes[anchor], total - length - at + 1);
            if (!found) break;
            at = static_cast<size_t>(static_cast<const uint8_t *>(found) - base) - anchor;
          }
          bool hit = matches_at(base + at, pattern);
          /* at == 0 is the start of the readable run: the carry holds all of a shorter run */
          if (hit && lead && at != 0)
            hit = at >= lead && std::all_of(base + at - lead, base + at,
                                            [](uint8_t byte) { return byte == 0; });
          if (hit) {
            if (result.hits.size() >= options.max_hits) {
              result.truncated = true;
              more = false;
            } else {
              result.hits.push_back(address - have + at);
              control.hits = result.hits.size();
            }
          }
          at++;
        }
        carried = std::min(total, keep);
        std::memcpy(carry.data(), base + total - carried, carried);
        previous_end = address + size;
        return more;
      });
  result.cancelled = !finished && !result.truncated;
  return result;
}

int hex_digit(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  return -1;
}

bool is_space(char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == ','; }

/* Strict UTF-8 to code points: false on a malformed sequence. */
bool decode_utf8(std::string_view text, std::vector<uint32_t> &out) {
  for (size_t i = 0; i < text.size();) {
    const uint8_t first = static_cast<uint8_t>(text[i]);
    const int extra = first < 0x80 ? 0 : (first >> 5) == 6 ? 1 : (first >> 4) == 14 ? 2
                                       : (first >> 3) == 30 ? 3 : -1;
    if (extra < 0 || i + extra >= text.size()) return false;
    uint32_t point = extra == 0 ? first : first & (0x3F >> extra);
    for (int k = 1; k <= extra; k++) {
      const uint8_t next = static_cast<uint8_t>(text[i + k]);
      if ((next & 0xC0) != 0x80) return false;
      point = point << 6 | (next & 0x3F);
    }
    static const uint32_t smallest[] = {0, 0x80, 0x800, 0x10000};
    if (point < smallest[extra] || point > 0x10FFFF || (point >= 0xD800 && point <= 0xDFFF))
      return false;
    out.push_back(point);
    i += extra + 1;
  }
  return true;
}

bool is_letter(uint32_t unit) { return (unit | 0x20) >= 'a' && (unit | 0x20) <= 'z'; }

Address module_base(const std::vector<Region> &map, std::string_view name) {
  /* the map is sorted: the first region of a name is the module's lowest */
  for (const Region &region : map)
    if (region.name == name) return region.start;
  return 0;
}

/* Regions cut to whole 8-byte slots, so every piece starts on a slot. */
std::vector<Region> slot_regions(MemoryAccess &memory, const SearchFilter &filter) {
  std::vector<Region> regions = filter_regions(memory.regions(), filter);
  for (Region &region : regions) {
    region.start = std::min(region.end, (region.start + 7) & ~Address{7});
    region.end = std::max(region.start, region.end & ~Address{7});
  }
  return regions;
}

struct PathNode {
  Address slot;
  uint32_t parent; /* index into the level below */
  uint32_t offset;
};

} // namespace

std::vector<Region> filter_regions(const std::vector<Region> &regions, const SearchFilter &filter) {
  std::vector<Region> out;
  for (const Region &region : regions) {
    if (!(region.protection & kRead)) continue;
    if (filter.writable && *filter.writable != !!(region.protection & kWrite)) continue;
    if (filter.executable && *filter.executable != !!(region.protection & kExecute)) continue;
    if (filter.graphics && *filter.graphics != !!(region.protection & kGraphics)) continue;
    if (filter.exclude && filter.exclude(region)) continue;
    if (region.name.find(filter.name_contains) == std::string::npos) continue;
    Region cut = region;
    cut.start = std::max(cut.start, filter.start);
    cut.end = std::min(cut.end, filter.end);
    if (cut.start < cut.end) out.push_back(std::move(cut));
  }
  /* the carry and the pointer levels rely on ascending addresses */
  std::sort(out.begin(), out.end(),
            [](const Region &a, const Region &b) { return a.start < b.start; });
  return out;
}

bool is_static_region(const Region &region) {
  /* a named heap or a thread's stack ("SceLibcHeap", "MainThread") is found again nowhere after a restart */
  const RegionKind kind = region_kind(region);
  return kind == RegionKind::Executable || kind == RegionKind::Library;
}

bool parse_pattern(std::string_view text, BytePattern &out, std::string &error) {
  out = {};
  bool any_fixed = false;
  for (size_t i = 0; i < text.size();) {
    if (is_space(text[i])) {
      i++;
      continue;
    }
    size_t end = i;
    while (end < text.size() && !is_space(text[end])) end++;
    const std::string_view token = text.substr(i, end - i);
    i = end;
    uint8_t byte = 0, mask = 0;
    bool good = token.size() == 2 || token == "?";
    for (size_t k = 0; good && k < token.size(); k++) {
      const int digit = hex_digit(token[k]);
      if (digit < 0 && token[k] != '?') good = false;
      byte = static_cast<uint8_t>(byte << 4 | (digit < 0 ? 0 : digit));
      mask = static_cast<uint8_t>(mask << 4 | (digit < 0 ? 0x0 : 0xF));
    }
    if (!good) {
      error = "byte " + std::to_string(out.bytes.size() + 1) + " \"" + std::string(token) +
              "\": expected two characters, each a hex digit or ?";
      return false;
    }
    any_fixed |= mask != 0;
    out.bytes.push_back(byte);
    out.mask.push_back(mask);
  }
  if (out.bytes.empty()) error = "the pattern is empty";
  else if (!any_fixed) error = "the pattern has only wildcards";
  else if (out.bytes.size() > kMaxPatternBytes) error = "the pattern is longer than 1024 bytes";
  else return true;
  return false;
}

SearchResult search_pattern(MemoryAccess &memory, const BytePattern &pattern,
                            const SearchOptions &options, SearchControl &control) {
  return run_pattern(memory, pattern, 0, options, control);
}

SearchResult search_text(MemoryAccess &memory, const TextQuery &query, const SearchOptions &options,
                         SearchControl &control) {
  SearchResult bad;
  std::vector<uint32_t> points;
  if (query.text.empty()) bad.error = "the text is empty";
  else if (!decode_utf8(query.text, points)) bad.error = "the text is not valid UTF-8";
  if (!bad.error.empty()) return bad;

  const bool wide = query.encoding == TextEncoding::Utf16LE;
  BytePattern pattern;
  const auto add = [&](uint32_t unit) {
    const bool fold = !query.case_sensitive && is_letter(unit);
    pattern.bytes.push_back(static_cast<uint8_t>(fold ? unit & 0xDF : unit));
    pattern.mask.push_back(fold ? 0xDF : 0xFF);
    if (wide) {
      pattern.bytes.push_back(static_cast<uint8_t>(unit >> 8));
      pattern.mask.push_back(0xFF);
    }
  };
  if (wide) {
    for (uint32_t point : points) {
      if (point >= 0x10000) {
        add(0xD800 + ((point - 0x10000) >> 10));
        add(0xDC00 + ((point - 0x10000) & 0x3FF));
      } else {
        add(point);
      }
    }
  } else {
    /* UTF-8 bytes of a non-ASCII character are >= 0x80: never taken for a letter */
    for (char c : query.text) add(static_cast<uint8_t>(c));
  }
  if (query.whole_string) add(0);
  return run_pattern(memory, pattern, query.whole_string ? (wide ? 2 : 1) : 0, options, control);
}

PointerResult search_pointers(MemoryAccess &memory, Address target, uint32_t max_offset,
                              const SearchOptions &options, SearchControl &control) {
  PointerResult result;
  const std::vector<Region> regions = slot_regions(memory, options.filter);
  const bool finished =
      walk(memory, regions, options.chunk_size, 0, control, 0, 1,
           [&](size_t, Address address, uint8_t *data, size_t size) {
             for (size_t at = 0; at + 8 <= size; at += 8) {
               Address value;
               std::memcpy(&value, data + at, 8);
               if (value > target || target - value > max_offset) continue;
               if (result.hits.size() >= options.max_hits) {
                 result.truncated = true;
                 return false;
               }
               result.hits.push_back({address + at, static_cast<uint32_t>(target - value)});
               control.hits = result.hits.size();
             }
             return true;
           });
  result.cancelled = !finished && !result.truncated;
  return result;
}

PointerPathResult search_pointer_paths(MemoryAccess &memory, Address target,
                                       const PointerPathOptions &options, SearchControl &control) {
  PointerPathResult result;
  const int depth = std::clamp(options.depth, 1, kMaxPointerDepth);
  const std::vector<Region> map = memory.regions();
  const std::vector<Region> regions = slot_regions(memory, options.filter);
  /* levels[0] is the target itself; levels[k] the non-static slots k dereferences away */
  std::vector<std::vector<PathNode>> levels(1);
  levels[0].push_back({target, 0, 0});
  bool stopped = false;

  for (int level = 1; level <= depth && !stopped && !levels[level - 1].empty(); level++) {
    const std::vector<PathNode> &below = levels[level - 1];
    std::vector<PathNode> found;
    const Address highest = below.back().slot;
    const Address lowest = below.front().slot > options.max_offset
                               ? below.front().slot - options.max_offset : 0;
    size_t module_region = SIZE_MAX; /* region the cached module index belongs to */
    uint32_t module = 0;
    const bool finished = walk(
        memory, regions, options.chunk_size, 0, control, static_cast<float>(level - 1) / depth,
        1.0f / depth, [&](size_t index, Address address, uint8_t *data, size_t size) {
          const bool is_static = is_static_region(regions[index]);
          for (size_t at = 0; at + 8 <= size; at += 8) {
            Address value;
            std::memcpy(&value, data + at, 8);
            if (value < lowest || value > highest) continue;
            const auto next = std::lower_bound(
                below.begin(), below.end(), value,
                [](const PathNode &node, Address wanted) { return node.slot < wanted; });
            if (next->slot - value > options.max_offset) continue;
            const PathNode node{address + at, static_cast<uint32_t>(next - below.begin()),
                                static_cast<uint32_t>(next->slot - value)};
            if (!is_static) {
              if (found.size() < options.max_candidates_per_level) found.push_back(node);
              else result.truncated = true;
              continue;
            }
            if (result.paths.size() >= options.max_paths) {
              result.truncated = true;
              return false;
            }
            if (module_region != index) {
              const std::string &name = regions[index].name;
              module = 0;
              while (module < result.modules.size() && result.modules[module].name != name)
                module++;
              if (module == result.modules.size())
                result.modules.push_back({name, module_base(map, name)});
              module_region = index;
            }
            PointerChain path;
            path.module = module;
            path.depth = static_cast<uint32_t>(level);
            path.module_offset = node.slot - result.modules[module].base;
            PathNode step = node;
            for (int k = 0; k < level; k++) {
              path.offsets[k] = step.offset;
              step = levels[level - 1 - k][step.parent];
            }
            result.paths.push_back(path);
            control.hits = result.paths.size();
          }
          return true;
        });
    stopped = !finished;
    levels.push_back(std::move(found));
  }
  result.cancelled = stopped && control.cancel;
  if (!stopped) control.progress = 1;
  return result;
}

bool resolve_pointer_path(MemoryAccess &memory, std::string_view module, uint64_t module_offset,
                          const uint32_t *offsets, size_t depth, Address &out) {
  const std::vector<Region> map = memory.regions();
  const bool known = std::any_of(map.begin(), map.end(),
                                 [&](const Region &region) { return region.name == module; });
  if (!known || module.empty()) return false;
  Address address = module_base(map, module) + module_offset;
  for (size_t k = 0; k < depth; k++) {
    Address value;
    if (!memory.read(address, &value, 8)) return false;
    address = value + offsets[k];
  }
  out = address;
  return true;
}

} // namespace memdbg
