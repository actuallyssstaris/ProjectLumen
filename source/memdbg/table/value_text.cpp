/* Value text <-> bytes for the address table. Hosts are little-endian (x86-64, arm64). */
#include "table/table.hpp"

#include <charconv>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace memdbg {
namespace {

bool is_signed(ValueType type) {
  return type == ValueType::I8 || type == ValueType::I16 || type == ValueType::I32 ||
         type == ValueType::I64;
}

uint64_t load_raw(const uint8_t *data, size_t size) {
  uint64_t value = 0;
  std::memcpy(&value, data, size);
  return value;
}

int64_t sign_extend(uint64_t value, size_t size) {
  const unsigned shift = 64 - 8 * static_cast<unsigned>(size);
  return static_cast<int64_t>(value << shift) >> shift;
}

template <typename T> T load(const uint8_t *data) {
  T value;
  std::memcpy(&value, data, sizeof(value));
  return value;
}

std::string_view trim(std::string_view text) {
  while (!text.empty() && (text.front() == ' ' || text.front() == '\t')) text.remove_prefix(1);
  while (!text.empty() && (text.back() == ' ' || text.back() == '\t')) text.remove_suffix(1);
  return text;
}

bool parse_integer(std::string_view text, bool with_sign, size_t size, uint64_t &out) {
  bool negative = false;
  if (!text.empty() && (text[0] == '-' || text[0] == '+')) {
    negative = text[0] == '-';
    text.remove_prefix(1);
  }
  int base = 10;
  if (text.size() > 2 && text[0] == '0' && (text[1] == 'x' || text[1] == 'X')) {
    base = 16;
    text.remove_prefix(2);
  }
  uint64_t magnitude = 0;
  const char *end = text.data() + text.size();
  const auto result = std::from_chars(text.data(), end, magnitude, base);
  if (result.ec != std::errc() || result.ptr != end) return false;
  const uint64_t all = size == 8 ? ~0ull : (1ull << (8 * size)) - 1;
  const uint64_t top = 1ull << (8 * size - 1);
  /* Hex is a bit pattern: 0xFFFFFFFF is a valid i32. */
  const uint64_t limit = negative ? (with_sign ? top : 0) : (with_sign && base == 10 ? top - 1 : all);
  if (magnitude > limit) return false;
  out = negative ? 0 - magnitude : magnitude;
  return true;
}

bool parse_float(std::string_view text, double &out) {
  const std::string copy(text);
  if (copy.empty() || copy.size() > 64) return false;
  char *end = nullptr;
  out = std::strtod(copy.c_str(), &end);
  return end == copy.c_str() + copy.size();
}

/* The shortest text that reads back as the same value: 0.1f shows as 0.1. */
std::string format_float(double value, int digits, int max_digits, bool single) {
  char buffer[48];
  for (;; digits++) {
    std::snprintf(buffer, sizeof(buffer), "%.*g", digits, value);
    if (digits >= max_digits) break;
    const double back = std::strtod(buffer, nullptr);
    if (single ? static_cast<float>(back) == static_cast<float>(value) : back == value) break;
  }
  return buffer;
}

/* Strict decoder: no overlong forms, no surrogates, nothing above U+10FFFF. */
bool next_code_point(std::string_view text, size_t &at, uint32_t &out) {
  const auto byte = [&](size_t i) { return static_cast<uint8_t>(text[i]); };
  const uint8_t lead = byte(at);
  const size_t count = lead < 0x80 ? 1 : (lead >> 5) == 6 ? 2 : (lead >> 4) == 14 ? 3 : (lead >> 3) == 30 ? 4 : 0;
  if (!count || at + count > text.size()) return false;
  uint32_t value = count == 1 ? lead : lead & (0x3f >> (count - 1));
  for (size_t i = 1; i < count; i++) {
    if ((byte(at + i) & 0xc0) != 0x80) return false;
    value = (value << 6) | (byte(at + i) & 0x3f);
  }
  static const uint32_t smallest[] = {0, 0, 0x80, 0x800, 0x10000};
  if (value < smallest[count] || value > 0x10ffff || (value >= 0xd800 && value <= 0xdfff))
    return false;
  at += count;
  out = value;
  return true;
}

int hex_digit(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  return -1;
}

} // namespace

bool table_valid_utf8(std::string_view text) {
  uint32_t code_point;
  for (size_t at = 0; at < text.size();)
    if (!next_code_point(text, at, code_point)) return false;
  return true;
}

void table_append_utf8(std::string &out, uint32_t cp) {
  if (cp < 0x80) {
    out += static_cast<char>(cp);
  } else if (cp < 0x800) {
    out += static_cast<char>(0xc0 | (cp >> 6));
    out += static_cast<char>(0x80 | (cp & 0x3f));
  } else if (cp < 0x10000) {
    out += static_cast<char>(0xe0 | (cp >> 12));
    out += static_cast<char>(0x80 | ((cp >> 6) & 0x3f));
    out += static_cast<char>(0x80 | (cp & 0x3f));
  } else {
    out += static_cast<char>(0xf0 | (cp >> 18));
    out += static_cast<char>(0x80 | ((cp >> 12) & 0x3f));
    out += static_cast<char>(0x80 | ((cp >> 6) & 0x3f));
    out += static_cast<char>(0x80 | (cp & 0x3f));
  }
}

