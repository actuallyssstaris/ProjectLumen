/* Contains code ported from ZhiThemes (https://github.com/itsRealZhi/ZhiThemes),
   Copyright (C) 2026 Zhi (ZhiThemes author), GNU GPL v3 or later, with the
   GPL 7(b) attribution term in docs/licenses/ZhiThemes-NOTICE.txt.
   ZhiThemes by Zhi - modified for AniketosHEN. */

/* Themes: the theme's native fields onto our settings and back (pure; see
   look_map.hpp). Ported from ZhiThemes: the avatarCrop rule
   (zt_native_theme.cpp) and the font style siblings (homeui_js_inject.cpp
   style_sibling). Modified for AniketosHEN: our settings are the target. */

#include "aniketos_theme/themes/look_map.hpp"

#include "aniketos_shell/home/particle_sim.hpp"
#include "aniketos_theme/theme_config.hpp"
#include "aniketos_themes/theme_store.hpp"
#include "cJSON.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <iterator>
#include <sys/stat.h>
#include <unistd.h>

namespace ThemeLook::Map {

/* Every setting ThemeLook writes. A wrong name does not compile. */
#define THEME_LOOK_OWNED(X)                                                    \
  X(home_video_enabled) X(home_video_path) X(home_video_sound)                 \
  X(home_video_volume) X(home_image_enabled) X(home_image_path)                \
  X(home_background_global) X(home_bg_dim) X(home_bg_haze)                     \
  X(home_bg_vignette) X(home_bg_edges) X(home_particles_enabled)               \
  X(home_particles_count) X(home_particles_style) X(home_particles_hue)        \
  X(home_particles_speed) X(account_avatar_enabled) X(account_avatar_path)     \
  X(custom_font_enabled) X(custom_font_path)                                   \
  X(shell_background_animation) X(shell_background_animation_speed)            \
  X(shell_background_base_r) X(shell_background_base_g)                        \
  X(shell_background_base_b) X(shell_background_enabled)                       \
  X(shell_background_force_home) X(shell_background_glow_r)                    \
  X(shell_background_glow_g) X(shell_background_glow_b)                        \
  X(shell_background_glow_intensity) X(shell_background_image_enabled)         \
  X(shell_background_image_path) X(shell_background_image_transition)          \
  X(shell_background_particles) X(shell_background_preset)                     \
  X(shell_background_wave_enabled) X(shell_background_ps3_waves)               \
  X(shell_clock_date_r) X(shell_clock_date_g) X(shell_clock_date_b)            \
  X(shell_clock_date_font_size) X(shell_clock_date_order)                      \
  X(shell_clock_date_separator) X(shell_clock_date_spacing)                    \
  X(shell_clock_enabled) X(shell_clock_hour_format) X(shell_clock_month_style) \
  X(shell_clock_show_date) X(shell_clock_show_seconds)                         \
  X(shell_clock_show_year) X(shell_clock_time_r) X(shell_clock_time_g)         \
  X(shell_clock_time_b) X(shell_clock_time_font_size)                          \
  X(shell_clock_weekday_style) X(shell_tiles_outline_animation)                \
  X(shell_tiles_outline_animation_speed) X(shell_tiles_outline_r)              \
  X(shell_tiles_outline_g) X(shell_tiles_outline_b)                            \
  X(shell_tiles_outline_enabled) X(shell_tiles_outline_preset)                 \
  X(shell_tiles_outline_sync_background) X(shell_ui_panels_animation)          \
  X(shell_ui_panels_animation_speed) X(shell_ui_panels_r)                      \
  X(shell_ui_panels_g) X(shell_ui_panels_b) X(shell_ui_panels_enabled)         \
  X(shell_ui_panels_opacity) X(shell_ui_panels_strength)                       \
  X(system_icon_color_enabled) X(system_icon_color_r) X(system_icon_color_g)   \
  X(system_icon_color_b) X(system_icon_color_animation)                        \
  X(system_icon_color_animation_speed)

void CopyOwned(const onion::Settings &from, onion::Settings *to) {
#define THEME_LOOK_COPY(f) to->f = from.f;
  THEME_LOOK_OWNED(THEME_LOOK_COPY)
#undef THEME_LOOK_COPY
}

void MergeUserChanges(const onion::Settings &current,
                      const onion::Settings &applied, onion::Settings *user) {
#define THEME_LOOK_MERGE(f)                                                    \
  if (!(current.f == applied.f))                                               \
    user->f = current.f;
  THEME_LOOK_OWNED(THEME_LOOK_MERGE)
#undef THEME_LOOK_MERGE
}

bool OwnedEqual(const onion::Settings &a, const onion::Settings &b) {
  bool same = true;
#define THEME_LOOK_EQUAL(f) same = same && a.f == b.f;
  THEME_LOOK_OWNED(THEME_LOOK_EQUAL)
#undef THEME_LOOK_EQUAL
  return same;
}

namespace {

int hex_digit(char c) {
  if (c >= '0' && c <= '9')
    return c - '0';
  c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
}

int pct(double value, int low, int high) {
  return std::clamp(static_cast<int>(std::lround(value * 100.0)), low, high);
}

int channel(double value) {
  return std::clamp(static_cast<int>(std::lround(value)), 0, 255);
}

bool ends_with(const std::string &text, const char *suffix) {
  const size_t length = std::strlen(suffix);
  if (text.size() < length)
    return false;
  for (size_t i = 0; i < length; ++i)
    if (std::tolower(static_cast<unsigned char>(
            text[text.size() - length + i])) != suffix[i])
      return false;
  return true;
}

bool is_video(const std::string &path) {
  return ends_with(path, ".mp4") || ends_with(path, ".m4v");
}

bool exists(const std::string &path) {
  struct stat info {};
  return !path.empty() && stat(path.c_str(), &info) == 0 && info.st_size > 0;
}

/* Our transition names, in NativeShellBackground::ImageTransition order. */
constexpr const char *kTransitions[] = {"ripple", "slideLeft", "slideRight",
                                        "fade", "rippleBack"};

} // namespace

bool IsFontFile(const std::string &path) {
  if (!ends_with(path, ".ttf") && !ends_with(path, ".otf"))
    return false;
  const int fd = open(path.c_str(), O_RDONLY);
  if (fd < 0)
    return false;
  struct stat info {};
  unsigned char head[4] = {};
  const bool read_ok = fstat(fd, &info) == 0 && S_ISREG(info.st_mode) &&
                       read(fd, head, sizeof(head)) == ssize_t(sizeof(head));
  close(fd);
  return read_ok && (std::memcmp(head, "\x00\x01\x00\x00", 4) == 0 ||
                     std::memcmp(head, "OTTO", 4) == 0 ||
                     std::memcmp(head, "true", 4) == 0);
}

void ParseBoxes(std::string_view detail, std::map<std::string, Box> *boxes) {
  static constexpr std::string_view kIds[] = {
      "tabs",     "tiles",       "tileName",    "clock",    "ownClock",
      "search",   "settings",    "profile",     "powerBtn", "trophyBtn",
      "padInfo",  "folderStrip", "folderTitle", "hubTitle", "hubButtons",
      "bar",      "system",      "henIcon", /* round 4 */
      "tileFocus", "tilePrev",   "tileNext",    "tileNext2", "focusFrame", "groupL1",
      "groupR1"}; /* round 5 */
  while (!detail.empty()) {
    const size_t space = detail.find(' ');
    const std::string token(detail.substr(0, space));
    detail.remove_prefix(space == std::string_view::npos ? detail.size() : space + 1);
    const size_t eq = token.find('=');
    if (eq == std::string::npos ||
        std::find(std::begin(kIds), std::end(kIds), token.substr(0, eq)) == std::end(kIds))
      continue;
    Box box{};
    const char *p = token.c_str() + eq + 1;
    bool good = true;
    for (int i = 0; i < 4 && good; ++i) {
      char *next = nullptr;
      box[i] = std::strtod(p, &next);
      good = next != p && std::isfinite(box[i]) && std::fabs(box[i]) <= 100000 &&
             (i == 3 ? *next == '\0' : *next == ',');
      p = next + (i < 3 ? 1 : 0);
    }
    if (good)
      (*boxes)[token.substr(0, eq)] = box;
  }
}

namespace {

/* printable ASCII of 1..max bytes (ids, kinds, space names) */
bool plain_text(const char *s, size_t max) {
  const size_t n = s ? std::strlen(s) : 0;
  if (!n || n > max)
    return false;
  for (size_t i = 0; i < n; ++i)
    if (s[i] < 0x21 || s[i] > 0x7e)
      return false;
  return true;
}

std::string json_text(const cJSON *o, const char *key, size_t max) {
  const cJSON *v = cJSON_GetObjectItemCaseSensitive(o, key);
  if (!cJSON_IsString(v) || std::strlen(v->valuestring) > max)
    return {};
  std::string out = v->valuestring;
  for (const char c : out)
    if (static_cast<unsigned char>(c) < 0x20)
      return {};
  return out;
}

/* an absolute console path without "..", else "" */
std::string json_path(const cJSON *o, const char *key) {
  const std::string p = json_text(o, key, 240);
  return p.size() > 1 && p[0] == '/' && p.find("/../") == std::string::npos &&
                 p.compare(p.size() > 3 ? p.size() - 3 : 0, 3, "/..") != 0
             ? p
             : std::string();
}

/* a number in [lo, hi], else `fallback` */
double json_num(const cJSON *o, const char *key, double lo, double hi, double fallback) {
  const cJSON *v = cJSON_GetObjectItemCaseSensitive(o, key);
  return cJSON_IsNumber(v) && std::isfinite(v->valuedouble) && v->valuedouble >= lo &&
                 v->valuedouble <= hi
             ? v->valuedouble
             : fallback;
}

/* round 5: the |home line's editor fields, each checked, as a JSON object */
std::string home_extra(const cJSON *o) {
  cJSON *x = cJSON_CreateObject();
  if (!x)
    return {};
  const std::string theme = json_text(o, "theme", 64);
  cJSON_AddStringToObject(x, "theme", plain_text(theme.c_str(), 64) ? theme.c_str() : "");
  cJSON_AddBoolToObject(x, "themed", cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(o, "themed")));
  cJSON_AddNumberToObject(x, "tab_font_stock", json_num(o, "font_stock", 8, 128, 0));
  cJSON *sizes = cJSON_AddArrayToObject(x, "font_sizes");
  const cJSON *v = nullptr;
  int n = 0;
  cJSON_ArrayForEach(v, cJSON_GetObjectItemCaseSensitive(o, "font_sizes")) {
    if (cJSON_IsNumber(v) && v->valuedouble >= 1 && v->valuedouble <= 300 && n++ < 32)
      cJSON_AddItemToArray(sizes, cJSON_CreateNumber(v->valuedouble));
  }
  cJSON_AddNumberToObject(x, "time_font", json_num(o, "time_font", 0, 300, 0));
  cJSON_AddNumberToObject(x, "date_font", json_num(o, "date_font", 0, 300, 0));
  /* glyphs: space id -> hex of one private-use code point */
  cJSON *glyphs = cJSON_AddObjectToObject(x, "glyphs");
  n = 0;
  cJSON_ArrayForEach(v, cJSON_GetObjectItemCaseSensitive(o, "glyphs")) {
    char *end = nullptr;
    const unsigned long code =
        cJSON_IsString(v) && std::strlen(v->valuestring) == 4 ? std::strtoul(v->valuestring, &end, 16) : 0;
    if (code >= 0xe000 && code <= 0xf8ff && end && *end == '\0' && v->string &&
        plain_text(v->string, 64) && n++ < 16)
      cJSON_AddStringToObject(glyphs, v->string, v->valuestring);
  }
  const cJSON *pad = cJSON_GetObjectItemCaseSensitive(o, "pad");
  if (cJSON_IsObject(pad)) {
    cJSON *p = cJSON_AddObjectToObject(x, "pad");
    const double pct = json_num(pad, "pct", 0, 100, -1);
    if (pct >= 0)
      cJSON_AddNumberToObject(p, "pct", pct);
    else
      cJSON_AddNullToObject(p, "pct");
    cJSON_AddBoolToObject(p, "charging", cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(pad, "charging")));
  } else {
    cJSON_AddNullToObject(x, "pad");
  }
  static constexpr const char *kRowKeys[] = {
      "tileSize", "focusSize", "rowTileGap", "rowGapAfter", "rowGapBefore", "focusX",
      "focusY",   "rowX",      "rowOffsetY", "rowMaxGames", "stock_tile",   "stock_focus"};
  const cJSON *row = cJSON_GetObjectItemCaseSensitive(o, "row");
  cJSON *values = cJSON_AddObjectToObject(x, "row_values");
  for (const char *key : kRowKeys)
    if (cJSON_IsNumber(cJSON_GetObjectItemCaseSensitive(row, key)))
      cJSON_AddNumberToObject(values, key, json_num(row, key, -100000, 100000, 0));
  char *text = cJSON_PrintUnformatted(x);
  std::string out = text ? text : "";
  cJSON_free(text);
  cJSON_Delete(x);
  return out;
}

} // namespace

