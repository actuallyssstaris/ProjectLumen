/* A small strict JSON value (RFC 8259). Numbers keep their literal text, so a
 * 64-bit integer and the digits a user typed survive; cJSON keeps doubles only. */
#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace memdbg::json {

class Value {
public:
  enum class Kind : uint8_t { Null, Bool, Number, String, Array, Object };

  Value() = default;
  Value(bool value) : kind_(Kind::Bool), boolean_(value) {}
  Value(int value) : Value(static_cast<int64_t>(value)) {}
  Value(int64_t value);
  Value(uint64_t value);
  Value(double value); /* NaN and infinities become strings: JSON has no such numbers */
  Value(const char *text) : kind_(Kind::String), text_(text) {}
  Value(std::string text) : kind_(Kind::String), text_(std::move(text)) {}
  Value(std::string_view text) : kind_(Kind::String), text_(text) {}
  Value(const Value &);
  Value(Value &&) noexcept;
  Value &operator=(Value);
  ~Value();

  static Value array();
  static Value object();
  /* A number from its literal; the caller guarantees the JSON number grammar. */
  static Value number(std::string literal);

  Kind kind() const { return kind_; }
  bool is_null() const { return kind_ == Kind::Null; }
  bool is_bool() const { return kind_ == Kind::Bool; }
  bool is_number() const { return kind_ == Kind::Number; }
  bool is_string() const { return kind_ == Kind::String; }
  bool is_array() const { return kind_ == Kind::Array; }
  bool is_object() const { return kind_ == Kind::Object; }

  bool boolean() const { return boolean_; }
  /* The string's content, or the number's literal. */
  const std::string &text() const { return text_; }
  /* The array's items, or the object's values in the order of keys(). */
  const std::vector<Value> &items() const { return items_; }
  const std::vector<std::string> &keys() const { return keys_; }

  /* nullptr when this is not an object or has no such key. */
  const Value *find(std::string_view key) const;
  Value &push(Value item);
  Value &set(std::string key, Value value);

private:
  Kind kind_ = Kind::Null;
  bool boolean_ = false;
  std::string text_;
  std::vector<Value> items_;
  std::vector<std::string> keys_;
};

struct ParseLimits {
  size_t max_depth = 32;
};

/* Strict: one value, valid UTF-8, no trailing bytes, no duplicate keys. */
bool parse(std::string_view text, Value &out, std::string &error, ParseLimits limits = {});

/* Invalid UTF-8 inside a string is written as U+FFFD: memory holds anything. */
std::string serialize(const Value &value);

} // namespace memdbg::json
