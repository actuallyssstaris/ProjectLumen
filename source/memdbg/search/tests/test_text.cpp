#include "memdbg/fake_memory.hpp"
#include "memdbg/test.hpp"
#include "search/search.hpp"

using namespace memdbg;

namespace {

constexpr size_t kPage = 16 * 1024;
constexpr Address kBase = 0x40000;

void put8(std::vector<uint8_t> &to, size_t at, std::string_view text) {
  std::copy(text.begin(), text.end(), to.begin() + at);
}
void put16(std::vector<uint8_t> &to, size_t at, std::u16string_view text) {
  for (char16_t unit : text) {
    to[at++] = static_cast<uint8_t>(unit);
    to[at++] = static_cast<uint8_t>(unit >> 8);
  }
}

std::vector<Address> find(MemoryAccess &memory, std::string text, TextEncoding encoding,
                          bool case_sensitive, bool whole = false) {
  SearchControl control;
  SearchOptions options;
  options.chunk_size = kPage;
  const SearchResult result =
      search_text(memory, {std::move(text), encoding, case_sensitive, whole}, options, control);
  CHECK(result.error.empty());
  return result.hits;
}

std::vector<Address> at(std::initializer_list<size_t> offsets) {
  std::vector<Address> out;
  for (size_t offset : offsets) out.push_back(kBase + offset);
  return out;
}

void run() {
  FakeMemory memory;
  std::vector<uint8_t> bytes(3 * kPage, 0x01);
  put8(bytes, 0, std::string_view("Gold\0", 5));           /* whole: starts the readable run */
  put8(bytes, 50, "xGold Coins");
  put8(bytes, 100, std::string_view("\0gOLD\0", 6));       /* whole at 101 */
  put8(bytes, 200, "G\xC3\xB6ld z\xC5\x82oto");            /* Göld złoto */
  put8(bytes, kPage - 3, std::string_view("\0GOLD\0", 6)); /* whole, across a chunk boundary */
  put16(bytes, 1001, u"Gold");                             /* odd address: still found */
  put16(bytes, 2000, std::u16string_view(u"\0gold\0", 6));
  put16(bytes, 2 * kPage - 5, u"GOLD");                    /* across a chunk boundary */
  put16(bytes, 3000, u"złoto \U0001F600");            /* złoto + a surrogate pair */
  put16(bytes, 3100, u"Ňold");                        /* U+0147: low byte 'G', not a G */
  memory.map(kBase, bytes);

  CHECK(find(memory, "Gold", TextEncoding::Utf8, true) == at({0, 51}));
  CHECK(find(memory, "gold", TextEncoding::Utf8, false) == at({0, 51, 101, kPage - 2}));
  CHECK(find(memory, "Gold", TextEncoding::Utf8, false, true) == at({0, 101, kPage - 2}));
  CHECK(find(memory, "Gold", TextEncoding::Utf8, true, true) == at({0}));
  /* folding is ASCII only: ö and ł match only themselves */
  CHECK(find(memory, "g\xC3\xB6LD Z\xC5\x82OTO", TextEncoding::Utf8, false) == at({200}));
  CHECK(find(memory, "G\xC3\x96ld", TextEncoding::Utf8, false).empty());

  CHECK(find(memory, "Gold", TextEncoding::Utf16LE, true) == at({1001}));
  CHECK(find(memory, "gold", TextEncoding::Utf16LE, false) == at({1001, 2002, 2 * kPage - 5}));
  CHECK(find(memory, "GOLD", TextEncoding::Utf16LE, false, true) == at({2002}));
  CHECK(find(memory, "z\xC5\x82oto \xF0\x9F\x98\x80", TextEncoding::Utf16LE, true) == at({3000}));
  CHECK(find(memory, "old", TextEncoding::Utf16LE, false).size() == 4);

  SearchControl control;
  CHECK(!search_text(memory, {"", TextEncoding::Utf8, true, false}, {}, control).error.empty());
  CHECK(!search_text(memory, {"\xC3", TextEncoding::Utf16LE, true, false}, {}, control).error.empty());
  CHECK(!search_text(memory, {"\xC0\x80", TextEncoding::Utf8, true, false}, {}, control).error.empty());
  SearchOptions capped;
  capped.max_hits = 2;
  const SearchResult cut = search_text(memory, {"o", TextEncoding::Utf8, false, false}, capped, control);
  CHECK(cut.truncated && cut.hits.size() == 2);
}

} // namespace

TEST_MAIN({ run(); })
