/* The console-free half of access/: record parsing, region clean-up, the
 * page splitter and the firmware rule. Header-only so the host tests cover
 * exactly what access_ps5.cpp runs. */
#pragma once

#include "memdbg/types.hpp"

#include <algorithm>
#include <cstring>
#include <optional>
#include <string_view>

namespace memdbg {

enum class Backend : uint8_t { Mdbg, Dmap };

/* Same threshold as cheats/memory_backends.cpp; takes 0x0840 or 0x08400000. */
constexpr Backend backend_for_firmware(uint32_t firmware) {
  const uint32_t major = firmware > 0xFFFFu ? firmware >> 16 : firmware;
  return major >= 0x840u ? Backend::Dmap : Backend::Mdbg;
}

constexpr bool range_ok(Address address, size_t size) {
  return size != 0 && address + size > address;
}

/* Walks [address, address + size) one translated run at a time.
 * translate(va, &phys, &phys_limit) and copy(phys, buffer, n) return false on
 * failure; the first failure stops the walk (the buffer may be half filled). */
template <class Translate, class Copy>
bool copy_by_pages(Address address, uint8_t *buffer, size_t size, Translate &&translate,
                   Copy &&copy) {
  if (!range_ok(address, size)) return false;
  while (size) {
    uint64_t phys = 0, limit = 0;
    if (!translate(address, &phys, &limit) || limit <= phys) return false;
    const size_t chunk = static_cast<size_t>(std::min<uint64_t>(size, limit - phys));
    if (!copy(phys, buffer, chunk)) return false;
    address += chunk;
    buffer += chunk;
    size -= chunk;
  }
  return true;
}

/* One stretch of physical memory that backs consecutive virtual bytes. */
struct PhysRun {
  uint64_t phys = 0;
  size_t size = 0;
};

/* Translates all of [address, address + size) before anything is copied and joins pages that
 * follow each other physically, so a read costs one kernel copy per run instead of five per page.
 * False when a page is missing: nothing was copied yet. Runs are cut at max_run. */
template <class Translate>
bool plan_runs(Address address, size_t size, size_t max_run, Translate &&translate, std::vector<PhysRun> &out) {
  out.clear();
  if (!range_ok(address, size) || max_run == 0) return false;
  while (size) {
    uint64_t phys = 0, limit = 0;
    if (!translate(address, &phys, &limit) || limit <= phys) return false;
    size_t chunk = static_cast<size_t>(std::min<uint64_t>(size, limit - phys));
    address += chunk;
    size -= chunk;
    if (!out.empty() && out.back().phys + out.back().size == phys && out.back().size < max_run) {
      const size_t joined = std::min(chunk, max_run - out.back().size);
      out.back().size += joined;
      phys += joined;
      chunk -= joined;
    }
    for (; chunk; phys += std::min(chunk, max_run), chunk -= std::min(chunk, max_run))
      out.push_back({phys, std::min(chunk, max_run)});
  }
  return true;
}

constexpr uint64_t kPtePresent = 1, kPteLarge = 0x80, kPtePhysMask = (1ull << 52) - 1;

/* The 4-level x86-64 walk of libonion_proc/proc_dmap.cpp (same masks), reading whole table pages
 * through read_phys(phys, out, 4096) and keeping the last one of each level: a sequential read
 * fetches one table page per 2 MiB instead of four entries per page.
 * The tables can change under a running game: forget() the kept pages after a few milliseconds, and
 * never use a walker for a write. */
template <class ReadPhys>
class PageWalker {
public:
  PageWalker(uint64_t root, ReadPhys read_phys)
      : root_(root & kPtePhysMask & ~0xFFFull), read_phys_(std::move(read_phys)), entries_(4 * 512) {}

