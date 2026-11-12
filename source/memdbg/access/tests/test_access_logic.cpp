#include "access/access_logic.hpp"
#include "memdbg/test.hpp"

#include <cstdio>
#include <string>

using namespace memdbg;

static void put(std::vector<uint8_t> &to, size_t at, uint64_t value, size_t bytes) {
  std::memcpy(to.data() + at, &value, bytes);
}

/* One KERN_PROC_VMMAP record as the kernel writes it: path cut at its NUL, padded to 8. */
static void add_vmentry(std::vector<uint8_t> &to, uint64_t start, uint64_t end, uint32_t protection,
                        const char *path) {
  const size_t base = to.size();
  const size_t record = (kVmentryPath + std::strlen(path) + 1 + 7) & ~size_t{7};
  to.resize(base + record);
  put(to, base, record, 4);
  put(to, base + kVmentryStart, start, 8);
  put(to, base + kVmentryEnd, end, 8);
  put(to, base + kVmentryProtection, protection, 4);
  std::memcpy(to.data() + base + kVmentryPath, path, std::strlen(path));
}

static void firmware_rule() {
  CHECK(backend_for_firmware(0x0403) == Backend::Mdbg);
  CHECK(backend_for_firmware(0x0839) == Backend::Mdbg);
  CHECK(backend_for_firmware(0x0840) == Backend::Dmap);
  CHECK(backend_for_firmware(0x1140) == Backend::Dmap);
  CHECK(backend_for_firmware(0x08390000) == Backend::Mdbg); /* kernel_get_fw_version form */
  CHECK(backend_for_firmware(0x13420000) == Backend::Dmap);
}

static void vmmap() {
  std::vector<uint8_t> buffer;
  add_vmentry(buffer, 0x400000, 0x404000, 5, "/app0/eboot.bin");
  add_vmentry(buffer, 0x404000, 0x408000, 0x13, ""); /* extra Sony bits are dropped */
  add_vmentry(buffer, 0x500000, 0x500000, 3, "");    /* empty range is dropped */
  std::vector<Region> regions = parse_vmmap(buffer.data(), buffer.size());
  CHECK(regions.size() == 2);
  CHECK(regions[0].start == 0x400000 && regions[0].end == 0x404000);
  CHECK(regions[0].protection == (kRead | kExecute) && regions[0].name == "eboot.bin");
  CHECK(regions[1].protection == (kRead | kWrite) && regions[1].name.empty());
  std::vector<uint64_t> offsets;
  put(buffer, kVmentryOffset, 0xd0c00000, 8);
  CHECK(parse_vmmap(buffer.data(), buffer.size(), &offsets).size() == 2 && offsets.size() == 2 && offsets[0] == 0xd0c00000);

  CHECK(parse_vmmap(buffer.data(), 0).empty());
  CHECK(parse_vmmap(buffer.data(), 152 + 100).size() == 1); /* cut second record ignored */
  std::vector<uint8_t> bad = buffer;
  put(bad, 0, 0, 4); /* zero record size must not loop */
  CHECK(parse_vmmap(bad.data(), bad.size()).empty());
  put(bad, 0, 0xFFFFFFFF, 4);
  CHECK(parse_vmmap(bad.data(), bad.size()).empty());
  /* a record that ends before the path still gives its range */
  std::vector<uint8_t> shorter(64);
  put(shorter, 0, 64, 4);
  put(shorter, kVmentryStart, 0x1000, 8);
  put(shorter, kVmentryEnd, 0x2000, 8);
  CHECK(parse_vmmap(shorter.data(), shorter.size()).size() == 1);
}