bool table_parse_value(ValueType type, size_t length, std::string_view text,
                       std::vector<uint8_t> &out) {
  out.clear();
  const size_t size = value_size(type);
  if (type == ValueType::F32 || type == ValueType::F64) {
    double value;
    if (!parse_float(trim(text), value)) return false;
    out.resize(size);
    if (type == ValueType::F64) {
      std::memcpy(out.data(), &value, 8);
    } else {
      /* Not a compare with FLT_MAX: its own 9-digit text is a hair above it. */
      const float narrow = static_cast<float>(value);
      if (std::isfinite(value) && !std::isfinite(narrow)) return false;
      std::memcpy(out.data(), &narrow, 4);
    }
    return true;
  }
  if (size) {
    uint64_t value;
    if (!parse_integer(trim(text), is_signed(type), size, value)) return false;
    out.resize(size);
    std::memcpy(out.data(), &value, size);
    return true;
  }
  if (length == 0 || length > kTableMaxValueLength) return false;
  if (type == ValueType::Bytes) {
    int high = -1;
    for (char c : text) {
      if (c == ' ' || c == '\t' || c == ',') {
        if (high >= 0) return false; /* a pair never spans a gap */
        continue;
      }
      const int digit = hex_digit(c);
      if (digit < 0) return false;
      if (high < 0) {
        high = digit;
      } else {
        out.push_back(static_cast<uint8_t>(high << 4 | digit));
        high = -1;
      }
    }
    return high < 0 && out.size() == length;
  }
  if (type == ValueType::Utf8) {
    if (!table_valid_utf8(text) || text.size() > length) return false;
    out.assign(text.begin(), text.end());
  } else {
    uint32_t cp;
    for (size_t at = 0; at < text.size();) {
      if (!next_code_point(text, at, cp)) return false;
      const auto unit = [&](uint32_t u) {
        out.push_back(static_cast<uint8_t>(u));
        out.push_back(static_cast<uint8_t>(u >> 8));
      };
      if (cp >= 0x10000) {
        unit(0xd800 + ((cp - 0x10000) >> 10));
        unit(0xdc00 + ((cp - 0x10000) & 0x3ff));
      } else {
        unit(cp);
      }
    }
    if (length % 2 || out.size() > length) return false;
  }
  out.resize(length, 0);
  return true;
}

std::string table_format_value(ValueType type, const uint8_t *data, size_t size) {
  switch (type) {
  case ValueType::F32: return format_float(load<float>(data), 6, 9, true);
  case ValueType::F64: return format_float(load<double>(data), 15, 17, false);
  case ValueType::Bytes: {
    std::string out;
    for (size_t i = 0; i < size; i++) {
      char pair[4];
      std::snprintf(pair, sizeof(pair), i ? " %02X" : "%02X", data[i]);
      out += pair;
    }
    return out;
  }
  case ValueType::Utf8: {
    const std::string_view text(reinterpret_cast<const char *>(data),
                                strnlen(reinterpret_cast<const char *>(data), size));
    std::string out;
    for (size_t at = 0; at < text.size();) {
      uint32_t cp;
      const size_t start = at;
      if (next_code_point(text, at, cp)) {
        out.append(text.substr(start, at - start));
      } else {
        out += '?'; /* the page gets valid UTF-8 whatever the game holds */
        at++;
      }
    }
    return out;
  }
  case ValueType::Utf16: {
    std::string out;
    for (size_t i = 0; i + 1 < size; i += 2) {
      uint32_t cp = load<uint16_t>(data + i);
      if (!cp) break;
      if (cp >= 0xd800 && cp <= 0xdfff) {
        const uint32_t low = i + 3 < size ? load<uint16_t>(data + i + 2) : 0;
        if (cp < 0xdc00 && low >= 0xdc00 && low <= 0xdfff) {
          cp = 0x10000 + ((cp - 0xd800) << 10) + (low - 0xdc00);
          i += 2;
        } else {
          cp = 0xfffd;
        }
      }
      table_append_utf8(out, cp);
    }
    return out;
  }
  default: break;
  }
  const uint64_t raw = load_raw(data, value_size(type));
  return is_signed(type) ? std::to_string(sign_extend(raw, value_size(type))) : std::to_string(raw);
}

int table_compare_values(ValueType type, const uint8_t *a, const uint8_t *b) {
  const auto order = [](auto x, auto y) { return x < y ? -1 : x > y ? 1 : 0; };
  const size_t size = value_size(type);
  if (type == ValueType::F32) return order(load<float>(a), load<float>(b));
  if (type == ValueType::F64) return order(load<double>(a), load<double>(b));
  if (!size) return 0;
  if (is_signed(type)) return order(sign_extend(load_raw(a, size), size), sign_extend(load_raw(b, size), size));
  return order(load_raw(a, size), load_raw(b, size));
}

} // namespace memdbg