bool NoteRowEvent(std::string_view event, std::string_view detail, long long now,
                  HomeRow *row) {
  constexpr size_t kMaxDetail = 4096, kMaxTiles = 64, kMaxSpaces = 8;
  if (detail.size() > kMaxDetail || !row)
    return false;
  cJSON *o = cJSON_ParseWithLength(detail.data(), detail.size());
  bool ok = false;
  if (cJSON_IsObject(o)) {
    const std::string space = json_text(o, "s", 64);
    const bool space_ok = plain_text(space.c_str(), 64) &&
                          (row->spaces.count(space) || row->spaces.size() < kMaxSpaces);
    if (event == "tile" && space_ok) {
      const cJSON *i = cJSON_GetObjectItemCaseSensitive(o, "i");
      const cJSON *n = cJSON_GetObjectItemCaseSensitive(o, "n");
      const cJSON *t = cJSON_GetObjectItemCaseSensitive(o, "t");
      RowTile tile;
      tile.id = json_text(t, "id", 40);
      tile.name = json_text(t, "name", 320);
      tile.kind = json_text(t, "kind", 8);
      tile.icon = json_path(t, "icon");
      tile.bg = json_path(t, "bg");
      static constexpr std::string_view kKinds[] = {"store", "system", "game",
                                                    "app",   "folder", "web"};
      const bool kind_ok =
          std::find(std::begin(kKinds), std::end(kKinds), tile.kind) != std::end(kKinds);
      if (cJSON_IsNumber(i) && cJSON_IsNumber(n) && n->valuedouble >= 1 &&
          n->valuedouble <= kMaxTiles && i->valuedouble >= 0 &&
          i->valuedouble < n->valuedouble && i->valuedouble == int(i->valuedouble) &&
          plain_text(tile.id.c_str(), 40) && kind_ok) {
        RowSpace &list = row->spaces[space];
        const size_t at = size_t(i->valuedouble);
        if (at == 0 || list.items.size() != size_t(n->valuedouble))
          list.items.assign(size_t(n->valuedouble), RowTile{});
        list.items[at] = std::move(tile);
        list.at = now;
        ok = true;
      }
    } else if (event == "focus" && space_ok) {
      RowSpace &list = row->spaces[space];
      list.focus = json_text(o, "focus", 40);
      list.open = json_text(o, "open", 40);
      if (!plain_text(list.focus.c_str(), 40))
        list.focus.clear();
      if (!plain_text(list.open.c_str(), 40))
        list.open.clear();
      row->space = space;
      if (cJSON_GetObjectItemCaseSensitive(o, "stock"))
        row->stock_bg = json_path(o, "stock");
      ok = true;
    } else if (event == "home") {
      row->home_known = true;
      row->home_script = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(o, "script"));
      const cJSON *font = cJSON_GetObjectItemCaseSensitive(o, "font");
      row->tab_font = cJSON_IsNumber(font) && font->valuedouble >= 8 && font->valuedouble <= 128
                          ? static_cast<int>(font->valuedouble)
                          : 0;
      row->home_tabs.clear();
      const cJSON *tab = nullptr;
      cJSON_ArrayForEach(tab, cJSON_GetObjectItemCaseSensitive(o, "tabs")) {
        if (cJSON_IsString(tab) && plain_text(tab->valuestring, 64) && row->home_tabs.size() < 16)
          row->home_tabs.push_back(tab->valuestring);
      }
      row->home_extra = home_extra(o);
      ok = true;
    }
  }
  cJSON_Delete(o);
  return ok;
}