  bool translate(Address va, uint64_t *phys, uint64_t *limit) {
    uint64_t table = root_;
    for (int level = 0; level < 4; level++) {
      const int shift = 39 - 9 * level;
      uint64_t *entries = entries_.data() + level * 512;
      if (!cached_[level] || tables_[level] != table) {
        cached_[level] = false;
        if (!read_phys_(table, entries, 4096)) return false;
        cached_[level] = true;
        tables_[level] = table;
      }
      const uint64_t entry = entries[(va >> shift) & 0x1FF];
      if (!(entry & kPtePresent)) return false;
      if (level == 3 || (entry & kPteLarge)) {
        if (level == 0) return false; /* no 512 GiB pages */
        const uint64_t span = 1ull << shift;
        const uint64_t base = entry & kPtePhysMask & ~(span - 1);
        *phys = base | (va & (span - 1));
        *limit = base + span;
        last_entry_ = entry;
        return true;
      }
      table = entry & kPtePhysMask & ~0xFFFull;
    }
    return false;
  }

  /* Forget the kept table pages: the next walk reads them again. */
  void forget() { std::fill(std::begin(cached_), std::end(cached_), false); }

  /* The entry that mapped the last translated page: its flag bits tell the caching of that memory. */
  uint64_t last_entry() const { return last_entry_; }

private:
  uint64_t last_entry_ = 0;
  uint64_t root_;
  ReadPhys read_phys_;
  std::vector<uint64_t> entries_;
  uint64_t tables_[4] = {};
  bool cached_[4] = {};
};

/* A kernel copy slower than 250 MB/s: the direct-map view of that memory is not cached (a game's
 * direct memory reads at ~40 MB/s there, ordinary memory at GB/s). Too small a copy says nothing. */
constexpr bool copy_is_slow(uint64_t microseconds, size_t bytes) {
  return bytes >= 0x1000 && microseconds * 1024 > 4 * static_cast<uint64_t>(bytes);
}

/* mdbg's syscall reports no error when it copies nothing or stops half way: marks are put where its
 * bytes must land and must be gone afterwards. */
constexpr size_t kMarkStep = 256u << 10;
constexpr uint64_t kMark = 0x6D656D6462672E21ull;
inline void place_marks(uint8_t *buffer, size_t size) {
  if (size < 8) return;
  for (size_t end = kMarkStep; end < size; end += kMarkStep) std::memcpy(buffer + end - 8, &kMark, 8);
  std::memcpy(buffer + size - 8, &kMark, 8);
}
inline bool marks_gone(const uint8_t *buffer, size_t size) {
  if (size < 8) return false;
  for (size_t end = kMarkStep; end < size; end += kMarkStep)
    if (std::memcmp(buffer + end - 8, &kMark, 8) == 0) return false;
  return std::memcmp(buffer + size - 8, &kMark, 8) != 0;
}

/* True when every byte of [address, address + size) lies in a region that has all of `needed`
 * (regions sorted by start). The mdbg path asks this first: its syscall reports no error for a hole. */
inline bool covered(const std::vector<Region> &regions, Address address, size_t size, uint32_t needed) {
  if (!range_ok(address, size)) return false;
  const Address end = address + size;
  for (const Region &region : regions) {
    if (region.end <= address) continue;
    if (region.start > address || (region.protection & needed) != needed) return false;
    address = region.end;
    if (address >= end) return true;
  }
  return false;
}

namespace access_detail {
template <class T> T load(const uint8_t *at) {
  T value;
  std::memcpy(&value, at, sizeof(value));
  return value;
}
inline std::string printable(const uint8_t *text, size_t max) {
  size_t length = 0;
  while (length < max && text[length]) {
    if (text[length] < 0x20 || text[length] > 0x7e) return {};
    length++;
  }
  return std::string(reinterpret_cast<const char *>(text), length);
}
} // namespace access_detail

/* struct kinfo_vmentry (sys/user.h); access_ps5.cpp asserts these against the SDK. */
constexpr size_t kVmentryStart = 8, kVmentryEnd = 16, kVmentryOffset = 24, kVmentryProtection = 56, kVmentryPath = 136;

/* The KERN_PROC_VMMAP buffer: variable-size records, path truncated at its NUL. */
inline std::vector<Region> parse_vmmap(const uint8_t *data, size_t size, std::vector<uint64_t> *offsets = nullptr) {
  using access_detail::load;
  std::vector<Region> out;
  for (size_t at = 0; size - at >= kVmentryProtection + 4;) {
    const int32_t record = load<int32_t>(data + at);
    if (record < static_cast<int32_t>(kVmentryProtection + 4) || static_cast<size_t>(record) > size - at)
      break;
    Region region;
    region.start = load<uint64_t>(data + at + kVmentryStart);
    region.end = load<uint64_t>(data + at + kVmentryEnd);
    region.protection = load<uint32_t>(data + at + kVmentryProtection) & 7u;
    if (static_cast<size_t>(record) > kVmentryPath) {
      const std::string path =
          access_detail::printable(data + at + kVmentryPath, record - kVmentryPath);
      region.name = path.substr(path.find_last_of('/') + 1); /* npos + 1 == 0 */
    }
    if (region.end > region.start) {
      out.push_back(std::move(region));
      if (offsets) offsets->push_back(load<uint64_t>(data + at + kVmentryOffset));
    }
    at += record;
  }
  return out;
}

/* struct vm_map_entry in the kernel. prev/next/start/end are FreeBSD's and were the same on every
 * firmware looked at; protection and Sony's name field move, so detect_map_entry_layout() finds them
 * on the console from the raw entries. */
constexpr size_t kMapEntryNext = 8, kMapEntryStart = 0x20, kMapEntryEnd = 0x28, kMapEntryNameSize = 32;
constexpr size_t kMapEntryFirstFree = kMapEntryEnd + 8, kMaxMapEntryBytes = 0x400;

struct MapEntryLayout {
  size_t protection = 0;
  size_t name = 0;
  constexpr size_t bytes() const { return std::max(protection + 1, name + kMapEntryNameSize); }
};

/* Size of one kernel map entry from the entries' addresses: they all come from one kernel zone, so the
 * closest two lie one entry apart (0x178 on 11.40 and 13.42). Reading past an entry could leave its slab.
 * 0 when the addresses do not tell. */
inline size_t map_entry_size(std::vector<uint64_t> addresses) {
  std::sort(addresses.begin(), addresses.end());
  uint64_t size = ~uint64_t{0};
  for (size_t i = 1; i < addresses.size(); i++) size = std::min(size, addresses[i] - addresses[i - 1]);
  return size >= kMapEntryFirstFree + kMapEntryNameSize && size <= kMaxMapEntryBytes ? static_cast<size_t>(size) : 0;
}

namespace access_detail {
/* Length of the printable NUL-terminated string at `text`; 0 when it starts with NUL, -1 when it is no such string. */
inline int text_length(const uint8_t *text, size_t max) {
  for (size_t i = 0; i < max; i++) {
    if (!text[i]) return static_cast<int>(i);
    if (text[i] < 0x20 || text[i] > 0x7e) return -1;
  }
  return -1;
}
} // namespace access_detail

/* Finds protection and Sony's name field in the kernel map entries of one process. `records` holds the
 * first bytes of every entry (all the same size, at most one entry), `map` the sysctl map sorted by start.
 * - protection: the one offset whose low 3 bits equal the sysctl protection on every entry both maps
 *   have; most entries must be shared and show at least two different protections.
 * - name: offsets where every entry holds a printable NUL-terminated string or starts with NUL, with at
 *   least 8 different strings of 2+ characters. A string read one byte late is still one, so a field
 *   shows up as a few offsets in a row: the lowest is the field, and every other must lie inside it.
 * Anything else (none, two candidates, overlapping fields) is nullopt: no names rather than wrong ones. */
inline std::optional<MapEntryLayout> detect_map_entry_layout(const std::vector<std::vector<uint8_t>> &records,
                                                             const std::vector<Region> &map) {
  using access_detail::load;
  constexpr size_t kMinShared = 8, kMinNames = 8;
  if (records.empty()) return std::nullopt;
  const size_t size = records[0].size();
  if (size < kMapEntryFirstFree + kMapEntryNameSize || size > kMaxMapEntryBytes) return std::nullopt;
  std::vector<std::pair<const uint8_t *, uint32_t>> shared;
  uint32_t seen = 0; /* one bit per protection value */
  for (const std::vector<uint8_t> &record : records) {
    if (record.size() != size) return std::nullopt;
    const Address start = load<uint64_t>(record.data() + kMapEntryStart);
    const auto found = std::lower_bound(map.begin(), map.end(), start,
                                        [](const Region &region, Address at) { return region.start < at; });
    if (found == map.end() || found->start != start) continue;
    shared.push_back({record.data(), found->protection & 7u});
    seen |= 1u << (found->protection & 7u);
  }
  if (shared.size() < kMinShared || shared.size() * 2 < records.size() || !(seen & (seen - 1))) return std::nullopt;

  std::optional<size_t> protection;
  for (size_t at = kMapEntryFirstFree; at < size; at++) {
    if (!std::all_of(shared.begin(), shared.end(), [at](const auto &entry) { return (entry.first[at] & 7u) == entry.second; }))
      continue;
    if (protection) return std::nullopt;
    protection = at;
  }
  if (!protection) return std::nullopt;

  std::optional<size_t> name;
  for (size_t at = kMapEntryFirstFree; at + kMapEntryNameSize <= size; at++) {
    std::vector<std::string_view> names; /* distinct, up to kMinNames */
    bool field = true;
    for (const std::vector<uint8_t> &record : records) {
      const int length = access_detail::text_length(record.data() + at, kMapEntryNameSize);
      if (length < 0) {
        field = false;
        break;
      }
      const std::string_view text(reinterpret_cast<const char *>(record.data() + at), static_cast<size_t>(length));
      if (length >= 2 && names.size() < kMinNames && std::find(names.begin(), names.end(), text) == names.end())
        names.push_back(text);
    }
    if (!field || names.size() < kMinNames) continue;
    if (!name) name = at;
    else if (at >= *name + kMapEntryNameSize) return std::nullopt; /* a second field */
  }
  if (!name || (*protection >= *name && *protection < *name + kMapEntryNameSize)) return std::nullopt;
  return MapEntryLayout{*protection, *name};
}

/* What the walk may follow: an aligned address in the kernel half. */
constexpr bool kernel_pointer_ok(uint64_t pointer) {
  return pointer >= 0xFFFF800000000000ull && (pointer & 7u) == 0;
}

struct MapEntry {
  uint64_t next = 0;
  Region region;
};

/* `record` holds the first layout.bytes() of one kernel vm_map_entry. */
inline MapEntry parse_map_entry(const uint8_t *record, const MapEntryLayout &layout) {
  using access_detail::load;
  MapEntry entry;
  entry.next = load<uint64_t>(record + kMapEntryNext);
  entry.region.start = load<uint64_t>(record + kMapEntryStart);
  entry.region.end = load<uint64_t>(record + kMapEntryEnd);
  entry.region.protection = record[layout.protection] & 7u;
  entry.region.name = access_detail::printable(record + layout.name, kMapEntryNameSize);
  return entry;
}

/* The layout is right when the kernel entries agree with the sysctl map on every start they share
 * (and share most of them): a wrong protection offset cannot pass that by chance. */
inline bool names_agree(const std::vector<Region> &map, const std::vector<Region> &kernel) {
  size_t same = 0;
  for (const Region &entry : kernel) {
    const auto found = std::lower_bound(map.begin(), map.end(), entry.start,
                                        [](const Region &region, Address start) { return region.start < start; });
    if (found == map.end() || found->start != entry.start) continue;
    if (found->protection != entry.protection) return false;
    same++;
  }
  return !kernel.empty() && same * 2 >= kernel.size();
}

/* The kernel walk relies on fixed offsets: one absurd entry discards all of it. */
inline bool plausible_map(const std::vector<Region> &regions) {
  if (regions.empty()) return false;
  for (const Region &region : regions)
    if (region.start >= region.end || ((region.start | region.end) & 0xFFFu) ||
        region.end > 0x0000800000000000ull)
      return false;
  return true;
}

/* Gives unnamed regions the name of the entry of `named` that starts at the same address. */
inline void apply_names(std::vector<Region> &regions, const std::vector<Region> &named) {
  for (Region &region : regions) {
    if (!region.name.empty()) continue;
    for (const Region &other : named)
      if (other.start == region.start) {
        region.name = other.name;
        break;
      }
  }
}

/* Sorted by start, empty ranges dropped, touching ranges of one kind joined. */
inline std::vector<Region> normalize_regions(std::vector<Region> regions) {
  std::sort(regions.begin(), regions.end(),
            [](const Region &a, const Region &b) { return a.start < b.start; });
  std::vector<Region> out;
  for (Region &region : regions) {
    if (region.end <= region.start) continue;
    if (!out.empty() && out.back().end == region.start &&
        out.back().protection == region.protection && out.back().name == region.name)
      out.back().end = region.end;
    else
      out.push_back(std::move(region));
  }
  return out;
}

/* Only graphics memory is mapped write-combined/uncached; kernel entries cannot tell it from data (NOTES.md). */
constexpr uint64_t kPteWriteThrough = 0x08, kPteCacheDisable = 0x10;
constexpr bool pte_is_graphics(uint64_t entry) { return entry & (kPteWriteThrough | kPteCacheDisable); }

/* Verdicts keyed by (start, end, object offset): a mapping replaced at the same place gets another offset. */
class GraphicsMarks {
public:
  static constexpr size_t kProbePages = 64;

