/* /api/v1/cheats: the games with cheat files, a game's cheats, and turning
   one on or off in the running game. The list and the toggle are util's own
   CheatService, the one the TV's in-game cheats menu reaches over IPC, so
   both share the one live session; ShellUI only names the running game's
   process (op apps.process), as it does for its menu.
   /api/v1/cheats/sync: the Toolbox's "Download cheats", the same
   CheatSyncService call as its IPC (default catalog and mirror). The TV
   shows the usual start/done notifications. */
#include "api_common.hpp"
#include "cheats/cheat_service.hpp"
#include "cheats/sync/cheat_sync_service.hpp"
#include "common_utils.h"
#include "connect/api.hpp"
#include "connect/bridge.hpp"
#include "remote_apps.hpp"
#include "remote_cheats.hpp"
#include "util_platform.h"

#include <dirent.h>
#include <mutex>
#include <sys/stat.h>

namespace web::api {
namespace {

/* The cheats folder's games, rebuilt when the folder changes (a download
   adds or removes files and so moves the folder's mtime). */
struct Folder {
  std::mutex mu;
  bool scanned = false;
  time_t mtime = 0;
  long mtime_ns = 0;
  remote_cheats::Index index;
};
Folder folder;

remote_cheats::Index cheat_index() {
  struct stat st {};
  std::lock_guard<std::mutex> lock(folder.mu);
  if (stat(ONION_CHEATS_DIR, &st) != 0) {
    folder.scanned = false;
    folder.index.clear();
    return {};
  }
  if (folder.scanned && folder.mtime == st.st_mtim.tv_sec && folder.mtime_ns == st.st_mtim.tv_nsec)
    return folder.index;
  std::vector<std::string> names;
  if (DIR *dir = opendir(ONION_CHEATS_DIR)) {
    while (const dirent *e = readdir(dir))
      names.emplace_back(e->d_name);
    closedir(dir);
  }
  folder.index = remote_cheats::index(names);
  folder.mtime = st.st_mtim.tv_sec;
  folder.mtime_ns = st.st_mtim.tv_nsec;
  folder.scanned = true;
  return folder.index;
}

/* The installed version the way the TV menu resolves it ("" unknown). */
std::string installed_version(const std::string &id) {
  char version[32] = {};
  return util_resolve_game_version(id.c_str(), version, sizeof(version)) == 0 ? version : "";
}

cJSON *strings(const std::vector<std::string> &list) {
  cJSON *out = cJSON_CreateArray();
  for (const std::string &s : list)
    cJSON_AddItemToArray(out, cJSON_CreateString(s.c_str()));
  return out;
}

void add_text_or_null(cJSON *o, const char *key, const std::string &value) {
  if (value.empty())
    cJSON_AddNullToObject(o, key);
  else
    cJSON_AddStringToObject(o, key, value.c_str());
}

void list_games(Request &, Response &res) {
  const remote_cheats::Index index = cheat_index();
  const std::string running = running_title();
  cJSON *data = cJSON_CreateObject();
  cJSON *items = cJSON_AddArrayToObject(data, "items");
  cJSON *first = nullptr; /* the running game leads */
  for (const auto &[id, meta] : installed_titles()) {
    const auto found = index.find(id);
    if (found == index.end())
      continue;
    const std::string installed = installed_version(id);
    cJSON *o = cJSON_CreateObject();
    cJSON_AddStringToObject(o, "title_id", id.c_str());
    cJSON_AddStringToObject(o, "name", meta.title.empty() ? id.c_str() : meta.title.c_str());
    cJSON_AddStringToObject(o, "platform", meta.platform.c_str());
    cJSON_AddStringToObject(o, "icon", ("/api/v1/apps/" + id + "/icon").c_str());
    add_text_or_null(o, "version", installed);
    cJSON_AddItemToObject(o, "versions", strings(found->second.versions));
    cJSON_AddBoolToObject(o, "match",
                          remote_cheats::has_version(found->second, remote_cheats::version_token(installed)));
    cJSON_AddNumberToObject(o, "files", found->second.files);
    cJSON_AddBoolToObject(o, "running", id == running);
    if (id == running)
      first = o;
    else
      cJSON_AddItemToArray(items, o);
  }
  if (first)
    cJSON_InsertItemInArray(items, 0, first);
  add_text_or_null(data, "running", running);
  cJSON *collection = cJSON_AddObjectToObject(data, "collection");
  int files = 0;
  for (const auto &entry : index)
    files += entry.second.files;
  cJSON_AddNumberToObject(collection, "titles", static_cast<double>(index.size()));
  cJSON_AddNumberToObject(collection, "files", files);
  ok(res, data);
}

/* The running game's process from ShellUI; false with @why otherwise. */
bool running_process(onion::cheats::ProcessIdentity &out, std::string &title_id, std::string &why) {
  std::string reply;
  if (!bridge_call("apps.process", "{}", reply, 3000)) {
    why = reply == "not_running" || reply == "no_process" ? reply : "shellui_unavailable";
    return false;
  }
  Json root = json(onion_cjson::parse_exact(reply.data(), reply.size()));
  title_id = onion_cjson::string_item(root.get(), "title_id", "");
  out.pid = onion_cjson::int_item(root.get(), "pid", 0);
  out.appid = onion_cjson::int_item(root.get(), "app_id", 0);
  out.process_name = onion_cjson::string_item(root.get(), "process", "");
  out.session_generation = std::strtoull(onion_cjson::string_item(root.get(), "generation", "0"), nullptr, 10);
  if (!out.valid()) {
    why = "no_process";
    return false;
  }
  return true;
}

/* GET /cheats/{title_id}[?version=]: the running game's live list (toggles
   work) when the shown version is the installed one, else the files read
   only, with "reason" saying why. */
void get_game(Request &req, Response &res) {
  const std::string id = req.params["title_id"];
  if (!remote_apps::valid_title_id(id)) {
    fail(res, 400, "invalid_id", "Not a title id (4 capital letters and 5 digits).");
    return;
  }
  const remote_cheats::Index index = cheat_index();
  const auto found = index.find(id);
  if (found == index.end()) {
    fail(res, 404, "not_found", "There are no cheats for this game on the PS5.");
    return;
  }
  const auto q = req.query.find("version");
  const std::string installed = installed_version(id);
  const std::string token = remote_cheats::version_token(installed);
  const std::string shown =
      remote_cheats::pick(found->second, q == req.query.end() ? "" : q->second, token);

  onion::cheats::CheatRequest request;
  request.game = {id, shown};
  std::string reason, running_id;
  onion::cheats::ProcessIdentity process;
  const bool have = running_process(process, running_id, reason);
  const bool running = have && running_id == id;
  if (have && !running)
    reason = "not_running";
  else if (running && (token.empty() || shown != token))
    reason = "other_version";
  else if (running) {
    request.mode = onion::cheats::CheatViewMode::Runtime;
    request.game.version = installed; /* as the IPC passes it */
    request.process = process;
  }

  auto &service = onion::cheats::CheatService::instance();
  service.ensureDir();
  std::string list;
  if (service.exportListJson(request, list) < 0 && request.mode == onion::cheats::CheatViewMode::Runtime) {
    /* no file fits this process (process-scoped files): show them read only */
    reason = "no_match";
    request.mode = onion::cheats::CheatViewMode::Browse;
    request.game.version = shown;
    request.process.reset();
    list.clear();
    service.exportListJson(request, list);
  }
  int count = 0;
  cJSON *groups = list.empty() ? nullptr : remote_cheats::groups(list, &count);
  if (!groups) {
    fail(res, 422, "failed", "The cheat files of this game could not be read.");
    return;
  }
  const bool live = request.mode == onion::cheats::CheatViewMode::Runtime;
  onion_cjson::Root root(list);
  remote_apps::Meta meta;
  const bool is_installed = title_meta(id, &meta);
  const char *file_name = onion_cjson::string_item(root.get(), "name", "");

  cJSON *data = cJSON_CreateObject();
  cJSON_AddStringToObject(data, "title_id", id.c_str());
  cJSON_AddStringToObject(data, "name", is_installed && !meta.title.empty() ? meta.title.c_str()
                                        : file_name[0] ? file_name : id.c_str());
  cJSON_AddBoolToObject(data, "installed", is_installed);
  cJSON_AddStringToObject(data, "platform", is_installed ? meta.platform.c_str() : "");
  if (is_installed)
    cJSON_AddStringToObject(data, "icon", ("/api/v1/apps/" + id + "/icon").c_str());
  else
    cJSON_AddNullToObject(data, "icon");
  add_text_or_null(data, "installed_version", installed);
  cJSON_AddStringToObject(data, "version", shown.c_str());
  cJSON_AddItemToObject(data, "versions", strings(found->second.versions));
  cJSON_AddBoolToObject(data, "match", remote_cheats::has_version(found->second, token));
  cJSON_AddBoolToObject(data, "running", running);
  cJSON_AddBoolToObject(data, "live", live);
  add_text_or_null(data, "session", live ? onion_cjson::string_item(root.get(), "sessionId", "") : "");
  add_text_or_null(data, "reason", live ? "" : reason);
  cJSON_AddNumberToObject(data, "count", count);
  cJSON_AddItemToObject(data, "groups", groups);
  ok(res, data);
}

/* POST /cheats/{title_id}/toggle {"session","key","enabled"}: the TV menu's
   toggle (CheatService::toggle), only inside the live session GET gave. */
void toggle(Request &req, Response &res) {
  if (!remote_apps::valid_title_id(req.params["title_id"])) {
    fail(res, 400, "invalid_id", "Not a title id (4 capital letters and 5 digits).");
    return;
  }
  Json body = json_body(req, res);
  if (!body)
    return;
  const std::string session = onion_cjson::string_item(body.get(), "session", "");
  const std::string key = onion_cjson::string_item(body.get(), "key", "");
  const cJSON *enabled = onion_cjson::item(body.get(), "enabled");
  if (session.empty() || session.size() > 128 || !remote_cheats::valid_key(key) || !cJSON_IsBool(enabled)) {
    fail(res, 400, "invalid_value", "Send the session, the cheat's key and enabled true or false.");
    return;
  }
  std::string status;
  if (onion::cheats::CheatService::instance().toggle(session, key, cJSON_IsTrue(enabled), status) < 0) {
    /* a new game session, changed files or a refused write: the page
       reloads the list; the message is the console's own text */
    fail(res, 422, "failed", status.empty() ? "The cheat could not be changed; reload the list." : status.c_str());
    return;
  }
  changed("cheats");
  cJSON *data = cJSON_CreateObject();
  cJSON_AddStringToObject(data, "key", key.c_str());
  cJSON_AddBoolToObject(data, "enabled", cJSON_IsTrue(enabled));
  cJSON_AddStringToObject(data, "status", status.c_str());
  ok(res, data);
}

using onion::cheats::sync::CheatSyncService;
using onion::cheats::sync::CheatSyncStatus;

const char *state_name(CheatSyncStatus::State state) {
  switch (state) {
  case CheatSyncStatus::State::Running:
    return "running";
  case CheatSyncStatus::State::Ok:
    return "ok";
  case CheatSyncStatus::State::Error:
    return "error";
  default:
    return "idle";
  }
}

void start(Request &, Response &res) {
  const auto result =
      CheatSyncService::instance().start(g_settings.snapshot(), nullptr, nullptr);
  if (result == CheatSyncService::StartResult::AlreadyRunning)
    fail(res, 409, "busy", "Cheats are already downloading.");
  else if (result == CheatSyncService::StartResult::Rejected)
    fail(res, 422, "failed", "The cheat download was refused.");
  else
    ok(res, cheats_json(CheatSyncService::instance().status()), 202);
}

} // namespace

/* Same fields as the Toolbox IPC's make_sync_status_json. */
cJSON *cheats_json(const CheatSyncStatus &s) {
  cJSON *out = cJSON_CreateObject();
  cJSON_AddNumberToObject(out, "task_id", s.task_id);
  cJSON_AddStringToObject(out, "state", state_name(s.state));
  cJSON_AddStringToObject(out, "phase", s.phase.c_str());
  cJSON_AddNumberToObject(out, "progress", s.progress_percent);
  cJSON_AddNumberToObject(out, "completed", static_cast<double>(s.completed));
  cJSON_AddNumberToObject(out, "total", static_cast<double>(s.total));
  cJSON_AddStringToObject(out, "error", s.error.c_str());
  cJSON_AddStringToObject(
      out, "mirror",
      s.mirror == onion::cheats::sync::CheatMirrorId::Cnb ? "cnb" : "github");
  cJSON_AddStringToObject(out, "catalog", s.catalog_id.c_str());
  return out;
}

void register_cheats() {
  route(Method::Get, "/api/v1/cheats", Authed, list_games);
  route(Method::Get, "/api/v1/cheats/{title_id}", Authed, get_game);
  /* No TV approval: the in-game menu needs none either, and the approval
     dialog waits for Home, which a running game hides. */
  route(Method::Post, "/api/v1/cheats/{title_id}/toggle", Authed | Mutating, toggle);
  route(Method::Get, "/api/v1/cheats/sync", Authed, [](Request &, Response &res) {
    ok(res, cheats_json(CheatSyncService::instance().status()));
  });
  route(Method::Post, "/api/v1/cheats/sync", Authed | Mutating, start);
  route(Method::Delete, "/api/v1/cheats/sync/tasks/{id}", Authed | Mutating,
        [](Request &req, Response &res) {
          uint32_t id;
          if (!task_param(req, res, CheatSyncService::instance().status().task_id,
                          &id))
            return;
          if (!CheatSyncService::instance().cancel(id)) {
            fail(res, 409, "not_running", "This task is not running.");
            return;
          }
          ok(res, cheats_json(CheatSyncService::instance().status()));
        });
}

} // namespace web::api