void ParseRow(std::string_view detail, std::vector<std::string> *game,
              std::vector<std::string> *media) {
  constexpr size_t kMaxItems = 512, kMaxItem = 64;
  while (!detail.empty()) {
    const size_t semi = detail.find(';');
    const std::string_view part = detail.substr(0, semi);
    detail.remove_prefix(semi == std::string_view::npos ? detail.size() : semi + 1);
    const size_t eq = part.find('=');
    if (eq == std::string_view::npos)
      continue;
    std::vector<std::string> *list = part.substr(0, eq) == "game"    ? game
                                     : part.substr(0, eq) == "media" ? media
                                                                     : nullptr;
    if (!list)
      continue;
    list->clear();
    std::string_view items = part.substr(eq + 1);
    while (!items.empty() && list->size() < kMaxItems) {
      const size_t comma = items.find(',');
      const std::string_view item = items.substr(0, comma);
      items.remove_prefix(comma == std::string_view::npos ? items.size() : comma + 1);
      bool printable = !item.empty() && item.size() <= kMaxItem;
      for (const char c : item)
        printable = printable && c >= 0x20 && c <= 0x7e;
      if (printable)
        list->emplace_back(item);
    }
  }
}

bool ParseColor(std::string_view text, Rgb *out) {
  if (text.size() >= 2 && text.front() == '\'' && text.back() == '\'')
    text = text.substr(1, text.size() - 2);
  if ((text.size() != 7 && text.size() != 9) || text[0] != '#')
    return false;
  int bytes[4] = {0, 0, 0, 255};
  for (size_t i = 0; i < (text.size() - 1) / 2; ++i) {
    const int high = hex_digit(text[1 + i * 2]);
    const int low = hex_digit(text[2 + i * 2]);
    if (high < 0 || low < 0)
      return false;
    bytes[i] = high * 16 + low;
  }
  if (out)
    *out = {bytes[0], bytes[1], bytes[2], bytes[3] / 255.0};
  return true;
}

