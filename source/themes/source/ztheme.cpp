/* Contains code ported from ZhiThemes (https://github.com/itsRealZhi/ZhiThemes),
   Copyright (C) 2026 Zhi (ZhiThemes author), GNU GPL v3 or later, with the
   GPL 7(b) attribution term in docs/licenses/ZhiThemes-NOTICE.txt.
   ZhiThemes by Zhi - modified for AniketosHEN. */
/* Themes: reading, checking and writing .ztheme files. The line grammar and
   the "plain values only" rule are Zhi's (homeui_js_inject.cpp find_block,
   line_value, safe_value, safe_tokens); the typed checks by the field
   catalog and the writer are AniketosHEN's. Nothing of a theme file is ever
   run: only its values are taken. */
#include "aniketos_themes/ztheme.hpp"
#include "ztheme_internal.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>

namespace AkThemes {

const char kCredit[] = "ZhiThemes by Zhi - modified for AniketosHEN";
const char kZhiUrl[] = "https://github.com/itsRealZhi/ZhiThemes";

namespace {

constexpr size_t kMaxUnknownKey = 64;
constexpr int kMaxUnknown = 1024;
constexpr int kMaxTokens = 512;
constexpr size_t kMaxNotes = 16;
constexpr size_t kDefaultTextBytes = 80;
constexpr size_t kMaxQuoted = 4096; /* the longest Text field (fields.def) */
constexpr char kAniketosPrefix[] = "/data/AniketosHEN/";

bool is_ident(char c) {
  return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
         (c >= '0' && c <= '9') || c == '_';
}
bool is_alnum(char c) {
  return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
         (c >= '0' && c <= '9');
}
bool is_hex(char c) {
  return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') ||
         (c >= 'A' && c <= 'F');
}

struct Block {
  size_t from = std::string_view::npos, to = std::string_view::npos;
  bool found() const { return from != std::string_view::npos; }
};

/* The first `};` after `open` that is not inside a quoted value. */
size_t block_end(std::string_view src, size_t open) {
  char quote = 0;
  for (size_t at = open; at + 1 < src.size(); ++at) {
    const char c = src[at];
    if (quote) {
      if (c == quote)
        quote = 0;
      continue;
    }
    if (c == '\'' || c == '"') {
      quote = c;
      continue;
    }
    if (c == '}' && src[at + 1] == ';')
      return at;
  }
  return std::string_view::npos;
}

/* From the first `{` after `head` to the first `};` after it (Zhi's
   find_block). `start` lets TOKENS be looked for after THEME only. */
Block find_block(std::string_view src, std::string_view head, size_t start = 0) {
  Block b;
  const size_t at = src.find(head, start);
  if (at == std::string_view::npos)
    return b;
  const size_t open = src.find('{', at);
  const size_t end =
      open == std::string_view::npos ? open : block_end(src, open);
  if (end == std::string_view::npos)
    return b;
  b.from = open + 1;
  b.to = end;
  return b;
}

/* "key: value" on one line (Zhi's line_value). */
bool line_value(std::string_view line, std::string_view *key,
                std::string_view *value) {
  size_t i = 0;
  while (i < line.size() && (line[i] == ' ' || line[i] == '\t'))
    ++i;
  const size_t k = i;
  while (i < line.size() && is_ident(line[i]))
    ++i;
  if (i == k || (line[k] >= '0' && line[k] <= '9'))
    return false;
  *key = line.substr(k, i - k);
  while (i < line.size() && line[i] == ' ')
    ++i;
  if (i >= line.size() || line[i] != ':')
    return false;
  ++i;
  while (i < line.size() && line[i] == ' ')
    ++i;
  if (i >= line.size())
    return false;
  size_t e = i;
  if (line[i] == '\'') {
    e = line.find('\'', i + 1);
    if (e == std::string_view::npos)
      return false;
    ++e;
  } else {
    while (e < line.size() && line[e] != ',' && line[e] != ' ' && line[e] != '/')
      ++e;
  }
  *value = line.substr(i, e - i);
  return !value->empty();
}

bool is_number(std::string_view v) {
  if (v.empty())
    return false;
  size_t i = v[0] == '-' ? 1 : 0, digits = 0, dots = 0;
  for (; i < v.size(); ++i) {
    if (v[i] >= '0' && v[i] <= '9')
      ++digits;
    else if (v[i] == '.' && dots++ == 0)
      continue;
    else
      return false;
  }
  return digits > 0;
}

/* A value is data only: true/false, a number or a 'string' with no
   backslash and no quote inside (Zhi's safe_value). */
bool safe_value(std::string_view v) {
  if (v == "true" || v == "false")
    return true;
  if (v.size() >= 2 && v.front() == '\'' && v.back() == '\'')
    return v.find('\\') == std::string_view::npos &&
           v.find('\'', 1) == v.size() - 1;
  return is_number(v);
}

bool quoted(std::string_view v) {
  return v.size() >= 2 && v.front() == '\'' && v.back() == '\'';
}

/* Length of the UTF-8 sequence at s[i], 0 when it is not a valid one. */
size_t utf8_seq(std::string_view s, size_t i) {
  const unsigned char c = static_cast<unsigned char>(s[i]);
  size_t n = c < 0x80 ? 1 : (c >> 5) == 6 ? 2 : (c >> 4) == 14 ? 3 : (c >> 3) == 30 ? 4 : 0;
  if (n == 0 || i + n > s.size())
    return 0;
  for (size_t k = 1; k < n; ++k)
    if ((static_cast<unsigned char>(s[i + k]) & 0xc0) != 0x80)
      return 0;
  if (n == 2 && c < 0xc2)
    return 0; /* overlong */
  return n;
}

bool valid_utf8(std::string_view s) {
  for (size_t i = 0; i < s.size();) {
    const size_t n = utf8_seq(s, i);
    if (!n)
      return false;
    i += n;
  }
  return true;
}

bool has_control(std::string_view s) {
  for (char c : s)
    if (static_cast<unsigned char>(c) < 0x20 || c == 0x7f)
      return true;
  return false;
}

/* Shortest decimal that reads back to the same double, at most 6 decimals,
   no exponent. */
std::string format_number(double v) {
  if (!std::isfinite(v))
    v = 0;
  char text[64];
  for (int precision = 0; precision <= 6; ++precision) {
    std::snprintf(text, sizeof(text), "%.*f", precision, v);
    if (std::strtod(text, nullptr) == v || precision == 6)
      break;
  }
  std::string out = text;
  if (out.find('.') != std::string::npos) {
    while (out.back() == '0')
      out.pop_back();
    if (out.back() == '.')
      out.pop_back();
  }
  if (out == "-0")
    out = "0";
  return out;
}

bool choice_ok(const Field &field, std::string_view value) {
  std::string_view list = field.choices;
  for (;;) {
    const size_t bar = list.find('|');
    if (list.substr(0, bar) == value)
      return true;
    if (bar == std::string_view::npos)
      return false;
    list.remove_prefix(bar + 1);
  }
}

bool clean_path(std::string_view path) {
  return path.find("..") == std::string_view::npos &&
         path.find("//") == std::string_view::npos &&
         path.find("/./") == std::string_view::npos && !has_control(path);
}

enum class Check { Ok, Clamped, Bad };

/* The typed check of one plain value against its field. `*normal` is the
   value as it is stored (a number is clamped and written short). */
Check check_value(const Field &field, std::string_view raw, std::string *normal,
                  std::string_view zhi_prefix, std::string *why) {
  switch (field.type) {
  case Type::Bool:
    if (raw != "true" && raw != "false") {
      *why = "not true or false";
      return Check::Bad;
    }
    *normal = std::string(raw);
    return Check::Ok;
  case Type::Num: {
    if (!is_number(raw)) {
      *why = "not a number";
      return Check::Bad;
    }
    const double v = std::strtod(std::string(raw).c_str(), nullptr);
    const double clamped = std::clamp(v, field.min, field.max);
    *normal = format_number(clamped);
    return clamped == v ? Check::Ok : Check::Clamped;
  }
  default:
    break;
  }
  if (!quoted(raw)) {
    *why = "not a quoted text";
    return Check::Bad;
  }
  const std::string_view text = raw.substr(1, raw.size() - 2);
  *normal = std::string(raw);
  switch (field.type) {
  case Type::Color:
    if (text.empty() || ((text.size() == 7 || text.size() == 9) && text[0] == '#' &&
                         std::all_of(text.begin() + 1, text.end(), is_hex)))
      return Check::Ok;
    *why = "not a colour '#rrggbb' or '#rrggbbaa'";
    return Check::Bad;
  case Type::Choice:
    if (choice_ok(field, text))
      return Check::Ok;
    *why = "not one of its choices";
    return Check::Bad;
  case Type::Text: {
    const size_t limit = field.max > 0 ? size_t(field.max) : kDefaultTextBytes;
    if (text.size() > limit) {
      *why = "longer than " + std::to_string(limit) + " bytes";
      return Check::Bad;
    }
    if (has_control(text) || text.find("};") != std::string_view::npos) {
      *why = "control characters or '};'";
      return Check::Bad;
    }
    return Check::Ok;
  }
  case Type::File:
    /* Themes r2 (F1): only media files of the field's kind, so a theme can
       never point at config.ini, a key or another personal file */
    if (text.empty())
      return Check::Ok;
    if (ValidAssetName(text)) {
      /* an icon field may also name a system icon ('game', 'l1') */
      if (Internal::MediaExtension(field.asset, text) ||
          (field.asset == Asset::Icons && text.find('.') == std::string_view::npos))
        return Check::Ok;
      *why = "not a file of this kind (extension)";
      return Check::Bad;
    }
    if (!Internal::MediaFolder(field.asset, text).empty())
      return Check::Ok;
    /* the import only: ZhiThemes' own folder, in the /data or /user/data view */
    if (!zhi_prefix.empty() && clean_path(text) &&
        Internal::MediaExtension(field.asset, Internal::BaseName(text)) &&
        (text.starts_with(zhi_prefix) ||
         (text.starts_with("/user") && text.substr(5).starts_with(zhi_prefix))))
      return Check::Ok;
    *why = "not a file name or a file in one of this kind's media folders";
    return Check::Bad;
  default:
    *why = "unknown type";
    return Check::Bad;
  }
}

Entry *find_entry(std::vector<Entry> &values, std::string_view key) {
  for (Entry &e : values)
    if (e.key == key)
      return &e;
  return nullptr;
}

/* One quoted value for JavaScript: ASCII only, \uXXXX for everything else,
   and the characters that could end the string or a script escaped too. */
void js_string(std::string &out, std::string_view text) {
  static const char kHex[] = "0123456789abcdef";
  auto unit = [&out](unsigned v) {
    out += "\\u";
    for (int shift = 12; shift >= 0; shift -= 4)
      out += kHex[(v >> shift) & 15];
  };
  out += '\'';
  for (size_t i = 0; i < text.size();) {
    const unsigned char c = static_cast<unsigned char>(text[i]);
    const size_t n = utf8_seq(text, i);
    if (!n) {
      unit(0xfffd);
      ++i;
      continue;
    }
    if (n == 1) {
      if (c < 0x20 || c == 0x7f || c == '\'' || c == '\\' || c == '<' || c == '>' ||
          c == '"')
        unit(c);
      else
        out += char(c);
      ++i;
      continue;
    }
    unsigned cp = n == 2 ? (c & 0x1f) : n == 3 ? (c & 0x0f) : (c & 0x07);
    for (size_t k = 1; k < n; ++k)
      cp = (cp << 6) | (static_cast<unsigned char>(text[i + k]) & 0x3f);
    if (cp >= 0x10000) {
      cp -= 0x10000;
      unit(0xd800 + (cp >> 10));
      unit(0xdc00 + (cp & 0x3ff));
    } else {
      unit(cp);
    }
    i += n;
  }
  out += '\'';
}

} // namespace

namespace Internal {

bool MediaExtension(Asset kind, std::string_view name) {
  const size_t dot = name.rfind('.');
  if (dot == std::string_view::npos || dot == 0 || name.size() - dot > 5)
    return false;
  std::string ext(name.substr(dot));
  for (char &c : ext)
    if (c >= 'A' && c <= 'Z')
      c = char(c - 'A' + 'a');
  const auto any = [&ext](std::initializer_list<const char *> list) {
    for (const char *e : list)
      if (ext == e)
        return true;
    return false;
  };
  switch (kind) {
  case Asset::Wallpapers:
    return any({".mp4", ".m4v", ".png", ".jpg", ".jpeg"});
  case Asset::Icons:
    return ext == ".png";
  case Asset::Fonts:
    return any({".ttf", ".otf"});
  case Asset::Avatars:
    return any({".png", ".jpg", ".jpeg", ".gif"});
  default:
    return false;
  }
}

std::string MediaFolder(Asset kind, std::string_view value) {
  if (!value.starts_with(kAniketosPrefix) || !clean_path(value))
    return {};
  const std::string_view rest = value.substr(sizeof(kAniketosPrefix) - 1);
  const size_t slash = rest.rfind('/');
  if (slash == std::string_view::npos)
    return {};
  const std::string_view folder = rest.substr(0, slash), file = rest.substr(slash + 1);
  if (file.empty() || file[0] == '.' || !MediaExtension(kind, file))
    return {};
  /* a theme's own kind folder: themes/<name>/<kind> */
  const char *own = kind == Asset::Wallpapers ? "wallpapers"
                    : kind == Asset::Icons    ? "icons"
                    : kind == Asset::Fonts    ? "fonts"
                                              : nullptr;
  if (own && folder.starts_with("themes/")) {
    const std::string_view theme = folder.substr(7);
    const size_t cut = theme.find('/');
    if (cut != std::string_view::npos && ValidThemeName(theme.substr(0, cut)) &&
        theme.substr(cut + 1) == own)
      return std::string(folder);
    return {};
  }
  static constexpr std::string_view kWallpapers[] = {"ShellUI/videos", "ShellUI/background"};
  static constexpr std::string_view kIcons[] = {"ShellUI/particles", "ShellUI/icons",
                                                "covers/folders"};
  static constexpr std::string_view kFonts[] = {"fonts"};
  static constexpr std::string_view kAvatars[] = {"ShellUI/avatars"};
  const auto match = [folder](const auto &list) {
    for (const std::string_view f : list)
      if (folder == f)
        return true;
    return false;
  };
  const bool ok = kind == Asset::Wallpapers ? match(kWallpapers)
                  : kind == Asset::Icons    ? match(kIcons)
                  : kind == Asset::Fonts    ? match(kFonts)
                  : kind == Asset::Avatars  ? match(kAvatars)
                                            : false;
  return ok ? std::string(folder) : std::string();
}

std::string Unquote(std::string_view raw) {
  return std::string(quoted(raw) ? raw.substr(1, raw.size() - 2) : raw);
}

std::string_view BaseName(std::string_view value) {
  const size_t slash = value.rfind('/');
  return slash == std::string_view::npos ? value : value.substr(slash + 1);
}

bool ParseWith(std::string_view text, Theme *out, ParseReport *report,
               std::string *error, std::string_view zhi_prefix) {
  ParseReport local;
  ParseReport &rep = report ? *report : local;
  rep = {};
  auto fail = [error](const char *why) {
    if (error)
      *error = why;
    return false;
  };
  if (text.size() > kMaxThemeFile)
    return fail("the file is larger than 2 MiB");
  const Block theme_block = find_block(text, "var THEME");
  if (!theme_block.found())
    return fail("no THEME block: not a theme file");

  Theme theme;
  theme.name = out ? out->name : std::string();
  int unknown_kept = 0;
  const std::string_view block =
      text.substr(theme_block.from, theme_block.to - theme_block.from);
  for (size_t at = 0; at <= block.size();) {
    size_t end = block.find('\n', at);
    if (end == std::string_view::npos)
      end = block.size();
    std::string_view line = block.substr(at, end - at);
    at = end + 1;
    if (!line.empty() && line.back() == '\r') /* a file saved with CRLF */
      line.remove_suffix(1);
    std::string_view key_view, value;
    if (!line_value(line, &key_view, &value))
      continue;
    std::string key(key_view);
    if (key.compare(0, 12, "homeTrophies") == 0) /* renamed fakeTrophies* */
      key = "fakeTrophies" + key.substr(12);
    if (!safe_value(value)) {
      ++rep.unsafe;
      if (rep.notes.size() < kMaxNotes)
        rep.notes.push_back(key + ": not a plain value");
      continue;
    }
    if (quoted(value) && !valid_utf8(value))
      return fail("a quoted value is not valid UTF-8");
    if (find_entry(theme.values, key))
      continue; /* the first one wins, as in ZhiThemes */
    const Field *field = FindField(key);
    if (!field) {
      if (key.size() <= kMaxUnknownKey && unknown_kept < kMaxUnknown) {
        theme.values.push_back({key, std::string(value)});
        ++unknown_kept;
      }
      ++rep.unknown;
      continue;
    }
    std::string normal, why;
    switch (check_value(*field, value, &normal, zhi_prefix, &why)) {
    case Check::Bad:
      ++rep.unsafe;
      if (rep.notes.size() < kMaxNotes)
        rep.notes.push_back(key + ": " + why);
      continue;
    case Check::Clamped:
      ++rep.clamped;
      [[fallthrough]];
    case Check::Ok:
      theme.values.push_back({key, normal});
      ++rep.taken;
      break;
    }
  }

  const Block tokens_block = find_block(text, "var TOKENS", theme_block.to);
  if (tokens_block.found()) {
    const std::string_view tokens =
        text.substr(tokens_block.from, tokens_block.to - tokens_block.from);
    for (size_t at = 0; at <= tokens.size();) {
      size_t end = tokens.find('\n', at);
      if (end == std::string_view::npos)
        end = tokens.size();
      const std::string_view line = tokens.substr(at, end - at);
      at = end + 1;
      /* Zhi's safe_tokens: 'name': value, then nothing but an optional comment */
      const size_t i = line.find_first_not_of(" \t\r");
      if (i == std::string_view::npos || line.compare(i, 2, "/*") == 0)
        continue;
      bool ok = line[i] == '\'';
      size_t k = i + 1;
      while (ok && k < line.size() &&
             (is_alnum(line[k]) || line[k] == '.' || line[k] == '-' || line[k] == '_'))
        ++k;
      ok = ok && k > i + 1 && k < line.size() && line[k] == '\'';
      const size_t c = ok ? line.find_first_not_of(' ', k + 1) : std::string_view::npos;
      ok = ok && c != std::string_view::npos && line[c] == ':';
      const size_t v = ok ? line.find_first_not_of(' ', c + 1) : std::string_view::npos;
      size_t e = v;
      if (ok && v != std::string_view::npos) {
        if (line[v] == '\'') {
          const size_t close = line.find('\'', v + 1);
          e = close == std::string_view::npos ? close : close + 1;
        } else {
          while (e < line.size() && line[e] != ',' && line[e] != ' ' && line[e] != '\r')
            ++e;
        }
      }
      ok = ok && v != std::string_view::npos && e != std::string_view::npos &&
           safe_value(line.substr(v, e - v)) && valid_utf8(line.substr(v, e - v));
      if (ok) {
        const size_t r = line.find_first_not_of(" ,\r", e);
        const size_t close = r == std::string_view::npos ? r : line.find("*/", r);
        ok = r == std::string_view::npos ||
             (line.compare(r, 2, "/*") == 0 && close != std::string_view::npos &&
              line.find_first_not_of(" \r", close + 2) == std::string_view::npos);
      }
      if (!ok || int(theme.tokens.size()) >= kMaxTokens) {
        ++rep.bad_tokens;
        continue;
      }
      theme.tokens.push_back({std::string(line.substr(i + 1, k - i - 1)),
                              std::string(line.substr(v, e - v))});
    }
  }
  if (out)
    *out = std::move(theme);
  return true;
}

} // namespace Internal

const std::string *Theme::Raw(std::string_view key) const {
  for (const Entry &e : values)
    if (e.key == key)
      return &e.raw;
  return nullptr;
}

bool Theme::Bool(std::string_view key) const {
  const std::string *raw = Raw(key);
  if (raw)
    return *raw == "true";
  const Field *field = FindField(key);
  return field && std::strcmp(field->stock, "true") == 0;
}

double Theme::Num(std::string_view key) const {
  const std::string *raw = Raw(key);
  if (raw && is_number(*raw))
    return std::strtod(raw->c_str(), nullptr);
  const Field *field = FindField(key);
  return field ? std::strtod(field->stock, nullptr) : 0;
}

std::string Theme::Str(std::string_view key) const {
  const std::string *raw = Raw(key);
  if (raw)
    return Internal::Unquote(*raw);
  const Field *field = FindField(key);
  return field ? Internal::Unquote(field->stock) : std::string();
}

bool Theme::Set(std::string_view key, std::string_view raw, std::string *error) {
  const Field *field = FindField(key);
  if (!field) {
    if (error)
      *error = "unknown field";
    return false;
  }
  if (!safe_value(raw) || (quoted(raw) && !valid_utf8(raw))) {
    if (error)
      *error = "not a plain value (true, false, a number or 'text')";
    return false;
  }
  std::string normal, why;
  if (check_value(*field, raw, &normal, {}, &why) == Check::Bad) {
    if (error)
      *error = why;
    return false;
  }
  if (Entry *entry = find_entry(values, key))
    entry->raw = normal;
  else
    values.push_back({std::string(key), normal});
  return true;
}

void Theme::Reset(std::string_view key) {
  values.erase(std::remove_if(values.begin(), values.end(),
                              [key](const Entry &e) { return e.key == key; }),
               values.end());
}

bool Parse(std::string_view text, Theme *out, ParseReport *report,
           std::string *error) {
  return Internal::ParseWith(text, out, report, error, {});
}

std::string Serialize(const Theme &theme, bool pack) {
  std::string out;
  out.reserve(32768);
  out += "/* ZhiThemes theme (format: https://github.com/itsRealZhi/ZhiThemes).\n"
         "   Written by AniketosHEN. ";
  out += kCredit;
  out += ". */\nvar THEME = {\n";
  const char *group = nullptr;
  for (const Field &field : Fields()) {
    if (group && std::strcmp(group, field.group) != 0) {
      out += "  /* --- ";
      out += field.group;
      out += " --- */\n";
    }
    group = field.group;
    std::string value;
    if (std::strcmp(field.key, "themeName") == 0 && !theme.name.empty()) {
      value = Quote(theme.name);
    } else if (pack && (field.flags & kPersonal)) {
      value = field.stock;
    } else {
      const std::string *raw = theme.Raw(field.key);
      value = raw ? *raw : field.stock;
      if (pack && field.type == Type::File && value.find('/') != std::string::npos)
        value = "'" + std::string(Internal::BaseName(Internal::Unquote(value))) + "'";
    }
    out += "  ";
    out += field.key;
    out += ": ";
    out += value;
    out += ",\n";
  }
  bool kept = false;
  for (const Entry &entry : theme.values) {
    if (FindField(entry.key))
      continue;
    if (!kept)
      out += "  /* --- kept --- */\n";
    kept = true;
    out += "  " + entry.key + ": " + entry.raw + ",\n";
  }
  out += "};\nvar TOKENS = {\n";
  for (const Entry &token : theme.tokens)
    out += "  '" + token.key + "': " + token.raw + ",\n";
  out += "};\n";
  return out;
}

std::string JsValues(const Theme &theme) {
  std::string out = "{";
  bool first = true;
  for (const Field &field : Fields()) {
    if ((field.flags & (kSupported | kJs)) != (kSupported | kJs) ||
        (field.flags & kPersonal))
      continue;
    if (!first)
      out += ',';
    first = false;
    out += field.key;
    out += ':';
    switch (field.type) {
    case Type::Bool:
      out += theme.Bool(field.key) ? "true" : "false";
      break;
    case Type::Num:
      out += format_number(theme.Num(field.key));
      break;
    default:
      js_string(out, theme.Str(field.key));
      break;
    }
  }
  out += '}';
  return out;
}

std::string Quote(std::string_view text) {
  std::string out = "'";
  for (size_t i = 0; i < text.size();) {
    const size_t n = utf8_seq(text, i);
    if (!n) {
      ++i; /* not UTF-8: dropped */
      continue;
    }
    const char c = text[i];
    const bool drop = n == 1 && (c == '\'' || c == '\\' ||
                                 static_cast<unsigned char>(c) < 0x20 || c == 0x7f ||
                                 (c == ';' && out.back() == '}'));
    if (!drop) {
      if (out.size() - 1 + n > kMaxQuoted)
        break;
      out.append(text.substr(i, n));
    }
    i += n;
  }
  return out + "'";
}

bool ValidThemeName(std::string_view name) {
  if (name.empty() || name.size() > 40)
    return false;
  if (!(is_alnum(name[0]) || name[0] == '_'))
    return false;
  return std::all_of(name.begin(), name.end(), [](char c) {
    return is_alnum(c) || c == '.' || c == '_' || c == '-';
  });
}

bool ReservedThemeName(std::string_view name) {
  static constexpr std::string_view kTaken[] = {
      "fields", "log",    "favourites", "enabled", "import",  "import-zhithemes",
      "rebuild-aniketos", "web", "fetch", "layout",  "covers", "games",
      "preview", "avatars"};
  for (const std::string_view taken : kTaken)
    if (name == taken)
      return true;
  return false;
}

bool ValidAssetName(std::string_view name) {
  if (name.empty() || name.size() > 80)
    return false;
  if (!(is_alnum(name[0]) || name[0] == '_' || name[0] == '-'))
    return false;
  return std::all_of(name.begin(), name.end(), [](char c) {
    return is_alnum(c) || c == '.' || c == '_' || c == '-';
  });
}

bool ValidTitleId(std::string_view id) {
  if (id.size() != 9)
    return false;
  for (size_t i = 0; i < 9; ++i)
    if (i < 4 ? !(id[i] >= 'A' && id[i] <= 'Z') : !(id[i] >= '0' && id[i] <= '9'))
      return false;
  return true;
}

} // namespace AkThemes
