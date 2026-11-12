/* Memory Debugger: the non-numeric searches (byte patterns, text, pointers).
 *
 * Every search reads the chosen regions in chunks, splits a chunk that fails to
 * read into 16 KiB pages, finds matches that straddle chunks (and adjacent
 * regions) but never across an unreadable hole, keeps at most a capped number
 * of hits and can be cancelled and polled through a SearchControl.
 *
 * Multi-level pointer search (search_pointer_paths), honestly:
 *   Level 1 scans every aligned 8-byte slot for a value in [target - max_offset,
 *   target]. A slot inside a static region (named, not "anon:") ends a path;
 *   the other slots become the targets of level 2, and so on up to `depth`.
 *   Cost: `depth` full passes over the chosen regions, one binary search per
 *   plausible slot; memory 16 bytes per kept candidate per level.
 *   Limits: only 8-byte aligned pointers; a slot is linked to the nearest
 *   candidate above its value only (other paths through the same slot are
 *   dropped); candidates past the per-level cap are dropped in address order,
 *   not by quality, so a truncated search can miss the best path; the game runs
 *   while the passes read, so a path can be stale: verify with
 *   resolve_pointer_path, ideally again after a game restart; "static" trusts
 *   the region names of the memory map (no names, no paths). */
#pragma once

#include "memdbg/types.hpp"

#include <atomic>
#include <optional>
#include <string_view>

namespace memdbg {

/* Shared by the thread that runs a search and the thread that polls it. */
struct SearchControl {
  std::atomic<bool> cancel{false};
  std::atomic<float> progress{0}; /* 0..1 */
  std::atomic<uint64_t> hits{0};  /* kept so far */
};

/* Unreadable regions never pass. Regions are clipped to [start, end). */
struct SearchFilter {
  std::optional<bool> writable;   /* unset: either */
  std::optional<bool> executable; /* unset: either */
  Address start = 0;
  Address end = ~Address{0};
  std::string name_contains;
  std::optional<bool> graphics;              /* the kGraphics bit; unset: either */
  bool (*exclude)(const Region &) = nullptr; /* a rule by name from the caller */
};
std::vector<Region> filter_regions(const std::vector<Region> &regions, const SearchFilter &filter);

/* The executable or a library (view/: region_kind), where a pointer is found again after a restart. */
bool is_static_region(const Region &region);

struct SearchOptions {
  SearchFilter filter;
  size_t max_hits = 100000;
  size_t chunk_size = 4u << 20; /* rounded down to 16 KiB pages */
};

struct SearchResult {
  std::vector<Address> hits; /* ascending */
  bool truncated = false;    /* stopped at max_hits */
  bool cancelled = false;
  std::string error; /* not empty: the query was invalid, nothing was read */
};

constexpr size_t kMaxPatternBytes = 1024;

/* bytes[i] is already masked; mask nibbles are 0xF (fixed) or 0x0 (wildcard),
 * except the 0xDF that text search uses for letters of either case. */
struct BytePattern {
  std::vector<uint8_t> bytes;
  std::vector<uint8_t> mask;
};

/* "48 8B ?? 05 1? ?F": tokens of two characters, each a hex digit or '?'; a
 * lone "?" is a whole byte. On failure returns false and says why. */
bool parse_pattern(std::string_view text, BytePattern &out, std::string &error);

SearchResult search_pattern(MemoryAccess &memory, const BytePattern &pattern,
                            const SearchOptions &options, SearchControl &control);

enum class TextEncoding : uint8_t { Utf8, Utf16LE };

struct TextQuery {
  std::string text; /* UTF-8 */
  TextEncoding encoding = TextEncoding::Utf8;
  bool case_sensitive = true; /* false folds ASCII letters only */
  /* A NUL unit must follow, and a NUL unit or the start of readable memory
   * must precede. */
  bool whole_string = false;
};

/* Hits are the address of the first character. */
SearchResult search_text(MemoryAccess &memory, const TextQuery &query, const SearchOptions &options,
                         SearchControl &control);

struct PointerHit {
  Address slot = 0;
  uint32_t offset = 0; /* target - value */
};

struct PointerResult {
  std::vector<PointerHit> hits; /* ascending by slot */
  bool truncated = false;
  bool cancelled = false;
};

/* Every 8-byte aligned slot whose value is in [target - max_offset, target]. */
PointerResult search_pointers(MemoryAccess &memory, Address target, uint32_t max_offset,
                              const SearchOptions &options, SearchControl &control);

constexpr int kMaxPointerDepth = 8;

struct PointerPathOptions {
  SearchFilter filter; /* where pointers are looked for, at every level */
  uint32_t max_offset = 0x1000;
  int depth = 3; /* dereferences, 1..kMaxPointerDepth */
  size_t max_candidates_per_level = 100000;
  size_t max_paths = 10000;
  size_t chunk_size = 4u << 20;
};

struct PointerModule {
  std::string name;
  Address base = 0; /* lowest start of the regions with this name, at scan time */
};

/* target == [...[[module base + module_offset] + offsets[0]] + offsets[1]...] + offsets[depth - 1] */
struct PointerChain {
  uint32_t module = 0; /* index into PointerPathResult::modules */
  uint32_t depth = 0;
  uint64_t module_offset = 0;
  uint32_t offsets[kMaxPointerDepth] = {};
};

struct PointerPathResult {
  std::vector<PointerModule> modules;
  std::vector<PointerChain> paths; /* shortest first */
  bool truncated = false;         /* a cap was hit: paths may be missing */
  bool cancelled = false;
};

PointerPathResult search_pointer_paths(MemoryAccess &memory, Address target,
                                       const PointerPathOptions &options, SearchControl &control);

/* Follows a path in the process as it is now (after a restart too): false when
 * the module is gone or a read fails. */
bool resolve_pointer_path(MemoryAccess &memory, std::string_view module, uint64_t module_offset,
                          const uint32_t *offsets, size_t depth, Address &out);

} // namespace memdbg