std::string HexColor(int r, int g, int b) {
  char text[8];
  std::snprintf(text, sizeof(text), "#%02x%02x%02x", std::clamp(r, 0, 255),
                std::clamp(g, 0, 255), std::clamp(b, 0, 255));
  return text;
}

int ParticleSetting(std::string_view name) {
  if (name.empty())
    return 0;
  for (int index = 0; index < ParticleSim::PresetCount(); ++index)
    if (name == ParticleSim::PresetAt(index).key)
      return index + 1;
  return -1;
}

std::string ParticleName(int setting) {
  if (setting <= 0 || setting > ParticleSim::PresetCount())
    return {};
  return ParticleSim::PresetAt(setting - 1).key;
}

ClockDate ParseDatePattern(std::string_view pattern) {
  ClockDate date;
  date.weekday_style = 0;
  date.year = false;
  int day_at = -1, month_at = -1, year_at = -1, parts = 0;
  bool separator_set = false;
  std::string literal; /* text since the last date part */
  for (size_t i = 0; i < pattern.size();) {
    const char c = pattern[i];
    size_t run = 1;
    while (i + run < pattern.size() && pattern[i + run] == c)
      ++run;
    const bool token = c == 'd' || c == 'M' || c == 'y';
    if (!token) {
      literal += c;
      ++i;
      continue;
    }
    const bool weekday = c == 'd' && run >= 3;
    if (!weekday) {
      /* the text between the first two date parts is the separator */
      if (parts == 1 && !separator_set) {
        separator_set = true;
        const size_t first = literal.find_first_not_of(' ');
        const std::string trimmed =
            first == std::string::npos ? std::string() : literal.substr(first);
        date.separator = trimmed.rfind("/", 0) == 0                ? 1
                         : trimmed.rfind(".", 0) == 0              ? 2
                         : trimmed.rfind("-", 0) == 0              ? 3
                         : trimmed.rfind("\xC2\xB7", 0) == 0       ? 5
                                                                   : 4;
      }
      ++parts;
      literal.clear();
    }
    const int at = static_cast<int>(i);
    if (weekday)
      date.weekday_style = run >= 4 ? 2 : 1;
    else if (c == 'd')
      day_at = at;
    else if (c == 'M') {
      month_at = at;
      date.month_style = run >= 4 ? 2 : run == 3 ? 1 : 0;
    } else {
      year_at = at;
      date.year = true;
    }
    i += run;
  }
  if (year_at >= 0 && (day_at < 0 || year_at < day_at) &&
      (month_at < 0 || year_at < month_at))
    date.order = 3;
  else if (month_at >= 0 && day_at >= 0 && month_at < day_at)
    date.order = 2;
  else
    date.order = 1;
  return date;
}

std::string DatePattern(const ClockDate &date) {
  static const char *const kSeparators[] = {" ", "/", ".", "-", " ",
                                            " \xC2\xB7 "};
  const char *separator =
      kSeparators[std::clamp(date.separator, 0, 5)];
  const char *month = date.month_style == 2   ? "MMMM"
                      : date.month_style == 1 ? "MMM"
                                              : "MM";
  std::vector<const char *> parts;
  if (date.order == 2)
    parts = {month, "dd", date.year ? "yyyy" : nullptr};
  else if (date.order == 3)
    parts = {date.year ? "yyyy" : nullptr, month, "dd"};
  else
    parts = {"dd", month, date.year ? "yyyy" : nullptr};
  std::string out = date.weekday_style == 2   ? "dddd, "
                    : date.weekday_style == 1 ? "ddd, "
                                              : "";
  bool first = true;
  for (const char *part : parts) {
    if (!part)
      continue;
    if (!first)
      out += separator;
    out += part;
    first = false;
  }
  return out;
}

bool ParseCrop(std::string_view text, int *x, int *y, int *side) {
  const std::string copy(text);
  int a = 0, b = 0, c = 0;
  char tail = 0;
  /* Zhi's rule (zt_native_theme.cpp): three numbers, x and y from 0, side
     above 0 */
  if (std::sscanf(copy.c_str(), "%d,%d,%d%c", &a, &b, &c, &tail) != 3 ||
      a < 0 || b < 0 || c <= 0)
    return false;
  if (x)
    *x = a;
  if (y)
    *y = b;
  if (side)
    *side = c;
  return true;
}

