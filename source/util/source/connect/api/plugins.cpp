/* /api/v1/plugins and /api/v1/sprx: the crit daemon's managers, through the
   same IPC calls the Toolbox makes (by id only; no paths from the web), and
   the per-game plugin folders the daemon loads from at game start. */
#include "api_common.hpp"
#include "connect/api.hpp"

#include <onion/ipc_client.hpp>
#include <onion/plugin_folder.hpp>

#include <algorithm>
#include <dirent.h>
#include <string>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

namespace web::api {
namespace {

IPC_Client &crit() { return IPC_Client::getInstance(false); }

void daemon_failed(Response &res) {
  fail(res, 502, "daemon_failed", "The HEN daemon refused or is not running.");
}

void list_plugins(Request &, Response &res) {
  std::vector<PluginInventoryItem> plugins;
  if (!crit().ListPlugins(plugins)) {
    daemon_failed(res);
    return;
  }
  cJSON *data = cJSON_CreateArray();
  for (const auto &p : plugins) {
    cJSON *item = cJSON_CreateObject();
    cJSON_AddStringToObject(item, "id", p.plugin_id.c_str());
    cJSON_AddStringToObject(item, "name", p.name.c_str());
    cJSON_AddStringToObject(item, "version", p.version.c_str());
    cJSON_AddBoolToObject(item, "running", p.running);
    cJSON_AddBoolToObject(item, "autostart", p.auto_start);
    cJSON_AddItemToArray(data, item);
  }
  ok(res, data);
}

/* Runs one plugin operation and answers the fresh list. */
template <typename Op> void plugin_op(Request &req, Response &res, Op op) {
  std::string id;
  if (!text_param(req, res, "id", &id))
    return;
  if (!op(id)) {
    daemon_failed(res);
    return;
  }
  changed("plugins");
  list_plugins(req, res);
}

void patch_plugin(Request &req, Response &res) {
  Json body = json_body(req, res);
  if (!body)
    return;
  const cJSON *autostart = onion_cjson::item(body.get(), "autostart");
  if (!cJSON_IsBool(autostart)) {
    fail(res, 400, "invalid_value", "Send {\"autostart\": true|false}.");
    return;
  }
  const bool on = cJSON_IsTrue(autostart);
  if (on && !require_trusted(req, res))
    return;
  plugin_op(req, res, [on](const std::string &id) {
    return crit().SetPluginAutoStart(id, on);
  });
}

void list_sprx(Request &, Response &res) {
  std::vector<SprxInventoryItem> sprx;
  if (!crit().ListSprx(sprx)) {
    daemon_failed(res);
    return;
  }
  cJSON *data = cJSON_CreateArray();
  for (const auto &s : sprx) {
    cJSON *item = cJSON_CreateObject();
    cJSON_AddStringToObject(item, "id", s.id.c_str());
    cJSON_AddStringToObject(item, "path", s.path.c_str());
    cJSON_AddBoolToObject(item, "enabled", s.enabled);
    cJSON_AddBoolToObject(item, "autostart", s.auto_start);
    cJSON_AddNumberToObject(item, "priority", s.priority);
    cJSON_AddBoolToObject(item, "loaded", s.loaded_for_current_target);
    cJSON *titles = cJSON_AddArrayToObject(item, "titles");
    for (const auto &t : s.titles)
      cJSON_AddItemToArray(titles, cJSON_CreateString(t.c_str()));
    cJSON *prefixes = cJSON_AddArrayToObject(item, "prefixes");
    for (const auto &t : s.prefixes)
      cJSON_AddItemToArray(prefixes, cJSON_CreateString(t.c_str()));
    cJSON_AddStringToObject(item, "source", s.source.c_str());
    cJSON_AddStringToObject(item, "error", s.error.c_str());
    cJSON_AddItemToArray(data, item);
  }
  ok(res, data);
}

const char *kind_text(onion::pluginloader::Kind kind) {
  switch (kind) {
  case onion::pluginloader::Kind::Sprx: return "sprx";
  case onion::pluginloader::Kind::Prx: return "prx";
  case onion::pluginloader::Kind::Elf: return "elf";
  }
  return "";
}

/* Every plugin file of every folder (the daemon's config.ini/status.ini are
   not plugins and stay out). */
void list_folders(Request &, Response &res) {
  struct Item {
    std::string title, name, kind;
    long long size;
  };
  std::vector<Item> items;
  if (DIR *root = opendir(kPluginFolders)) {
    while (const dirent *folder = readdir(root)) {
      const std::string title = folder->d_name;
      if (title != onion::pluginloader::kAllFolder &&
          !onion::pluginloader::valid_title(title))
        continue;
      DIR *dir = opendir((std::string(kPluginFolders) + "/" + title).c_str());
      if (!dir)
        continue;
      while (const dirent *file = readdir(dir)) {
        onion::pluginloader::Kind kind{};
        struct stat st {};
        const std::string path = std::string(kPluginFolders) + "/" + title + "/" + file->d_name;
        if (items.size() < 512 && onion::pluginloader::plugin_kind(file->d_name, &kind) &&
            stat(path.c_str(), &st) == 0 && S_ISREG(st.st_mode))
          items.push_back({title, file->d_name, kind_text(kind), static_cast<long long>(st.st_size)});
      }
      closedir(dir);
    }
    closedir(root);
  }
  std::sort(items.begin(), items.end(), [](const Item &a, const Item &b) {
    return a.title != b.title ? a.title < b.title : a.name < b.name;
  });
  cJSON *data = cJSON_CreateObject();
  cJSON *list = cJSON_AddArrayToObject(data, "items");
  for (const Item &i : items) {
    cJSON *item = cJSON_CreateObject();
    cJSON_AddStringToObject(item, "title", i.title.c_str());
    cJSON_AddStringToObject(item, "name", i.name.c_str());
    cJSON_AddStringToObject(item, "kind", i.kind.c_str());
    cJSON_AddNumberToObject(item, "size", static_cast<double>(i.size));
    cJSON_AddItemToArray(list, item);
  }
  ok(res, data);
}

void delete_folder_file(Request &req, Response &res) {
  std::string title, name;
  if (!text_param(req, res, "title", &title) || !text_param(req, res, "name", &name, 255))
    return;
  onion::pluginloader::Kind kind{};
  if ((title != onion::pluginloader::kAllFolder && !onion::pluginloader::valid_title(title)) ||
      !onion::pluginloader::plugin_kind(name, &kind)) {
    fail(res, 400, "invalid_param", "Not a plugin folder file.");
    return;
  }
  const std::string path = std::string(kPluginFolders) + "/" + title + "/" + name;
  struct stat st {};
  if (lstat(path.c_str(), &st) != 0 || !S_ISREG(st.st_mode)) {
    fail(res, 404, "not_found", "No such plugin file.");
    return;
  }
  if (unlink(path.c_str()) != 0) {
    fail(res, 500, "io", "The file could not be deleted.");
    return;
  }
  changed("sprx");
  list_folders(req, res);
}

template <typename Op> void sprx_op(Request &req, Response &res, Op op) {
  std::string id;
  if (!text_param(req, res, "id", &id, 256))
    return;
  if (!op(id)) {
    daemon_failed(res);
    return;
  }
  changed("sprx");
  list_sprx(req, res);
}

} // namespace

void register_plugins() {
  constexpr unsigned kDanger = Authed | Mutating | Dangerous;
  route(Method::Get, "/api/v1/plugins", Authed, list_plugins);
  route(Method::Post, "/api/v1/plugins", kDanger | Streamed, upload_plugin);
  route(Method::Post, "/api/v1/plugins/{id}/start", kDanger, [](Request &q, Response &r) {
    plugin_op(q, r, [](const std::string &id) { return crit().StartPlugin(id); });
  });
  route(Method::Post, "/api/v1/plugins/{id}/stop", kDanger, [](Request &q, Response &r) {
    plugin_op(q, r, [](const std::string &id) { return crit().StopPlugin(id); });
  });
  route(Method::Post, "/api/v1/plugins/{id}/reload", kDanger, [](Request &q, Response &r) {
    plugin_op(q, r, [](const std::string &id) { return crit().ReloadPlugin(id); });
  });
  route(Method::Patch, "/api/v1/plugins/{id}", Authed | Mutating, patch_plugin);
  route(Method::Delete, "/api/v1/plugins/{id}", kDanger, [](Request &q, Response &r) {
    plugin_op(q, r, [](const std::string &id) { return crit().DeletePlugin(id); });
  });

  route(Method::Get, "/api/v1/sprx", Authed, list_sprx);
  route(Method::Post, "/api/v1/sprx", kDanger | Streamed, upload_sprx);
  route(Method::Get, "/api/v1/sprx/folders", Authed, list_folders);
  route(Method::Delete, "/api/v1/sprx/folders/{title}/{name}", kDanger, delete_folder_file);
  route(Method::Patch, "/api/v1/sprx/{id}", Authed | Mutating, [](Request &q, Response &r) {
    Json body = json_body(q, r);
    if (!body)
      return;
    const cJSON *enabled = onion_cjson::item(body.get(), "enabled");
    if (!cJSON_IsBool(enabled)) {
      fail(r, 400, "invalid_value", "Send {\"enabled\": true|false}.");
      return;
    }
    const bool on = cJSON_IsTrue(enabled);
    if (on && !require_trusted(q, r))
      return;
    sprx_op(q, r, [on](const std::string &id) { return crit().SetSprxEnabled(id, on); });
  });
  route(Method::Delete, "/api/v1/sprx/{id}", kDanger, [](Request &q, Response &r) {
    sprx_op(q, r, [](const std::string &id) { return crit().DeleteSprx(id); });
  });
}

} // namespace web::api
