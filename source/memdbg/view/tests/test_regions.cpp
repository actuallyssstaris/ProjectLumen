#include "memdbg/fake_memory.hpp"
#include "memdbg/test.hpp"
#include "view/view.hpp"

using namespace memdbg;

/* A map modelled on a console game: segments of the executable, libraries, heaps, GPU. */
static std::vector<Region> game_map() {
  const uint32_t rx = kRead | kExecute, ro = kRead, rw = kRead | kWrite;
  std::vector<Region> map;
  Address at = 0x400000;
  auto add = [&](uint64_t size, uint32_t protection, const char *name) {
    map.push_back({at, at + size, protection, name});
    at += size + 0x4000;
  };
  add(0x2000000, rx, "executable");
  add(0x800000, ro, "executable");
  add(0x400000, rw, "executable");
  add(0x1000000, rw, "executable"); /* bss */
  at = 0x800000000;
  for (const char *name : {"libkernel.sprx", "libSceLibcInternal.sprx", "libc.prx", "libSceFios2.prx",
                           "libSceGnmDriver.sprx", "libSceAgc.sprx", "libScePad.sprx", "libSceAudioOut.sprx",
                           "libSceNet.sprx", "libSceVideoOut.sprx", "libfmod.prx", "/app0/sce_module/libPhysX.PRX"}) {
    add(0x100000, rx, name);
    add(0x40000, ro, name);
    add(0x20000, rw, name);
  }
  at = 0x200000000;
  for (int i = 0; i < 40; i++) add(0x200000, rw, i % 4 ? "anon:000819401c98" : "");
  add(0x40000000, rw, "anon:GameHeap");       /* 1 GiB: a real heap */
  add(0x10000, rw | kExecute, "anon:jit");    /* writable code */
  add(0x100000, 0, "anon:guard");             /* no access */
  at = 0x7ef000000;
  add(0x200000, rw, "main stack");
  add(0x10000, rw, "SceAudioThread Stack");
  at = 0x1000000000;
  add(0x80000000, rw, "SceGnmDriver");        /* GPU command memory */
  add(0x100000000, rw | kGraphics, "GPU shared vram");
  add(0x10000000, rw | kGraphics, "");        /* a PS4 game's graphics memory has no name */
  add(0x100000, rw, "SceLibcHeap");           /* the game's malloc */
  add(0x10000000, rw, "SceVideoOutFrameBuffer");
  add(0x1000000, ro, "/app0/data.pak");
  add(0x200000, rw, "SceNpTrophy");
  add(0x400000000, rw, "anon:reserve");       /* 16 GiB reservation */
  std::sort(map.begin(), map.end(), [](const Region &a, const Region &b) { return a.start < b.start; });
  return map;
}

static uint64_t bytes_of(const std::vector<Region> &regions) {
  uint64_t total = 0;
  for (const Region &r : regions) total += r.end - r.start;
  return total;
}
static bool has(const std::vector<Region> &regions, const char *name) {
  for (const Region &r : regions)
    if (r.name == name) return true;
  return false;
}

static void test_modules() {
  /* modules: the executable and the libraries, each from its lowest region; a named heap and a thread are none */
  const std::vector<Region> small = {
      {0x400000, 0x500000, kRead | kExecute, "executable"}, {0x500000, 0x520000, kRead, "executable"},
      {0x600000, 0x640000, kRead | kWrite | kGraphics, "executable"}, {0x700000, 0x710000, kRead | kWrite, "SceLibcHeap"},
      {0x800000, 0x810000, kRead | kExecute, "libc.prx"}, {0x810000, 0x820000, kRead | kWrite, "anon:between"},
      {0x820000, 0x830000, kRead | kWrite, "libc.prx"}, {0x900000, 0x910000, kRead | kWrite, "MainThread"},
      {0xa00000, 0xa00000, kRead, "libempty.sprx"}};
  const ModuleMap modules = map_modules(small);
  CHECK(modules.modules.size() == 2 && modules.pieces.size() == 5);
  const Module &exe = modules.modules[0], &libc = modules.modules[1];
  CHECK(exe.name == "executable" && exe.kind == RegionKind::Executable && exe.base == 0x400000 && exe.end == 0x640000 &&
        exe.size == 0x160000 && exe.regions == 3 && exe.protection == (kRead | kWrite | kExecute));
  CHECK(libc.name == "libc.prx" && libc.kind == RegionKind::Library && libc.base == 0x800000 && libc.end == 0x830000 &&
        libc.size == 0x20000 && libc.regions == 2);
  CHECK(module_relative(modules, 0x400000) == "executable+0x0" && module_relative(modules, 0x63ffff) == "executable+0x23ffff");
  CHECK(module_relative(modules, 0x820008) == "libc.prx+0x20008"); /* from the base, not from its second region */
  /* the gap inside a module's span, a mapping of another owner in it, what lies before, after and outside */
  for (const Address outside : {Address{0x520000}, Address{0x810000}, Address{0x81ffff}, Address{0x3fffff}, Address{0x830000},
                                Address{0x700010}, Address{0x900010}, Address{0}, ~Address{0}})
    CHECK(module_relative(modules, outside).empty() && !module_at(modules, outside));
  CHECK(find_module(modules, "libc.prx") == &libc && find_module(modules, "eboot") == &exe &&
        find_module(modules, "eboot.bin") == &exe && !find_module(modules, "libc") && !find_module(modules, ""));
  CHECK(map_modules({}).modules.empty() && module_relative(map_modules({}), 0x1000).empty());
}

