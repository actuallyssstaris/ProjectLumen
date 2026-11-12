#include "memdbg/fake_memory.hpp"
#include "memdbg/test.hpp"
#include "search/search.hpp"

using namespace memdbg;

namespace {

constexpr size_t kPage = 16 * 1024;
constexpr Address kExe = 0x400000;     /* "executable": text then data, both named */
constexpr Address kExeData = 0x410000;
constexpr Address kLib = 0x800000;
constexpr Address kHeap = 0x20000000;
constexpr Address kTarget = kHeap + 0x3000 + 0x48; /* the player's health */

void put(std::vector<uint8_t> &to, size_t at, Address value) { std::memcpy(to.data() + at, &value, 8); }

/* executable+0x10120 -> game (heap+0x1000) +0x18 -> world (heap+0x2000) +0x80 -> player (heap+0x3000) +0x48
 * libgame.prx+0x40 -> player +0x48 directly; heap noise around it. */
void build(FakeMemory &memory) {
  std::vector<uint8_t> text(kPage, 0x90), data(kPage, 0), lib(kPage, 0), heap(4 * kPage, 0);
  put(data, 0x120, kHeap + 0x1000);
  put(heap, 0x1018, kHeap + 0x2000);
  put(heap, 0x2080, kHeap + 0x3000);
  put(lib, 0x40, kHeap + 0x3000);
  put(heap, 0x5000, kTarget);          /* exact pointer, offset 0 */
  put(heap, 0x5008, kTarget + 8);      /* above the target: never a hit */
  put(heap, 0x5010, kTarget - 0x1001); /* just out of range */
  put(heap, 0x5019, kTarget);          /* not aligned: never a hit */
  put(heap, 4 * kPage - 8, kTarget - 0x1000); /* last slot of the region, largest offset */
  memory.map(kExe, text, kRead | kExecute, "executable");
  memory.map(kExeData, data, kRead | kWrite, "executable");
  memory.map(kLib, lib, kRead | kWrite, "libgame.prx");
  memory.map(kHeap, heap, kRead | kWrite, "anon:heap");
}

bool has_path(FakeMemory &memory, const PointerPathResult &result, std::string_view module,
              uint64_t offset, std::vector<uint32_t> offsets) {
  for (const PointerChain &path : result.paths) {
    Address resolved = 0;
    /* every reported path must lead to the target */
    CHECK(resolve_pointer_path(memory, result.modules[path.module].name, path.module_offset,
                               path.offsets, path.depth, resolved) && resolved == kTarget);
    if (result.modules[path.module].name == module && path.module_offset == offset &&
        std::vector<uint32_t>(path.offsets, path.offsets + path.depth) == offsets)
      return true;
  }
  return false;
}

void run() {
  FakeMemory memory;
  build(memory);
  SearchOptions options;
  options.chunk_size = kPage;

  SearchControl control;
  PointerResult one = search_pointers(memory, kTarget, 0x1000, options, control);
  CHECK(one.hits.size() == 4 && !one.truncated && control.hits == 4 && control.progress == 1.0f);
  CHECK(one.hits[0].slot == kLib + 0x40 && one.hits[0].offset == 0x48);
  CHECK(one.hits[1].slot == kHeap + 0x2080 && one.hits[1].offset == 0x48);
  CHECK(one.hits[2].slot == kHeap + 0x5000 && one.hits[2].offset == 0);
  CHECK(one.hits[3].slot == kHeap + 4 * kPage - 8 && one.hits[3].offset == 0x1000);
  CHECK(search_pointers(memory, kTarget, 0, options, control).hits.size() == 1);
  options.max_hits = 2;
  one = search_pointers(memory, kTarget, 0x1000, options, control);
  CHECK(one.truncated && !one.cancelled && one.hits.size() == 2);
  options.max_hits = 100;
  options.filter.name_contains = "lib";
  CHECK(search_pointers(memory, kTarget, 0x1000, options, control).hits.size() == 1);
  options.filter = {};
  options.filter.start = kHeap + 0x2081; /* a clipped start is rounded up to a slot */
  options.filter.end = kHeap + 0x5007;   /* and a clipped end down */
  CHECK(search_pointers(memory, kTarget, 0x1000, options, control).hits.empty());

  PointerPathOptions deep;
  deep.chunk_size = kPage;
  SearchControl paths_control;
  PointerPathResult paths = search_pointer_paths(memory, kTarget, deep, paths_control);
  CHECK(!paths.truncated && !paths.cancelled && paths_control.progress == 1.0f);
  CHECK(paths.paths.size() == 2 && paths_control.hits == 2);
  CHECK(has_path(memory, paths, "libgame.prx", 0x40, {0x48}));
  /* the base is relative to the module's lowest region, not to the data segment */
  CHECK(has_path(memory, paths, "executable", 0x10120, {0x18, 0x80, 0x48}));
  CHECK(paths.paths[0].depth == 1 && paths.modules[paths.paths[1].module].base == kExe);

  deep.depth = 2;
  paths = search_pointer_paths(memory, kTarget, deep, paths_control);
  CHECK(paths.paths.size() == 1 && paths.paths[0].depth == 1);

  deep.depth = 3;
  deep.max_candidates_per_level = 1; /* level 1 keeps heap+0x2080 only: still enough here */
  paths = search_pointer_paths(memory, kTarget, deep, paths_control);
  CHECK(paths.truncated && has_path(memory, paths, "executable", 0x10120, {0x18, 0x80, 0x48}));
  deep.max_candidates_per_level = 100000;
  deep.max_paths = 1;
  paths = search_pointer_paths(memory, kTarget, deep, paths_control);
  CHECK(paths.truncated && !paths.cancelled && paths.paths.size() == 1);

  /* after a "restart" the heap and the modules moved: the saved path still resolves */
  FakeMemory restarted;
  std::vector<uint8_t> data(kPage, 0), heap(kPage, 0);
  put(data, 0x120, 0x7000100);
  put(heap, 0x118, 0x7000800);
  put(heap, 0x880, 0x7000900);
  restarted.map(0x900000, std::vector<uint8_t>(0x10000, 0x90), kRead | kExecute, "executable");
  restarted.map(0x910000, data, kRead | kWrite, "executable");
  restarted.map(0x7000000, heap, kRead | kWrite, "anon:heap");
  const uint32_t offsets[] = {0x18, 0x80, 0x48};
  Address resolved = 0;
  CHECK(resolve_pointer_path(restarted, "executable", 0x10120, offsets, 3, resolved) &&
        resolved == 0x7000948);
  CHECK(!resolve_pointer_path(restarted, "libgame.prx", 0x40, offsets, 1, resolved));
  CHECK(!resolve_pointer_path(restarted, "executable", 0x10128, offsets, 3, resolved));

  SearchControl cancelled;
  cancelled.cancel = true;
  paths = search_pointer_paths(memory, kTarget, PointerPathOptions{}, cancelled);
  CHECK(paths.cancelled && paths.paths.empty());
  CHECK(search_pointers(memory, kTarget, 8, SearchOptions{}, cancelled).cancelled);
  CHECK(is_static_region({0, 1, kRead, "libc.prx"}) && !is_static_region({0, 1, kRead, ""}) &&
        !is_static_region({0, 1, kRead, "anon:heap"}));
  /* named, but found nowhere again after a restart: the system allocator's heap, a thread's stack */
  CHECK(is_static_region({0, 1, kRead, "executable"}) && is_static_region({0, 1, kRead, "libkernel.sprx"}) &&
        !is_static_region({0, 1, kRead, "SceLibcHeap"}) && !is_static_region({0, 1, kRead, "MainThread"}) &&
        !is_static_region({0, 1, kRead, "stack guard"}));
  FakeMemory named;
  build(named);
  std::vector<uint8_t> libc_heap(kPage, 0);
  put(libc_heap, 0x10, kHeap + 0x3000);
  named.map(0x900000, libc_heap, kRead | kWrite, "SceLibcHeap");
  SearchControl named_control;
  PointerPathOptions fresh;
  fresh.chunk_size = kPage;
  PointerPathResult from_modules = search_pointer_paths(named, kTarget, fresh, named_control);
  CHECK(from_modules.paths.size() == 2 && from_modules.modules.size() == 2);
  for (const PointerModule &module : from_modules.modules) CHECK(module.name != "SceLibcHeap");
}

} // namespace

TEST_MAIN({ run(); })
