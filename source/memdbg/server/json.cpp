#include "server/json.hpp"

#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace memdbg::json {

Value::Value(int64_t value) : kind_(Kind::Number), text_(std::to_string(value)) {}
Value::Value(uint64_t value) : kind_(Kind::Number), text_(std::to_string(value)) {}

Value::Value(double value) {
  if (std::isnan(value) || std::isinf(value)) {
    kind_ = Kind::String;
    text_ = std::isnan(value) ? "NaN" : value > 0 ? "Infinity" : "-Infinity";
    return;
  }
  kind_ = Kind::Number;
  char buffer[40];
  /* the shortest of the usual precisions that reads back as the same double */
  for (int precision : {15, 16, 17}) {
    std::snprintf(buffer, sizeof(buffer), "%.*g", precision, value);
    if (std::strtod(buffer, nullptr) == value) break;
  }
  text_ = buffer;
}

Value::Value(const Value &) = default;
Value::Value(Value &&) noexcept = default;
Value &Value::operator=(Value other) {
  kind_ = other.kind_;
  boolean_ = other.boolean_;
  text_ = std::move(other.text_);
  items_ = std::move(other.items_);
  keys_ = std::move(other.keys_);
  return *this;
}
Value::~Value() = default;

Value Value::array() {
  Value value;
  value.kind_ = Kind::Array;
  return value;
}
Value Value::object() {
  Value value;
  value.kind_ = Kind::Object;
  return value;
}
Value Value::number(std::string literal) {
  Value value;
  value.kind_ = Kind::Number;
  value.text_ = std::move(literal);
  return value;
}

const Value *Value::find(std::string_view key) const {
  for (size_t i = 0; i < keys_.size(); i++)
    if (keys_[i] == key) return &items_[i];
  return nullptr;
}
Value &Value::push(Value item) {
  items_.push_back(std::move(item));
  return *this;
}
Value &Value::set(std::string key, Value value) {
  for (size_t i = 0; i < keys_.size(); i++)
    if (keys_[i] == key) {
      items_[i] = std::move(value);
      return *this;
    }
  keys_.push_back(std::move(key));
  items_.push_back(std::move(value));
  return *this;
}

