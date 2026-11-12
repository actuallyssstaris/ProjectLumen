#include "memdbg/fake_memory.hpp"
#include "memdbg/test.hpp"
#include "view/view.hpp"

#include <cstring>

using namespace memdbg;

static const InspectField &field(const Inspection &inspection, const char *name) {
  static const InspectField missing;
  for (const InspectField &f : inspection.fields)
    if (f.name == name) return f;
  return missing;
}

static std::vector<uint8_t> padded(std::initializer_list<uint8_t> head, size_t size = 0x100) {
  std::vector<uint8_t> bytes(head);
  bytes.resize(size, 0);
  return bytes;
}

static void run() {
  FakeMemory memory;
  memory.map(0x400000, std::vector<uint8_t>(0x1000, 0x90), kRead | kExecute, "executable");
  memory.map(0x404000, std::vector<uint8_t>(0x1000, 0), kRead | kWrite, "executable");
  memory.map(0x800000, std::vector<uint8_t>(0x1000, 0), kRead, "libc.prx");
  memory.map(0x900000, std::vector<uint8_t>(0x1000, 0), kRead | kWrite, "anon:heap");

  { /* every number type from the same bytes */
    memory.map(0x1000, padded({0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff}));
    const Inspection all = inspect(memory, 0x1000);
    CHECK(all.fields.size() == 14 && all.available == 64);
    CHECK(field(all, "i8").text == "-1" && field(all, "u8").text == "255");
    CHECK(field(all, "i16").text == "-1" && field(all, "u16").text == "65535");
    CHECK(field(all, "i32").text == "-1" && field(all, "u32").text == "4294967295");
    CHECK(field(all, "i64").text == "-1" && field(all, "u64").text == "18446744073709551615");
    CHECK(field(all, "pointer").text == "0xffffffffffffffff" && field(all, "pointer").detail.empty());
    CHECK(field(all, "f32").text == "nan" || field(all, "f32").text == "-nan");
    CHECK(field(all, "hex").text == "ff ff ff ff ff ff ff ff 00 00 00 00 00 00 00 00" && field(all, "hex").readable);
    for (const InspectField &f : all.fields) CHECK(f.readable);
  }
  { /* floats */
    std::vector<uint8_t> bytes(0x100, 0);
    const float f = 1.5f;
    std::memcpy(bytes.data(), &f, 4);
    memory.map(0x2000, bytes);
    CHECK(field(inspect(memory, 0x2000), "f32").text == "1.5");
    const double d = -0.1;
    std::memcpy(bytes.data(), &d, 8);
    memory.map(0x3000, bytes);
    CHECK(field(inspect(memory, 0x3000), "f64").text == "-0.10000000000000001");
  }
  { /* pointers: into a module (from its lowest mapping), into a block, into nothing */
    std::vector<uint8_t> bytes(0x100, 0);
    const uint64_t targets[3] = {0x404010, 0x900020, 0x123};
    std::memcpy(bytes.data(), targets, sizeof targets);
    memory.map(0x5000, bytes);
    CHECK(field(inspect(memory, 0x5000), "pointer").detail == "executable+0x4010");
    CHECK(field(inspect(memory, 0x5008), "pointer").detail == "0x900000+0x20");
    CHECK(field(inspect(memory, 0x5010), "pointer").text == "0x123" && field(inspect(memory, 0x5010), "pointer").detail.empty());
    CHECK(describe_address(memory.regions(), 0x800abc) == "libc.prx+0xabc" && describe_address(memory.regions(), 0x7).empty());
  }
  { /* text: good, control characters, 4-byte sequence */
    memory.map(0x6000, padded({'H', 'i', '\n', 0xc5, 0x82, 0xf0, 0x9f, 0x98, 0x80, 0, 'x'}));
    const InspectField utf8 = field(inspect(memory, 0x6000), "utf8");
    CHECK(utf8.text == "Hi.\xC5\x82\xF0\x9F\x98\x80" && utf8.readable && utf8.detail.empty());
    memory.map(0x6800, padded({'H', 0, 'i', 0, 0x42, 0x01, 0x3d, 0xd8, 0x00, 0xde, 0, 0, 'x', 0}));
    const InspectField utf16 = field(inspect(memory, 0x6800), "utf16");
    CHECK(utf16.text == "Hi\xC5\x82\xF0\x9F\x98\x80" && utf16.readable && utf16.detail.empty());
  }
  { /* invalid UTF-8: stray continuation, overlong, surrogate, too large, cut sequence before a letter */
    memory.map(0x7000, padded({'a', 0x80, 'b', 0xc0, 0xaf, 'c', 0xed, 0xa0, 0x80, 'd', 0xf4, 0x90, 0x80, 0x80, 'e', 0xe2, 0x82, 'f', 0}));
    const InspectField utf8 = field(inspect(memory, 0x7000), "utf8");
    const std::string bad = "\xEF\xBF\xBD";
    CHECK(utf8.text == "a" + bad + "b" + bad + bad + "c" + bad + bad + bad + "d" + bad + bad + bad + bad + "e" + bad + bad + "f");
    CHECK(utf8.readable && !utf8.detail.empty());
  }
  { /* invalid UTF-16: lone low surrogate, high surrogate without its pair */
    memory.map(0x7800, padded({'a', 0, 0x00, 0xdc, 'b', 0, 0x3d, 0xd8, 'c', 0, 0, 0}));
    const InspectField utf16 = field(inspect(memory, 0x7800), "utf16");
    CHECK(utf16.text == "a\xEF\xBF\xBD" "b\xEF\xBF\xBD" "c" && !utf16.detail.empty() && utf16.readable);
  }
  { /* text without a terminator stops at the limit, not flagged */
    memory.map(0x8000, std::vector<uint8_t>(0x100, 'A'));
    const Inspection i = inspect(memory, 0x8000);
    CHECK(field(i, "utf8").text == std::string(kInspectTextBytes, 'A') && field(i, "utf8").readable);
    CHECK(field(i, "utf16").text.size() == 3 * kInspectTextBytes / 2 && field(i, "utf16").readable); /* U+4141 x16 */
  }
  { /* unreadable tails: 3 bytes left before the end of the block */
    memory.map(0xa000, std::vector<uint8_t>{0x01, 0x02, 'A', 'B', 0xe2});
    const Inspection tail = inspect(memory, 0xa002);
    CHECK(tail.available == 3);
    CHECK(field(tail, "u8").text == "65" && field(tail, "u16").text == "16961" && field(tail, "u16").readable);
    for (const char *name : {"i32", "u32", "i64", "u64", "f32", "f64", "pointer"})
      CHECK(field(tail, name).text == "??" && !field(tail, name).readable);
    CHECK(field(tail, "utf8").text == "AB" && !field(tail, "utf8").readable && field(tail, "utf8").detail.empty());
    CHECK(field(tail, "utf16").text == "\xE4\x89\x81" && !field(tail, "utf16").readable);
    CHECK(field(tail, "hex").text == "41 42 e2 ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ??" && !field(tail, "hex").readable);
    const Inspection nothing = inspect(memory, 0xdead0000);
    CHECK(nothing.available == 0 && nothing.fields.size() == 14);
    for (const InspectField &f : nothing.fields) CHECK(!f.readable);
    CHECK(field(nothing, "utf8").text.empty() && field(nothing, "u8").text == "??");
  }

  { /* go-to expressions */
    const uint64_t chain[2] = {0x900100, 0};
    memory.write(0x404010, chain, 8);
    const uint64_t second = 0x404800;
    memory.write(0x900120, &second, 8);
    auto good = [&](const char *text, Address want) {
      const AddressResult r = parse_address(text, memory);
      if (!r.ok || r.address != want) std::fprintf(stderr, "  '%s' -> %s 0x%llx\n", text, r.error.c_str(), (unsigned long long)r.address);
      return r.ok && r.address == want && r.error.empty();
    };
    CHECK(good("0x1234", 0x1234) && good("0X1f", 0x1f) && good("4096", 4096) && good("  0x10 + 16 - 0x1 ", 0x1f));
    CHECK(good("eboot.bin+0x1a1", 0x4001a1) && good("executable+0x1a1", 0x4001a1) && good("EBOOT+1", 0x400001));
    CHECK(good("libc.prx+10", 0x80000a) && good("libc+0x10", 0x800010) && good("\"libc.prx\"-1", 0x7fffff));
    CHECK(good("[0x404010]+8", 0x900108) && good("[eboot.bin+0x4010]", 0x900100));
    CHECK(good("[[eboot.bin+0x4010]+0x20]+0x20", 0x404820) && good("[ [ 0x404010 ] + 0x20 ]", 0x404800));
    CHECK(good("0xffffffffffffffff", ~0ull) && good("18446744073709551615", ~0ull) && good("0-1", ~0ull));

    auto bad = [&](const char *text, const char *needle) {
      const AddressResult r = parse_address(text, memory);
      if (r.ok || r.error.find(needle) == std::string::npos) std::fprintf(stderr, "  '%s' -> '%s'\n", text, r.error.c_str());
      return !r.ok && r.address == 0 && r.error.find(needle) != std::string::npos;
    };
    CHECK(bad("", "missing") && bad("   ", "missing") && bad("0x10+", "missing (column 6)"));
    CHECK(bad("0x", "not a number") && bad("0x12g4", "not a number") && bad("12ab", "not a number"));
    CHECK(bad("0x1ffffffffffffffff", "64 bits") && bad("18446744073709551616", "64 bits"));
    CHECK(bad("nolib.prx+4", "no module named 'nolib.prx'") && bad("7f0012a000x", "not a number") && bad("deadbeef", "needs 0x"));
    CHECK(bad("anon:heap", "no module")); /* blocks are not modules */
    CHECK(bad("[0x404010", "closing ]") && bad("0x10]", "unexpected ']' (column 5)") && bad("0x10 0x20", "unexpected '0'"));
    CHECK(bad("0x10 * 2", "unexpected '*'") && bad("\"libc.prx", "closing quote") && bad("+", "unexpected '+'"));
    CHECK(bad("[0x123]", "cannot read the pointer at 0x123")); /* unmapped */
    CHECK(bad("[[0x404018]+8]", "cannot read the pointer at 0x8")); /* a null pointer in the chain */
    CHECK(bad("[0x900ffc]", "cannot read")); /* the pointer crosses the end of the block */
    CHECK(bad(std::string(40, '[').c_str(), "nested"));
  }
}

TEST_MAIN(run())