static void kernel_entry() {
  const MapEntryLayout layout{0x64, 0x150};
  CHECK(layout.bytes() == 0x170 && (MapEntryLayout{0x180, 0x150}.bytes() == 0x181));
  std::vector<uint8_t> record(layout.bytes());
  put(record, kMapEntryNext, 0xFFFFFFFF12345678ull, 8);
  put(record, kMapEntryStart, 0x800000000, 8);
  put(record, kMapEntryEnd, 0x800004000, 8);
  record[layout.protection] = 0x33;
  std::memcpy(record.data() + layout.name, "executable", 10);
  MapEntry entry = parse_map_entry(record.data(), layout);
  CHECK(entry.next == 0xFFFFFFFF12345678ull);
  CHECK(entry.region.start == 0x800000000 && entry.region.end == 0x800004000);
  CHECK(entry.region.protection == (kRead | kWrite) && entry.region.name == "executable");
  record[layout.name + 2] = 0x01; /* not text: wrong offset or garbage */
  CHECK(parse_map_entry(record.data(), layout).region.name.empty());
  std::memset(record.data() + layout.name, 'a', kMapEntryNameSize); /* no NUL */
  CHECK(parse_map_entry(record.data(), layout).region.name.size() == kMapEntryNameSize);

  CHECK(kernel_pointer_ok(0xFFFFA6E44AE18578ull));
  CHECK(!kernel_pointer_ok(0) && !kernel_pointer_ok(0x7FFFFFFFF000ull) && !kernel_pointer_ok(0xFFFFA6E44AE18571ull));

  /* names are taken only when the kernel entries agree with the sysctl map */
  const std::vector<Region> map = {{0x1000, 0x2000, 5, ""}, {0x3000, 0x4000, 3, ""}, {0x5000, 0x6000, 1, ""}};
  CHECK(names_agree(map, {{0x1000, 0x2000, 5, "executable"}, {0x3000, 0x4000, 3, "anon:heap"}}));
  CHECK(!names_agree(map, {{0x1000, 0x2000, 5, "executable"}, {0x3000, 0x4000, 7, "x"}})); /* wrong protection offset */
  CHECK(!names_agree(map, {{0x7000, 0x8000, 5, "a"}, {0x9000, 0xa000, 3, "b"}, {0x1000, 0x2000, 5, "c"}})); /* other map */
  CHECK(!names_agree(map, {}));

  CHECK(!plausible_map({}));
  CHECK(plausible_map({{0x1000, 0x2000, 3, ""}}));
  CHECK(!plausible_map({{0x1000, 0x2000, 3, ""}, {0x3000, 0x3000, 3, ""}}));
  CHECK(!plausible_map({{0x1001, 0x2000, 3, ""}}));
  CHECK(!plausible_map({{0x1000, 0xFFFF800000000000ull, 3, ""}}));
}

/* Real kernel map entries (0x178 bytes each) and the sysctl map ("start end protection" in hex) of one
 * process, captured on the console on 2026-11-12 (PS5 Slim, 11.40). */
struct Capture {
  std::vector<std::vector<uint8_t>> records;
  std::vector<Region> map;
  std::vector<uint64_t> addresses; /* of the entries, in list order; only for whole-process captures */
};

static Capture capture(const char *name) {
  std::string base(__FILE__);
  base = base.substr(0, base.find_last_of('/') + 1) + "fixtures/" + name;
  Capture out;
  if (FILE *file = std::fopen((base + ".entries").c_str(), "rb")) {
    std::vector<uint8_t> record(0x178);
    while (std::fread(record.data(), 1, record.size(), file) == record.size()) out.records.push_back(record);
    std::fclose(file);
  }
  unsigned long long start = 0, end = 0, address = 0;
  unsigned protection = 0;
  if (FILE *file = std::fopen((base + ".map").c_str(), "r")) {
    while (std::fscanf(file, "%llx %llx %x", &start, &end, &protection) == 3) out.map.push_back({start, end, protection & 7u, ""});
    std::fclose(file);
  }
  if (FILE *file = std::fopen((base + ".addrs").c_str(), "r")) {
    while (std::fscanf(file, "%llx", &address) == 1) out.addresses.push_back(address);
    std::fclose(file);
  }
  CHECK(!out.records.empty() && !out.map.empty());
  return out;
}

static size_t named(const Capture &capture, const MapEntryLayout &layout) {
  size_t count = 0;
  for (const std::vector<uint8_t> &record : capture.records) count += !parse_map_entry(record.data(), layout).region.name.empty();
  return count;
}