std::string Num(double value) {
  if (!std::isfinite(value))
    return "0";
  char text[48];
  std::snprintf(text, sizeof(text), "%.6f", value);
  std::string out = text;
  out.erase(out.find_last_not_of('0') + 1);
  if (!out.empty() && out.back() == '.')
    out.pop_back();
  if (out == "-0")
    out = "0";
  return out;
}

/* Port of ZhiThemes' style_sibling (homeui_js_inject.cpp). */
std::string StyleSibling(const std::string &path, int style) {
  static const char *const kStyleNames[4] = {"", "Bold", "Italic",
                                             "BoldItalic"};
  const size_t slash = path.rfind('/'), dot = path.rfind('.');
  if (style <= 0 || style > 3 || path.empty() || dot == std::string::npos ||
      (slash != std::string::npos && dot < slash))
    return {};
  const std::string dir = path.substr(0, slash + 1);
  const std::string stem = path.substr(slash + 1, dot - slash - 1);
  const std::string ext = path.substr(dot);
  const std::string target = kStyleNames[style];
  std::vector<std::string> tries;
  static const char *const kWeights[] = {"Regular", "Medium", "Light",
                                         "Book",    "Roman",  "Normal"};
  for (const char *weight : kWeights) {
    const size_t at = stem.rfind(weight);
    if (at == std::string::npos)
      continue;
    const std::string head = stem.substr(0, at);
    const std::string tail = stem.substr(at + std::strlen(weight));
    if (style == 2)
      tries.push_back(head + weight + "Italic" + tail);
    tries.push_back(head + target + tail);
    if (style == 3)
      tries.push_back(head + "Bold Italic" + tail);
  }
  tries.push_back(stem + "-" + target);
  tries.push_back(stem + target);
  for (const std::string &name : tries)
    if (name != stem && exists(dir + name + ext))
      return dir + name + ext;
  return {};
}

