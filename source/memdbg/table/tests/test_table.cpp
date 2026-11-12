#include "memdbg/fake_memory.hpp"
#include "memdbg/test.hpp"
#include "table/table.hpp"

using namespace memdbg;

namespace {

template <typename T> void poke(FakeMemory &memory, Address address, T value) {
  memory.write(address, &value, sizeof(value));
}
template <typename T> T peek(FakeMemory &memory, Address address) {
  T value{};
  memory.read(address, &value, sizeof(value));
  return value;
}

TableEntry fixed(ValueType type, Address address, uint32_t length = 0) {
  TableEntry entry;
  entry.type = type;
  entry.address = address;
  entry.length = length;
  return entry;
}

LiveValue live(AddressTable &table, uint32_t id) {
  for (const LiveValue &value : table.read_all())
    if (value.id == id) return value;
  return {};
}

void test_entries() {
  AddressTable table;
  std::string error;
  const uint32_t a = table.add(fixed(ValueType::I32, 0x1000));
  const uint32_t b = table.add(fixed(ValueType::Utf8, 0x1000, 8));
  const uint32_t c = table.add(fixed(ValueType::F32, 0x1000));
  CHECK(a && b && c && a != b && b != c);
  CHECK(!table.add(fixed(ValueType::Utf8, 0x1000, 0), &error) && error == "bad length");
  CHECK(!table.add(fixed(ValueType::Utf16, 0x1000, 3)) && !table.add(fixed(ValueType::Bytes, 0, kTableMaxValueLength + 1)));
  TableEntry bad = fixed(ValueType::I32, 0);
  bad.label = "\xff";
  CHECK(!table.add(bad));
  bad.label.clear();
  bad.frozen_value = "abc";
  CHECK(!table.add(bad));

  CHECK(table.move(c, 0) && table.entries()[0].id == c && table.entries()[2].id == b);
  CHECK(table.move(c, 99) && table.entries()[2].id == c && !table.move(999, 0));
  CHECK(table.edit(a, [](TableEntry &entry) { entry.label = "Health"; entry.id = 77; }));
  CHECK(table.get(a) && table.get(a)->label == "Health" && !table.get(77));
  /* A change that does not validate leaves the entry alone. */
  CHECK(!table.edit(a, [](TableEntry &entry) { entry.type = ValueType::Bytes; }, &error));
  CHECK(table.get(a)->type == ValueType::I32 && !table.edit(999, [](TableEntry &) {}));
  CHECK(table.remove(b) && !table.remove(b) && table.entries().size() == 2);
  CHECK(table.add(fixed(ValueType::U8, 0)) > c); /* ids are never reused */

  AddressTable full;
  for (size_t i = 0; i < kTableMaxEntries; i++) full.add(fixed(ValueType::U8, i));
  CHECK(!full.add(fixed(ValueType::U8, 0), &error) && error == "table full");
}

void test_live_values() {
  FakeMemory memory;
  memory.map(0x1000, std::vector<uint8_t>(64));
  AddressTable table;
  const uint32_t number = table.add(fixed(ValueType::I32, 0x1000));
  const uint32_t name = table.add(fixed(ValueType::Utf16, 0x1010, 16));
  const uint32_t outside = table.add(fixed(ValueType::U64, 0x103c)); /* runs past the block */
  CHECK(live(table, number).text == "??" && !live(table, number).readable); /* not attached */
  std::string error;
  CHECK(!table.write(number, "5", &error) && error == "not attached");

  table.set_memory(&memory);
  CHECK(table.write(number, "-42") && peek<int32_t>(memory, 0x1000) == -42);
  CHECK(live(table, number).text == "-42" && live(table, number).address == 0x1000);
  CHECK(table.write(name, "Zoë 🎮") && live(table, name).text == "Zoë 🎮");
  CHECK(table.write(name, "ab") && live(table, name).text == "ab" && peek<uint16_t>(memory, 0x1014) == 0);
  CHECK(!table.write(number, "1.5", &error) && error == "value does not fit the type");
  CHECK(!table.write(name, "123456789") && !table.write(999, "1"));
  CHECK(live(table, outside).text == "??" && live(table, outside).broken_step == -1);
  CHECK(!table.write(outside, "1", &error) && error == "address is not readable");
  CHECK(table.read_all().size() == 3);
}

void test_pointer_paths() {
  FakeMemory memory;
  memory.map(0x400000, std::vector<uint8_t>(0x100), kRead | kExecute, "eboot.bin");
  memory.map(0x500000, std::vector<uint8_t>(0x100), kRead | kWrite, "eboot.bin"); /* its data: not the base */
  memory.map(0x10000, std::vector<uint8_t>(0x100));
  memory.map(0x20000, std::vector<uint8_t>(0x100));
  poke<uint64_t>(memory, 0x400020, 0x10000); /* module + 0x20 -> A */
  poke<uint64_t>(memory, 0x10010, 0x20040);  /* A + 0x10 -> B + 0x40 */
  poke<int32_t>(memory, 0x20038, 1234);      /* value at B + 0x40 - 8 */

  AddressTable table;
  table.set_memory(&memory);
  TableEntry entry = fixed(ValueType::I32, 0);
  entry.pointer = PointerPath{"eboot.bin", 0x20, {0x10, -8}};
  const uint32_t by_module = table.add(entry);
  entry.pointer = PointerPath{"", 0x400020, {0x10, -8}};
  const uint32_t by_address = table.add(entry);
  entry.pointer = PointerPath{"", 0x20038, {}};
  const uint32_t no_offsets = table.add(entry);
  for (uint32_t id : {by_module, by_address, no_offsets}) {
    const LiveValue value = live(table, id);
    CHECK(value.readable && value.text == "1234" && value.address == 0x20038 && value.broken_step == -1);
  }
  CHECK(table.write(by_module, "77") && peek<int32_t>(memory, 0x20038) == 77);

  entry.pointer = PointerPath{"libnone.prx", 0x20, {0x10}};
  const LiveValue no_module = live(table, table.add(entry));
  CHECK(!no_module.readable && no_module.text == "??" && no_module.broken_step == 0);
  entry.pointer = PointerPath{"", 0x999000, {0x10, -8}};
  CHECK(live(table, table.add(entry)).broken_step == 1);
  poke<uint64_t>(memory, 0x10010, 0xdead0000); /* the second hop now points nowhere */
  CHECK(live(table, by_module).broken_step == -1 && !live(table, by_module).readable);
  poke<uint64_t>(memory, 0x400020, 0xdead0000);
  LiveValue broken = live(table, by_module);
  CHECK(broken.broken_step == 2 && broken.address == 0 && broken.text == "??");
  CHECK(!table.write(by_module, "1"));

  entry.pointer = PointerPath{"", 0, std::vector<int64_t>(kTableMaxOffsets + 1, 0)};
  CHECK(!table.add(entry));

  /* where a module starts is asked once, not on every read and every tick of the freeze loop */
  struct Counting final : MemoryAccess {
    FakeMemory &memory;
    int maps = 0;
    explicit Counting(FakeMemory &m) : memory(m) {}
    bool read(Address address, void *out, size_t size) override { return memory.read(address, out, size); }
    bool write(Address address, const void *data, size_t size) override { return memory.write(address, data, size); }
    std::vector<Region> regions() override {
      maps++;
      return memory.regions();
    }
  } counting(memory);
  poke<uint64_t>(memory, 0x400020, 0x10000);
  poke<uint64_t>(memory, 0x10010, 0x20040);
  AddressTable kept;
  kept.set_memory(&counting);
  entry.pointer = PointerPath{"eboot.bin", 0x20, {0x10, -8}};
  entry.active = true;
  const uint32_t frozen = kept.add(entry);
  entry.active = false;
  entry.pointer = PointerPath{"eboot.bin", 0x28, {}};
  kept.add(entry);
  entry.pointer = PointerPath{"libnone.prx", 0, {}};
  const uint32_t missing = kept.add(entry);
  for (int i = 0; i < 50; i++) {
    kept.tick();
    kept.read_all();
  }
  CHECK(counting.maps == 2); /* once for the module that is there, once for the one that is not */
  CHECK(live(kept, frozen).readable && live(kept, frozen).address == 0x20038 && live(kept, missing).broken_step == 0);
  kept.set_memory(&counting); /* attached again: both asked again */
  CHECK(live(kept, frozen).readable && counting.maps == 4);
}

void test_freeze() {
  FakeMemory memory;
  memory.map(0x1000, std::vector<uint8_t>(64));
  AddressTable table;
  table.set_memory(&memory);
  poke<int32_t>(memory, 0x1000, 100);
  poke<int32_t>(memory, 0x1004, 50);
  const uint32_t health = table.add(fixed(ValueType::I32, 0x1000));
  const uint32_t idle = table.add(fixed(ValueType::I32, 0x1004));

  CHECK(table.tick().writes == 0 && table.tick().failed.empty());
  /* Freezing with no value captures the live one, without a write. */
  CHECK(table.edit(health, [](TableEntry &entry) { entry.active = true; }));
  TickReport report = table.tick();
  CHECK(report.writes == 0 && report.failed.empty() && table.get(health)->frozen_value == "100");
  poke<int32_t>(memory, 0x1000, 60);
  poke<int32_t>(memory, 0x1004, 7);
  report = table.tick();
  CHECK(report.writes == 1 && peek<int32_t>(memory, 0x1000) == 100);
  CHECK(peek<int32_t>(memory, 0x1004) == 7); /* never touches what is not frozen */
  CHECK(table.tick().writes == 0);

  /* A value kept but not active is not written either. */
  CHECK(table.edit(idle, [](TableEntry &entry) { entry.frozen_value = "999"; }));
  CHECK(table.tick().writes == 0 && peek<int32_t>(memory, 0x1004) == 7);

  /* Writing a frozen entry moves the freeze. */
  CHECK(table.write(health, "250") && table.tick().writes == 0 && peek<int32_t>(memory, 0x1000) == 250);
  poke<int32_t>(memory, 0x1000, 1);
  CHECK(table.tick().writes == 1 && peek<int32_t>(memory, 0x1000) == 250);

  table.edit(health, [](TableEntry &entry) { entry.mode = FreezeMode::NeverDecrease; });
  poke<int32_t>(memory, 0x1000, 300); /* a pickup: allowed, and the floor follows */
  CHECK(table.tick().writes == 0 && peek<int32_t>(memory, 0x1000) == 300);
  poke<int32_t>(memory, 0x1000, 290);
  CHECK(table.tick().writes == 1 && peek<int32_t>(memory, 0x1000) == 300);

  table.edit(health, [](TableEntry &entry) { entry.mode = FreezeMode::NeverIncrease; entry.frozen_value = "-5"; });
  poke<int32_t>(memory, 0x1000, -9);
  CHECK(table.tick().writes == 0 && table.get(health)->frozen_value == "-9");
  poke<int32_t>(memory, 0x1000, 4);
  CHECK(table.tick().writes == 1 && peek<int32_t>(memory, 0x1000) == -9);

  table.edit(health, [](TableEntry &entry) { entry.active = false; });
  poke<int32_t>(memory, 0x1000, 4);
  CHECK(table.tick().writes == 0 && peek<int32_t>(memory, 0x1000) == 4);

  /* Floats and strings freeze by bytes; the Never* modes mean exact for a string. */
  TableEntry speed = fixed(ValueType::F32, 0x1010);
  speed.active = true;
  speed.frozen_value = "0.1";
  speed.mode = FreezeMode::NeverDecrease;
  table.add(speed);
  TableEntry name = fixed(ValueType::Utf8, 0x1020, 8);
  name.active = true;
  name.frozen_value = "żółw";
  name.mode = FreezeMode::NeverIncrease;
  const uint32_t name_id = table.add(name);
  CHECK(table.tick().writes == 2 && peek<float>(memory, 0x1010) == 0.1f && table.tick().writes == 0);
  poke<float>(memory, 0x1010, 0.05f);
  poke<uint8_t>(memory, 0x1020, 'x');
  CHECK(table.tick().writes == 2 && peek<float>(memory, 0x1010) == 0.1f);
  CHECK(live(table, name_id).text == "żółw");
}

void test_memory_comes_and_goes() {
  FakeMemory memory;
  memory.map(0x1000, std::vector<uint8_t>(16));
  memory.map(0x3000, std::vector<uint8_t>(16), kRead | kWrite, "game");
  AddressTable table;
  table.set_memory(&memory);
  TableEntry direct = fixed(ValueType::U16, 0x1000);
  direct.active = true;
  direct.frozen_value = "9";
  const uint32_t a = table.add(direct);
  TableEntry path = fixed(ValueType::U16, 0);
  path.pointer = PointerPath{"game", 0, {4}};
  path.active = true; /* no value yet, and its target is not there yet */
  const uint32_t b = table.add(path);
  const uint32_t passive = table.add(fixed(ValueType::U16, 0x5000));

  TickReport report = table.tick();
  CHECK(report.writes == 1 && report.failed == std::vector<uint32_t>({b}));
  CHECK(!table.get(b)->frozen_value && passive);

  memory.unmap(0x1000);
  memory.unmap(0x3000);
  const size_t reads = memory.reads;
  for (int i = 0; i < 50; i++) {
    report = table.tick();
    CHECK(report.writes == 0 && report.failed == std::vector<uint32_t>({a, b}));
  }
  /* one attempt per entry per tick, no retries (the path's module is still believed to be where it was) */
  CHECK(memory.reads - reads <= 100);
  CHECK(table.get(a)->active && table.get(a)->frozen_value == "9");

  table.set_memory(nullptr); /* detached: the process vanished */
  report = table.tick();
  CHECK(report.writes == 0 && report.failed.size() == 2 && table.read_all()[0].text == "??");

  table.set_memory(&memory);
  memory.map(0x1000, std::vector<uint8_t>(16));
  memory.map(0x3000, std::vector<uint8_t>(16), kRead | kWrite, "game");
  memory.map(0x7000, std::vector<uint8_t>(16));
  poke<uint64_t>(memory, 0x3000, 0x7000);
  poke<uint16_t>(memory, 0x7004, 31);
  report = table.tick();
  CHECK(report.writes == 1 && report.failed.empty() && peek<uint16_t>(memory, 0x1000) == 9);
  CHECK(table.get(b)->frozen_value == "31"); /* captured once it could be read */
  poke<uint16_t>(memory, 0x7004, 2);
  CHECK(table.tick().writes == 1 && peek<uint16_t>(memory, 0x7004) == 31);

  /* Readable but not writable is a failure, not a write. */
  memory.unmap(0x1000);
  FakeMemory read_only;
  struct NoWrite final : MemoryAccess {
    FakeMemory *inner;
    bool read(Address address, void *out, size_t size) override { return inner->read(address, out, size); }
    bool write(Address, const void *, size_t) override { return false; }
    std::vector<Region> regions() override { return inner->regions(); }
  } no_write;
  no_write.inner = &read_only;
  read_only.map(0x1000, std::vector<uint8_t>(16));
  table.set_memory(&no_write);
  report = table.tick();
  CHECK(report.writes == 0 && report.failed == std::vector<uint32_t>({a, b}));
}

} // namespace

TEST_MAIN({
  test_entries();
  test_live_values();
  test_pointer_paths();
  test_freeze();
  test_memory_comes_and_goes();
})
