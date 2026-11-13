/* /api/v1/console/look and /console/account: the console hero of the web
   page. What Home looks like (the video or picture behind it, the particles)
   and the signed-in account (name, picture, the Shell Menu's avatar
   choices). ShellUI names the files (remote/look_remote.cpp); util checks
   them against the HEN's own folders (connect/look_rules.hpp) and streams
   them, with Range for <video>. Account data is identity: same approval as
   GET /console/identity. */
#include "api_common.hpp"
#include "connect/api.hpp"
#include "connect/look_rules.hpp"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <ctime>
#include <string>
#include <sys/stat.h>
#include <unistd.h>

namespace web::api {
namespace {

namespace rules = web::look_rules;
using rules::Use;

constexpr int kTimeoutMs = 3000;
constexpr const char *kDefaultAvatar = "default";

/* ?v= of a file: changes when it is replaced or another one is chosen. */
std::string stamp(const std::string &path, const struct stat &st) {
  uint32_t hash = 2166136261u; /* FNV-1a */
  for (const char c : path)
    hash = (hash ^ static_cast<uint8_t>(c)) * 16777619u;
  char out[64];
  std::snprintf(out, sizeof(out), "%x%llx%llx", hash,
                static_cast<unsigned long long>(st.st_mtime),
                static_cast<unsigned long long>(st.st_size));
  return out;
}

/* A path from ShellUI, as util reads it, when it is one of the HEN's files
   for @use and is there; "" otherwise. */
std::string checked(const char *shellui_path, Use use, struct stat *st) {
  if (!shellui_path || !*shellui_path)
    return {};
  const std::string path = rules::util_path(shellui_path);
  if (!rules::allowed(path, use) || stat(path.c_str(), st) != 0 ||
      !S_ISREG(st->st_mode) || st->st_size <= 0)
    return {};
  return path;
}

void add_url(cJSON *object, const char *key, const char *shellui_path, Use use,
             const std::string &base) {
  struct stat st {};
  const std::string path = checked(shellui_path, use, &st);
  if (path.empty())
    cJSON_AddNullToObject(object, key);
  else
    cJSON_AddStringToObject(object, key, (base + "?v=" + stamp(path, st)).c_str());
}

/* The file, whole or the one byte range asked for; the server streams it. */
void serve_file(Request &req, Response &res, const std::string &path) {
  const int fd = path.empty() ? -1 : open(path.c_str(), O_RDONLY);
  struct stat st {};
  if (fd < 0 || fstat(fd, &st) != 0 || !S_ISREG(st.st_mode)) {
    if (fd >= 0)
      close(fd);
    fail(res, 404, "not_found", "There is no such picture or video now.");
    return;
  }
  const long long size = static_cast<long long>(st.st_size);
  long long first = 0, last = size - 1;
  const auto range = req.headers.find("range");
  switch (rules::parse_range(range == req.headers.end() ? "" : range->second, size,
                             &first, &last)) {
  case rules::Range::Unsatisfiable:
    close(fd);
    fail(res, 416, "range_not_satisfiable", "Ask for one byte range inside the file.");
    res.headers.emplace_back("Content-Range", "bytes */" + std::to_string(size));
    return;
  case rules::Range::Part:
    res.status = 206;
    res.headers.emplace_back("Content-Range", "bytes " + std::to_string(first) + "-" +
                                                  std::to_string(last) + "/" +
                                                  std::to_string(size));
    break;
  case rules::Range::Whole:
    break;
  }
  res.content_type = rules::media_type(path);
  res.headers.emplace_back("Accept-Ranges", "bytes");
  res.headers.emplace_back("Cache-Control", "private, max-age=3600");
  res.file_fd = fd;
  res.file_offset = first;
  res.file_length = last - first + 1;
}

/* ---- look --------------------------------------------------------------- */

void get_look(Request &, Response &res) {
  cJSON *reply = nullptr;
  if (!bridge_json(res, "look.get", nullptr, kTimeoutMs, &reply))
    return;
  Json look = json(reply);
  cJSON *data = cJSON_CreateObject();

  const cJSON *shown = onion_cjson::item(look.get(), "background");
  const char *shown_path = onion_cjson::string_item(shown, "path", "");
  cJSON *background = cJSON_AddObjectToObject(data, "background");
  struct stat st {};
  const std::string path = checked(shown_path, Use::Background, &st);
  cJSON_AddStringToObject(background, "kind",
                          path.empty() ? "none"
                                       : onion_cjson::string_item(shown, "kind", "none"));
  add_url(background, "url", shown_path, Use::Background, "/api/v1/console/look/background");
  if (path.empty())
    cJSON_AddNullToObject(background, "type");
  else
    cJSON_AddStringToObject(background, "type", rules::media_type(path));

  cJSON *particles = cJSON_DetachItemFromObjectCaseSensitive(look.get(), "particles");
  if (!cJSON_IsObject(particles)) {
    cJSON_Delete(particles);
    particles = cJSON_CreateObject();
    cJSON_AddBoolToObject(particles, "enabled", false);
  }
  Json textures = json(cJSON_DetachItemFromObjectCaseSensitive(particles, "textures"));
  cJSON *urls = cJSON_AddArrayToObject(particles, "image_urls");
  cJSON *named = cJSON_AddArrayToObject(particles, "textures"); /* the preset names them */
  int index = 0;
  const cJSON *texture = nullptr;
  cJSON_ArrayForEach(texture, textures.get()) {
    struct stat tst {};
    const std::string file =
        checked(cJSON_IsString(texture) ? texture->valuestring : nullptr, Use::Particle, &tst);
    if (!file.empty()) {
      const std::string url = "/api/v1/console/look/particles/" + std::to_string(index) +
                              "?v=" + stamp(file, tst);
      cJSON_AddItemToArray(urls, cJSON_CreateString(url.c_str()));
      cJSON *item = cJSON_CreateObject();
      cJSON_AddStringToObject(item, "name", file.substr(file.rfind('/') + 1).c_str());
      cJSON_AddStringToObject(item, "url", url.c_str());
      cJSON_AddItemToArray(named, item);
    }
    ++index;
  }
  cJSON_AddItemToObject(data, "particles", particles);
  /* Themes r4: the console's clock (12/24-hour, our own clock's settings)
     and whether our icon is in the top bar, as ShellUI reports them */
  cJSON *clock = cJSON_DetachItemFromObjectCaseSensitive(look.get(), "clock");
  /* (util's libc has no zone: ShellUI's clock.utc_offset gives it) */
  const cJSON *zone = onion_cjson::item(clock, "utc_offset");
  const bool zoned = cJSON_IsNumber(zone) && zone->valuedouble >= -720 && zone->valuedouble <= 840;
  const double offset = zoned ? zone->valuedouble : 0;
  if (cJSON_IsObject(clock))
    cJSON_AddItemToObject(data, "clock", clock);
  else
    cJSON_Delete(clock);
  cJSON_AddBoolToObject(data, "hen_icon",
                        cJSON_IsTrue(onion_cjson::item(look.get(), "hen_icon")));
  /* round 5: the font the console's text is drawn with now (only its file name) */
  const cJSON *font = onion_cjson::item(look.get(), "font");
  if (cJSON_IsObject(font)) {
    cJSON *f = cJSON_AddObjectToObject(data, "font");
    cJSON_AddBoolToObject(f, "custom", cJSON_IsTrue(onion_cjson::item(font, "custom")));
    cJSON_AddStringToObject(f, "file", std::string(onion_cjson::string_item(font, "file", "")).substr(0, 128).c_str());
  }
  /* the console's own clock (its time and zone), so the editor's clocks show
     what the TV shows even when the console's time differs from the phone's */
  cJSON *at = cJSON_AddObjectToObject(data, "time");
  cJSON_AddNumberToObject(at, "epoch", static_cast<double>(time(nullptr)));
  if (zoned)
    cJSON_AddNumberToObject(at, "offset", offset);
  ok(res, data);
}

void get_background(Request &req, Response &res) {
  cJSON *reply = nullptr;
  if (!bridge_json(res, "look.get", nullptr, kTimeoutMs, &reply))
    return;
  Json look = json(reply);
  struct stat st {};
  serve_file(req, res,
             checked(onion_cjson::string_item(onion_cjson::item(look.get(), "background"),
                                              "path", ""),
                     Use::Background, &st));
}

void get_particle(Request &req, Response &res) {
  const std::string &text = req.params["n"];
  char *end = nullptr;
  const long n = std::strtol(text.c_str(), &end, 10);
  if (text.empty() || text.size() > 3 || *end || n < 0) {
    fail(res, 400, "invalid_param", "Not a picture number.");
    return;
  }
  cJSON *reply = nullptr;
  if (!bridge_json(res, "look.get", nullptr, kTimeoutMs, &reply))
    return;
  Json look = json(reply);
  const cJSON *texture = cJSON_GetArrayItem(
      onion_cjson::item(onion_cjson::item(look.get(), "particles"), "textures"),
      static_cast<int>(n));
  struct stat st {};
  serve_file(req, res,
             checked(cJSON_IsString(texture) ? texture->valuestring : nullptr,
                     Use::Particle, &st));
}

/* ---- account -------------------------------------------------------------- */

void get_account(Request &req, Response &res) {
  if (!identity_allowed(req, res))
    return;
  cJSON *reply = nullptr;
  if (!bridge_json(res, "account.get", nullptr, kTimeoutMs, &reply))
    return;
  Json account = json(reply);
  cJSON *data = cJSON_CreateObject();
  cJSON_AddStringToObject(data, "name", onion_cjson::string_item(account.get(), "name", ""));
  cJSON_AddStringToObject(data, "system_name",
                          onion_cjson::string_item(account.get(), "system_name", ""));
  add_url(data, "avatar_url", onion_cjson::string_item(account.get(), "avatar", ""),
          Use::Avatar, "/api/v1/console/account/avatar");
  cJSON_AddBoolToObject(data, "avatar_custom", onion_cjson::bool_item(account.get(), "custom"));
  ok(res, data);
}

void get_avatar(Request &req, Response &res) {
  if (!identity_allowed(req, res))
    return;
  cJSON *reply = nullptr;
  if (!bridge_json(res, "account.get", nullptr, kTimeoutMs, &reply))
    return;
  Json account = json(reply);
  struct stat st {};
  serve_file(req, res,
             checked(onion_cjson::string_item(account.get(), "avatar", ""), Use::Avatar, &st));
}

void get_avatars(Request &req, Response &res) {
  if (!identity_allowed(req, res))
    return;
  cJSON *reply = nullptr;
  if (!bridge_json(res, "account.avatars", nullptr, kTimeoutMs, &reply))
    return;
  Json avatars = json(reply);
  cJSON *data = cJSON_CreateObject();
  const std::string chosen = onion_cjson::string_item(avatars.get(), "chosen", "");
  cJSON_AddStringToObject(data, "current",
                          chosen.empty() ? kDefaultAvatar
                                         : chosen.substr(chosen.rfind('/') + 1).c_str());
  cJSON *items = cJSON_AddArrayToObject(data, "items");
  cJSON *system = cJSON_CreateObject();
  cJSON_AddStringToObject(system, "id", kDefaultAvatar);
  cJSON_AddStringToObject(system, "name", "PS5 default");
  add_url(system, "url", onion_cjson::string_item(avatars.get(), "system", ""), Use::Avatar,
          std::string("/api/v1/console/account/avatars/") + kDefaultAvatar);
  cJSON_AddItemToArray(items, system);
  const cJSON *file = nullptr;
  cJSON_ArrayForEach(file, onion_cjson::item(avatars.get(), "files")) {
    if (!cJSON_IsString(file))
      continue;
    const std::string path = file->valuestring;
    const std::string name = path.substr(path.rfind('/') + 1);
    cJSON *item = cJSON_CreateObject();
    cJSON_AddStringToObject(item, "id", name.c_str());
    cJSON_AddStringToObject(item, "name", name.c_str());
    add_url(item, "url", path.c_str(), Use::Avatar,
            "/api/v1/console/account/avatars/" + rules::url_segment(name));
    const std::string ext = media_rules::extension(name);
    cJSON_AddBoolToObject(item, "animated", ext == ".gif" || ext == ".webp");
    cJSON_AddItemToArray(items, item);
  }
  ok(res, data);
}

/* One choice's picture: a file of the avatars folder by name, or the
   system's own picture for "default". */
void get_avatar_choice(Request &req, Response &res) {
  if (!identity_allowed(req, res))
    return;
  std::string id;
  if (!text_param(req, res, "id", &id, media_rules::kMaxNameLength))
    return;
  struct stat st {};
  if (id != kDefaultAvatar) {
    const std::string path = std::string(media_rules::find_kind("avatar")->folder) + "/" + id;
    serve_file(req, res, rules::allowed(path, Use::Avatar) ? path : std::string());
    return;
  }
  cJSON *reply = nullptr;
  if (!bridge_json(res, "account.get", nullptr, kTimeoutMs, &reply))
    return;
  Json account = json(reply);
  serve_file(req, res,
             checked(onion_cjson::string_item(account.get(), "system_avatar", ""),
                     Use::Avatar, &st));
}

/* {"id": "default" | "<file name>"}: through the Shell Menu's avatar rows. */
void put_avatar(Request &req, Response &res) {
  if (req.device_trusted && !req.approved) {
    fail(res, 403, "approval_required", "Approve this device on your PS5 first.");
    return;
  }
  if (!identity_allowed(req, res))
    return;
  Json body = json_body(req, res);
  if (!body)
    return;
  const cJSON *id = onion_cjson::item(body.get(), "id");
  if (!cJSON_IsString(id) || !id->valuestring[0] ||
      std::strlen(id->valuestring) > media_rules::kMaxNameLength) {
    fail(res, 400, "invalid_value", "id must be \"default\" or an avatar file name.");
    return;
  }
  cJSON *args = cJSON_CreateObject();
  cJSON_AddStringToObject(args, "name",
                          std::string(id->valuestring) == kDefaultAvatar ? "" : id->valuestring);
  cJSON_AddBoolToObject(args, "trusted", trusted(req));
  cJSON *reply = nullptr;
  if (!bridge_json(res, "account.set_avatar", args, 5000, &reply))
    return;
  cJSON_Delete(reply);
  get_account(req, res);
}

} // namespace

void register_look() {
  route(Method::Get, "/api/v1/console/look", Authed, get_look);
  route(Method::Get, "/api/v1/console/look/background", Authed, get_background);
  route(Method::Get, "/api/v1/console/look/particles/{n}", Authed, get_particle);
  route(Method::Get, "/api/v1/console/account", Authed, get_account);
  route(Method::Get, "/api/v1/console/account/avatar", Authed, get_avatar);
  route(Method::Put, "/api/v1/console/account/avatar", Authed | Mutating, put_avatar);
  route(Method::Get, "/api/v1/console/account/avatars", Authed, get_avatars);
  route(Method::Get, "/api/v1/console/account/avatars/{id}", Authed, get_avatar_choice);
}

} // namespace web::api
