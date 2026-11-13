#pragma once

/* Remote control API, the console's own icons (/api/v1/system/font and
 * /api/v1/system/icons/{name}): the pure parts, host-tested in
 * util/tests/test_remote_sysicons.cpp. Only the fixed, read-only system files
 * below are ever opened; a name from the web is a key in their own tables of
 * names, never a path. */

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace remote_sysicons {

/* The icon font libScePsm loads for the system text (clock, battery, PS
   logos...: private-use characters). */
constexpr const char *kFontPath = "/system_ex/common_ex/font2/PS4Icon.ttf";
/* PUI resource files (RCOF) holding the system's pictures, searched in this
   order: the PUI icon set (iconid_* and emoji_* on 11.40), then the React
   Native shell's set (iconid_* on older firmwares, system_assets_* later). */
constexpr const char *kIconSets[] = {
    "/system_ex/vsh_asset/Sce.PlayStation.PUI_UI3.rco",
    "/system_ex/vsh_asset/ReactNative.Components.CommonAssets.rco",
};
constexpr size_t kIconSetCount = sizeof(kIconSets) / sizeof(kIconSets[0]);

constexpr size_t kMaxFont = 4u << 20;
constexpr size_t kMaxTables = 4u << 20; /* everything in front of the data */
constexpr size_t kMaxIcon = 1u << 20;
constexpr size_t kHeaderSize = 0x50;
constexpr size_t kMaxName = 96;

/* Where one picture lies: which of kIconSets, and where in that file. */
struct Span {
  uint32_t file = 0;
  uint64_t offset = 0;
  uint32_t size = 0;
};
using Index = std::map<std::string, Span, std::less<>>;

inline uint32_t u32(const unsigned char *p) {
  return p[0] | p[1] << 8 | p[2] << 16 | static_cast<uint32_t>(p[3]) << 24;
}

/* An icon name from the web: [A-Za-z0-9_@-] only. */
inline bool valid_name(std::string_view name) {
  if (name.empty() || name.size() > kMaxName)
    return false;
  for (const char c : name)
    if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
          c == '_' || c == '@' || c == '-'))
      return false;
  return true;
}

/* How many bytes from the file's start add_icons needs: every table lies in
   front of the data table (header 0x48). 0 when @head (at least kHeaderSize
   bytes) is no RCOF header or the tables are out of range. */
inline size_t tables_end(const unsigned char *head, size_t size) {
  if (size < kHeaderSize || std::memcmp(head, "RCOF", 4) != 0)
    return 0;
  const uint32_t data = u32(head + 0x48);
  if (data < kHeaderSize || data > kMaxTables)
    return 0;
  for (size_t t = 0; t < 4; ++t) /* node tree, names, ?, attribute names */
    if (uint64_t(u32(head + 0x08 + 8 * t)) + u32(head + 0x0C + 8 * t) > data)
      return 0;
  return data;
}

/* Adds the named pictures of one RCOF file (number @file of kIconSets) to
   *@out; names already there stay (an earlier file wins). @rco is the file
   from its start up to tables_end(), @file_size the whole file's.
   Layout: header tables (offset, size) at 0x08 node tree, 0x10 names (4-byte
   node offset + NUL-ended name, 4-aligned), 0x20 attribute/element names,
   0x48 data. A node is 7 words (its element name, attribute count, parent,
   siblings, children), then 4 words per attribute (name, type, two values);
   type 8 is a file: offset and size in the data table. Only "texture" nodes
   count; their "src" file, else their first. */