static void layout_detection() {
  /* both consoles: the layout the table had, found from the bytes alone */
  for (const char *name : {"slim-11.40-rdr2", "slim-11.40-nkui", "fat-13.42-nkui"}) {
    const Capture real = capture(name);
    const std::optional<MapEntryLayout> found = detect_map_entry_layout(real.records, real.map);
    CHECK(found && found->protection == 0x64 && found->name == 0x150);
  }
  const Capture game = capture("slim-11.40-rdr2"), system = capture("fat-13.42-nkui");
  const MapEntryLayout table{0x64, 0x150}; /* the old per-firmware table's entry for 11.40 and 13.42 */
  CHECK(parse_map_entry(game.records[0].data(), table).region.name == "executable");
  CHECK(named(game, table) == 59 && named(system, table) == system.records.size());

  /* the entry size from the addresses: 0x178 on both */
  CHECK(map_entry_size(capture("slim-11.40-nkui").addresses) == 0x178);
  CHECK(map_entry_size(system.addresses) == 0x178);
  CHECK(map_entry_size({}) == 0 && map_entry_size({0xFFFF800000001000ull}) == 0);
  CHECK(map_entry_size({0xFFFF800000001000ull, 0xFFFF800000001010ull}) == 0); /* too small for an entry */
  CHECK(map_entry_size({0xFFFF800000001000ull, 0xFFFF800000002000ull}) == 0); /* more than one entry is read */

  /* SceShellUI: one entry's kernel protection differs from the sysctl (NOTES.md): no layout */
  const Capture shell = capture("fat-13.42-shellui");
  CHECK(!detect_map_entry_layout(shell.records, shell.map));

  /* two offsets agree with the sysctl: ambiguous, no layout */
  Capture twin = system;
  std::erase_if(twin.records, [](const std::vector<uint8_t> &record) { return (record[0x66] & 7) != (record[0x64] & 7); });
  CHECK(twin.records.size() >= 16 && !detect_map_entry_layout(twin.records, twin.map));

  /* a second name-like field 0x40 bytes before the real one: no layout */
  Capture copied = system;
  for (std::vector<uint8_t> &record : copied.records) std::memcpy(record.data() + 0x110, record.data() + 0x150, kMapEntryNameSize);
  CHECK(!detect_map_entry_layout(copied.records, copied.map));

  /* no map, other process's map, mixed sizes, too few entries: no layout */
  CHECK(!detect_map_entry_layout(system.records, {}));
  CHECK(!detect_map_entry_layout(system.records, game.map));
  Capture mixed = system;
  mixed.records[3].resize(0x170);
  CHECK(!detect_map_entry_layout(mixed.records, mixed.map));
  CHECK(!detect_map_entry_layout({system.records.begin(), system.records.begin() + 4}, system.map));
  CHECK(!detect_map_entry_layout({}, system.map));

  /* names short enough that one-byte-late reads are not names: the field still starts at its first byte */
  Capture shortnames = system;
  for (size_t i = 0; i < shortnames.records.size(); i++) {
    std::memset(shortnames.records[i].data() + 0x150, 0, kMapEntryNameSize);
    std::snprintf(reinterpret_cast<char *>(shortnames.records[i].data() + 0x150), kMapEntryNameSize, "n%zu", i % 20);
  }
  const std::optional<MapEntryLayout> found = detect_map_entry_layout(shortnames.records, shortnames.map);
  CHECK(found && found->name == 0x150);
}

static void regions() {
  std::vector<Region> map = {{0x3000, 0x4000, 3, ""}, {0x1000, 0x2000, 5, "eboot.bin"}};
  apply_names(map, {{0x3000, 0x4000, 3, "anon:heap"}, {0x1000, 0x2000, 5, "executable"}});
  CHECK(map[0].name == "anon:heap" && map[1].name == "eboot.bin"); /* own name wins */

  std::vector<Region> out = normalize_regions({{0x5000, 0x6000, 3, "b"},
                                               {0x1000, 0x2000, 3, "a"},
                                               {0x2000, 0x3000, 3, "a"},
                                               {0x3000, 0x4000, 1, "a"},
                                               {0x4000, 0x5000, 3, "a"},
                                               {0x9000, 0x9000, 3, "a"},
                                               {0x7000, 0x8000, 3, "b"}});
  CHECK(out.size() == 5);
  CHECK(out[0].start == 0x1000 && out[0].end == 0x3000); /* joined */
  CHECK(out[1].protection == 1);                         /* other protection: kept apart */
  CHECK(out[2].name == "a" && out[3].name == "b");       /* other name: kept apart */
  CHECK(out[4].start == 0x7000);                         /* gap: kept apart */
  for (size_t i = 1; i < out.size(); i++) CHECK(out[i - 1].end <= out[i].start);
}

