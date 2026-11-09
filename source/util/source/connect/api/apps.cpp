/* /api/v1/apps: the installed games and apps, their icons, and starting or
   closing one. util reads the title files itself (read only); starting and
   closing run in ShellUI (ops apps.launch / apps.close), since util lost the
   SystemService rights with PTRACE_AUTHID. Title ids only, never paths. */
#include "api_common.hpp"
#include "connect/api.hpp"
#include "connect/bridge.hpp"
#include "connect/presence.hpp"
#include "remote_apps.hpp"
#include "util_platform.h"

#include <onion/distribution.h>

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <dirent.h>
#include <fcntl.h>
#include <initializer_list>
#include <mutex>
#include <pthread.h>
#include <set>
#include <string>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

namespace web::api {
namespace {

constexpr const char *kTitleRoots[] = {"/user/app", "/user/appmeta", "/user/appmeta/external"};
constexpr const char *kHiddenFile = ONION_DIST_USER_DATA_ROOT "/hidden_apps.json";
constexpr size_t kMaxParam = 256 * 1024;

struct App {
  std::string id, location;
  remote_apps::Meta meta;
  long long size = -1; /* app.pkg of an internal install; -1 unknown */
};

struct Library {
  std::mutex mu;
  bool scanned = false;
  time_t stamps[3] = {}; /* mtimes of kTitleRoots: a title came or went */
  time_t scanned_at = 0;
  std::vector<App> apps;
};
Library library;

struct Running {
  std::string title_id; /* "" = nothing runs */
  int app_id = -1;
};

bool read_file(const std::string &path, size_t max, std::string &out) {
  char *buf = nullptr;
  size_t size = 0;
  if (util_file_read_alloc(path.c_str(), &buf, &size, max) < 0)
    return false;
  out.assign(buf, size);
  std::free(buf);
  return true;
}

bool exists(const std::string &path, struct stat *st = nullptr) {
  struct stat s {};
  const bool found = stat(path.c_str(), &s) == 0;
  if (st)
    *st = s;
  return found;
}

/* Where the system keeps a title's param file and icon, first wins. */
std::vector<std::string> meta_dirs(const std::string &id) {
  return {"/user/appmeta/" + id, "/user/appmeta/external/" + id,
          "/system_data/priv/appmeta/" + id, "/user/app/" + id + "/sce_sys"};
}

/* PS4 titles have a param.sfo ({KEY: value}), PS5 ones a param.json. */
cJSON *read_param(const std::string &id, bool *ps4) {
  std::string text;
  for (const std::string &dir : meta_dirs(id))
    if (read_file(dir + "/param.sfo", kMaxParam, text))
      if (cJSON *sfo = remote_apps::sfo_json(text)) {
        *ps4 = true;
        return sfo;
      }
  for (const std::string &dir : meta_dirs(id))
    if (read_file(dir + "/param.json", kMaxParam, text))
      if (cJSON *param = remote_apps::param_json(text)) {
        *ps4 = false;
        return param;
      }
  return nullptr;
}

bool read_app(const std::string &id, App &app) {
  if (!title_meta(id, &app.meta))
    return false;
  app.id = id;
  struct stat st {};
  const std::string dir = "/user/app/" + id;
  app.location = exists(dir + "/mount.lnk") ? "dump" : exists(dir) ? "internal" : "external";
  app.size = exists(dir + "/app.pkg", &st) && S_ISREG(st.st_mode) ? st.st_size : -1;
  return true;
}

std::string lower(std::string s) {
  for (char &c : s)
    c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return s;
}

/* Rescans when asked or when a title folder changed. Caller holds library.mu. */
void refresh_locked(bool force) {
  time_t stamps[3] = {};
  for (size_t i = 0; i < 3; ++i) {
    struct stat st {};
    stamps[i] = exists(kTitleRoots[i], &st) ? st.st_mtime : 0;
  }
  if (!force && library.scanned && std::equal(stamps, stamps + 3, library.stamps))
    return;
  std::set<std::string> ids;
  for (const char *root : kTitleRoots)
    if (DIR *dir = opendir(root)) {
      while (dirent *e = readdir(dir))
        if (remote_apps::valid_title_id(e->d_name))
          ids.insert(e->d_name);
      closedir(dir);
    }
  std::vector<App> apps;
  for (const std::string &id : ids) {
    App app;
    if (read_app(id, app))
      apps.push_back(std::move(app));
  }
  std::sort(apps.begin(), apps.end(), [](const App &a, const App &b) {
    return lower(a.meta.title) < lower(b.meta.title);
  });
  library.apps = std::move(apps);
  std::copy(stamps, stamps + 3, library.stamps);
  library.scanned = true;
  library.scanned_at = time(nullptr);
}

/* The Home menu's hidden apps (ShellUI owns the file; read only here). */
std::set<std::string> hidden_titles() {
  std::set<std::string> out;
  std::string text;
  if (!read_file(kHiddenFile, 64 * 1024, text))
    return out;
  Json root = json(onion_cjson::parse_exact(text.data(), text.size()));
  const cJSON *id = nullptr;
  cJSON_ArrayForEach(id, onion_cjson::item(root.get(), "hidden"))
    if (cJSON_IsString(id) && id->valuestring)
      out.insert(id->valuestring);
  return out;
}

/* ShellUI knows for sure; util's own lookup when ShellUI is not attached. */
Running running_now() {
  Running r;
  std::string reply;
  if (bridge_connected() && bridge_call("apps.running", "{}", reply, 1500)) {
    Json root = json(onion_cjson::parse_exact(reply.data(), reply.size()));
    r.title_id = onion_cjson::string_item(root.get(), "title_id", "");
    r.app_id = onion_cjson::int_item(root.get(), "app_id", -1);
    return r;
  }
  game_context_t game{};
  if (util_get_running_bigapp(&game) == 0 && game.title_id[0]) {
    r.title_id = game.title_id;
    r.app_id = game.appid;
  }
  return r;
}

cJSON *running_json(const Running &r) {
  if (r.title_id.empty())
    return cJSON_CreateNull();
  cJSON *o = cJSON_CreateObject();
  cJSON_AddStringToObject(o, "title_id", r.title_id.c_str());
  cJSON_AddNumberToObject(o, "app_id", r.app_id);
  return o;
}

cJSON *app_json(const App &a, const std::set<std::string> &hidden, const Running &r) {
  cJSON *o = cJSON_CreateObject();
  cJSON_AddStringToObject(o, "title_id", a.id.c_str());
  cJSON_AddStringToObject(o, "title", a.meta.title.c_str());
  cJSON_AddStringToObject(o, "content_id", a.meta.content_id.c_str());
  cJSON_AddStringToObject(o, "version", a.meta.version.c_str());
  cJSON_AddStringToObject(o, "platform", a.meta.platform.c_str());
  cJSON_AddStringToObject(o, "category", a.meta.category.c_str());
  cJSON_AddStringToObject(o, "location", a.location.c_str());
  if (a.size >= 0)
    cJSON_AddNumberToObject(o, "size", static_cast<double>(a.size));
  else
    cJSON_AddNullToObject(o, "size");
  cJSON_AddBoolToObject(o, "hidden", hidden.count(a.id) > 0);
  cJSON_AddBoolToObject(o, "running", r.title_id == a.id);
  cJSON_AddStringToObject(o, "icon", ("/api/v1/apps/" + a.id + "/icon").c_str());
  return o;
}

/* {title_id} of the path, 400 invalid_id unless it is one. */
bool title_param(const Request &req, Response &res, std::string *id) {
  const auto it = req.params.find("title_id");
  if (it == req.params.end() || !remote_apps::valid_title_id(it->second)) {
    fail(res, 400, "invalid_id", "Not a title id (4 capital letters and 5 digits).");
    return false;
  }
  *id = it->second;
  return true;
}

/* The installed title {title_id}; else answers 400 or 404. */
bool find_app(const Request &req, Response &res, App *out) {
  std::string id;
  if (!title_param(req, res, &id))
    return false;
  std::lock_guard<std::mutex> lock(library.mu);
  refresh_locked(false);
  for (const App &a : library.apps)
    if (a.id == id) {
      *out = a;
      return true;
    }
  fail(res, 404, "not_found", "That title is not installed.");
  return false;
}

void list_apps(Request &req, Response &res) {
  const auto q = req.query.find("refresh");
  const bool force = q != req.query.end() && q->second == "1";
  const std::set<std::string> hidden = hidden_titles();
  const Running r = running_now();
  cJSON *data = cJSON_CreateObject();
  cJSON *items = cJSON_AddArrayToObject(data, "items");
  {
    std::lock_guard<std::mutex> lock(library.mu);
    refresh_locked(force);
    for (const App &a : library.apps)
      cJSON_AddItemToArray(items, app_json(a, hidden, r));
    cJSON_AddNumberToObject(data, "scanned_at", static_cast<double>(library.scanned_at));
  }
  cJSON_AddItemToObject(data, "running", running_json(r));
  ok(res, data);
}

void get_app(Request &req, Response &res) {
  App app;
  if (!find_app(req, res, &app))
    return;
  const std::string &id = app.id;
  cJSON *data = app_json(app, hidden_titles(), running_now());
  bool ps4 = false;
  cJSON *param = read_param(id, &ps4);
  cJSON_AddItemToObject(data, "param", param ? param : cJSON_CreateNull());
  struct stat st {};
  if (exists("/user/patch/" + id + "/patch.pkg", &st) && S_ISREG(st.st_mode)) {
    cJSON *patch = cJSON_AddObjectToObject(data, "patch");
    cJSON_AddNumberToObject(patch, "size", static_cast<double>(st.st_size));
  } else {
    cJSON_AddNullToObject(data, "patch");
  }
  /* A dump names the folder it is mounted from. */
  std::string link;
  if (read_file("/user/app/" + id + "/mount.lnk", 1024, link)) {
    link.resize(strnlen(link.c_str(), link.size()));
    while (!link.empty() && std::isspace(static_cast<unsigned char>(link.back())))
      link.pop_back();
  }
  if (!link.empty() && link[0] == '/')
    cJSON_AddStringToObject(data, "mount_path", link.c_str());
  else
    cJSON_AddNullToObject(data, "mount_path");
  ok(res, data);
}

/* One of a title's pictures, first file found in the meta dirs, streamed with
   the icon's caching (ETag = mtime-size). names is a fixed allow-list. */
void send_picture(Request &req, Response &res, std::initializer_list<const char *> names,
                  const char *missing) {
  std::string id;
  if (!title_param(req, res, &id))
    return;
  for (const char *name : names)
    for (const std::string &dir : meta_dirs(id)) {
      const std::string path = dir + "/" + name;
      const int fd = open(path.c_str(), O_RDONLY);
      struct stat st {};
      if (fd < 0)
        continue;
      if (fstat(fd, &st) != 0 || !S_ISREG(st.st_mode)) {
        close(fd);
        continue;
      }
      const std::string etag = "\"" + std::to_string(static_cast<long long>(st.st_mtime)) +
                               "-" + std::to_string(static_cast<long long>(st.st_size)) + "\"";
      res.headers.emplace_back("Cache-Control", "private, max-age=3600");
      res.headers.emplace_back("ETag", etag);
      const auto inm = req.headers.find("if-none-match");
      if (inm != req.headers.end() && inm->second.find(etag) != std::string::npos) {
        close(fd);
        res.status = 304;
        res.content_type.clear();
        return;
      }
      res.status = 200;
      res.content_type = "image/png";
      res.file_fd = fd;
      res.file_length = static_cast<long long>(st.st_size);
      return;
    }
  fail(res, 404, "not_found", missing);
}

void get_icon(Request &req, Response &res) {
  send_picture(req, res, {"icon0.png"}, "This title has no icon.");
}

/* The game's background art: PS4 titles keep it in pic1 (pic0 is often the
   same with the logo), PS5 titles only ship pic0.png. */
void get_background(Request &req, Response &res) {
  send_picture(req, res, {"pic1.png", "pic0.png"}, "This title has no background picture.");
}

void launch(Request &req, Response &res) {
  App app;
  if (!find_app(req, res, &app))
    return;
  cJSON *args = cJSON_CreateObject();
  cJSON_AddStringToObject(args, "title_id", app.id.c_str());
  cJSON *data = nullptr;
  /* a game takes a few seconds to come up */
  if (!bridge_json(res, "apps.launch", args, 15000, &data))
    return;
  ok(res, data, cJSON_IsTrue(onion_cjson::item(data, "already_running")) ? 200 : 202);
}

void close_app(Request &req, Response &res) {
  std::string id;
  if (req.params.count("title_id") && !title_param(req, res, &id))
    return;
  cJSON *args = cJSON_CreateObject();
  if (!id.empty())
    cJSON_AddStringToObject(args, "title_id", id.c_str());
  bridge_answer(res, "apps.close", args, 10000);
}

/* SSE `app` when the running game or app changes, polled once a second
   while a page listens. */
void *ticker(void *) {
  std::string last;
  for (;;) {
    sleep(1);
    if (sse_stream_count() <= 0) {
      last.clear();
      continue;
    }
    const Running r = running_now();
    presence_seen(r.title_id);
    const std::string key = r.title_id + ":" + std::to_string(r.app_id);
    if (key == last)
      continue;
    last = key;
    cJSON *o = cJSON_CreateObject();
    if (r.title_id.empty())
      cJSON_AddNullToObject(o, "title_id");
    else
      cJSON_AddStringToObject(o, "title_id", r.title_id.c_str());
    cJSON_AddNumberToObject(o, "app_id", r.title_id.empty() ? -1 : r.app_id);
    cJSON_AddBoolToObject(o, "running", !r.title_id.empty());
    sse_broadcast("app", onion_cjson::print_owned(o));
  }
  return nullptr;
}

} // namespace

std::string running_title() { return running_now().title_id; }

std::vector<std::pair<std::string, remote_apps::Meta>> installed_titles() {
  std::vector<std::pair<std::string, remote_apps::Meta>> out;
  std::lock_guard<std::mutex> lock(library.mu);
  refresh_locked(false);
  for (const App &a : library.apps)
    out.emplace_back(a.id, a.meta);
  return out;
}

bool title_meta(const std::string &id, remote_apps::Meta *meta) {
  bool ps4 = false;
  Json param = json(read_param(id, &ps4));
  if (!param)
    return false;
  *meta = ps4 ? remote_apps::meta_from_sfo(id, param.get())
              : remote_apps::meta_from_param(id, param.get());
  return true;
}

void register_apps() {
  route(Method::Get, "/api/v1/apps", Authed, list_apps);
  route(Method::Get, "/api/v1/apps/{title_id}", Authed, get_app);
  route(Method::Get, "/api/v1/apps/{title_id}/icon", Authed, get_icon);
  route(Method::Get, "/api/v1/apps/{title_id}/background", Authed, get_background);
  /* Dangerous: a title may be a homebrew package (any code), a start takes
     over the TV and a close loses the player's unsaved game. */
  route(Method::Post, "/api/v1/apps/{title_id}/launch", Authed | Mutating | Dangerous, launch);
  route(Method::Post, "/api/v1/apps/running/close", Authed | Mutating | Dangerous, close_app);
  route(Method::Post, "/api/v1/apps/{title_id}/close", Authed | Mutating | Dangerous, close_app);
  pthread_t thread;
  if (pthread_create(&thread, nullptr, ticker, nullptr) == 0)
    pthread_detach(thread);
}

} // namespace web::api