inline void add_icons(const unsigned char *rco, size_t size, uint64_t file_size,
                      uint32_t file, Index *out) {
  const size_t end = tables_end(rco, size);
  if (!end || end > size)
    return;
  const uint32_t tree = u32(rco + 0x08), tree_size = u32(rco + 0x0C);
  const uint32_t names = u32(rco + 0x10), names_size = u32(rco + 0x14);
  const uint32_t words = u32(rco + 0x20), words_size = u32(rco + 0x24);
  const uint64_t data = u32(rco + 0x48);
  const uint64_t data_size = file_size > data ? file_size - data : 0;
  /* the attribute/element name at @at, or "" */
  const auto word = [&](uint32_t at) -> std::string_view {
    if (at >= words_size)
      return {};
    const auto *p = reinterpret_cast<const char *>(rco + words + at);
    const void *nul = std::memchr(p, 0, words_size - at);
    return nul ? std::string_view(p, size_t(static_cast<const char *>(nul) - p))
               : std::string_view();
  };
  size_t pos = names;
  while (pos + 5 <= size_t(names) + names_size) {
    const uint32_t node = u32(rco + pos);
    const unsigned char *text = rco + pos + 4;
    const auto *nul = static_cast<const unsigned char *>(
        std::memchr(text, 0, size_t(names) + names_size - (pos + 4)));
    if (!nul)
      break;
    const std::string_view name(reinterpret_cast<const char *>(text), size_t(nul - text));
    pos = (size_t(nul - rco) + 4) & ~size_t(3);
    if (name.empty() || out->count(name) || uint64_t(node) + 28 > tree_size)
      continue;
    const unsigned char *w = rco + tree + node;
    const uint32_t attrs = u32(w + 4);
    if (word(u32(w)) != "texture" || attrs > 64 ||
        uint64_t(node) + 28 + 16ull * attrs > tree_size)
      continue;
    const unsigned char *pick = nullptr;
    for (uint32_t k = 0; k < attrs; ++k) {
      const unsigned char *a = w + 28 + 16 * k;
      if (u32(a + 4) == 8 && (!pick || word(u32(a)) == "src")) {
        pick = a;
        if (word(u32(a)) == "src")
          break;
      }
    }
    if (!pick)
      continue;
    const uint32_t offset = u32(pick + 8), length = u32(pick + 12);
    if (length && length <= kMaxIcon && uint64_t(offset) + length <= data_size)
      out->emplace(std::string(name), Span{file, data + offset, length});
  }
}

/* The site's names for pictures whose resource name differs. */
struct Alias {
  const char *name, *resource;
};
constexpr Alias kAliases[] = {
    {"trophy_platinum", "trophy_grade1_platinum"}, {"trophy_gold", "trophy_grade2_gold"},
    {"trophy_silver", "trophy_grade3_silver"},     {"trophy_bronze", "trophy_grade4_bronze"},
    {"trophy_hidden", "trophy_grade_hidden"},
};
/* Resource name prefixes tried in order for a name; "" = the name as is. */
constexpr const char *kPrefixes[] = {"iconid_", "emoji_", "system_assets_", ""};

/* The picture a web name stands for on this firmware, or null: its alias
   first, then each prefix in kPrefixes. */
inline const Span *resolve(const Index &index, std::string_view name) {
  for (const Alias &alias : kAliases)
    if (name == alias.name) {
      name = alias.resource;
      break;
    }
  for (const char *prefix : kPrefixes) {
    const auto it = index.find(std::string(prefix) + std::string(name));
    if (it != index.end())
      return &it->second;
  }
  return nullptr;
}

/* The web type of a picture from its first bytes: PNG or SVG, else null
   (DDS/GNF textures, sounds and anything else are not served). */
inline const char *image_type(const unsigned char *p, size_t n) {
  if (n >= 8 && std::memcmp(p, "\x89PNG\r\n\x1a\n", 8) == 0)
    return "image/png";
  if ((n >= 5 && std::memcmp(p, "<?xml", 5) == 0) ||
      (n >= 4 && std::memcmp(p, "<svg", 4) == 0))
    return "image/svg+xml";
  return nullptr;
}

/* A TrueType/OpenType font's first bytes. */
inline bool is_font(const unsigned char *p, size_t n) {
  return n >= 12 && (std::memcmp(p, "\0\1\0\0", 4) == 0 || std::memcmp(p, "OTTO", 4) == 0 ||
                     std::memcmp(p, "true", 4) == 0);
}

/* ---- round 5: the system fonts (/api/v1/system/fonts) ---- */

/* The folders the system's text fonts are in (SST family, script fonts, the
   glyph fonts), listed at run time; a name is looked for in them in order. */
constexpr const char *kFontFolders[] = {"/preinst/common/font", "/system_ex/common_ex/font2"};
constexpr size_t kFontFolderCount = sizeof(kFontFolders) / sizeof(kFontFolders[0]);
constexpr size_t kMaxSystemFont = 32u << 20;
constexpr size_t kMaxCmap = 1u << 20;
constexpr size_t kMaxHas = 16;

/* A plain font file name: letters, digits, '.', '_', '-', ending in .otf or
   .ttf, at most 96 bytes, not starting with '.'. */
inline bool valid_font_name(std::string_view name) {
  if (name.size() < 5 || name.size() > kMaxName || name[0] == '.')
    return false;
  for (const char c : name)
    if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
          c == '.' || c == '_' || c == '-'))
      return false;
  std::string ext(name.substr(name.size() - 4));
  for (char &c : ext)
    c = static_cast<char>(c >= 'A' && c <= 'Z' ? c + 32 : c);
  return ext == ".otf" || ext == ".ttf";
}

