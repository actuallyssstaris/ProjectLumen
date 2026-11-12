/* Text <-> bytes for everything the API carries: addresses, typed values,
 * hex dumps, byte patterns, type and compare names. */
#pragma once

#include "server/api.hpp"
#include "server/json.hpp"

#include <string>
#include <string_view>
#include <vector>

namespace memdbg::api {

const char *type_name(ValueType type);
bool parse_type(std::string_view name, ValueType &out);
bool parse_compare(std::string_view name, Compare &out);

/* "0x7f0012a000" */
std::string hex_address(Address address);
/* "0x10" or "-0x8" */
std::string hex_offset(int64_t offset);

/* A JSON number without fraction or exponent, or a string: decimal or 0x hex. */
bool parse_u64(const json::Value &value, uint64_t &out);
bool parse_i64(const json::Value &value, int64_t &out);

/* "0a1bff", lower case, no spaces. */
std::string hex_bytes(const uint8_t *data, size_t size);
/* Pairs of hex digits, spaces between pairs allowed; false when empty or odd. */
bool parse_hex_bytes(std::string_view text, std::vector<uint8_t> &out);
/* "48 8B ?? 0?": ? is a wildcard nibble. false when empty, odd or all wildcards. */
bool parse_pattern(std::string_view text, std::vector<uint8_t> &bytes, std::vector<uint8_t> &mask);

/* The value as its bytes in memory. `decimals` (may be null) gets the digits
 * typed after the decimal point of a float. */
bool encode_value(ValueType type, const json::Value &value, std::vector<uint8_t> &out,
                  int *decimals, std::string &error);
/* null when `size` is too short for the type. 64-bit integers are decimal
 * strings, bytes a hex string, text stops at the first NUL. */
json::Value decode_value(ValueType type, const uint8_t *data, size_t size);

} // namespace memdbg::api
