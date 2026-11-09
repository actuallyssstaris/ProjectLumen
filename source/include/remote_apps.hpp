#pragma once

/* Remote control API, installed games and apps (/api/v1/apps): the pure parts,
 * shared by util (list, details) and ShellUI (launch/close ops) and
 * host-tested in util/tests/test_remote_apps.cpp. */

#include "onion_cjson.hpp"

#include <cstdint>
#include <cstring>
#include <string>
#include <string_view>

namespace remote_apps {

/* 4 capital letters + 5 digits: PPSA01234, CUSA00001, homebrew LAPY20009.
   Never a system title (NPXS): those are not the player's to start or close.
   The only form a title id from the web may take; it ends up in paths. */
inline bool valid_title_id(std::string_view id) {
  if (id.size() != 9 || id.compare(0, 4, "NPXS") == 0)
    return false;
  for (size_t i = 0; i < 9; ++i) {
    const char c = id[i];
    if (i < 4 ? !(c >= 'A' && c <= 'Z') : !(c >= '0' && c <= '9'))
      return false;
  }
  return true;
}

/* Sony's own title id prefixes (PS5 PPSA/PCSA..., PS4 CUSA and the regional
   disc ones). Anything else installed is a homebrew package. */
inline bool sony_prefix(std::string_view id) {
  static const char *const kPrefixes[] = {"PPSA", "PPSE", "PCSA", "CUSA", "CUSB",
                                          "CUSC", "PCAS", "PCJS", "PCKS", "PLAS",
                                          "PLJM", "PLJS", "PLKS"};
  for (const char *p : kPrefixes)
    if (id.size() >= 4 && id.compare(0, 4, p) == 0)
      return true;
  return false;
}

/* Every entry of a param.sfo as {KEY: "text" | number}; nullptr when @d is
   not one. Strings stop at their first NUL. */
inline cJSON *sfo_json(const std::string &d) {
  const auto u16 = [&](size_t at) -> uint32_t {
    const auto *b = reinterpret_cast<const uint8_t *>(d.data()) + at;
    return b[0] | b[1] << 8;
  };
  const auto u32 = [&](size_t at) -> uint32_t {
    const auto *b = reinterpret_cast<const uint8_t *>(d.data()) + at;
    return b[0] | b[1] << 8 | b[2] << 16 | static_cast<uint32_t>(b[3]) << 24;
  };
  if (d.size() < 20 || d.compare(0, 4, std::string("\0PSF", 4)) != 0)
    return nullptr;
  const uint64_t keys = u32(8), data = u32(12), count = u32(16);
  cJSON *out = cJSON_CreateObject();
  for (uint64_t i = 0; i < count && 20 + i * 16 + 16 <= d.size(); ++i) {
    const size_t e = 20 + i * 16;
    const uint64_t k = keys + u16(e), v = data + u32(e + 12), len = u32(e + 4);
    if (k >= d.size() || v + len > d.size())
      continue;
    const std::string key(d.c_str() + k, strnlen(d.c_str() + k, d.size() - k));
    if (key.empty() || onion_cjson::item(out, key.c_str()))
      continue;
    if (u16(e + 2) == 0x0404 && len == 4)
      cJSON_AddNumberToObject(out, key.c_str(), u32(v));
    else
      cJSON_AddStringToObject(
          out, key.c_str(), std::string(d.c_str() + v, strnlen(d.c_str() + v, len)).c_str());
  }
  return out;
}

/* A param.json as an object; nullptr otherwise. Tolerates a BOM and the
   NUL padding some packages leave at the end. */
inline cJSON *param_json(std::string text) {
  if (text.compare(0, 3, "\xEF\xBB\xBF") == 0)
    text.erase(0, 3);
  while (!text.empty() && (text.back() == '\0' || text.back() == ' ' ||
                           text.back() == '\n' || text.back() == '\r'))
    text.pop_back();
  cJSON *root = onion_cjson::parse_exact(text.data(), text.size());
  if (!cJSON_IsObject(root)) {
    cJSON_Delete(root);
    return nullptr;
  }
  return root;
}

/* What the list shows of a title. */
struct Meta {
  std::string title, content_id, version, platform, category;
};

/* PS4 titles (param.sfo): CATEGORY gd/gp (gdo/gpo: PS2 classics) are games,
   the like of gde/gdk are apps. */
inline Meta meta_from_sfo(const std::string &id, const cJSON *sfo) {
  Meta m;
  m.platform = "ps4";
  m.title = onion_cjson::string_item(sfo, "TITLE", "");
  m.content_id = onion_cjson::string_item(sfo, "CONTENT_ID", "");
  m.version = onion_cjson::string_item(sfo, "APP_VER", "");
  if (m.version.empty())
    m.version = onion_cjson::string_item(sfo, "VERSION", "");
  const std::string cat = onion_cjson::string_item(sfo, "CATEGORY", "");
  const bool game = cat.empty() || cat == "gd" || cat == "gp" || cat == "gdo" || cat == "gpo";
  m.category = !sony_prefix(id) ? "homebrew" : game ? "game" : "app";
  if (m.title.empty())
    m.title = id;
  return m;
}

/* PS5 titles (param.json): applicationCategoryType 0 is a game, 65536 every
   other app (media apps included); the name is the default language's. */
inline Meta meta_from_param(const std::string &id, const cJSON *param) {
  Meta m;
  m.platform = "ps5";
  const cJSON *loc = onion_cjson::item(param, "localizedParameters");
  const char *lang = onion_cjson::string_item(loc, "defaultLanguage", "en-US");
  m.title = onion_cjson::string_item(onion_cjson::item(loc, lang), "titleName", "");
  if (m.title.empty())
    m.title = onion_cjson::string_item(onion_cjson::item(loc, "en-US"), "titleName", "");
  m.content_id = onion_cjson::string_item(param, "contentId", "");
  m.version = onion_cjson::string_item(param, "contentVersion", "");
  if (m.version.empty())
    m.version = onion_cjson::string_item(param, "masterVersion", "");
  const cJSON *type = onion_cjson::item(param, "applicationCategoryType");
  const bool game = !cJSON_IsNumber(type) || type->valuedouble == 0;
  m.category = !sony_prefix(id) ? "homebrew" : game ? "game" : "app";
  if (m.title.empty())
    m.title = id;
  return m;
}

} // namespace remote_apps