static void splitter() {
  /* 0x1000 pages, page 2 missing, physical = virtual + 0x100000 */
  auto translate = [](Address va, uint64_t *phys, uint64_t *limit) {
    if ((va >> 12) == 2) return false;
    *phys = va + 0x100000;
    *limit = (((va >> 12) + 1) << 12) + 0x100000;
    return true;
  };
  std::vector<std::pair<uint64_t, size_t>> chunks;
  auto copy = [&](uint64_t phys, uint8_t *to, size_t n) {
    chunks.push_back({phys, n});
    std::memset(to, 0xAB, n);
    return true;
  };
  std::vector<uint8_t> buffer(0x3000);
  CHECK(copy_by_pages(0x0FF0, buffer.data(), 0x1010, translate, copy));
  CHECK(chunks.size() == 2);
  CHECK(chunks[0] == std::make_pair(uint64_t{0x100FF0}, size_t{0x10}));
  CHECK(chunks[1] == std::make_pair(uint64_t{0x101000}, size_t{0x1000}));
  CHECK(buffer[0x100F] == 0xAB && buffer[0x1010] == 0);

  chunks.clear();
  CHECK(!copy_by_pages(0x1800, buffer.data(), 0x1000, translate, copy)); /* runs into page 2 */
  CHECK(chunks.size() == 1);
  CHECK(!copy_by_pages(0x2000, buffer.data(), 1, translate, copy));
  CHECK(!copy_by_pages(0x1000, buffer.data(), 0, translate, copy));
  CHECK(!copy_by_pages(~0ull - 4, buffer.data(), 16, translate, copy)); /* wraps */
  CHECK(!copy_by_pages(0x1000, buffer.data(), 8, translate,
                       [](uint64_t, uint8_t *, size_t) { return false; }));
  /* a translation that makes no progress must fail, not spin */
  CHECK(!copy_by_pages(0x1000, buffer.data(), 8,
                       [](Address, uint64_t *phys, uint64_t *limit) { return *phys = *limit = 5, true; },
                       copy));
}

/* Physical memory for the walker: 4 KiB frames by number. */
struct FakePhys {
  std::vector<std::vector<uint64_t>> frames = std::vector<std::vector<uint64_t>>(16, std::vector<uint64_t>(512, 0));
  int reads = 0;
  bool read(uint64_t phys, void *out, size_t size) {
    reads++;
    if (phys % 4096 || size != 4096 || phys / 4096 >= frames.size()) return false;
    std::memcpy(out, frames[phys / 4096].data(), 4096);
    return true;
  }
};

