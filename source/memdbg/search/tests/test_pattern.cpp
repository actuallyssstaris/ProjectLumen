#include "memdbg/fake_memory.hpp"
#include "memdbg/test.hpp"
#include "search/search.hpp"

#include <chrono>

using namespace memdbg;

namespace {

constexpr size_t kPage = 16 * 1024;

/* One region whose pages can be unreadable, and a cancel after some reads. */
class Holey final : public MemoryAccess {
public:
  Address start = 0x100000;
  std::vector<uint8_t> bytes;
  std::vector<Address> holes; /* page starts */
  SearchControl *cancel_control = nullptr;
  size_t cancel_after = 0, reads = 0;

  bool read(Address address, void *out, size_t size) override {
    if (cancel_control && ++reads > cancel_after) cancel_control->cancel = true;
    if (address < start || address + size > start + bytes.size()) return false;
    for (Address hole : holes)
      if (address < hole + kPage && hole < address + size) return false;
    std::memcpy(out, bytes.data() + (address - start), size);
    return true;
  }
  bool write(Address, const void *, size_t) override { return false; }
  std::vector<Region> regions() override { return {{start, start + bytes.size(), kRead, ""}}; }
  void put(size_t offset, std::initializer_list<uint8_t> data) {
    std::copy(data.begin(), data.end(), bytes.begin() + offset);
  }
};

BytePattern pattern_of(const char *text) {
  BytePattern pattern;
  std::string error;
  CHECK(parse_pattern(text, pattern, error));
  return pattern;
}

std::vector<Address> find(MemoryAccess &memory, const char *text, SearchOptions options = {}) {
  SearchControl control;
  options.chunk_size = kPage; /* small chunks: every test crosses boundaries */
  return search_pattern(memory, pattern_of(text), options, control).hits;
}

void test_parse() {
  BytePattern p;
  std::string error;
  CHECK(parse_pattern(" 48 8b ?? 05 1? ?F ? ", p, error));
  CHECK((p.bytes == std::vector<uint8_t>{0x48, 0x8B, 0, 0x05, 0x10, 0x0F, 0}));
  CHECK((p.mask == std::vector<uint8_t>{0xFF, 0xFF, 0, 0xFF, 0xF0, 0x0F, 0}));
  for (const char *bad : {"", "   ", "?? ??", "4", "48 8", "488B", "GG", "48 0x8B", "4?? 12"}) {
    error.clear();
    CHECK(!parse_pattern(bad, p, error) && !error.empty());
  }
  CHECK(!parse_pattern("48 zz", p, error) && error.find("byte 2") != std::string::npos);
  std::string huge;
  for (size_t i = 0; i <= kMaxPatternBytes; i++) huge += "11 ";
  CHECK(!parse_pattern(huge, p, error));
}

void test_matching() {
  FakeMemory memory;
  std::vector<uint8_t> a(3 * kPage, 0xEE), b(kPage, 0xEE);
  const auto put = [](std::vector<uint8_t> &to, size_t at, std::initializer_list<uint8_t> data) {
    std::copy(data.begin(), data.end(), to.begin() + at);
  };
  put(a, 0, {0x48, 0x8B, 0x77, 0x05, 0x1A});         /* region start */
  put(a, kPage - 2, {0x48, 0x8B, 0x00, 0x05, 0x1F}); /* across a chunk boundary */
  put(a, 2 * kPage, {0x48, 0x8B, 0x01, 0x05, 0x2A}); /* half byte differs: no match */
  put(a, 3 * kPage - 3, {0x48, 0x8B, 0x02});         /* across two adjacent regions */
  put(b, 0, {0x05, 0x10});
  put(b, kPage - 5, {0x48, 0x8B, 0x03, 0x05, 0x11}); /* region end */
  put(b, 100, {0x48, 0x8B, 0x03, 0x05});             /* cut short by other bytes */
  memory.map(0x10000, a);
  memory.map(0x10000 + a.size(), b, kRead | kExecute, "libc.prx");
  memory.map(0x90000, a, 0); /* not readable: never searched */
  const Address b0 = 0x10000 + a.size();
  CHECK((find(memory, "48 8B ?? 05 1?") ==
         std::vector<Address>{0x10000, 0x10000 + kPage - 2, b0 - 3, b0 + kPage - 5}));
  CHECK(memory.reads < 20); /* chunks, not bytes */
  /* a pattern with no anchor byte (half bytes only) and one that starts with wildcards */
  CHECK(find(memory, "4? ?B ?? ?5 1?").size() == 4);
  CHECK((find(memory, "?? ?? 77 05") == std::vector<Address>{0x10000}));

  SearchOptions options;
  options.filter.executable = true;
  CHECK((find(memory, "48 8B ?? 05 1?", options) == std::vector<Address>{b0 + kPage - 5}));
  options.filter = {};
  options.filter.writable = true;
  CHECK(find(memory, "48 8B ?? 05 1?", options).size() == 2);
  options.filter = {};
  options.filter.name_contains = "libc";
  CHECK(find(memory, "48 8B ?? 05 1?", options).size() == 1);
  options.filter = {};
  options.filter.graphics = false;
  memory.map(0xA0000, b, kRead | kWrite | kGraphics);
  CHECK(find(memory, "48 8B ?? 05 1?", options).size() == 4);
  options.filter.graphics = true;
  CHECK((find(memory, "48 8B ?? 05 1?", options) == std::vector<Address>{0xA0000 + kPage - 5}));
  options.filter = {};
  options.filter.exclude = [](const Region &region) { return region.name == "libc.prx"; };
  CHECK(find(memory, "48 8B ?? 05 1?", options).size() == 3);
  memory.unmap(0xA0000);
  options.filter = {};
  options.filter.start = 0x10001; /* clipped ranges: the first hit is cut off */
  options.filter.end = b0 + 1;
  CHECK((find(memory, "48 8B ?? 05 1?", options) == std::vector<Address>{0x10000 + kPage - 2}));

  FakeMemory runs;
  runs.map(0x5000, std::vector<uint8_t>(2 * kPage + 7, 0xAA));
  const std::vector<Address> overlapping = find(runs, "AA AA AA");
  CHECK(overlapping.size() == 2 * kPage + 5 && overlapping[1] == 0x5001);
  CHECK(std::adjacent_find(overlapping.begin(), overlapping.end(),
                           [](Address x, Address y) { return y != x + 1; }) == overlapping.end());
  CHECK(find(runs, "AA").size() == 2 * kPage + 7); /* one byte: no carry at all */

  SearchOptions capped;
  capped.max_hits = 10;
  capped.chunk_size = kPage;
  SearchControl control;
  const SearchResult cut = search_pattern(runs, pattern_of("AA AA"), capped, control);
  CHECK(cut.truncated && !cut.cancelled && cut.hits.size() == 10 && control.hits == 10);

  SearchControl full;
  const SearchResult all = search_pattern(runs, pattern_of("AA AA"), {}, full);
  CHECK(!all.truncated && !all.cancelled && full.progress == 1.0f);
  CHECK(!search_pattern(runs, BytePattern{}, {}, full).error.empty());
}

void test_holes_and_cancel() {
  Holey memory;
  memory.bytes.assign(8 * kPage, 0);
  memory.holes = {memory.start + 2 * kPage, memory.start + 5 * kPage};
  memory.put(100, {1, 2, 3, 4});
  memory.put(2 * kPage - 2, {1, 2, 3, 4}); /* runs into the hole */
  memory.put(2 * kPage - 2, {1, 2});
  memory.put(3 * kPage, {3, 4});           /* halves on both sides of the hole: not a match */
  memory.put(3 * kPage + 9, {1, 2, 3, 4});
  memory.put(5 * kPage + 50, {1, 2, 3, 4}); /* inside the hole */
  memory.put(8 * kPage - 4, {1, 2, 3, 4});
  for (size_t chunk : {kPage, 4 * kPage, size_t{4} << 20}) {
    SearchOptions options;
    options.chunk_size = chunk;
    SearchControl control;
    const SearchResult result = search_pattern(memory, pattern_of("01 02 03 04"), options, control);
    CHECK((result.hits == std::vector<Address>{memory.start + 100, memory.start + 3 * kPage + 9,
                                               memory.start + 8 * kPage - 4}));
    CHECK(!result.cancelled && control.progress == 1.0f);
  }

  SearchControl control;
  control.cancel = true;
  SearchResult result = search_pattern(memory, pattern_of("00"), {}, control);
  CHECK(result.cancelled && result.hits.empty());

  SearchControl later;
  memory.holes.clear();
  memory.cancel_control = &later;
  memory.cancel_after = 3;
  SearchOptions options;
  options.chunk_size = kPage;
  result = search_pattern(memory, pattern_of("00"), options, later);
  /* the read that raises the flag is still searched: 4 of 8 pages */
  CHECK(result.cancelled && !result.truncated && !result.hits.empty());
  CHECK(result.hits.back() < memory.start + 4 * kPage && later.progress == 0.5f);

  /* the game exited: the map lists a region whose every read fails */
  struct Dead final : MemoryAccess {
    bool read(Address, void *, size_t) override { return false; }
    bool write(Address, const void *, size_t) override { return false; }
    std::vector<Region> regions() override { return {{0x1000, 0x1000 + 40 * kPage, kRead, ""}}; }
  } dead;
  SearchControl none;
  CHECK(search_pattern(dead, pattern_of("01"), {}, none).hits.empty() && none.progress == 1.0f);
}

void benchmark() {
  const size_t size = 64u << 20;
  std::vector<uint8_t> bytes(size);
  uint64_t x = 88172645463325252ull;
  for (size_t i = 0; i < size; i += 8) {
    x ^= x << 13, x ^= x >> 7, x ^= x << 17;
    std::memcpy(bytes.data() + i, &x, 8);
  }
  const uint8_t planted[] = {0x48, 0x8B, 0x33, 0x05, 0x17, 0xC3, 0x90, 0x90};
  std::memcpy(bytes.data() + size - 8, planted, 8);
  FakeMemory memory;
  memory.map(0x200000000, std::move(bytes));
  SearchControl control;
  const auto begin = std::chrono::steady_clock::now();
  const SearchResult result =
      search_pattern(memory, pattern_of("48 8B ?? 05 1? C3 90 90"), {}, control);
  const double ms =
      std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - begin).count();
  CHECK(!result.hits.empty() && result.hits.back() == 0x200000000 + size - 8);
  std::printf("benchmark: pattern \"48 8B ?? 05 1? C3 90 90\" over 64 MB random: %.1f ms, %.0f MB/s "
              "(sanitizer build, reads included)\n", ms, 64000.0 / ms);
}

} // namespace

TEST_MAIN({
  test_parse();
  test_matching();
  test_holes_and_cancel();
  benchmark();
})