void ApplyTheme(const AkThemes::Theme &theme, const Roots &roots,
                onion::Settings *s, Extras *e, std::vector<std::string> *notes) {
  using AkThemes::Asset;
  *e = Extras{};
  const auto note = [&](const std::string &text) {
    if (notes)
      notes->push_back(text);
  };
  const auto on = [&](const char *key) { return theme.Bool(key); };
  const auto num = [&](const char *key) { return theme.Num(key); };
  const auto file = [&](const char *key, Asset kind) {
    const std::string value = theme.Str(key);
    if (value.empty())
      return std::string();
    std::string path = AkThemes::Store::ResolveFile(
        roots.themes, roots.data, roots.name, kind, value);
    if (path.empty())
      note(std::string(key) + ": '" + value +
           "' is not a file of this theme; left out");
    return path;
  };
  const auto color = [&](const char *key, int *r, int *g, int *b) {
    Rgb rgb;
    if (!ParseColor(theme.Str(key), &rgb))
      return false;
    *r = rgb.r;
    *g = rgb.g;
    *b = rgb.b;
    return true;
  };

  /* wallpaper: a video plays behind Home, a picture stands in its place */
  const std::string wallpaper =
      on("wallpaperOn") ? file("wallpaper", Asset::Wallpapers) : std::string();
  const std::string picture =
      on("wallpaperOn") ? file("aniketos_wallpaperPicture", Asset::Wallpapers)
                        : std::string();
  const bool video = is_video(wallpaper);
  s->home_video_enabled = video;
  s->home_video_path = video ? wallpaper : std::string();
  s->home_image_path = !picture.empty() ? picture
                       : video          ? std::string()
                                        : wallpaper;
  s->home_image_enabled = !s->home_image_path.empty();
  s->home_video_sound = on("wallpaperVideoSound");
  s->home_video_volume = pct(num("wallpaperVideoVolume"), 0, 100);
  s->home_background_global = on("sysBgWallpaper");
  s->home_bg_dim = pct(num("bgDim"), 0, 100);
  s->home_bg_haze = pct(num("aniketos_bgHaze"), 0, 100);
  s->home_bg_vignette = pct(num("bgVignette"), 0, 100);
  s->home_bg_edges = pct(num("bgEdges"), 0, 100);

  /* particles: a style by name, else the dots (or one picture) tinted */
  s->home_particles_enabled = on("particlesOn");
  s->home_particles_count =
      std::clamp(static_cast<int>(std::lround(num("particlesCount"))), 20, 150);
  const std::string style = theme.Str("particlesStyle");
  int setting = ParticleSetting(style);
  if (setting < 0) {
    note("particlesStyle: no style '" + style + "' here; the dots instead");
    setting = 0;
  }
  s->home_particles_style = setting;
  s->home_particles_hue =
      std::clamp(static_cast<int>(std::lround(num("particlesHue"))), 0, 359);
  s->home_particles_speed = pct(num("particlesSpeed"), 25, 300);
  e->particles_folder = setting == 0 && on("aniketos_particlesFolder");
  e->particles_image = setting == 0 && !e->particles_folder
                           ? file("particlesImage", Asset::Icons)
                           : std::string();
  e->particles_scale = std::clamp(num("particlesScale"), 0.25, 3.0);
  e->particles_size = std::clamp(num("particlesSize"), 1.0, 200.0);
  e->particles_opacity = std::clamp(num("particlesOpacity"), 0.0, 1.0);
  Rgb dots;
  if (ParseColor(theme.Str("particlesColor"), &dots))
    e->particles_color = static_cast<uint32_t>(dots.r << 16 | dots.g << 8 |
                                               dots.b);

  /* avatar, with the square chosen in Zhi's avatar maker */
  const std::string avatar =
      on("avatarOn") ? file("avatar", Asset::Avatars) : std::string();
  s->account_avatar_enabled = !avatar.empty();
  s->account_avatar_path = avatar;
  int crop_x = 0, crop_y = 0, crop_side = 0;
  if (!avatar.empty() &&
      ParseCrop(theme.Str("avatarCrop"), &crop_x, &crop_y, &crop_side))
    e->avatar_crop = std::to_string(crop_x) + "," + std::to_string(crop_y) +
                     "," + std::to_string(crop_side);

  /* font: one file per SST style (Zhi's mapping), the missing ones by
     systemFontMissing */
  /* Themes r2 (F2): a file that is no font never reaches the font hook */
  const auto font_file = [&](const char *key, std::string path) {
    if (!path.empty() && !IsFontFile(path)) {
      /* Themes r2 (integrate): a theme copied without its Assets names fonts that are not there */
      note(std::string(key) + ": '" + path +
           (access(path.c_str(), F_OK) != 0 ? "' is missing; left out"
                                            : "' is not a font file; left out"));
      path.clear();
    }
    return path;
  };
  const std::string font = font_file("systemFont", file("systemFont", Asset::Fonts));
  s->custom_font_enabled = !font.empty();
  s->custom_font_path = font;
  e->font_missing = theme.Str("systemFontMissing");
  if (e->font_missing.empty())
    e->font_missing = "same";
  if (!font.empty()) {
    std::string *styles[4] = {nullptr, &e->font_bold, &e->font_italic,
                              &e->font_bold_italic};
    const char *keys[4] = {nullptr, "systemFontBold", "systemFontItalic",
                           "systemFontBoldItalic"};
    for (int i = 1; i < 4; ++i) {
      *styles[i] = font_file(keys[i], file(keys[i], Asset::Fonts));
      if (styles[i]->empty())
        *styles[i] = font_file(keys[i], StyleSibling(font, i));
    }
  }

  /* native panels and icons */
  s->shell_ui_panels_enabled = on("panelTintOn");
  color("panelTintColor", &s->shell_ui_panels_r, &s->shell_ui_panels_g,
        &s->shell_ui_panels_b);
  s->shell_ui_panels_strength = pct(num("panelTintStrength"), 0, 100);
  s->shell_ui_panels_opacity = pct(num("panelTintOpacity"), 0, 200);
  s->shell_ui_panels_animation = on("aniketos_panelTintRainbow") ? 1 : 0;
  s->shell_ui_panels_animation_speed =
      pct(num("aniketos_panelTintSpeed"), 25, 400);
  s->system_icon_color_enabled = on("iconTintOn");
  color("iconTintColor", &s->system_icon_color_r, &s->system_icon_color_g,
        &s->system_icon_color_b);
  s->system_icon_color_animation = on("aniketos_iconTintRainbow") ? 1 : 0;
  s->system_icon_color_animation_speed =
      pct(num("aniketos_iconTintSpeed"), 25, 400);

  /* the system background (BGLayer), preset Custom */
  s->shell_background_enabled = on("shellBgOn");
  s->shell_background_preset = static_cast<int>(AniketosTheme::Preset::Custom);
  color("shellBgColor", &s->shell_background_base_r,
        &s->shell_background_base_g, &s->shell_background_base_b);
  color("shellBgGlow", &s->shell_background_glow_r,
        &s->shell_background_glow_g, &s->shell_background_glow_b);
  s->shell_background_glow_intensity = pct(num("shellBgGlowIntensity"), 0, 200);
  s->shell_background_animation = on("shellBgRainbow") ? 1 : 0;
  s->shell_background_animation_speed = pct(num("shellBgRainbowSpeed"), 25, 400);
  const std::string shell_image =
      on("aniketos_shellBgImageOn")
          ? file("aniketos_shellBgImage", Asset::Wallpapers)
          : std::string();
  s->shell_background_image_enabled = !shell_image.empty();
  if (!shell_image.empty())
    s->shell_background_image_path = shell_image;
  const std::string transition = theme.Str("aniketos_shellBgTransition");
  s->shell_background_image_transition = 3; /* fade */
  for (int i = 0; i < 5; ++i)
    if (transition == kTransitions[i])
      s->shell_background_image_transition = i;
  /* Sony's wave forces Home's own background: only when the theme says so
     (a ZhiThemes theme has no such field, whatever the catalog's stock) */
  s->shell_background_wave_enabled =
      theme.Raw("aniketos_shellBgWaves") && on("aniketos_shellBgWaves");
  s->shell_background_ps3_waves = on("aniketos_shellBgPs3Waves");
  /* true hides Sony's background particles (ParticleMode::Off) */
  s->shell_background_particles = on("aniketos_shellBgParticles") ? 1 : 0;
  s->shell_background_force_home = on("aniketos_shellBgForceHome");

  /* focus frame: colour only */
  s->shell_tiles_outline_enabled =
      on("focusLineColorOn") || on("focusRainbow");
  s->shell_tiles_outline_preset = static_cast<int>(AniketosTheme::OutlinePreset::Custom);
  s->shell_tiles_outline_r = channel(num("focusLineR"));
  s->shell_tiles_outline_g = channel(num("focusLineG"));
  s->shell_tiles_outline_b = channel(num("focusLineB"));
  s->shell_tiles_outline_sync_background = on("aniketos_focusSyncBackground");
  s->shell_tiles_outline_animation = on("focusRainbow") ? 1 : 0;
  s->shell_tiles_outline_animation_speed =
      pct(num("focusShimmerSpeed"), 25, 400);
  e->hide_focus = on("hideFocus");
  e->hide_glow = on("hideGlow");
  e->focus_line_alpha = std::clamp(num("focusLineAlpha"), 0.0, 1.0);
  e->glow_on = on("focusGlowColorOn");
  e->glow_r = static_cast<uint8_t>(channel(num("focusGlowR")));
  e->glow_g = static_cast<uint8_t>(channel(num("focusGlowG")));
  e->glow_b = static_cast<uint8_t>(channel(num("focusGlowB")));
  e->glow_alpha = std::clamp(num("focusGlowAlpha"), 0.0, 1.0);
  /* Themes r2: the frame's shape, drawn by home_tiles.cpp (catalog ranges) */
  e->focus_thickness = num("focusThickness");
  e->focus_gap = num("focusGap");
  e->focus_corners = num("focusCorners");
  e->focus_animated = on("focusAnimated");
  e->focus_intensity = num("focusIntensity");

  /* our clock draws the text; the theme script places it */
  s->shell_clock_enabled = on("ownClock");
  s->shell_clock_hour_format = on("ownClock24h") ? 1 : 2;
  s->shell_clock_show_seconds = on("ownClockSeconds");
  s->shell_clock_show_date = on("ownClockDate");
  const ClockDate date = ParseDatePattern(theme.Str("ownClockDateFormat"));
  s->shell_clock_date_order = date.order;
  s->shell_clock_date_separator = date.separator;
  s->shell_clock_month_style = date.month_style;
  s->shell_clock_weekday_style = date.weekday_style;
  s->shell_clock_show_year = date.year;
  s->shell_clock_time_font_size =
      std::clamp(static_cast<int>(std::lround(num("ownClockFontSize"))), 8, 96);
  s->shell_clock_date_font_size = std::clamp(
      static_cast<int>(std::lround(num("ownClockDateFontSize"))), 8, 96);
  color("ownClockColor", &s->shell_clock_time_r, &s->shell_clock_time_g,
        &s->shell_clock_time_b);
  color("ownClockDateColor", &s->shell_clock_date_r, &s->shell_clock_date_g,
        &s->shell_clock_date_b);
  s->shell_clock_date_spacing = std::clamp(
      static_cast<int>(std::lround(num("ownClockDateGap"))), -80, 160);
  e->clock_rainbow = on("aniketos_clockRainbow");
}

