#pragma once

/* Discord Rich Presence (util connect/api/presence.cpp): the pure parts,
 * host-tested in util/tests/test_remote_presence.cpp. ShellUI uses the hide
 * list helpers (connect_page.cpp). */

#include "onion_cjson.hpp"
#include "remote_apps.hpp"

#include <algorithm>
#include <ctime>
#include <string>
#include <string_view>
#include <vector>

namespace remote_presence {

/* Toolbox > Connect > Discord Rich Presence > Show (discord_presence_show). */
enum Show { kShowFull = 0, kShowGame = 1, kShowMinimal = 2 };

/* Hidden games: title ids, comma separated, in one config.ini line (256). */
constexpr size_t kMaxHidden = 20;

/* The running title's trophy set, as ShellUI's trophies.progress reads it. */
struct Trophies {
  bool known = false; /* the title has a trophy set and it was read */
  int earned = 0, total = 0, percent = 0;
  bool platinum = false;  /* earned */
  std::string last_name;  /* the newest unlocked trophy; "" none */
  long long last_at = 0;  /* unix seconds, console clock */
  bool operator==(const Trophies &) const = default;
};

/* What the console plays right now; title_id "" = nothing. */
struct State {
  bool enabled = false;
  std::string title_id, name, platform;
  std::string content_id, version, category; /* from the param file */
  time_t since = 0;
  Trophies trophies;
  int show = kShowFull;
  std::string hidden; /* the Hidden games setting */
  std::string hen_version, model;
};

/* The etaHEN-compatible port 8000 line the PC clients read. */
inline std::string line(const std::string &title_id) {
  return (title_id.empty() ? std::string("No game running") : title_id) + "\n";
}

/* 4 capital letters + 5 digits, system titles (NPXS) included: the running
   title's id goes into a param file path. */
inline bool lookup_id(std::string_view id) {
  if (id.size() != 9)
    return false;
  for (size_t i = 0; i < 9; ++i)
    if (i < 4 ? !(id[i] >= 'A' && id[i] <= 'Z') : !(id[i] >= '0' && id[i] <= '9'))
      return false;
  return true;
}

/* ps5 | ps4 | homebrew; @meta null when the title has no param file. */
inline const char *platform(const std::string &id, const remote_apps::Meta *meta) {
  if (meta)
    return meta->category == "homebrew" ? "homebrew"
                                        : meta->platform == "ps4" ? "ps4" : "ps5";
  if (id.compare(0, 4, "NPXS") == 0)
    return "ps5";
  if (!remote_apps::sony_prefix(id))
    return "homebrew";
  return id.compare(0, 3, "CUS") == 0 ? "ps4" : "ps5";
}

/* The Hidden games setting as title ids; anything else in it is dropped. */
inline std::vector<std::string> hidden_ids(std::string_view list) {
  std::vector<std::string> out;
  while (!list.empty()) {
    const size_t comma = list.find(',');
    const std::string_view id = list.substr(0, comma);
    if (remote_apps::valid_title_id(id) && out.size() < kMaxHidden)
      out.emplace_back(id);
    list = comma == std::string_view::npos ? std::string_view() : list.substr(comma + 1);
  }
  return out;
}

inline bool is_hidden(std::string_view list, const std::string &id) {
  for (const std::string &h : hidden_ids(list))
    if (h == id)
      return true;
  return false;
}

/* Adds @id to the setting text or removes it; false when it is not a title
   id or the list is full. */
inline bool set_hidden(std::string *list, const std::string &id, bool hidden) {
  if (!remote_apps::valid_title_id(id))
    return false;
  std::vector<std::string> ids = hidden_ids(*list);
  std::string out;
  bool found = false;
  for (const std::string &h : ids) {
    found = found || h == id;
    if (h != id || hidden)
      out += (out.empty() ? "" : ",") + h;
  }
  if (hidden && !found) {
    if (ids.size() >= kMaxHidden)
      return false;
    out += (out.empty() ? "" : ",") + id;
  }
  *list = out;
  return true;
}

/* full | game (no trophies) | minimal (only "playing": no name, picture,
   store link or trophies; a hidden game is always minimal). */
inline const char *privacy(int show, bool hidden) {
  if (hidden || show == kShowMinimal)
    return "minimal";
  return show == kShowGame ? "game" : "full";
}

inline const char *privacy(const State &s) {
  return privacy(s.show, !s.title_id.empty() && is_hidden(s.hidden, s.title_id));
}

/* The PlayStation Store page of a retail title (content id UP9000-PPSA01341_00-
   ASTROSPLAYROOM00 of the same title id); "" for homebrew or anything else. */
inline std::string store_url(const std::string &id, const std::string &category,
                             const std::string &content_id) {
  const auto upper = [](char c) { return c >= 'A' && c <= 'Z'; };
  const auto digit = [](char c) { return c >= '0' && c <= '9'; };
  const std::string &c = content_id;
  if (!remote_apps::sony_prefix(id) || category == "homebrew" || c.size() != 36 ||
      !upper(c[0]) || !upper(c[1]) || c[6] != '-' || c.compare(7, 9, id) != 0 ||
      c[16] != '_' || !digit(c[17]) || !digit(c[18]) || c[19] != '-')
    return {};
  for (size_t i = 2; i < 6; ++i)
    if (!digit(c[i]))
      return {};
  for (size_t i = 20; i < 36; ++i)
    if (!upper(c[i]) && !digit(c[i]))
      return {};
  return "https://store.playstation.com/product/" + c;
}

/* The family of a hardware model number: CFI-1xxx PS5, 2xxx Slim, 7xxx Pro. */
inline const char *model_name(std::string_view hw) {
  if (hw.compare(0, 5, "CFI-7") == 0)
    return "PS5 Pro";
  if (hw.compare(0, 5, "CFI-2") == 0)
    return "PS5 Slim";
  return "PS5";
}

/* Progress as the trophy points earned: bronze 15, silver 30, gold 90,
   platinum 180 (PSN's weights), so it follows the console's own meter rather
   than the plain trophy count. */
inline int trophy_percent(const cJSON *earned, const cJSON *total) {
  const auto points = [](const cJSON *c) {
    return 180 * onion_cjson::int_item(c, "platinum", 0) + 90 * onion_cjson::int_item(c, "gold", 0) +
           30 * onion_cjson::int_item(c, "silver", 0) + 15 * onion_cjson::int_item(c, "bronze", 0);
  };
  const int all = points(total), got = points(earned);
  return all > 0 && got > 0 ? std::min(100, got * 100 / all) : 0;
}

/* ShellUI's trophies.progress reply ({earned, total: counts, last}). */
inline Trophies trophies_from(const cJSON *reply) {
  Trophies t;
  const cJSON *earned = onion_cjson::item(reply, "earned");
  const cJSON *total = onion_cjson::item(reply, "total");
  if (!cJSON_IsObject(earned) || !cJSON_IsObject(total))
    return t;
  t.known = true;
  t.earned = onion_cjson::int_item(earned, "all", 0);
  t.total = onion_cjson::int_item(total, "all", 0);
  t.platinum = onion_cjson::int_item(earned, "platinum", 0) > 0;
  t.percent = trophy_percent(earned, total);
  const cJSON *last = onion_cjson::item(reply, "last");
  t.last_name = onion_cjson::string_item(last, "name", "");
  const cJSON *at = onion_cjson::item(last, "at");
  t.last_at = cJSON_IsNumber(at) ? static_cast<long long>(at->valuedouble) : 0;
  if (t.last_name.empty())
    t.last_at = 0;
  return t;
}

/* GET /api/v1/presence data and the SSE `presence` event. `elapsed`
   (seconds playing, by the console's own clock) lets a client that does not
   share the console's time of day show the right play time; the same for a
   trophy's `ago`. The console drops what the privacy setting hides, so it
   never reaches the PC. */
inline cJSON *to_json(const State &s, time_t now = time(nullptr)) {
  cJSON *o = cJSON_CreateObject();
  cJSON_AddBoolToObject(o, "enabled", s.enabled);
  const bool playing = !s.title_id.empty();
  const std::string level = privacy(s);
  cJSON_AddStringToObject(o, "state", playing ? "playing" : "idle");
  cJSON_AddStringToObject(o, "privacy", level.c_str());
  const bool named = playing && level != "minimal";
  const auto text = [&](const char *key, const std::string &v, bool shown) {
    if (shown)
      cJSON_AddStringToObject(o, key, v.c_str());
    else
      cJSON_AddNullToObject(o, key);
  };
  const std::string store = store_url(s.title_id, s.category, s.content_id);
  text("title_id", s.title_id, named);
  text("name", s.name.empty() ? s.title_id : s.name, named);
  text("platform", s.platform, named);
  text("version", s.version, named && !s.version.empty());
  text("content_id", s.content_id, named && !store.empty());
  text("store_url", store, named && !store.empty());
  if (playing) {
    cJSON_AddNumberToObject(o, "since", static_cast<double>(s.since));
    cJSON_AddNumberToObject(o, "elapsed",
                            static_cast<double>(now > s.since ? now - s.since : 0));
  } else {
    cJSON_AddNullToObject(o, "since");
    cJSON_AddNullToObject(o, "elapsed");
  }
  cJSON_AddNullToObject(o, "icon_url"); /* no public picture known on the console */
  text("icon", "/api/v1/apps/" + s.title_id + "/icon", named);
  if (named && level == "full" && s.trophies.known) {
    const Trophies &t = s.trophies;
    cJSON *tr = cJSON_AddObjectToObject(o, "trophies");
    cJSON_AddNumberToObject(tr, "earned", t.earned);
    cJSON_AddNumberToObject(tr, "total", t.total);
    cJSON_AddNumberToObject(tr, "percent", t.percent);
    cJSON_AddBoolToObject(tr, "platinum", t.platinum);
    if (t.last_name.empty()) {
      cJSON_AddNullToObject(tr, "last");
    } else {
      cJSON *last = cJSON_AddObjectToObject(tr, "last");
      cJSON_AddStringToObject(last, "name", t.last_name.c_str());
      cJSON_AddNumberToObject(last, "at", static_cast<double>(t.last_at));
      cJSON_AddNumberToObject(last, "ago", static_cast<double>(
                                               now > t.last_at && t.last_at > 0 ? now - t.last_at : 0));
    }
  } else {
    cJSON_AddNullToObject(o, "trophies");
  }
  cJSON_AddStringToObject(o, "hen_version", s.hen_version.c_str());
  cJSON_AddStringToObject(o, "model", s.model.c_str());
  return o;
}

} // namespace remote_presence