TEST_MAIN({
  const std::vector<Region> map = game_map();
  const RegionSummary summary = summarize_regions(map);

  /* executable, 12 libraries, anonymous, stacks, other */
  CHECK(summary.groups.size() == 16);
  const RegionGroup &exe = summary.groups[0];
  CHECK(exe.kind == RegionKind::Executable && exe.name == "executable" && exe.members.size() == 4);
  CHECK(exe.start == 0x400000 && exe.size == 0x2000000 + 0x800000 + 0x400000 + 0x1000000);
  CHECK(exe.end == map[3].end && exe.protection == (kRead | kWrite | kExecute));
  size_t libraries = 0;
  Address last = 0;
  for (const RegionGroup &g : summary.groups) {
    if (g.kind != RegionKind::Library) continue;
    libraries++;
    CHECK(g.members.size() == 3 && g.size == 0x160000 && g.start > last); /* address order */
    last = g.start;
  }
  CHECK(libraries == 12 && summary.groups[1].name == "libkernel.sprx" && summary.groups[12].name == "libphysx.prx");
  const RegionGroup &heap = summary.groups[13];
  CHECK(heap.kind == RegionKind::Heap && heap.name == "anonymous" && heap.members.size() == 45);
  const RegionGroup &stacks = summary.groups[14];
  CHECK(stacks.kind == RegionKind::Stack && stacks.members.size() == 2 && stacks.size == 0x210000);
  const RegionGroup &other = summary.groups[15];
  CHECK(other.kind == RegionKind::Other && other.members.size() == 6);
  size_t members = 0;
  uint64_t sizes = 0;
  for (const RegionGroup &g : summary.groups) {
    members += g.members.size();
    sizes += g.size;
    for (uint32_t index : g.members) CHECK(region_kind(map[index]) == g.kind);
  }
  CHECK(members == map.size() && sizes == summary.total_bytes && summary.total_bytes == bytes_of(map));
  CHECK(summary.readable_bytes == summary.total_bytes - 0x100000);
  CHECK(summary.writable_bytes == bytes_of(preset_regions(map, ScanPreset::Writable)) + 0x110000000);
  CHECK(summarize_regions({}).groups.empty());

  /* presets: graphics memory and the console's own mappings stay out of game data, big reservations stay in */
  const std::vector<Region> data = preset_regions(map, ScanPreset::GameData);
  CHECK(has(data, "executable") && has(data, "libc.prx") && has(data, "anon:GameHeap") && has(data, "") &&
        has(data, "anon:000819401c98") && has(data, "main stack") && has(data, "SceLibcHeap") && has(data, "anon:reserve"));
  CHECK(has(data, "libSceGnmDriver.sprx")); /* a library's data is kept whatever its name */
  CHECK(!has(data, "SceGnmDriver") && !has(data, "GPU shared vram") && !has(data, "SceVideoOutFrameBuffer") &&
        !has(data, "SceNpTrophy") && !has(data, "SceAudioThread Stack"));
  CHECK(!has(data, "anon:jit") && !has(data, "anon:guard") && !has(data, "/app0/data.pak"));
  for (const Region &r : data) CHECK((r.protection & (kRead | kWrite | kExecute | kGraphics)) == (kRead | kWrite));
  CHECK(data.size() == 2 + 12 + 40 + 1 + 1 + 1 + 1);

  const std::vector<Region> writable = preset_regions(map, ScanPreset::Writable);
  CHECK(has(writable, "anon:jit") && has(writable, "SceGnmDriver") && !has(writable, "anon:guard") &&
        !has(writable, "GPU shared vram") && writable.size() == data.size() + 5);
  const std::vector<Region> code = preset_regions(map, ScanPreset::Code);
  CHECK(code.size() == 1 + 12 + 1 && has(code, "anon:jit"));
  CHECK(preset_regions(map, ScanPreset::Readable).size() == map.size() - 1);
  CHECK(!in_preset({0x1000, 0x2000, kWrite, ""}, ScanPreset::Writable));

  /* system mappings by name; unnamed and doubtful ones are game data */
  for (const char *name : {"stack guard", "SceGnmCwsr", "SceAgcDdid", "SceKernelInternalMemory", "/SceAuOut2SysShm0x147",
                           "SceNpLookup", "SceVideoOutServiceThread"})
    CHECK(is_system_region({0x1000, 0x2000, kRead | kWrite, name}));
  for (const char *name : {"", "anon:00000057a7f8", "SceLibcHeap", "SceNpGlobalHeap", "SceSaveDataHeap", "SceKernelPrimaryTcbTls",
                           "sceVoiceUpdate", "[RAGE] RenderThread", "executable", "libSceNet.sprx", "/"})
    CHECK(!is_system_region({0x1000, 0x2000, kRead | kWrite, name}));

  CHECK(describe_address(map, 0x400000 + 0x2000000 + 0x4000 + 0x10) == "executable+0x2004010");

  test_modules();
})
