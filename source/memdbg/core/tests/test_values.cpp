#include "core/core.hpp"
#include "memdbg/test.hpp"

#include <cmath>
#include <cstring>

using namespace memdbg;

template <class T> static bool parses_to(ValueType type, const char *text, T expected) {
  const auto parsed = parse_value(type, text);
  return parsed && std::memcmp(parsed->bytes.data(), &expected, sizeof expected) == 0;
}
static bool fails(ValueType type, const char *text) { return !parse_value(type, text); }
static std::string round_trip(ValueType type, const char *text) {
  const auto parsed = parse_value(type, text);
  return parsed ? format_value(type, parsed->bytes.data()) : "<failed>";
}

TEST_MAIN({
  /* integers: limits of every width, both signs */
  CHECK(parses_to<int8_t>(ValueType::I8, "-128", -128) && parses_to<int8_t>(ValueType::I8, "127", 127));
  CHECK(fails(ValueType::I8, "128") && fails(ValueType::I8, "-129"));
  CHECK(parses_to<uint8_t>(ValueType::U8, "255", 255) && fails(ValueType::U8, "256"));
  CHECK(fails(ValueType::U8, "-1") && parses_to<uint8_t>(ValueType::U8, "-0", 0));
  CHECK(parses_to<int16_t>(ValueType::I16, "-32768", -32768) && fails(ValueType::I16, "32768"));
  CHECK(parses_to<uint16_t>(ValueType::U16, "65535", 65535) && fails(ValueType::U16, "65536"));
  CHECK(parses_to<int32_t>(ValueType::I32, " -2147483648 ", INT32_MIN));
  CHECK(fails(ValueType::I32, "2147483648") && parses_to<uint32_t>(ValueType::U32, "4294967295", UINT32_MAX));
  CHECK(parses_to<int64_t>(ValueType::I64, "-9223372036854775808", INT64_MIN));
  CHECK(fails(ValueType::I64, "9223372036854775808") && fails(ValueType::I64, "-9223372036854775809"));
  CHECK(parses_to<uint64_t>(ValueType::U64, "18446744073709551615", UINT64_MAX));
  CHECK(fails(ValueType::U64, "18446744073709551616"));
  /* hex: a bit pattern for signed types, still bounded by the width */
  CHECK(parses_to<int8_t>(ValueType::I8, "0xff", -1) && fails(ValueType::I8, "0x100"));
  CHECK(parses_to<uint32_t>(ValueType::U32, "0XDEADbeef", 0xdeadbeef));
  CHECK(parses_to<int32_t>(ValueType::I32, "-0x10", -16) && parses_to<int32_t>(ValueType::I32, "+7", 7));
  CHECK(parses_to<uint64_t>(ValueType::U64, "0xffffffffffffffff", UINT64_MAX));
  /* junk */
  for (const char *junk : {"", " ", "-", "+", "0x", "12a", "1 2", "1.5", "--1", "0xg", "１"})
    CHECK(fails(ValueType::I32, junk));
  CHECK(fails(ValueType::Bytes, "1") && fails(ValueType::Utf8, "1"));

  /* floats */
  CHECK(parses_to<float>(ValueType::F32, "1.5", 1.5f) && parses_to<double>(ValueType::F64, "-2e3", -2000.0));
  CHECK(parses_to<double>(ValueType::F64, ".5", 0.5) && parses_to<double>(ValueType::F64, "5.", 5.0));
  CHECK(parses_to<double>(ValueType::F64, "1E+2", 100.0) && parses_to<float>(ValueType::F32, "0x10", 16.0f));
  for (const char *junk : {"", ".", "e5", "1e", "1.2.3", "nan", "inf", "1.5f", "1e+", "- 1", "1e999"})
    CHECK(fails(ValueType::F64, junk));
  CHECK(fails(ValueType::F32, "1e39") && parse_value(ValueType::F64, "1e39"));
  /* the rounded tolerance follows the decimals typed */
  CHECK(parse_value(ValueType::F32, "100")->rounded_tolerance == 0.5);
  CHECK(std::fabs(parse_value(ValueType::F32, "1.5")->rounded_tolerance - 0.05) < 1e-12);
  CHECK(std::fabs(parse_value(ValueType::F64, "1.250")->rounded_tolerance - 0.0005) < 1e-12);
  CHECK(std::fabs(parse_value(ValueType::F64, "15e-1")->rounded_tolerance - 0.05) < 1e-12);
  CHECK(parse_value(ValueType::F64, "1.5e3")->rounded_tolerance == 0.5);

  /* and back */
  CHECK(round_trip(ValueType::I8, "-128") == "-128" && round_trip(ValueType::I8, "0xff") == "-1");
  CHECK(round_trip(ValueType::U64, "18446744073709551615") == "18446744073709551615");
  CHECK(round_trip(ValueType::I64, "-9223372036854775808") == "-9223372036854775808");
  CHECK(round_trip(ValueType::U16, "0x1234") == "4660");
  CHECK(round_trip(ValueType::F32, "0.1") == "0.1" && round_trip(ValueType::F64, "0.1") == "0.1");
  CHECK(round_trip(ValueType::F32, "-1.5") == "-1.5" && round_trip(ValueType::F64, "100") == "100");
  CHECK(round_trip(ValueType::F64, "3.141592653589793") == "3.141592653589793");
  CHECK(format_value(ValueType::Bytes, nullptr).empty());

  CHECK(parse_compare("exact") == Compare::Exact && parse_compare("unknown") == Compare::Unknown);
  CHECK(parse_compare("decreased_by") == Compare::DecreasedBy && !parse_compare("bigger"));
})
