#include "memdbg/test.hpp"
#include "server/values.hpp"

#include <cstring>

using namespace memdbg;
using namespace memdbg::api;
using json::Value;

static std::string encoded(ValueType type, const Value &value, int *decimals = nullptr) {
  std::vector<uint8_t> bytes;
  std::string error;
  if (!encode_value(type, value, bytes, decimals, error)) return "!";
  return hex_bytes(bytes.data(), bytes.size());
}
static std::string decoded(ValueType type, const std::string &hex) {
  std::vector<uint8_t> bytes;
  parse_hex_bytes(hex, bytes);
  return json::serialize(decode_value(type, bytes.data(), bytes.size()));
}

static void run() {
  ValueType type;
  Compare compare;
  CHECK(parse_type("u16", type) && type == ValueType::U16 && std::string(type_name(type)) == "u16");
  CHECK(parse_type("utf16", type) && type == ValueType::Utf16 && !parse_type("U16", type) && !parse_type("", type));
  CHECK(parse_compare("decreased_by", compare) && compare == Compare::DecreasedBy && !parse_compare("eq", compare));

  uint64_t u = 0;
  int64_t i = 0;
  CHECK(parse_u64(Value("0x7f0012a000"), u) && u == 0x7f0012a000);
  CHECK(parse_u64(Value("4096"), u) && u == 4096 && parse_u64(Value::number("12"), u) && u == 12);
  CHECK(parse_u64(Value("0XfFfFfFfFfFfFfFfF"), u) && u == UINT64_MAX);
  CHECK(parse_u64(Value("18446744073709551615"), u) && u == UINT64_MAX);
  for (const char *bad : {"", "0x", "x", "-1", "1.5", "1e3", "18446744073709551616",
                          "0x10000000000000000", "12 3", "0x1g", "١"})
    CHECK(!parse_u64(Value(bad), u));
  CHECK(!parse_u64(Value::number("1.0"), u) && !parse_u64(Value(true), u) && !parse_u64(Value(), u));
  CHECK(parse_i64(Value("-0x8"), i) && i == -8 && parse_i64(Value::number("-9223372036854775808"), i) && i == INT64_MIN);
  CHECK(!parse_i64(Value("9223372036854775808"), i) && !parse_i64(Value("-9223372036854775809"), i));
  CHECK(hex_address(0) == "0x0" && hex_address(UINT64_MAX) == "0xffffffffffffffff");
  CHECK(hex_offset(16) == "0x10" && hex_offset(-8) == "-0x8" && hex_offset(INT64_MIN) == "-0x8000000000000000");

  std::vector<uint8_t> bytes, mask;
  CHECK(parse_hex_bytes("DE ad  beEF", bytes) && hex_bytes(bytes.data(), bytes.size()) == "deadbeef");
  for (const char *bad : {"", " ", "d", "dea", "d e", "zz", "??", "0x10"}) CHECK(!parse_hex_bytes(bad, bytes));
  CHECK(parse_pattern("48 8B ?? 0? ?5", bytes, mask) && hex_bytes(bytes.data(), 5) == "488b000005" &&
        hex_bytes(mask.data(), 5) == "ffff00f00f");
  CHECK(!parse_pattern("?? ??", bytes, mask) && !parse_pattern("48 8", bytes, mask) && !parse_pattern("", bytes, mask));

  /* integers: JSON numbers, decimal strings, hex strings; hex may spell the bits */
  CHECK(encoded(ValueType::I32, Value::number("100")) == "64000000");
  CHECK(encoded(ValueType::I32, Value("-1")) == "ffffffff" && encoded(ValueType::I32, Value("0xffffffff")) == "ffffffff");
  CHECK(encoded(ValueType::U8, Value::number("255")) == "ff" && encoded(ValueType::U8, Value::number("256")) == "!");
  CHECK(encoded(ValueType::I8, Value::number("-128")) == "80" && encoded(ValueType::I8, Value::number("-129")) == "!");
  CHECK(encoded(ValueType::I8, Value::number("128")) == "!" && encoded(ValueType::I8, Value("0x80")) == "80");
  CHECK(encoded(ValueType::U16, Value::number("-1")) == "!" && encoded(ValueType::U16, Value::number("-0")) == "0000");
  CHECK(encoded(ValueType::U64, Value("18446744073709551615")) == "ffffffffffffffff");
  CHECK(encoded(ValueType::I64, Value("-9223372036854775808")) == "0000000000000080");
  CHECK(encoded(ValueType::I64, Value("9223372036854775808")) == "!");
  CHECK(encoded(ValueType::I32, Value::number("1.5")) == "!" && encoded(ValueType::I32, Value(true)) == "!");
  CHECK(encoded(ValueType::I32, Value("")) == "!" && encoded(ValueType::I32, Value()) == "!");

  int decimals = -1;
  CHECK(encoded(ValueType::F32, Value::number("1.50"), &decimals) == "0000c03f" && decimals == 2);
  CHECK(encoded(ValueType::F64, Value("-2"), &decimals) == "00000000000000c0" && decimals == 0);
  CHECK(encoded(ValueType::F64, Value::number("1.5e3"), &decimals) == "0000000000709740" && decimals == 0);
  CHECK(encoded(ValueType::F32, Value::number("1e40")) == "!" && encoded(ValueType::F32, Value("abc")) == "!");
  CHECK(encoded(ValueType::F32, Value("1.5x")) == "!");

  CHECK(encoded(ValueType::Bytes, Value("01 ff")) == "01ff" && encoded(ValueType::Bytes, Value("0?")) == "!");
  CHECK(encoded(ValueType::Bytes, Value::number("1")) == "!");
  CHECK(encoded(ValueType::Utf8, Value("h\xc3\xa9")) == "68c3a9" && encoded(ValueType::Utf8, Value("")) == "!");
  CHECK(encoded(ValueType::Utf16, Value("h\xc3\xa9\xf0\x9f\x98\x80")) == "6800e9003dd800de");

  CHECK(decoded(ValueType::I8, "ff") == "-1" && decoded(ValueType::U8, "ff") == "255");
  CHECK(decoded(ValueType::I16, "0080") == "-32768" && decoded(ValueType::U32, "ffffffff") == "4294967295");
  CHECK(decoded(ValueType::I32, "64000000") == "100" && decoded(ValueType::I32, "640000") == "null");
  CHECK(decoded(ValueType::I64, "ffffffffffffffff") == "\"-1\"");
  CHECK(decoded(ValueType::U64, "ffffffffffffffff") == "\"18446744073709551615\"");
  CHECK(decoded(ValueType::F32, "0000c03f") == "1.5" && decoded(ValueType::F32, "cdcccc3d") == "0.1");
  CHECK(decoded(ValueType::F32, "0000c07f") == "\"NaN\"" && decoded(ValueType::F32, "000080ff") == "\"-Infinity\"");
  CHECK(decoded(ValueType::F64, "9a9999999999b93f") == "0.1" && decoded(ValueType::F64, "000000000000f07f") == "\"Infinity\"");
  CHECK(decoded(ValueType::Bytes, "00ff10") == "\"00ff10\"");
  CHECK(decoded(ValueType::Utf8, "68690041") == "\"hi\"" && decoded(ValueType::Utf8, "68ff") == "\"h\\ufffd\"");
  CHECK(decoded(ValueType::Utf16, "6800e9003dd800de00004100") == "\"h\xc3\xa9\xf0\x9f\x98\x80\"");
  /* a lone surrogate and an odd trailing byte do not break the reply */
  CHECK(decoded(ValueType::Utf16, "3dd8410000de42") == "\"\xef\xbf\xbd" "A\xef\xbf\xbd\"");
  CHECK(json::serialize(decode_value(ValueType::U8, nullptr, 0)) == "null");
}

TEST_MAIN(run())
