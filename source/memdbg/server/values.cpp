#include "server/values.hpp"

#include <cfloat>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <iterator>
#include <type_traits>
#include <cstring>

namespace memdbg::api {

namespace {

constexpr const char *kTypeNames[] = {"i8", "u8", "i16", "u16", "i32", "u32", "i64",
                                      "u64", "f32", "f64", "bytes", "utf8", "utf16"};
constexpr const char *kCompareNames[] = {"exact", "not", "greater", "less", "between",
                                         "unknown", "changed", "unchanged", "increased",
                                         "decreased", "increased_by", "decreased_by"};

int hex_digit(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  return -1;
}

std::string_view trim(std::string_view text) {
  while (!text.empty() && text.front() == ' ') text.remove_prefix(1);
  while (!text.empty() && text.back() == ' ') text.remove_suffix(1);
  return text;
}

/* Sign, then decimal digits or 0x and hex digits; nothing else. */
bool parse_integer(std::string_view text, bool &negative, uint64_t &magnitude, bool &hex) {
  text = trim(text);
  negative = !text.empty() && text[0] == '-';
  if (negative) text.remove_prefix(1);
  hex = text.size() > 2 && text[0] == '0' && (text[1] == 'x' || text[1] == 'X');
  if (hex) text.remove_prefix(2);
  if (text.empty()) return false;
  const uint64_t base = hex ? 16 : 10;
  magnitude = 0;
  for (const char c : text) {
    const int digit = hex_digit(c);
    if (digit < 0 || static_cast<uint64_t>(digit) >= base) return false;
    if (magnitude > (UINT64_MAX - static_cast<uint64_t>(digit)) / base) return false;
    magnitude = magnitude * base + static_cast<uint64_t>(digit);
  }
  return true;
}

bool integer_text(const json::Value &value, bool &negative, uint64_t &magnitude, bool &hex) {
  if (!value.is_number() && !value.is_string()) return false;
  return parse_integer(value.text(), negative, magnitude, hex);
}

bool parse_double(const json::Value &value, double &out, int *decimals) {
  if (!value.is_number() && !value.is_string()) return false;
  const std::string text(trim(value.text()));
  if (text.empty()) return false;
  char *end = nullptr;
  out = std::strtod(text.c_str(), &end);
  if (end != text.c_str() + text.size()) return false;
  if (decimals) {
    *decimals = 0;
    const size_t point = text.find('.');
    if (point != std::string::npos && text.find_first_of("eE") == std::string::npos)
      *decimals = static_cast<int>(text.size() - point - 1);
  }
  return true;
}

void append_utf16(std::vector<uint8_t> &out, uint32_t unit) {
  out.push_back(static_cast<uint8_t>(unit & 0xff));
  out.push_back(static_cast<uint8_t>(unit >> 8));
}

/* The input is valid UTF-8: the JSON parser checked it. */
std::vector<uint8_t> utf8_to_utf16(std::string_view text) {
  std::vector<uint8_t> out;
  for (size_t i = 0; i < text.size();) {
    const unsigned char lead = static_cast<unsigned char>(text[i]);
    const size_t length = lead >= 0xf0 ? 4 : lead >= 0xe0 ? 3 : lead >= 0xc0 ? 2 : 1;
    if (i + length > text.size()) break;
    uint32_t code = length == 1 ? lead : lead & (0xffu >> (length + 1));
    for (size_t k = 1; k < length; k++)
      code = (code << 6) | (static_cast<unsigned char>(text[i + k]) & 0x3f);
    i += length;
    if (code >= 0x10000) {
      code -= 0x10000;
      append_utf16(out, 0xd800 + (code >> 10));
      append_utf16(out, 0xdc00 + (code & 0x3ff));
    } else {
      append_utf16(out, code);
    }
  }
  return out;
}

void append_utf8(std::string &out, uint32_t code) {
  if (code < 0x80) {
    out += static_cast<char>(code);
  } else if (code < 0x800) {
    out += static_cast<char>(0xc0 | (code >> 6));
    out += static_cast<char>(0x80 | (code & 0x3f));
  } else if (code < 0x10000) {
    out += static_cast<char>(0xe0 | (code >> 12));
    out += static_cast<char>(0x80 | ((code >> 6) & 0x3f));
    out += static_cast<char>(0x80 | (code & 0x3f));
  } else {
    out += static_cast<char>(0xf0 | (code >> 18));
    out += static_cast<char>(0x80 | ((code >> 12) & 0x3f));
    out += static_cast<char>(0x80 | ((code >> 6) & 0x3f));
    out += static_cast<char>(0x80 | (code & 0x3f));
  }
}

std::string utf16_to_utf8(const uint8_t *data, size_t size) {
  std::string out;
  const auto unit = [&](size_t i) { return static_cast<uint32_t>(data[i] | (data[i + 1] << 8)); };
  for (size_t i = 0; i + 1 < size; i += 2) {
    uint32_t code = unit(i);
    if (code == 0) break;
    if (code >= 0xd800 && code <= 0xdbff && i + 3 < size && unit(i + 2) >= 0xdc00 &&
        unit(i + 2) <= 0xdfff) {
      code = 0x10000 + ((code - 0xd800) << 10) + (unit(i + 2) - 0xdc00);
      i += 2;
    } else if (code >= 0xd800 && code <= 0xdfff) {
      code = 0xfffd; /* a lone surrogate */
    }
    append_utf8(out, code);
  }
  return out;
}

template <typename T> json::Value integer_value(const uint8_t *data) {
  T value;
  std::memcpy(&value, data, sizeof(T));
  if (sizeof(T) == 8) return json::Value(std::to_string(value)); /* past 2^53 for a JS number */
  if (std::is_signed_v<T>) return json::Value(static_cast<int64_t>(value));
  return json::Value(static_cast<uint64_t>(value));
}

} // namespace

const char *type_name(ValueType type) { return kTypeNames[static_cast<size_t>(type)]; }

bool parse_type(std::string_view name, ValueType &out) {
  for (size_t i = 0; i < std::size(kTypeNames); i++)
    if (name == kTypeNames[i]) {
      out = static_cast<ValueType>(i);
      return true;
    }
  return false;
}

bool parse_compare(std::string_view name, Compare &out) {
  for (size_t i = 0; i < std::size(kCompareNames); i++)
    if (name == kCompareNames[i]) {
      out = static_cast<Compare>(i);
      return true;
    }
  return false;
}

std::string hex_address(Address address) {
  char buffer[24];
  std::snprintf(buffer, sizeof(buffer), "0x%llx", static_cast<unsigned long long>(address));
  return buffer;
}

std::string hex_offset(int64_t offset) {
  const uint64_t magnitude = offset < 0 ? 0 - static_cast<uint64_t>(offset) : static_cast<uint64_t>(offset);
  return (offset < 0 ? "-" : "") + hex_address(magnitude);
}

bool parse_u64(const json::Value &value, uint64_t &out) {
  bool negative, hex;
  return integer_text(value, negative, out, hex) && !negative;
}

bool parse_i64(const json::Value &value, int64_t &out) {
  bool negative, hex;
  uint64_t magnitude;
  if (!integer_text(value, negative, magnitude, hex)) return false;
  if (magnitude > (negative ? uint64_t{1} << 63 : static_cast<uint64_t>(INT64_MAX))) return false;
  out = static_cast<int64_t>(negative ? 0 - magnitude : magnitude);
  return true;
}

std::string hex_bytes(const uint8_t *data, size_t size) {
  static constexpr char kDigits[] = "0123456789abcdef";
  std::string out;
  out.reserve(size * 2);
  for (size_t i = 0; i < size; i++) {
    out += kDigits[data[i] >> 4];
    out += kDigits[data[i] & 15];
  }
  return out;
}

bool parse_pattern(std::string_view text, std::vector<uint8_t> &bytes, std::vector<uint8_t> &mask) {
  bytes.clear();
  mask.clear();
  bool any_fixed = false;
  for (size_t i = 0; i < text.size();) {
    if (text[i] == ' ') {
      i++;
      continue;
    }
    if (i + 1 >= text.size()) return false;
    uint8_t byte = 0, bits = 0;
    for (size_t k = 0; k < 2; k++) {
      const char c = text[i + k];
      const int digit = hex_digit(c);
      if (digit < 0 && c != '?') return false;
      byte = static_cast<uint8_t>(byte << 4 | (digit < 0 ? 0 : digit));
      bits = static_cast<uint8_t>(bits << 4 | (digit < 0 ? 0 : 15));
    }
    any_fixed = any_fixed || bits != 0;
    bytes.push_back(byte);
    mask.push_back(bits);
    i += 2;
  }
  return any_fixed;
}

bool parse_hex_bytes(std::string_view text, std::vector<uint8_t> &out) {
  std::vector<uint8_t> mask;
  if (text.find('?') != std::string_view::npos) return false;
  return parse_pattern(text, out, mask);
}

bool encode_value(ValueType type, const json::Value &value, std::vector<uint8_t> &out,
                  int *decimals, std::string &error) {
  out.clear();
  if (decimals) *decimals = 0;
  const size_t size = value_size(type);
  const auto fail = [&](const char *what) {
    error = std::string("value: ") + what + " for " + type_name(type);
    return false;
  };
  switch (type) {
  case ValueType::F32:
  case ValueType::F64: {
    double number;
    if (!parse_double(value, number, decimals)) return fail("not a number");
    out.resize(size);
    if (type == ValueType::F64) {
      std::memcpy(out.data(), &number, 8);
    } else {
      if (std::isfinite(number) && std::fabs(number) > FLT_MAX) return fail("out of range");
      const float narrow = static_cast<float>(number);
      std::memcpy(out.data(), &narrow, 4);
    }
    return true;
  }
  case ValueType::Bytes:
    if (!value.is_string() || !parse_hex_bytes(value.text(), out)) return fail("not a hex string");
    return true;
  case ValueType::Utf8:
  case ValueType::Utf16:
    if (!value.is_string() || value.text().empty()) return fail("not a non-empty string");
    if (type == ValueType::Utf8) out.assign(value.text().begin(), value.text().end());
    else out = utf8_to_utf16(value.text());
    return true;
  default: break;
  }
  bool negative, hex;
  uint64_t magnitude;
  if (!integer_text(value, negative, magnitude, hex)) return fail("not an integer");
  const bool is_signed = type == ValueType::I8 || type == ValueType::I16 ||
                         type == ValueType::I32 || type == ValueType::I64;
  const unsigned bits = static_cast<unsigned>(size * 8);
  const uint64_t unsigned_max = bits == 64 ? UINT64_MAX : (uint64_t{1} << bits) - 1;
  const uint64_t signed_max = unsigned_max >> 1;
  uint64_t limit = unsigned_max;
  if (negative) {
    if (!is_signed && magnitude != 0) return fail("out of range");
    limit = signed_max + 1;
  } else if (is_signed && !hex) {
    limit = signed_max; /* hex may spell the bit pattern: 0xffffffff is -1 as i32 */
  }
  if (magnitude > limit) return fail("out of range");
  const uint64_t raw = negative ? 0 - magnitude : magnitude;
  out.resize(size);
  std::memcpy(out.data(), &raw, size); /* little endian hosts only, as the console */
  return true;
}

json::Value decode_value(ValueType type, const uint8_t *data, size_t size) {
  if (!data || size < value_size(type)) return json::Value();
  switch (type) {
  case ValueType::I8: return integer_value<int8_t>(data);
  case ValueType::U8: return integer_value<uint8_t>(data);
  case ValueType::I16: return integer_value<int16_t>(data);
  case ValueType::U16: return integer_value<uint16_t>(data);
  case ValueType::I32: return integer_value<int32_t>(data);
  case ValueType::U32: return integer_value<uint32_t>(data);
  case ValueType::I64: return integer_value<int64_t>(data);
  case ValueType::U64: return integer_value<uint64_t>(data);
  case ValueType::F32: {
    float value;
    std::memcpy(&value, data, 4);
    if (!std::isfinite(value)) return json::Value(static_cast<double>(value));
    char buffer[32];
    /* the shortest text that reads back as the same float, not its double */
    for (int precision = 6; precision <= 9; precision++) {
      std::snprintf(buffer, sizeof(buffer), "%.*g", precision, static_cast<double>(value));
      if (std::strtof(buffer, nullptr) == value) break;
    }
    return json::Value::number(buffer);
  }
  case ValueType::F64: {
    double value;
    std::memcpy(&value, data, 8);
    return json::Value(value);
  }
  case ValueType::Bytes: return json::Value(hex_bytes(data, size));
  case ValueType::Utf8: {
    const void *nul = std::memchr(data, 0, size);
    const size_t length = nul ? static_cast<size_t>(static_cast<const uint8_t *>(nul) - data) : size;
    return json::Value(std::string(reinterpret_cast<const char *>(data), length));
  }
  case ValueType::Utf16: return json::Value(utf16_to_utf8(data, size));
  }
  return json::Value();
}

} // namespace memdbg::api