void BuildTheme(const onion::Settings &u, const BuildHints &h,
                AkThemes::Theme *out, std::vector<std::string> *notes) {
  *out = AkThemes::Theme{};
  out->name = "Aniketos";
  const auto set = [&](const char *key, const std::string &raw) {
    std::string error;
    if (!out->Set(key, raw, &error) && notes)
      notes->push_back(std::string(key) + ": " + raw + " not taken (" + error +
                       ")");
  };
  const auto flag = [&](const char *key, bool value) {
    set(key, value ? "true" : "false");
  };
  const auto number = [&](const char *key, double value) {
    set(key, Num(value));
  };
  const auto hex = [&](const char *key, int r, int g, int b) {
    set(key, "'" + HexColor(r, g, b) + "'");
  };
  /* a file as the theme writes it: the /data view of a path in our data
     folder; "" when it is elsewhere (a USB drive) */
  const auto path = [&](const char *key, const std::string &shellui_path) {
    if (shellui_path.empty()) {
      set(key, "''");
      return true;
    }
    const std::string prefix = h.user_root + "/";
    if (shellui_path.compare(0, prefix.size(), prefix) != 0 ||
        shellui_path.find_first_of("'\\") != std::string::npos) {
      if (notes)
        notes->push_back(std::string(key) + ": " + shellui_path +
                         " is outside the data folder; left out");
      set(key, "''");
      return false;
    }
    set(key, "'" + h.data_root + shellui_path.substr(h.user_root.size()) + "'");
    return true;
  };
  set("themeName", "'Aniketos'");

  const bool video = u.home_video_enabled && !h.video.empty();
  const bool image = u.home_image_enabled && !h.image.empty();
  const bool wall =
      path("wallpaper", video ? h.video : image ? h.image : std::string());
  flag("wallpaperOn", (video || image) && wall);
  path("aniketos_wallpaperPicture", video && image ? h.image : std::string());
  flag("wallpaperVideoSound", u.home_video_sound);
  number("wallpaperVideoVolume", std::clamp(u.home_video_volume, 0, 100) / 100.0);
  flag("sysBgWallpaper", u.home_background_global);
  number("bgDim", std::clamp(u.home_bg_dim, 0, 100) / 100.0);
  number("aniketos_bgHaze", std::clamp(u.home_bg_haze, 0, 100) / 100.0);
  number("bgVignette", std::clamp(u.home_bg_vignette, 0, 100) / 100.0);
  number("bgEdges", std::clamp(u.home_bg_edges, 0, 100) / 100.0);

  /* Home's JS fields that must keep today's look: the theme skips our
     Hermes tile patch, so the user's rounding becomes tileCorners (percent
     of half the stock 106 px tile, as the patch computes it), and the PS5
     draws inactive tabs in normal weight (Zhi's stock is bold). */
  number("tileCorners", u.shell_tiles_circular
                            ? std::lround(std::clamp(u.shell_tiles_corner_radius, 0, 100) * 53 / 100.0)
                            : 16);
  flag("tabsSameWeight", false);

  flag("particlesOn", u.home_particles_enabled);
  number("particlesCount", std::clamp(u.home_particles_count, 20, 150));
  set("particlesStyle", "'" + ParticleName(u.home_particles_style) + "'");
  flag("aniketos_particlesFolder", u.home_particles_style <= 0);
  number("particlesHue", std::clamp(u.home_particles_hue, 0, 359));
  number("particlesSpeed", std::clamp(u.home_particles_speed, 25, 300) / 100.0);

  const bool avatar = u.account_avatar_enabled && !h.avatar.empty();
  const std::string avatars = h.user_root + "/ShellUI/avatars/";
  if (avatar && h.avatar.compare(0, avatars.size(), avatars) == 0 &&
      h.avatar.find('/', avatars.size()) == std::string::npos)
    set("avatar", "'" + h.avatar.substr(avatars.size()) + "'");
  else
    path("avatar", avatar ? h.avatar : std::string());
  flag("avatarOn", avatar);

  /* one file for every style, as our font feature draws it */
  const std::string font =
      u.custom_font_enabled ? h.font : std::string();
  for (const char *key : {"systemFont", "systemFontBold", "systemFontItalic",
                          "systemFontBoldItalic"})
    path(key, font);
  set("systemFontMissing", "'same'");

  flag("panelTintOn", u.shell_ui_panels_enabled);
  hex("panelTintColor", u.shell_ui_panels_r, u.shell_ui_panels_g,
      u.shell_ui_panels_b);
  number("panelTintStrength", std::clamp(u.shell_ui_panels_strength, 0, 100) / 100.0);
  number("panelTintOpacity", std::clamp(u.shell_ui_panels_opacity, 0, 200) / 100.0);
  flag("aniketos_panelTintRainbow", u.shell_ui_panels_animation != 0);
  number("aniketos_panelTintSpeed",
         std::clamp(u.shell_ui_panels_animation_speed, 25, 300) / 100.0);
  flag("iconTintOn", u.system_icon_color_enabled);
  hex("iconTintColor", u.system_icon_color_r, u.system_icon_color_g,
      u.system_icon_color_b);
  flag("aniketos_iconTintRainbow", u.system_icon_color_animation != 0);
  number("aniketos_iconTintSpeed",
         std::clamp(u.system_icon_color_animation_speed, 25, 300) / 100.0);

  flag("shellBgOn", u.shell_background_enabled);
  hex("shellBgColor", u.shell_background_base_r, u.shell_background_base_g,
      u.shell_background_base_b);
  hex("shellBgGlow", u.shell_background_glow_r, u.shell_background_glow_g,
      u.shell_background_glow_b);
  number("shellBgGlowIntensity",
         std::clamp(u.shell_background_glow_intensity, 0, 200) / 100.0);
  flag("shellBgRainbow", u.shell_background_animation != 0);
  number("shellBgRainbowSpeed",
         std::clamp(u.shell_background_animation_speed, 25, 400) / 100.0);
  flag("aniketos_shellBgImageOn", u.shell_background_image_enabled &&
                                      path("aniketos_shellBgImage",
                                           u.shell_background_image_path));
  set("aniketos_shellBgTransition",
      std::string("'") +
          kTransitions[std::clamp(u.shell_background_image_transition, 0, 4)] +
          "'");
  flag("aniketos_shellBgWaves", u.shell_background_wave_enabled);
  flag("aniketos_shellBgPs3Waves", u.shell_background_ps3_waves);
  flag("aniketos_shellBgParticles",
       u.shell_background_particles == 1 || u.shell_background_particles == 3);
  flag("aniketos_shellBgForceHome", u.shell_background_force_home);

  /* the outline follows the background glow when synced */
  const bool synced = u.shell_tiles_outline_sync_background;
  flag("focusLineColorOn", u.shell_tiles_outline_enabled);
  number("focusLineR", synced ? u.shell_background_glow_r : u.shell_tiles_outline_r);
  number("focusLineG", synced ? u.shell_background_glow_g : u.shell_tiles_outline_g);
  number("focusLineB", synced ? u.shell_background_glow_b : u.shell_tiles_outline_b);
  flag("focusRainbow", (synced ? u.shell_background_animation
                               : u.shell_tiles_outline_animation) != 0);
  number("focusShimmerSpeed",
         std::clamp(synced ? u.shell_background_animation_speed
                           : u.shell_tiles_outline_animation_speed,
                    25, 400) / 100.0);
  flag("aniketos_focusSyncBackground", synced);
  /* Themes r2 (integrate): the user's outline is a plain colour, not Sony's
     shimmer, so the Aniketos theme looks the same as Themes off */
  flag("focusAnimated", false);

  flag("ownClock", u.shell_clock_enabled);
  flag("ownClock24h", u.shell_clock_hour_format == 0 ? !h.twelve_hour
                                                     : u.shell_clock_hour_format == 1);
  flag("ownClockSeconds", u.shell_clock_show_seconds);
  flag("ownClockDate", u.shell_clock_show_date);
  ClockDate date;
  date.order = u.shell_clock_date_order == 0 ? h.date_order
                                             : u.shell_clock_date_order;
  date.separator = u.shell_clock_date_separator == 0
                       ? h.date_separator
                       : u.shell_clock_date_separator;
  date.month_style = std::clamp(u.shell_clock_month_style, 0, 2);
  date.weekday_style = std::clamp(u.shell_clock_weekday_style, 0, 2);
  date.year = u.shell_clock_show_year;
  set("ownClockDateFormat", "'" + DatePattern(date) + "'");
  number("ownClockFontSize", std::clamp(u.shell_clock_time_font_size, 8, 96));
  hex("ownClockColor", u.shell_clock_time_r, u.shell_clock_time_g,
      u.shell_clock_time_b);
  number("ownClockDateFontSize", std::clamp(u.shell_clock_date_font_size, 8, 96));
  hex("ownClockDateColor", u.shell_clock_date_r, u.shell_clock_date_g,
      u.shell_clock_date_b);
  number("ownClockDateGap", std::clamp(u.shell_clock_date_spacing, -80, 160));
  const int global = u.vsh_color_animation;
  flag("aniketos_clockRainbow",
       u.shell_background_animation != 0 ||
           (u.vsh_global_theme_enabled &&
            (global == 1 || global == 2 || global == 4)));
}

} // namespace ThemeLook::Map
