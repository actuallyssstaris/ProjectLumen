#pragma once

/* Cheats on the web remote (util connect/api/cheats.cpp): the pure parts,
 * host-tested in util/tests/test_remote_cheats.cpp. File names follow the
 * cheat engine's TITLEID_VERSION[_PROCESS][_SOURCEID].ext
 * (cheats/runtime.h onion_cheat_parse_filename). */

#include "cheats/runtime.h"
#include "onion_cjson.hpp"
#include "remote_apps.hpp"

#include <algorithm>
#include <cstdlib>
#include <map>
#include <string>
#include <vector>

namespace remote_cheats {

/* Dotted numbers compared as numbers ("1.10" > "1.9", "01.002" == "1.2"),
   then as text. Negative when a is older. */
inline int compare_versions(const std::string &a, const std::string &b) {
  const char *x = a.c_str(), *y = b.c_str();
  for (;;) {
    char *xe = nullptr, *ye = nullptr;
    const unsigned long xn = std::strtoul(x, &xe, 10), yn = std::strtoul(y, &ye, 10);
    if (xe == x || ye == y)
      break; /* not a number here: text decides */
    if (xn != yn)
      return xn < yn ? -1 : 1;
    if (!*xe && !*ye)
      return 0;
    if (*xe != '.' || *ye != '.')
      break; /* "1.2" vs "1.2.1" or a letter: text decides */
    x = xe + 1;
    y = ye + 1;
  }
  const int c = a.compare(b);
  return c < 0 ? -1 : c > 0 ? 1 : 0;
}

/* One game's files in the cheats folder. */
struct Title {
  std::vector<std::string> versions; /* file name tokens, newest first */
  int files = 0;
};
using Index = std::map<std::string, Title>; /* title id -> */

/* The folder's file names -> games; names the engine would not load are
   skipped. */
inline Index index(const std::vector<std::string> &names) {
  Index out;
  for (const std::string &name : names) {
    onion_cheat_filename_t parts{};
    if (name.empty() || name[0] == '.' ||
        onion_cheat_parse_filename(name.c_str(), &parts) < 0 ||
        !remote_apps::valid_title_id(parts.title_id) || !parts.version[0])
      continue;
    Title &t = out[parts.title_id];
    ++t.files;
    if (std::find(t.versions.begin(), t.versions.end(), parts.version) == t.versions.end())
      t.versions.push_back(parts.version);
  }
  for (auto &entry : out)
    std::sort(entry.second.versions.begin(), entry.second.versions.end(),
              [](const std::string &a, const std::string &b) { return compare_versions(a, b) > 0; });
  return out;
}

/* An installed version as the token file names carry ("" = unknown). */
inline std::string version_token(const std::string &installed) {
  if (installed.empty() || installed == "unknown")
    return "";
  char out[ONION_CHEAT_VERSION_LEN] = {};
  onion_cheat_normalize_filename_token(installed.c_str(), out, sizeof(out));
  return out;
}

inline bool has_version(const Title &t, const std::string &v) {
  return !v.empty() && std::find(t.versions.begin(), t.versions.end(), v) != t.versions.end();
}

/* The version whose cheats to show: @wanted when it has files, else the
   installed one, else the newest; "" when the game has none. */
inline std::string pick(const Title &t, const std::string &wanted, const std::string &installed) {
  if (has_version(t, wanted))
    return wanted;
  if (has_version(t, installed))
    return installed;
  return t.versions.empty() ? "" : t.versions.front();
}

/* The cheat service's list JSON (CheatService::exportListJson) -> the API's
   "groups": [{format, authors, cheats: [{key, name, description, enabled}]}]
   (the service's flat duplicate list is dropped); nullptr when unreadable.
   *count gets the number of cheats. */
inline cJSON *groups(const std::string &service_json, int *count) {
  onion_cjson::Root root(service_json);
  cJSON *src = cJSON_DetachItemFromObjectCaseSensitive(root.get(), "groups");
  if (!cJSON_IsArray(src)) {
    cJSON_Delete(src);
    return nullptr;
  }
  cJSON *out = cJSON_CreateArray();
  *count = 0;
  const cJSON *g = nullptr;
  cJSON_ArrayForEach(g, src) {
    cJSON *group = cJSON_CreateObject();
    cJSON_AddStringToObject(group, "format", onion_cjson::string_item(g, "format", ""));
    cJSON *authors = cJSON_AddArrayToObject(group, "authors");
    const cJSON *a = nullptr;
    cJSON_ArrayForEach(a, onion_cjson::item(g, "authors")) if (cJSON_IsString(a) && a->valuestring[0])
        cJSON_AddItemToArray(authors, cJSON_CreateString(a->valuestring));
    cJSON *cheats = cJSON_AddArrayToObject(group, "cheats");
    const cJSON *c = nullptr;
    cJSON_ArrayForEach(c, onion_cjson::item(g, "cheats")) {
      const char *key = onion_cjson::string_item(c, "key", "");
      if (!key[0])
        continue;
      cJSON *cheat = cJSON_CreateObject();
      cJSON_AddStringToObject(cheat, "key", key);
      cJSON_AddStringToObject(cheat, "name", onion_cjson::string_item(c, "name", ""));
      cJSON_AddStringToObject(cheat, "description", onion_cjson::string_item(c, "description", ""));
      cJSON_AddBoolToObject(cheat, "enabled", onion_cjson::bool_item(c, "enabled"));
      cJSON_AddItemToArray(cheats, cheat);
      ++*count;
    }
    if (cJSON_GetArraySize(cheats) > 0)
      cJSON_AddItemToArray(out, group);
    else
      cJSON_Delete(group);
  }
  cJSON_Delete(src);
  return out;
}

/* A toggle's "key" as the service hands it out: "<source id>|<path>|<n>",
   at most 1 KiB, no control characters. The service checks it again against
   the files the running game's session loaded. */
inline bool valid_key(const std::string &key) {
  if (key.empty() || key.size() > 1024 || std::count(key.begin(), key.end(), '|') < 2)
    return false;
  return std::none_of(key.begin(), key.end(), [](char c) { return static_cast<unsigned char>(c) < 0x20; });
}

} // namespace remote_cheats
