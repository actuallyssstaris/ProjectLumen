#include "memdbg/fake_memory.hpp"
#include "memdbg/test.hpp"
#include "view/view.hpp"

using namespace memdbg;

static std::vector<uint8_t> ramp(size_t size, uint8_t first = 0) {
  std::vector<uint8_t> bytes(size);
  for (size_t i = 0; i < size; i++) bytes[i] = uint8_t(first + i);
  return bytes;
}

static void run() {
  FakeMemory memory;
  memory.map(0x10000, ramp(0x2000, 1), kRead | kWrite, "anon:a");
  memory.map(0x12000, ramp(0x1000, 7), kRead, "libc.prx"); /* touches anon:a */
  memory.map(0x14000, ramp(0x1000, 9), kWrite, "anon:noread");
  memory.map(0x16000, ramp(0x20000), kRead | kWrite, "anon:big");

  { /* inside one region: one read, one span */
    memory.reads = 0;
    const ViewWindow w = read_window(memory, 0x10010, 0x100);
    CHECK(w.bytes.size() == 0x100 && w.bytes[0] == 0x11 && w.bytes[0xff] == 0x10);
    CHECK(w.spans.size() == 1 && w.spans[0].readable && w.spans[0].offset == 0 && w.spans[0].length == 0x100);
    CHECK(w.regions.size() == 1 && w.regions[0].name == "anon:a" && w.spans[0].region == 0);
    CHECK(memory.reads == 1 && !w.truncated);
  }
  { /* hole before, region border, hole, unreadable region, hole */
    memory.reads = 0;
    const ViewWindow w = read_window(memory, 0xf000, 0x7000);
    CHECK(w.spans.size() == 6);
    CHECK(!w.spans[0].readable && w.spans[0].region == -1 && w.spans[0].length == 0x1000);
    CHECK(w.spans[1].readable && w.spans[1].offset == 0x1000 && w.spans[1].length == 0x2000);
    CHECK(w.regions[size_t(w.spans[1].region)].name == "anon:a");
    CHECK(w.spans[2].readable && w.spans[2].offset == 0x3000 && w.spans[2].length == 0x1000);
    CHECK(w.regions[size_t(w.spans[2].region)].name == "libc.prx");
    CHECK(!w.spans[3].readable && w.spans[3].region == -1 && w.spans[3].length == 0x1000);
    CHECK(!w.spans[4].readable && w.regions[size_t(w.spans[4].region)].name == "anon:noread");
    CHECK(!w.spans[5].readable && w.spans[5].region == -1 && w.spans[5].offset == 0x6000);
    CHECK(w.bytes[0] == 0 && w.bytes[0x1000] == 1 && w.bytes[0x3000] == 7 && w.bytes[0x5000] == 0);
    CHECK(w.regions.size() == 3 && memory.reads <= 4); /* page-wise, never byte-wise */
    size_t covered = 0;
    for (const ViewSpan &span : w.spans) {
      CHECK(span.offset == covered);
      covered += span.length;
    }
    CHECK(covered == w.bytes.size());
  }
  { /* the cap, and the end of the address space */
    const ViewWindow w = read_window(memory, 0x16000, 0x20000);
    CHECK(w.truncated && w.bytes.size() == kViewMaxWindow && w.spans.size() == 1 && w.spans[0].readable);
    const ViewWindow top = read_window(memory, ~0ull - 0xf, 0x100);
    CHECK(top.truncated && top.bytes.size() == 0x10 && top.spans.size() == 1 && !top.spans[0].readable);
    const ViewWindow none = read_window(memory, 0x10000, 0);
    CHECK(none.bytes.empty() && none.spans.empty());
  }
  { /* a stale map: the region is listed but half of it is gone -> page-wise fallback */
    struct Stale final : MemoryAccess {
      FakeMemory &real;
      explicit Stale(FakeMemory &m) : real(m) {}
      bool read(Address a, void *out, size_t n) override { return real.read(a, out, n); }
      bool write(Address, const void *, size_t) override { return false; }
      std::vector<Region> regions() override { return {{0x10000, 0x16000, kRead, "anon:stale"}}; }
    } stale(memory);
    memory.reads = 0;
    const ViewWindow w = read_window(stale, 0x11800, 0x3000);
    CHECK(w.spans.size() == 2 && w.spans[0].readable && w.spans[0].length == 0x1800);
    CHECK(!w.spans[1].readable && w.spans[1].length == 0x1800 && w.spans[1].region == 0);
    CHECK(w.bytes[0] == uint8_t(0x1801) && w.bytes[0x800] == 7 && w.bytes[0x1800] == 0);
    CHECK(memory.reads == 5);
  }

  { /* changes and ages over several polls */
    FakeMemory live;
    std::vector<uint8_t> &block = live.map(0x1000, std::vector<uint8_t>(0x100, 0));
    ChangeWatcher watcher(3);
    ChangeReport r = watcher.poll(live, 0x1000, 0x40);
    CHECK(r.changed.empty() && r.ages.size() == 0x40 && r.window.bytes.size() == 0x40);
    block[4] = 1; block[5] = 1; block[6] = 1; block[0x20] = 9;
    r = watcher.poll(live, 0x1000, 0x40);
    CHECK(r.changed.size() == 2 && r.changed[0].offset == 4 && r.changed[0].length == 3);
    CHECK(r.changed[1].offset == 0x20 && r.changed[1].length == 1);
    CHECK(r.ages[4] == 1 && r.ages[6] == 1 && r.ages[7] == 0 && r.ages[0x20] == 1);
    block[5] = 2;
    r = watcher.poll(live, 0x1000, 0x40);
    CHECK(r.changed.size() == 1 && r.changed[0].offset == 5 && r.changed[0].length == 1);
    CHECK(r.ages[4] == 2 && r.ages[5] == 1 && r.ages[6] == 2 && r.ages[0x20] == 2);
    r = watcher.poll(live, 0x1000, 0x40);
    CHECK(r.changed.empty() && r.ages[4] == 3 && r.ages[5] == 2);
    r = watcher.poll(live, 0x1000, 0x40);
    CHECK(r.ages[4] == 0 && r.ages[5] == 3 && r.ages[0x20] == 0); /* faded after 3 polls */
    r = watcher.poll(live, 0x1000, 0x40);
    CHECK(r.ages[5] == 0);

    /* scrolling keeps the history of the bytes still in view; new bytes are not "changed" */
    block[0x30] = 5;
    r = watcher.poll(live, 0x1000, 0x40);
    block[0x50] = 5;
    r = watcher.poll(live, 0x1020, 0x40);
    CHECK(r.changed.empty() && r.ages[0x10] == 2 && r.ages[0x30] == 0);
    block[0x50] = 6;
    r = watcher.poll(live, 0x1020, 0x40);
    CHECK(r.changed.size() == 1 && r.changed[0].offset == 0x30);

    /* a page that disappears and comes back with other bytes is not a change */
    live.unmap(0x1000);
    r = watcher.poll(live, 0x1020, 0x40);
    CHECK(r.changed.empty() && !r.window.spans[0].readable);
    live.map(0x1000, std::vector<uint8_t>(0x100, 0x77));
    r = watcher.poll(live, 0x1020, 0x40);
    CHECK(r.changed.empty());
    watcher.reset();
    r = watcher.poll(live, 0x1020, 0x40);
    CHECK(r.changed.empty() && r.ages[0x30] == 0);
    /* bounded: a huge request keeps one capped snapshot */
    r = watcher.poll(live, 0x1000, 1u << 30);
    CHECK(r.ages.size() == kViewMaxWindow && r.window.truncated);
  }
}