static void walker() {
  /* va 0x400000..: PML4[0] -> frame 2, PDPT[0] -> frame 3, PD[2] -> frame 4 (4K pages), PD[3] = a 2 MiB page */
  FakePhys phys;
  phys.frames[1][0] = 0x2000 | 1;
  phys.frames[2][0] = 0x3000 | 1;
  phys.frames[3][2] = 0x4000 | 1;
  phys.frames[3][3] = 0x8000000000A00000ull | 0x80 | 1; /* NX bit set: masked out */
  phys.frames[4][0] = 0x100000 | 1;
  phys.frames[4][1] = 0x101000 | 1;
  phys.frames[4][2] = 0x500000 | 1;
  /* frames[4][3] not present */
  PageWalker walk(0x1000, [&phys](uint64_t at, void *out, size_t n) { return phys.read(at, out, n); });
  uint64_t at = 0, limit = 0;
  CHECK(walk.translate(0x400123, &at, &limit) && at == 0x100123 && limit == 0x101000);
  CHECK(phys.reads == 4);
  CHECK(walk.translate(0x401000, &at, &limit) && at == 0x101000 && limit == 0x102000);
  CHECK(walk.translate(0x402FFF, &at, &limit) && at == 0x500FFF);
  CHECK(phys.reads == 4); /* the table pages were kept */
  CHECK(!walk.translate(0x403000, &at, &limit));
  CHECK(walk.translate(0x600010, &at, &limit) && at == 0xA00010 && limit == 0xC00000 && phys.reads == 4);
  CHECK(!walk.translate(0x8000000000ull, &at, &limit)); /* PML4[1] absent */
  CHECK(!walk.translate(0x40000000, &at, &limit));      /* PDPT[1] absent */
  phys.frames[2][1] = 0xFF000 | 1;                      /* a table outside physical memory: the read fails */
  PageWalker fresh(0x1000, [&phys](uint64_t at2, void *out, size_t n) { return phys.read(at2, out, n); });
  CHECK(!fresh.translate(0x40000000, &at, &limit));
  CHECK(fresh.translate(0x400000, &at, &limit) && at == 0x100000); /* a failed level is not kept as cached */

  /* runs: the two neighbouring frames join, the third is elsewhere */
  const auto translate = [&walk](Address va, uint64_t *p, uint64_t *l) { return walk.translate(va, p, l); };
  std::vector<PhysRun> runs;
  CHECK(plan_runs(0x400800, 0x2000, 1 << 20, translate, runs));
  CHECK(runs.size() == 2 && runs[0].phys == 0x100800 && runs[0].size == 0x1800 && runs[1].phys == 0x500000 &&
        runs[1].size == 0x800);
  CHECK(plan_runs(0x400000, 0x2000, 0x1800, translate, runs)); /* cut at max_run */
  CHECK(runs.size() == 2 && runs[0].size == 0x1800 && runs[1].phys == 0x101800 && runs[1].size == 0x800);
  CHECK(!plan_runs(0x402000, 0x2000, 1 << 20, translate, runs)); /* runs into the missing page: nothing planned */
  CHECK(!plan_runs(0x400000, 0, 1 << 20, translate, runs) && !plan_runs(~0ull - 4, 16, 1 << 20, translate, runs));
  CHECK(plan_runs(0x600000, 0x200000, 0x80000, translate, runs) && runs.size() == 4); /* a large page in pieces */
}

static void bulk() {
  CHECK(copy_is_slow(1400, 64 << 10) && copy_is_slow(100, 4096));   /* direct memory: ~25 us per KiB */
  CHECK(!copy_is_slow(14, 64 << 10) && !copy_is_slow(6, 4096));     /* ordinary memory */
  CHECK(!copy_is_slow(50, 512));                                    /* too small to tell */
  std::vector<uint8_t> buffer(600 << 10, 0);
  place_marks(buffer.data(), buffer.size());
  CHECK(!marks_gone(buffer.data(), buffer.size())); /* nothing was copied */
  std::fill(buffer.begin(), buffer.begin() + (300 << 10), 7);
  CHECK(!marks_gone(buffer.data(), buffer.size())); /* stopped half way */
  std::fill(buffer.begin(), buffer.end(), 7);
  CHECK(marks_gone(buffer.data(), buffer.size()));
  uint8_t tiny[4] = {};
  place_marks(tiny, sizeof(tiny));
  CHECK(!marks_gone(tiny, sizeof(tiny))); /* no room for a mark: never trusted */
}

static void holes() {
  const std::vector<Region> map = {{0x1000, 0x2000, 5, ""}, {0x2000, 0x3000, 3, ""}, {0x5000, 0x6000, 3, ""}};
  CHECK(covered(map, 0x1800, 0x1000, kRead)); /* across two touching regions */
  CHECK(!covered(map, 0x2800, 0x1000, kRead)); /* runs into the hole */
  CHECK(!covered(map, 0x3000, 8, kRead) && !covered(map, 0x10, 16, kRead) && !covered(map, 0x6000, 1, kRead));
  CHECK(!covered(map, 0x1800, 0x1000, kWrite)); /* the first region is not writable */
  CHECK(covered(map, 0x5000, 0x1000, kRead | kWrite) && covered(map, 0x1000, 1, 0));
  CHECK(!covered(map, 0x5000, 0, kRead) && !covered({}, 0x1000, 1, kRead));
}

