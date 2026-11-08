// Written without the C++ library on purpose: the unpacker links this file
// alone and must stay small.
#include <onion/version_compare.h>

#include <stddef.h>
#include <string.h>

namespace {

bool is_digit(char c) { return c >= '0' && c <= '9'; }

bool is_alpha(char c) {
  return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
}

char lower(char c) { return c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : c; }

struct Token {
  const char *start = nullptr;
  size_t length = 0;
  bool numeric = false;
};

const char *skip_prefix(const char *text) {
  if (!text)
    return "";
  while (*text == ' ' || (*text >= '\t' && *text <= '\r'))
    ++text;
  return *text == 'v' || *text == 'V' ? text + 1 : text;
}

// The next run of digits or of letters; everything else separates runs.
bool next_token(const char **cursor, Token *token) {
  const char *p = *cursor;
  while (*p && !is_digit(*p) && !is_alpha(*p))
    ++p;
  if (!*p) {
    *cursor = p;
    return false;
  }
  token->start = p;
  token->numeric = is_digit(*p);
  while (*p && (token->numeric ? is_digit(*p) : is_alpha(*p)))
    ++p;
  token->length = static_cast<size_t>(p - token->start);
  *cursor = p;
  return true;
}

int numeric_compare(Token a, Token b) {
  while (a.length && *a.start == '0') {
    ++a.start;
    --a.length;
  }
  while (b.length && *b.start == '0') {
    ++b.start;
    --b.length;
  }
  if (a.length != b.length)
    return a.length < b.length ? -1 : 1;
  const int cmp = memcmp(a.start, b.start, a.length);
  return cmp < 0 ? -1 : cmp > 0 ? 1 : 0;
}

int alpha_compare(Token a, Token b) {
  const size_t count = a.length < b.length ? a.length : b.length;
  for (size_t i = 0; i < count; ++i) {
    const char ca = lower(a.start[i]);
    const char cb = lower(b.start[i]);
    if (ca != cb)
      return ca < cb ? -1 : 1;
  }
  return a.length == b.length ? 0 : a.length < b.length ? -1 : 1;
}

} // namespace

extern "C" int onion_version_compare(const char *first, const char *second) {
  const char *a = skip_prefix(first);
  const char *b = skip_prefix(second);
  for (;;) {
    Token ta, tb;
    const bool have_a = next_token(&a, &ta);
    const bool have_b = next_token(&b, &tb);
    if (!have_a && !have_b)
      return 0;
    if (!have_a || !have_b) {
      // "1.0.1" > "1.0", but "1.0-beta" < "1.0".
      const bool numeric = have_a ? ta.numeric : tb.numeric;
      return (have_a == numeric) ? 1 : -1;
    }
    int cmp = 0;
    if (ta.numeric && tb.numeric)
      cmp = numeric_compare(ta, tb);
    else if (!ta.numeric && !tb.numeric)
      cmp = alpha_compare(ta, tb);
    else
      cmp = ta.numeric ? 1 : -1;
    if (cmp != 0)
      return cmp;
  }
}