namespace {

/* Length of the valid UTF-8 sequence at text[at], 0 when it is not one. */
size_t utf8_length(std::string_view text, size_t at) {
  const auto byte = [&](size_t i) { return static_cast<unsigned char>(text[i]); };
  const unsigned char lead = byte(at);
  if (lead < 0x80) return 1;
  size_t length = lead >= 0xf0 ? 4 : lead >= 0xe0 ? 3 : lead >= 0xc2 ? 2 : 0;
  if (!length || lead > 0xf4 || at + length > text.size()) return 0;
  for (size_t i = 1; i < length; i++)
    if ((byte(at + i) & 0xc0) != 0x80) return 0;
  const unsigned char second = byte(at + 1);
  if (lead == 0xe0 && second < 0xa0) return 0; /* overlong */
  if (lead == 0xed && second > 0x9f) return 0; /* surrogates */
  if (lead == 0xf0 && second < 0x90) return 0; /* overlong */
  if (lead == 0xf4 && second > 0x8f) return 0; /* above U+10FFFF */
  return length;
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

class Parser {
public:
  Parser(std::string_view text, ParseLimits limits) : text_(text), limits_(limits) {}

  bool run(Value &out, std::string &error) {
    skip_space();
    if (!value(out, 0)) {
      error = error_ + " at byte " + std::to_string(at_);
      return false;
    }
    skip_space();
    if (at_ != text_.size()) {
      error = "unexpected data after the value at byte " + std::to_string(at_);
      return false;
    }
    return true;
  }

private:
  bool fail(const char *what) {
    if (error_.empty()) error_ = what;
    return false;
  }
  bool more() const { return at_ < text_.size(); }
  char peek() const { return text_[at_]; }
  void skip_space() {
    while (more() && (peek() == ' ' || peek() == '\t' || peek() == '\n' || peek() == '\r')) at_++;
  }
  bool literal(std::string_view word) {
    if (text_.substr(at_, word.size()) != word) return fail("unknown literal");
    at_ += word.size();
    return true;
  }
  bool digits() {
    const size_t start = at_;
    while (more() && peek() >= '0' && peek() <= '9') at_++;
    return at_ > start;
  }

  bool number(Value &out) {
    const size_t start = at_;
    if (more() && peek() == '-') at_++;
    if (!more()) return fail("bad number");
    if (peek() == '0') {
      at_++;
    } else if (!digits()) {
      return fail("bad number");
    }
    if (more() && peek() == '.') {
      at_++;
      if (!digits()) return fail("bad number");
    }
    if (more() && (peek() == 'e' || peek() == 'E')) {
      at_++;
      if (more() && (peek() == '+' || peek() == '-')) at_++;
      if (!digits()) return fail("bad number");
    }
    out = Value::number(std::string(text_.substr(start, at_ - start)));
    return true;
  }

  bool hex4(uint32_t &code) {
    if (at_ + 4 > text_.size()) return fail("bad \\u escape");
    code = 0;
    for (int i = 0; i < 4; i++) {
      const char c = text_[at_++];
      uint32_t digit;
      if (c >= '0' && c <= '9') digit = static_cast<uint32_t>(c - '0');
      else if (c >= 'a' && c <= 'f') digit = static_cast<uint32_t>(c - 'a' + 10);
      else if (c >= 'A' && c <= 'F') digit = static_cast<uint32_t>(c - 'A' + 10);
      else return fail("bad \\u escape");
      code = code * 16 + digit;
    }
    return true;
  }

  bool string(std::string &out) {
    at_++; /* the opening quote */
    while (true) {
      if (!more()) return fail("unterminated string");
      const unsigned char c = static_cast<unsigned char>(peek());
      if (c == '"') {
        at_++;
        return true;
      }
      if (c < 0x20) return fail("control character in a string");
      if (c == '\\') {
        at_++;
        if (!more()) return fail("unterminated string");
        const char escape = text_[at_++];
        switch (escape) {
        case '"': out += '"'; break;
        case '\\': out += '\\'; break;
        case '/': out += '/'; break;
        case 'b': out += '\b'; break;
        case 'f': out += '\f'; break;
        case 'n': out += '\n'; break;
        case 'r': out += '\r'; break;
        case 't': out += '\t'; break;
        case 'u': {
          uint32_t code;
          if (!hex4(code)) return false;
          if (code >= 0xdc00 && code <= 0xdfff) return fail("lone surrogate");
          if (code >= 0xd800 && code <= 0xdbff) {
            uint32_t low;
            if (text_.substr(at_, 2) != "\\u") return fail("lone surrogate");
            at_ += 2;
            if (!hex4(low)) return false;
            if (low < 0xdc00 || low > 0xdfff) return fail("lone surrogate");
            code = 0x10000 + ((code - 0xd800) << 10) + (low - 0xdc00);
          }
          append_utf8(out, code);
          break;
        }
        default: return fail("bad escape");
        }
        continue;
      }
      const size_t length = utf8_length(text_, at_);
      if (!length) return fail("invalid UTF-8");
      out.append(text_.substr(at_, length));
      at_ += length;
    }
  }

  bool value(Value &out, size_t depth) {
    if (!more()) return fail("unexpected end");
    const char c = peek();
    if (c == '{' || c == '[') {
      if (depth >= limits_.max_depth) return fail("nested too deep");
      return c == '{' ? object(out, depth) : array(out, depth);
    }
    if (c == '"') {
      std::string text;
      if (!string(text)) return false;
      out = Value(std::move(text));
      return true;
    }
    if (c == 't') { out = Value(true); return literal("true"); }
    if (c == 'f') { out = Value(false); return literal("false"); }
    if (c == 'n') { out = Value(); return literal("null"); }
    if (c == '-' || (c >= '0' && c <= '9')) return number(out);
    return fail("unexpected character");
  }

  bool array(Value &out, size_t depth) {
    out = Value::array();
    at_++;
    skip_space();
    if (more() && peek() == ']') {
      at_++;
      return true;
    }
    while (true) {
      Value item;
      skip_space();
      if (!value(item, depth + 1)) return false;
      out.push(std::move(item));
      skip_space();
      if (!more()) return fail("unterminated array");
      const char c = text_[at_++];
      if (c == ']') return true;
      if (c != ',') { at_--; return fail("expected , or ]"); }
    }
  }

  bool object(Value &out, size_t depth) {
    out = Value::object();
    at_++;
    skip_space();
    if (more() && peek() == '}') {
      at_++;
      return true;
    }
    while (true) {
      skip_space();
      if (!more() || peek() != '"') return fail("expected a key");
      std::string key;
      if (!string(key)) return false;
      if (out.find(key)) return fail("duplicate key");
      skip_space();
      if (!more() || peek() != ':') return fail("expected :");
      at_++;
      skip_space();
      Value item;
      if (!value(item, depth + 1)) return false;
      out.set(std::move(key), std::move(item));
      skip_space();
      if (!more()) return fail("unterminated object");
      const char c = text_[at_++];
      if (c == '}') return true;
      if (c != ',') { at_--; return fail("expected , or }"); }
    }
  }

  std::string_view text_;
  ParseLimits limits_;
  size_t at_ = 0;
  std::string error_;
};

void write_string(std::string &out, std::string_view text) {
  out += '"';
  for (size_t i = 0; i < text.size();) {
    const unsigned char c = static_cast<unsigned char>(text[i]);
    if (c == '"' || c == '\\') {
      out += '\\';
      out += static_cast<char>(c);
      i++;
    } else if (c < 0x20 || c == 0x7f) {
      char buffer[8];
      std::snprintf(buffer, sizeof(buffer), "\\u%04x", c);
      out += buffer;
      i++;
    } else if (const size_t length = utf8_length(text, i)) {
      out.append(text.substr(i, length));
      i += length;
    } else {
      out += "\\ufffd";
      i++;
    }
  }
  out += '"';
}

void write(std::string &out, const Value &value) {
  switch (value.kind()) {
  case Value::Kind::Null: out += "null"; break;
  case Value::Kind::Bool: out += value.boolean() ? "true" : "false"; break;
  case Value::Kind::Number: out += value.text(); break;
  case Value::Kind::String: write_string(out, value.text()); break;
  case Value::Kind::Array: {
    out += '[';
    bool first = true;
    for (const Value &item : value.items()) {
      if (!first) out += ',';
      first = false;
      write(out, item);
    }
    out += ']';
    break;
  }
  case Value::Kind::Object: {
    out += '{';
    bool first = true;
    for (size_t i = 0; i < value.keys().size(); i++) {
      if (!first) out += ',';
      first = false;
      write_string(out, value.keys()[i]);
      out += ':';
      write(out, value.items()[i]);
    }
    out += '}';
    break;
  }
  }
}

} // namespace

bool parse(std::string_view text, Value &out, std::string &error, ParseLimits limits) {
  return Parser(text, limits).run(out, error);
}

std::string serialize(const Value &value) {
  std::string out;
  write(out, value);
  return out;
}

} // namespace memdbg::json