static void graphics() {
  /* page flags measured on 11.40 (NOTES.md): only the write-combined / uncached ones are graphics */
  CHECK(pte_is_graphics(0x80000000000000f7ull) && pte_is_graphics(0x87f));
  for (uint64_t flags : {0x067ull, 0xc67ull, 0x025ull, 0xca5ull, 0xc25ull, 0xc65ull, 0xc27ull, 0x8000000000000c67ull})
    CHECK(!pte_is_graphics(flags));

  /* pages: 0x10000.. write-back, 0x20000.. graphics from its third page on, 0x30000.. nothing present */
  int probes = 0;
  const auto entry_at = [&probes](Address va) -> uint64_t {
    probes++;
    if (va >= 0x10000 && va < 0x20000) return 0x067;
    if (va >= 0x22000 && va < 0x30000) return 0x0f7;
    return 0;
  };
  GraphicsMarks marks;
  std::vector<Region> map = {{0x10000, 0x20000, 3, ""}, {0x20000, 0x30000, 3, ""}, {0x30000, 0x40000, 3, ""},
                             {0x40000, 0x50000, 0, ""}};
  const std::vector<Region> fresh = map;
  marks.mark(map, {1, 2, 3, 4}, entry_at);
  CHECK(!(map[0].protection & kGraphics) && (map[1].protection & kGraphics) && !(map[2].protection & kGraphics));
  CHECK(map[3].protection == 0); /* not readable: never probed */
  CHECK(probes == 1 + 3 + 16);

  map = fresh;
  probes = 0;
  marks.mark(map, {1, 2, 3, 4}, entry_at);
  CHECK((map[1].protection & kGraphics) && probes == 16); /* verdicts kept; the empty one is probed again */

  map = fresh;
  probes = 0;
  marks.mark(map, {1, 9, 3, 4}, entry_at); /* replaced by another mapping at the same place */
  CHECK((map[1].protection & kGraphics) && probes == 3 + 16);

  map = {{0x10000, 0x20000, 3, ""}, {0x20000, 0x28000, 3, ""}};
  probes = 0;
  marks.mark(map, {}, entry_at); /* other end, no offsets: probed again */
  CHECK(!(map[0].protection & kGraphics) && (map[1].protection & kGraphics) && probes == 1 + 3);

  /* a big mapping is probed over its first kProbePages only */
  map = {{0x100000, 0x10000000, 1, ""}};
  probes = 0;
  marks.mark(map, {}, entry_at);
  CHECK(probes == static_cast<int>(GraphicsMarks::kProbePages) && map[0].protection == 1);

  /* the bit keeps graphics apart from the data next to it when regions are joined */
  map = {{0x10000, 0x20000, 3, ""}, {0x20000, 0x30000, 3, ""}};
  marks.mark(map, {}, entry_at);
  CHECK(normalize_regions(map).size() == 2);
}

static void processes() {
  uint8_t info[kAppInfoBytes] = {};
  std::memcpy(info + kAppInfoTitleId, "PPSA15508", 9);
  CHECK(title_id_from_app_info(info) == "PPSA15508");
  info[kAppInfoTitleId + 3] = 0x07;
  CHECK(title_id_from_app_info(info).empty());
  std::memset(info, 0, sizeof(info));
  CHECK(title_id_from_app_info(info).empty());

  std::vector<ProcessInfo> list = {{10, "SceShellUI", "NPXS40087"}, {20, "eboot.bin", "PPSA15508"},
                                   {30, "kernel", ""},             {40, "eboot.bin", "CUSA00001"}};
  games_first(list);
  CHECK(list[0].pid == 20 && list[1].pid == 40 && list[2].pid == 10 && list[3].pid == 30);
}

TEST_MAIN({
  firmware_rule();
  vmmap();
  kernel_entry();
  layout_detection();
  regions();
  splitter();
  walker();
  bulk();
  holes();
  graphics();
  processes();
})
