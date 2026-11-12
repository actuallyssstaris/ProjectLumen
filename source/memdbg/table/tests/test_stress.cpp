/* Edits, reads, imports and a memory that comes and goes while the freeze thread ticks. */
#include "memdbg/fake_memory.hpp"
#include "memdbg/test.hpp"
#include "table/table.hpp"

#include <atomic>
#include <chrono>
#include <thread>

using namespace memdbg;

namespace {

void test_stress() {
  FakeMemory memory;
  memory.map(0x1000, std::vector<uint8_t>(0x100), kRead | kWrite, "game");
  memory.map(0x9000, std::vector<uint8_t>(0x100)); /* never frozen: must stay zero */
  const uint64_t target = 0x1080;
  memory.write(0x1000, &target, sizeof(target));

  AddressTable table;
  table.set_memory(&memory);
  TableEntry guard;
  guard.type = ValueType::U64;
  guard.address = 0x9000;
  table.add(guard);
  TableEntry kept;
  kept.type = ValueType::I32;
  kept.pointer = PointerPath{"game", 0, {0x10}};
  kept.active = true;
  kept.frozen_value = "-7";
  const uint32_t kept_id = table.add(kept);

  std::atomic<bool> stop{false};
  std::atomic<size_t> writes{0}, ticks{0}, odd{0};
  std::vector<std::thread> threads;
  threads.emplace_back([&] {
    while (!stop) {
      const TickReport report = table.tick();
      writes += report.writes;
      ticks++;
    }
  });
  threads.emplace_back([&] { /* the user: adds, edits, reorders, removes */
    for (int i = 0; !stop; i++) {
      TableEntry entry;
      entry.type = static_cast<ValueType>(i % 13);
      entry.length = value_size(entry.type) ? 0 : 8;
      entry.address = 0x1020 + static_cast<Address>(i % 32);
      entry.active = i % 2;
      const uint32_t id = table.add(entry);
      table.edit(id, [&](TableEntry &e) { e.label = "entry " + std::to_string(i); e.active = !e.active; });
      table.move(id, static_cast<size_t>(i) % 4);
      table.write(id, "1");
      if (i % 3) table.remove(id);
      if (table.entries().size() > 200) table.import_json(table.export_json("T", "1"), i % 2);
    }
  });
  threads.emplace_back([&] { /* the page: polls values and the list */
    while (!stop) {
      /* Counted, not CHECKed: the harness counters are not atomic. */
      for (const LiveValue &value : table.read_all()) odd += !value.readable && value.text != "??";
      odd += table.entries().size() > kTableMaxEntries;
    }
  });
  threads.emplace_back([&] { /* the game: changes the value, exits, comes back */
    for (int i = 0; !stop; i++) {
      const int32_t value = i;
      memory.write(0x1090, &value, sizeof(value));
      if (i % 50 == 0) {
        memory.unmap(0x1000);
        std::this_thread::yield();
        memory.map(0x1000, std::vector<uint8_t>(0x100), kRead | kWrite, "game");
        memory.write(0x1000, &target, sizeof(target));
      }
      if (i % 500 == 0) {
        table.set_memory(nullptr);
        table.set_memory(&memory);
      }
    }
  });
  std::this_thread::sleep_for(std::chrono::milliseconds(1500));
  stop = true;
  for (std::thread &thread : threads) thread.join();

  uint64_t untouched = 1;
  CHECK(memory.read(0x9000, &untouched, sizeof(untouched)) && untouched == 0);
  CHECK(ticks > 10 && writes > 0 && odd == 0);
  /* The import with replace drops the first entries; whatever is left still works. */
  if (table.get(kept_id)) {
    int32_t value = 0;
    CHECK(table.tick().failed.empty() && memory.read(0x1090, &value, 4) && value == -7);
  }
  std::printf("  stress: %zu ticks, %zu freeze writes, %zu entries\n", ticks.load(), writes.load(),
              table.entries().size());
}

} // namespace

TEST_MAIN(test_stress())