  template <class EntryAt>
  void mark(std::vector<Region> &regions, const std::vector<uint64_t> &offsets, EntryAt &&entry_at) {
    std::vector<Known> next;
    for (size_t i = 0; i < regions.size(); i++) {
      Region &region = regions[i];
      const Known key{region.start, region.end, i < offsets.size() ? offsets[i] : 0, false};
      const auto found = std::lower_bound(known_.begin(), known_.end(), key.start,
                                          [](const Known &k, Address start) { return k.start < start; });
      std::optional<bool> graphics;
      if (found != known_.end() && found->start == key.start && found->end == key.end && found->offset == key.offset)
        graphics = found->graphics;
      else if (region.protection & kRead)
        for (Address va = region.start; va < region.end && va - region.start < kProbePages * 0x1000; va += 0x1000)
          if (const uint64_t entry = entry_at(va)) {
            graphics = pte_is_graphics(entry);
            break;
          }
      if (!graphics) continue;
      if (*graphics) region.protection |= kGraphics;
      next.push_back({key.start, key.end, key.offset, *graphics});
    }
    known_ = std::move(next); /* unmapped ones go */
  }

private:
  struct Known {
    Address start, end;
    uint64_t offset;
    bool graphics;
  };
  std::vector<Known> known_; /* sorted by start */
};

/* app_info_t of sceKernelGetAppInfo: title id at 16, 14 bytes (util_platform.c). */
constexpr size_t kAppInfoTitleId = 16, kAppInfoTitleIdSize = 14, kAppInfoBytes = 128;

inline std::string title_id_from_app_info(const uint8_t *info) {
  std::string id = access_detail::printable(info + kAppInfoTitleId, kAppInfoTitleIdSize - 1);
  for (char c : id)
    if (!((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9'))) return {};
  return id;
}

/* System apps carry NPXS ids; everything else with a title id is a game or homebrew. */
inline bool is_game_title(const std::string &title_id) {
  return !title_id.empty() && title_id.compare(0, 4, "NPXS") != 0;
}

inline bool is_game(const ProcessInfo &process) {
  return is_game_title(process.title_id);
}

inline void games_first(std::vector<ProcessInfo> &processes) {
  std::stable_partition(processes.begin(), processes.end(), is_game);
}

} // namespace memdbg
