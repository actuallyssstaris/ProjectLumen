#include "core/core.hpp"
#include "memdbg/fake_memory.hpp"
#include "memdbg/test.hpp"

#include <cstdlib>
#include <cstring>
#include <functional>

using namespace memdbg;

namespace {

constexpr size_t kPage = 16384;
constexpr Address kBase = 0x200000;

template <class T> std::vector<uint8_t> pack(std::initializer_list<T> values) {
  std::vector<uint8_t> out(values.size() * sizeof(T));
  std::memcpy(out.data(), values.begin(), out.size());
  return out;
}
template <class T> void put(std::vector<uint8_t> &bytes, size_t offset, T value) {
  std::memcpy(bytes.data() + offset, &value, sizeof value);
}
template <class T> ValueBytes raw(T value) {
  ValueBytes out{};
  std::memcpy(out.data(), &value, sizeof value);
  return out;
}
template <class T> ScanQuery query(Compare compare, T a = {}, T b = {}, double tolerance = 0) {
  return {compare, raw(a), raw(b), tolerance};
}

/* The hit addresses as value indexes from kBase. */
std::vector<int> slots(Scanner &scanner, size_t size) {
  std::vector<int> out;
  for (const Hit &hit : scanner.page(0, 1000)) out.push_back(int((hit.address - kBase) / size));
  return out;
}
using Slots = std::vector<int>;

/* FakeMemory seen as one region (so holes are inside it), with a hook on every read. */
struct Wrapped final : MemoryAccess {
  FakeMemory &inner;
  bool one_region = false;
  std::function<void()> on_read;
  explicit Wrapped(FakeMemory &memory) : inner(memory) {}
  bool read(Address address, void *out, size_t size) override {
    if (on_read) on_read();
    return inner.read(address, out, size);
  }
  bool write(Address address, const void *data, size_t size) override {
    return inner.write(address, data, size);
  }
  std::vector<Region> regions() override {
    std::vector<Region> all = inner.regions();
    if (!one_region || all.empty()) return all;
    return {{all.front().start, all.back().end, kRead | kWrite, ""}};
  }
};

void integers() {
  FakeMemory memory;
  auto &bytes = memory.map(kBase, pack<int32_t>({5, 10, 15, 20, -3, 10}));
  Scanner scanner(memory);
  ScanControl control;
  auto first = [&](ScanQuery q) {
    CHECK(scanner.first_scan({ValueType::I32, q, 0, {}}, control) == ScanStatus::Done);
    return slots(scanner, 4);
  };
  CHECK(first(query<int32_t>(Compare::Exact, 10)) == (Slots{1, 5}));
  CHECK(control.progress == 1 && control.hits == 2 && scanner.count() == 2 && !scanner.truncated());
  CHECK(first(query<int32_t>(Compare::Not, 10)) == (Slots{0, 2, 3, 4}));
  CHECK(first(query<int32_t>(Compare::Greater, 10)) == (Slots{2, 3}));
  CHECK(first(query<int32_t>(Compare::Less, 10)) == (Slots{0, 4}));
  CHECK(first(query<int32_t>(Compare::Between, 10, 15)) == (Slots{1, 2, 5}));
  CHECK(first(query<int32_t>(Compare::Between, 15, 10)) == (Slots{1, 2, 5}));
  CHECK(first(query<int32_t>(Compare::Unknown)) == (Slots{0, 1, 2, 3, 4, 5}));
  CHECK(!scanner.undo()); /* nothing before a first scan */

  bytes = pack<int32_t>({7, 10, 12, 21, -5, 10});
  auto next = [&](ScanQuery q) {
    CHECK(scanner.next_scan(q, control) == ScanStatus::Done);
    const Slots found = slots(scanner, 4);
    CHECK(scanner.undo() && scanner.count() == 6 && !scanner.undo());
    return found;
  };
  CHECK(next(query<int32_t>(Compare::Changed)) == (Slots{0, 2, 3, 4}));
  CHECK(next(query<int32_t>(Compare::Unchanged)) == (Slots{1, 5}));
  CHECK(next(query<int32_t>(Compare::Increased)) == (Slots{0, 3}));
  CHECK(next(query<int32_t>(Compare::Decreased)) == (Slots{2, 4}));
  CHECK(next(query<int32_t>(Compare::IncreasedBy, 2)) == (Slots{0}));
  CHECK(next(query<int32_t>(Compare::DecreasedBy, 3)) == (Slots{2}));
  CHECK(next(query<int32_t>(Compare::Exact, 21)) == (Slots{3}));
  CHECK(next(query<int32_t>(Compare::Not, 10)) == (Slots{0, 2, 3, 4}));
  CHECK(next(query<int32_t>(Compare::Greater, 10)) == (Slots{2, 3}));
  CHECK(next(query<int32_t>(Compare::Less, 7)) == (Slots{4}));
  CHECK(next(query<int32_t>(Compare::Between, -5, 7)) == (Slots{0, 4}));

  /* the previous value is the one the last scan saw; undo brings the older one back */
  CHECK(scanner.page(0, 1)[0].previous == raw<int32_t>(5));
  CHECK(scanner.next_scan(query<int32_t>(Compare::Changed), control) == ScanStatus::Done);
  const std::vector<Hit> hits = scanner.page(1, 2);
  CHECK(hits.size() == 2 && hits[0].address == kBase + 8 && hits[0].previous == raw<int32_t>(12));
  CHECK(hits[1].address == kBase + 12 && hits[1].previous == raw<int32_t>(21));
  CHECK(scanner.page(4, 10).empty() && scanner.page(3, 10).size() == 1);
  /* a second next scan narrows again and compares with the first next scan's values */
  bytes = pack<int32_t>({7, 10, 13, 21, -5, 10});
  CHECK(scanner.next_scan(query<int32_t>(Compare::Increased), control) == ScanStatus::Done);
  CHECK(slots(scanner, 4) == (Slots{2}) && scanner.undo() && scanner.count() == 4);

  /* wrong use */
  CHECK(scanner.next_scan(query<int32_t>(Compare::Unknown), control) == ScanStatus::Invalid);
  CHECK(scanner.first_scan({ValueType::I32, query<int32_t>(Compare::Changed), 0, {}}, control) == ScanStatus::Invalid);
  CHECK(scanner.first_scan({ValueType::Bytes, {}, 0, {}}, control) == ScanStatus::Invalid);
  scanner.reset();
  CHECK(!scanner.has_results() && scanner.next_scan(query<int32_t>(Compare::Exact, 1), control) == ScanStatus::Invalid);

  /* unsigned compares as unsigned, and a difference wraps like the game's arithmetic */
  FakeMemory small;
  auto &bytes8 = small.map(kBase, {250, 100, 200});
  Scanner scanner8(small);
  CHECK(scanner8.first_scan({ValueType::U8, query<uint8_t>(Compare::Greater, 200), 0, {}}, control) == ScanStatus::Done);
  CHECK(slots(scanner8, 1) == (Slots{0}));
  CHECK(scanner8.first_scan({ValueType::I8, query<int8_t>(Compare::Greater, 100), 0, {}}, control) == ScanStatus::Done);
  CHECK(scanner8.count() == 0);
  CHECK(scanner8.first_scan({ValueType::U8, query<uint8_t>(Compare::Unknown), 0, {}}, control) == ScanStatus::Done);
  bytes8 = {4, 110, 190};
  CHECK(scanner8.next_scan(query<uint8_t>(Compare::IncreasedBy, 10), control) == ScanStatus::Done);
  CHECK(slots(scanner8, 1) == (Slots{0, 1}));

  /* 64-bit values keep all their bits */
  FakeMemory wide;
  wide.map(kBase, pack<uint64_t>({0x1122334455667788ull, 0x55667788ull, UINT64_MAX}));
  Scanner scanner64(wide);
  CHECK(scanner64.first_scan({ValueType::U64, query<uint64_t>(Compare::Exact, 0x1122334455667788ull), 0, {}}, control) == ScanStatus::Done);
  CHECK(slots(scanner64, 8) == (Slots{0}));
  CHECK(scanner64.first_scan({ValueType::I64, query<int64_t>(Compare::Less, 0), 0, {}}, control) == ScanStatus::Done);
  CHECK(slots(scanner64, 8) == (Slots{2}));
}

void floats() {
  FakeMemory memory;
  auto &bytes = memory.map(kBase, pack<float>({1.0f, 1.54f, 1.46f, 2.5f, -1.5f, 100.0f}));
  Scanner scanner(memory);
  ScanControl control;
  auto first = [&](ScanQuery q) {
    CHECK(scanner.first_scan({ValueType::F32, q, 0, {}}, control) == ScanStatus::Done);
    return slots(scanner, 4);
  };
  const double rounded = parse_value(ValueType::F32, "1.5")->rounded_tolerance;
  CHECK(first(query<float>(Compare::Exact, 1.5f, 0, rounded)) == (Slots{1, 2}));
  CHECK(first(query<float>(Compare::Exact, 1.5f)).empty()); /* explicit tolerance 0 */
  CHECK(first(query<float>(Compare::Exact, 2.5f)) == (Slots{3}));
  CHECK(first(query<float>(Compare::Exact, 1.5f, 0, 0.5)) == (Slots{0, 1, 2}));
  CHECK(first(query<float>(Compare::Not, 1.5f, 0, rounded)) == (Slots{0, 3, 4, 5}));
  CHECK(first(query<float>(Compare::Greater, 1.5f)) == (Slots{1, 3, 5}));
  CHECK(first(query<float>(Compare::Less, 1.5f)) == (Slots{0, 2, 4}));
  CHECK(first(query<float>(Compare::Between, 1.0f, 2.0f)) == (Slots{0, 1, 2}));
  CHECK(first(query<float>(Compare::Unknown)).size() == 6);

  bytes = pack<float>({1.5f, 1.54f, 1.0f, 2.5f, -1.0f, 99.0f});
  auto next = [&](ScanQuery q) {
    CHECK(scanner.next_scan(q, control) == ScanStatus::Done);
    const Slots found = slots(scanner, 4);
    CHECK(scanner.undo());
    return found;
  };
  CHECK(next(query<float>(Compare::Changed)) == (Slots{0, 2, 4, 5}));
  CHECK(next(query<float>(Compare::Unchanged)) == (Slots{1, 3}));
  CHECK(next(query<float>(Compare::Increased)) == (Slots{0, 4}));
  CHECK(next(query<float>(Compare::Decreased)) == (Slots{2, 5}));
  CHECK(next(query<float>(Compare::IncreasedBy, 0.5f, 0, 0.001)) == (Slots{0, 4}));
  CHECK(next(query<float>(Compare::DecreasedBy, 1.0f, 0, 0.001)) == (Slots{5}));
  CHECK(next(query<float>(Compare::DecreasedBy, 1.0f, 0, 0.6)) == (Slots{2, 5}));
  CHECK(next(query<float>(Compare::Exact, 1.5f, 0, rounded)) == (Slots{0, 1}));
  CHECK(next(query<float>(Compare::Between, 2.0f, 99.0f)) == (Slots{3, 5}));

  FakeMemory doubles;
  doubles.map(kBase, pack<double>({0.1, 0.1000001, -7.25, 1e300}));
  Scanner scanner64(doubles);
  auto first64 = [&](ScanQuery q) {
    CHECK(scanner64.first_scan({ValueType::F64, q, 0, {}}, control) == ScanStatus::Done);
    return slots(scanner64, 8);
  };
  CHECK(first64(query<double>(Compare::Exact, 0.1)) == (Slots{0}));
  CHECK(first64(query<double>(Compare::Exact, 0.1, 0, 0.05)) == (Slots{0, 1}));
  CHECK(first64(query<double>(Compare::Greater, 1e299)) == (Slots{3}));
  CHECK(first64(query<double>(Compare::Less, 0.0)) == (Slots{2}));
}

void alignment() {
  FakeMemory memory;
  std::vector<uint8_t> bytes(3 * kPage);
  put<uint32_t>(bytes, 1, 0x11223344);
  put<uint32_t>(bytes, 8, 0x11223344);
  put<uint32_t>(bytes, kPage - 2, 0x11223344); /* across a chunk boundary */
  put<uint32_t>(bytes, 2 * kPage, 0x11223344);
  memory.map(kBase, bytes);
  ScanLimits limits;
  limits.chunk_size = kPage;
  Scanner scanner(memory, limits);
  ScanControl control;
  FirstScan scan{ValueType::U32, query<uint32_t>(Compare::Exact, 0x11223344), 0, {}};
  CHECK(scanner.first_scan(scan, control) == ScanStatus::Done);
  CHECK(slots(scanner, 1) == (Slots{8, int(2 * kPage)}));
  scan.alignment = 1;
  CHECK(scanner.first_scan(scan, control) == ScanStatus::Done);
  CHECK(slots(scanner, 1) == (Slots{1, 8, int(kPage - 2), int(2 * kPage)}));
  scan.alignment = 2;
  CHECK(scanner.first_scan(scan, control) == ScanStatus::Done);
  CHECK(slots(scanner, 1) == (Slots{8, int(kPage - 2), int(2 * kPage)}));
  /* overlapping hits keep their own previous values through a next scan */
  scan.alignment = 1;
  scan.query = query<uint32_t>(Compare::Unknown);
  CHECK(scanner.first_scan(scan, control) == ScanStatus::Done && scanner.count() == 3 * kPage - 3);
  uint8_t one = 1;
  memory.write(kBase + 100, &one, 1);
  CHECK(scanner.next_scan(query<uint32_t>(Compare::Changed), control) == ScanStatus::Done);
  CHECK(slots(scanner, 1) == (Slots{97, 98, 99, 100}));
  CHECK(scanner.page(3, 1)[0].previous == raw<uint32_t>(1));
}

void region_filters() {
  FakeMemory memory;
  memory.map(0x100000, pack<int32_t>({42, 42}), kRead | kWrite);
  memory.map(0x200000, pack<int32_t>({42}), kRead);
  memory.map(0x300000, pack<int32_t>({42}), kRead | kWrite | kExecute);
  memory.map(0x400000, pack<int32_t>({42}), kWrite); /* not readable: never scanned */
  memory.map(0x500000, pack<int32_t>({42}), kRead | kWrite | kGraphics, "SceGnmCwsr");
  Scanner scanner(memory);
  ScanControl control;
  auto found = [&](RegionFilter filter) {
    CHECK(scanner.first_scan({ValueType::I32, query<int32_t>(Compare::Exact, 42), 0, filter}, control) == ScanStatus::Done);
    std::vector<Address> out;
    for (const Hit &hit : scanner.page(0, 100)) out.push_back(hit.address);
    return out;
  };
  using Found = std::vector<Address>;
  CHECK(found({}) == (Found{0x100000, 0x100004, 0x300000, 0x500000}));
  CHECK(found({Want::Yes, Want::Any, 0, ~0ull, Want::No}) == (Found{0x100000, 0x100004, 0x300000}));
  CHECK(found({Want::Any, Want::Any, 0, ~0ull, Want::Yes}) == (Found{0x500000}));
  const auto by_name = [](const Region &region) { return region.name == "SceGnmCwsr"; };
  CHECK(found({Want::Yes, Want::Any, 0, ~0ull, Want::Any, by_name}) == (Found{0x100000, 0x100004, 0x300000}));
  CHECK(found({Want::Any, Want::Any, 0, ~0ull}) == (Found{0x100000, 0x100004, 0x200000, 0x300000, 0x500000}));
  CHECK(found({Want::Yes, Want::No, 0, ~0ull}) == (Found{0x100000, 0x100004, 0x500000}));
  CHECK(found({Want::No, Want::Any, 0, ~0ull}) == (Found{0x200000}));
  CHECK(found({Want::Any, Want::Yes, 0, ~0ull}) == (Found{0x300000}));
  CHECK(found({Want::Any, Want::Any, 0x100004, 0x200004}) == (Found{0x100004, 0x200000}));
  CHECK(found({Want::Any, Want::Any, 0x100001, 0x200003}) == (Found{0x100004})); /* a cut value is no hit */
  CHECK(found({Want::Any, Want::Any, 0x600000, ~0ull}).empty());
}

void hole_and_read_count() {
  /* 64 pages seen as one region, page 10 is not mapped */
  FakeMemory memory;
  memory.map(kBase, std::vector<uint8_t>(10 * kPage, 7));
  memory.map(kBase + 11 * kPage, std::vector<uint8_t>(53 * kPage, 7));
  Wrapped holey(memory);
  holey.one_region = true;
  Scanner scanner(holey);
  ScanControl control;
  CHECK(scanner.first_scan({ValueType::U8, query<uint8_t>(Compare::Exact, 7), 0, {}}, control) == ScanStatus::Done);
  CHECK(scanner.count() == 63 * kPage && !scanner.truncated());
  CHECK(memory.reads <= 20); /* halving, not one read per page */
  CHECK(scanner.page(10 * kPage - 1, 2)[1].address == kBase + 11 * kPage);
  /* the next scan meets the same hole: the hits around it stay */
  memory.reads = 0;
  CHECK(scanner.next_scan(query<uint8_t>(Compare::Unchanged), control) == ScanStatus::Done);
  CHECK(scanner.count() == 63 * kPage && memory.reads <= 20);
  /* a page dies between two scans while the map still lists it */
  memory.unmap(kBase);
  memory.map(kBase, std::vector<uint8_t>(9 * kPage, 7));
  CHECK(scanner.next_scan(query<uint8_t>(Compare::Unchanged), control) == ScanStatus::Done);
  CHECK(scanner.count() == 62 * kPage);

  /* 16 MiB in 4 MiB chunks: four reads, whatever the number of values */
  FakeMemory big;
  auto &bytes = big.map(kBase, std::vector<uint8_t>(16u << 20));
  put<int32_t>(bytes, 4, 99);
  put<int32_t>(bytes, (5u << 20) + 8, 99);
  put<int32_t>(bytes, (16u << 20) - 4, 99);
  Scanner wide(big);
  CHECK(wide.first_scan({ValueType::I32, query<int32_t>(Compare::Exact, 99), 0, {}}, control) == ScanStatus::Done);
  CHECK(wide.count() == 3 && big.reads == 4);
  big.reads = 0;
  CHECK(wide.next_scan(query<int32_t>(Compare::Unchanged), control) == ScanStatus::Done);
  CHECK(wide.count() == 3 && big.reads == 3); /* far apart: one small read each */
  CHECK(wide.first_scan({ValueType::I32, query<int32_t>(Compare::Unknown), 0, {}}, control) == ScanStatus::Done);
  CHECK(wide.count() == (4u << 20) && wide.ram_bytes() <= (16u << 20) + 4096);
  big.reads = 0;
  put<int32_t>(bytes, (5u << 20) + 8, 98);
  CHECK(wide.next_scan(query<int32_t>(Compare::Decreased), control) == ScanStatus::Done);
  CHECK(wide.count() == 1 && big.reads == 4 && wide.page(0, 1)[0].address == kBase + (5u << 20) + 8);
  /* a page that starts in one run and ends in the next (a run holds 65535 hits) */
  CHECK(wide.undo());
  const std::vector<Hit> hits = wide.page(65534, 3);
  CHECK(hits.size() == 3 && hits[0].address == kBase + 65534 * 4 && hits[2].address == kBase + 65536 * 4);
}

void cancel() {
  FakeMemory memory;
  memory.map(kBase, std::vector<uint8_t>(8 * kPage, 1));
  Wrapped hooked(memory);
  ScanLimits limits;
  limits.chunk_size = kPage;
  Scanner scanner(hooked, limits);
  ScanControl control;
  const FirstScan scan{ValueType::U8, query<uint8_t>(Compare::Exact, 1), 0, {}};
  control.cancel = true;
  CHECK(scanner.first_scan(scan, control) == ScanStatus::Cancelled && memory.reads == 0);
  control.cancel = false;
  hooked.on_read = [&] { control.cancel = memory.reads >= 2; };
  CHECK(scanner.first_scan(scan, control) == ScanStatus::Cancelled);
  CHECK(memory.reads == 3 && !scanner.has_results() && scanner.count() == 0);
  CHECK(control.progress > 0.3f && control.progress < 0.5f && control.hits == 3 * kPage);

  hooked.on_read = nullptr;
  control.cancel = false;
  CHECK(scanner.first_scan(scan, control) == ScanStatus::Done && scanner.count() == 8 * kPage);
  memory.reads = 0;
  hooked.on_read = [&] { control.cancel = memory.reads >= 2; };
  CHECK(scanner.next_scan(query<uint8_t>(Compare::Unchanged), control) == ScanStatus::Cancelled);
  CHECK(memory.reads == 3 && scanner.count() == 8 * kPage); /* the result set is as before */
  hooked.on_read = nullptr;
  control.cancel = false;
  CHECK(scanner.next_scan(query<uint8_t>(Compare::Unchanged), control) == ScanStatus::Done);
  CHECK(scanner.count() == 8 * kPage && control.progress == 1);
}

bool exists(const std::string &path) {
  std::FILE *file = std::fopen(path.c_str(), "rb");
  if (file) std::fclose(file);
  return file != nullptr;
}

void caps() {
  FakeMemory memory;
  auto &bytes = memory.map(kBase, std::vector<uint8_t>(64 * kPage, 3)); /* 1 MiB */
  ScanControl control;
  const FirstScan exact{ValueType::U8, query<uint8_t>(Compare::Exact, 3), 0, {}};
  const FirstScan unknown{ValueType::I32, query<int32_t>(Compare::Unknown), 0, {}};
  {
    ScanLimits limits;
    limits.max_hits = 100;
    Scanner scanner(memory, limits);
    CHECK(scanner.first_scan(exact, control) == ScanStatus::Done);
    CHECK(scanner.count() == 100 && scanner.truncated() && control.hits == 100);
    CHECK(scanner.page(99, 5).size() == 1 && scanner.page(99, 5)[0].address == kBase + 99);
    /* a narrowed truncated set is still an incomplete one */
    CHECK(scanner.next_scan(query<uint8_t>(Compare::Unchanged), control) == ScanStatus::Done);
    CHECK(scanner.count() == 100 && scanner.truncated());
  }
  {
    /* unknown initial value in RAM: stops at the cap instead of copying the game */
    ScanLimits limits;
    limits.max_ram_bytes = 4096;
    Scanner scanner(memory, limits);
    CHECK(scanner.first_scan(unknown, control) == ScanStatus::Done);
    CHECK(scanner.truncated() && scanner.count() == (4096 - 8) / 4 && scanner.ram_bytes() <= 4096);
    /* scattered hits: the runs count too */
    for (size_t i = 0; i < bytes.size(); i += 2) bytes[i] = 4;
    CHECK(scanner.first_scan(exact, control) == ScanStatus::Done);
    CHECK(scanner.truncated() && scanner.count() == 4096 / 9 && scanner.ram_bytes() <= 4096);
    /* both generations are bounded */
    CHECK(scanner.next_scan(query<uint8_t>(Compare::Unchanged), control) == ScanStatus::Done);
    CHECK(scanner.undo() && scanner.ram_bytes() <= 4096);
    std::fill(bytes.begin(), bytes.end(), 3);
  }
  {
    /* with a spill file the same scan is complete and RAM holds only the runs */
    const char *tmp = std::getenv("TMPDIR");
    ScanLimits limits;
    limits.max_ram_bytes = 4096;
    limits.spill_path = std::string(tmp ? tmp : "/tmp") + "/memdbg_core_test_spill";
    {
      Scanner scanner(memory, limits);
      CHECK(scanner.first_scan(unknown, control) == ScanStatus::Done);
      CHECK(!scanner.truncated() && scanner.count() == 16 * kPage && scanner.ram_bytes() <= 64);
      CHECK(exists(limits.spill_path + ".0"));
      put<int32_t>(bytes, 400, 0x03030304);
      put<int32_t>(bytes, 40000, 0x03030302);
      put<int32_t>(bytes, 800000, 0x03030302);
      CHECK(scanner.next_scan(query<int32_t>(Compare::Decreased), control) == ScanStatus::Done);
      CHECK(slots(scanner, 4) == (Slots{10000, 200000}));
      CHECK(scanner.page(1, 1)[0].previous == raw<int32_t>(0x03030302));
      CHECK(exists(limits.spill_path + ".0") && exists(limits.spill_path + ".1"));
      CHECK(scanner.undo() && scanner.count() == 16 * kPage && !exists(limits.spill_path + ".1"));
      CHECK(scanner.next_scan(query<int32_t>(Compare::Increased), control) == ScanStatus::Done);
      CHECK(slots(scanner, 4) == (Slots{100}) && scanner.page(0, 1)[0].previous == raw<int32_t>(0x03030304));
      CHECK(scanner.next_scan(query<int32_t>(Compare::Unchanged), control) == ScanStatus::Done);
      CHECK(scanner.count() == 1 && !exists(limits.spill_path + ".0"));
    }
    for (const char *suffix : {".0", ".1", ".2", ".3"}) CHECK(!exists(limits.spill_path + suffix));
    limits.spill_path = "/nonexistent-dir/spill";
    Scanner broken(memory, limits);
    CHECK(broken.first_scan(unknown, control) == ScanStatus::Failed && !broken.has_results());
  }
}

void memory_disappears() {
  FakeMemory memory;
  memory.map(0x100000, pack<int32_t>({1, 2, 3}));
  memory.map(0x100000 + kPage, pack<int32_t>({1, 2, 3}));
  memory.map(0x900000, pack<int32_t>({1, 2, 3}));
  Scanner scanner(memory);
  ScanControl control;
  CHECK(scanner.first_scan({ValueType::I32, query<int32_t>(Compare::Greater, 1), 0, {}}, control) == ScanStatus::Done);
  CHECK(scanner.count() == 6);
  memory.unmap(0x100000 + kPage);
  memory.reads = 0;
  CHECK(scanner.next_scan(query<int32_t>(Compare::Unchanged), control) == ScanStatus::Done);
  CHECK(scanner.count() == 4 && memory.reads == 2); /* nothing read where the map has nothing */
  CHECK(scanner.page(2, 1)[0].address == 0x900004);
  /* a region that shrank under a hit */
  memory.unmap(0x900000);
  memory.map(0x900000, pack<int32_t>({1, 2}));
  CHECK(scanner.next_scan(query<int32_t>(Compare::Unchanged), control) == ScanStatus::Done);
  CHECK(scanner.count() == 3);
  /* the game exits */
  memory.unmap(0x100000);
  memory.unmap(0x900000);
  CHECK(scanner.next_scan(query<int32_t>(Compare::Unchanged), control) == ScanStatus::Done);
  CHECK(scanner.count() == 0 && scanner.page(0, 10).empty() && control.progress == 1);
  CHECK(scanner.next_scan(query<int32_t>(Compare::Changed), control) == ScanStatus::Done);
  CHECK(scanner.undo() && scanner.undo() == false);
  CHECK(scanner.first_scan({ValueType::I32, query<int32_t>(Compare::Unknown), 0, {}}, control) == ScanStatus::Done);
  CHECK(scanner.count() == 0);
}

} // namespace

TEST_MAIN({
  integers();
  floats();
  alignment();
  region_filters();
  hole_and_read_count();
  cancel();
  caps();
  memory_disappears();
})