/* The viewer's memory keeps the map: a few bytes a second must not list a big game's regions each time. */
static void test_map_cache() {
  struct Counting final : MemoryAccess {
    FakeMemory memory;
    int maps = 0;
    bool read(Address address, void *out, size_t size) override { return memory.read(address, out, size); }
    bool write(Address address, const void *data, size_t size) override { return memory.write(address, data, size); }
    std::vector<Region> regions() override {
      maps++;
      return memory.regions();
    }
  } game;
  game.memory.map(0x1000, std::vector<uint8_t>(0x100, 0x11));

  const std::unique_ptr<MemoryAccess> kept = make_map_cache(game, 60000, 0);
  for (int i = 0; i < 20; i++) CHECK(read_window(*kept, 0x1010, 0x20).spans[0].readable);
  CHECK(game.maps == 1);
  /* a region mapped since is not seen while every read works... */
  game.memory.map(0x3000, std::vector<uint8_t>(0x100, 0x33));
  CHECK(!read_window(*kept, 0x3000, 0x10).spans[0].readable && game.maps == 1);
  /* ...a read that fails has the map read again: here a region that went away */
  game.memory.unmap(0x1000);
  CHECK(!read_window(*kept, 0x1010, 0x20).spans[0].readable && game.maps == 1);
  ViewWindow window = read_window(*kept, 0x3000, 0x10);
  CHECK(window.spans[0].readable && window.bytes[0] == 0x33 && game.maps == 2);
  CHECK(read_window(*kept, 0x1010, 0x20).regions.empty() && game.maps == 2); /* the gone region is unmapped now, no read tried */
  /* writes go through, and do not touch the kept map */
  const uint8_t byte = 0x44;
  CHECK(kept->write(0x3001, &byte, 1) && read_window(*kept, 0x3000, 0x10).bytes[1] == 0x44 && game.maps == 2);

  /* a failed read does not list the map more often than retry_ms; fresh_ms 0 lists every time */
  game.maps = 0;
  const std::unique_ptr<MemoryAccess> patient = make_map_cache(game, 60000, 60000);
  read_window(*patient, 0x3000, 0x10);
  game.memory.unmap(0x3000);
  for (int i = 0; i < 5; i++) CHECK(!read_window(*patient, 0x3000, 0x10).spans[0].readable);
  CHECK(game.maps == 1);
  game.maps = 0;
  const std::unique_ptr<MemoryAccess> never = make_map_cache(game, 0, 0);
  for (int i = 0; i < 5; i++) read_window(*never, 0x3000, 0x10);
  CHECK(game.maps == 5);
}

TEST_MAIN({
  run();
  test_map_cache();
})