inline const char *font_type(const unsigned char *p, size_t n) {
  return !is_font(p, n) ? nullptr : std::memcmp(p, "OTTO", 4) == 0 ? "font/otf" : "font/ttf";
}

inline uint32_t be16(const unsigned char *p) { return uint32_t(p[0]) << 8 | p[1]; }
inline uint32_t be32(const unsigned char *p) {
  return uint32_t(p[0]) << 24 | uint32_t(p[1]) << 16 | uint32_t(p[2]) << 8 | p[3];
}

/* The bytes of the table directory (12 + 16 per table) a font starts with. */
inline size_t table_dir_size(const unsigned char *head, size_t n) {
  return n >= 12 ? 12 + 16 * be16(head + 4) : 0;
}

/* Where table @tag is (offset, length) from the font's table directory
   @dir of @n bytes; false when it is not there. */
inline bool find_table(const unsigned char *dir, size_t n, const char *tag, uint32_t *offset,
                       uint32_t *length) {
  if (n < 12)
    return false;
  const size_t tables = be16(dir + 4);
  for (size_t i = 0; i < tables && 12 + 16 * (i + 1) <= n; ++i) {
    const unsigned char *e = dir + 12 + 16 * i;
    if (std::memcmp(e, tag, 4) == 0) {
      *offset = be32(e + 8);
      *length = be32(e + 12);
      return true;
    }
  }
  return false;
}

/* Does the cmap table @cmap (@n bytes) map @code to a glyph? Unicode
   subtables of format 4 and 12; every offset is checked against @n. */
inline bool cmap_has(const unsigned char *cmap, size_t n, uint32_t code) {
  if (n < 4)
    return false;
  const size_t count = be16(cmap + 2);
  for (size_t i = 0; i < count && 4 + 8 * (i + 1) <= n; ++i) {
    const unsigned char *rec = cmap + 4 + 8 * i;
    const uint32_t platform = be16(rec), encoding = be16(rec + 2), at = be32(rec + 4);
    const bool unicode = platform == 0 || (platform == 3 && (encoding == 1 || encoding == 10));
    if (!unicode || at > n || n - at < 4)
      continue;
    const unsigned char *t = cmap + at;
    const size_t room = n - at;
    const uint32_t format = be16(t);
    if (format == 12 && room >= 16) {
      const uint64_t groups = be32(t + 12);
      if (groups > (room - 16) / 12)
        continue;
      for (uint64_t g = 0; g < groups; ++g) {
        const unsigned char *gr = t + 16 + 12 * g;
        if (be32(gr) <= code && code <= be32(gr + 4))
          return be32(gr + 8) + (code - be32(gr)) != 0;
      }
    } else if (format == 4 && code <= 0xffff && room >= 14) {
      const size_t segs = be16(t + 6) / 2;
      if (16 + 8 * segs > room)
        continue;
      const unsigned char *ends = t + 14, *starts = ends + 2 * segs + 2;
      const unsigned char *deltas = starts + 2 * segs, *ranges = deltas + 2 * segs;
      for (size_t s = 0; s < segs; ++s) {
        if (be16(ends + 2 * s) < code)
          continue;
        if (be16(starts + 2 * s) > code)
          break;
        const uint32_t range = be16(ranges + 2 * s);
        if (range == 0)
          return ((code + be16(deltas + 2 * s)) & 0xffff) != 0;
        const size_t gi = static_cast<size_t>(ranges + 2 * s - t) + range +
                          2 * (code - be16(starts + 2 * s));
        if (gi + 2 > room)
          return false;
        const uint32_t glyph = be16(t + gi);
        return glyph != 0 && ((glyph + be16(deltas + 2 * s)) & 0xffff) != 0;
      }
    }
  }
  return false;
}

/* "efce,efaa": up to kMaxHas code points in hex (1-6 digits each, at most
   0x10ffff); false for anything else. */
inline bool parse_has(std::string_view text, std::vector<uint32_t> *out) {
  out->clear();
  if (!text.empty() && text.back() == ',')
    return false;
  while (!text.empty()) {
    const size_t comma = text.find(',');
    const std::string_view part = text.substr(0, comma);
    text.remove_prefix(comma == std::string_view::npos ? text.size() : comma + 1);
    if (part.empty() || part.size() > 6 || out->size() >= kMaxHas)
      return false;
    uint32_t v = 0;
    for (const char c : part) {
      const int d = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10
                    : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
      if (d < 0)
        return false;
      v = v * 16 + static_cast<uint32_t>(d);
    }
    if (v > 0x10ffff)
      return false;
    out->push_back(v);
  }
  return !out->empty();
}

} // namespace remote_sysicons
