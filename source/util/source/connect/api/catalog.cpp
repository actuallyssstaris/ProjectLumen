/* /api/v1/catalog: Payload Center. The list is built from the cached
   catalogs like ShellUI's payload_center.cpp; refresh/install/cancel are the
   same payload_center::Service calls as the Toolbox's IPC. */
#include "api_common.hpp"
#include "connect/api.hpp"
#include "payload_center/payload_center_service.hpp"
#include "payload_center/payload_center_store.hpp"

#include <onion/payload_catalog.hpp>
#include <onion/payload_catalog_policy.hpp>
#include <onion/payload_identity.h>
#include <onion/payload_sources_json.hpp>

#include <cstdint>
#include <cstdlib>
#include <map>
#include <string>
#include <unistd.h>

namespace web::api {
namespace {

namespace catalog = onion::payload_catalog;
namespace center = onion::payload_center;

struct Installed {
  std::string identity, version, last_update;
  bool autostart = false;
};

const char *state_name(center::Status::State state) {
  switch (state) {
  case center::Status::State::Running:
    return "running";
  case center::Status::State::Ok:
    return "ok";
  case center::Status::State::Error:
    return "error";
  default:
    return "idle";
  }
}

} // namespace

/* Same shape as the Toolbox IPC's make_payload_status_json. */
cJSON *task_json(const center::Status &s) {
  cJSON *task = cJSON_CreateObject();
  cJSON_AddNumberToObject(task, "task_id", s.task_id);
  cJSON_AddStringToObject(task, "state", state_name(s.state));
  cJSON_AddStringToObject(task, "phase", s.phase.c_str());
  cJSON_AddNumberToObject(task, "progress", s.progress);
  cJSON_AddNumberToObject(task, "completed", static_cast<double>(s.completed));
  cJSON_AddNumberToObject(task, "total", static_cast<double>(s.total));
  cJSON_AddStringToObject(task, "error", s.error.c_str());
  cJSON_AddStringToObject(task, "item", s.item.c_str());
  cJSON_AddStringToObject(task, "identity", s.identity.c_str());
  return task;
}

namespace {

catalog::SourcesFile sources() {
  catalog::SourcesFile loaded;
  if (!catalog::load_sources_file(center::kSourcesPath, &loaded))
    loaded = catalog::default_sources();
  return loaded;
}

std::map<std::string, Installed> installed_by_key() {
  std::map<std::string, Installed> out;
  for (const std::string &path : center::list_payload_files()) {
    center::ItemMeta meta;
    char id[ONION_PAYLOAD_IDENTITY_SIZE] = {};
    if (!center::read_meta(path, &meta) || meta.match_key.empty() ||
        !onion_payload_identity_from_path(path.c_str(), id, sizeof(id)))
      continue;
    out[meta.match_key] = {id, meta.item_version, meta.last_update,
                           access((path + ".auto_start").c_str(), F_OK) == 0};
  }
  return out;
}

/* shortcut: the whole list in one reply (up to 8 sources x 4096 items); add
   paging if big catalogs make the page slow. */
void get_catalog(Request &, Response &res) {
  const auto installed = installed_by_key();
  cJSON *data = cJSON_CreateObject();
  cJSON *source_list = cJSON_AddArrayToObject(data, "sources");
  cJSON *items = cJSON_AddArrayToObject(data, "items");
  for (const catalog::Source &source : sources().sources) {
    const std::string source_id = catalog::source_hash8(source.url);
    std::string body;
    center::CacheStatus cache;
    const bool cached = center::read_catalog_cache(source.url, &body, &cache);
    cJSON *s = cJSON_CreateObject();
    cJSON_AddStringToObject(s, "id", source_id.c_str());
    cJSON_AddStringToObject(s, "name", source.name.c_str());
    cJSON_AddStringToObject(s, "url", source.url.c_str());
    cJSON_AddBoolToObject(s, "builtin", source.builtin);
    cJSON_AddNumberToObject(s, "fetched_at", cached ? static_cast<double>(cache.fetched_at) : 0);
    cJSON_AddItemToArray(source_list, s);
    if (!cached)
      continue;
    const auto parsed = catalog::parse_catalog(body);
    if (!parsed.ok)
      continue;
    for (const catalog::Item &item : parsed.catalog.items) {
      cJSON *i = cJSON_CreateObject();
      cJSON_AddStringToObject(i, "source", source_id.c_str());
      cJSON_AddStringToObject(i, "id", item.id.c_str());
      cJSON_AddStringToObject(i, "name", item.name.c_str());
      cJSON_AddStringToObject(i, "version", item.version.c_str());
      cJSON_AddStringToObject(i, "category", item.category.c_str());
      cJSON_AddStringToObject(i, "description", item.description.c_str());
      cJSON_AddStringToObject(i, "updated", item.last_update.c_str());
      cJSON_AddBoolToObject(i, "insecure", item.insecure);
      cJSON_AddBoolToObject(i, "unsupported", item.unsupported_binary);
      const auto found = installed.find(catalog::item_match_key(item, source.url));
      const bool have = found != installed.end();
      cJSON_AddBoolToObject(i, "installed", have);
      cJSON_AddStringToObject(i, "identity", have ? found->second.identity.c_str() : "");
      cJSON_AddStringToObject(i, "installed_version",
                              have ? found->second.version.c_str() : "");
      cJSON_AddBoolToObject(i, "autostart", have && found->second.autostart);
      cJSON_AddBoolToObject(
          i, "update",
          have && !item.version.empty() && !found->second.version.empty() &&
              catalog::compare_versions(item.version, item.last_update,
                                        found->second.version,
                                        found->second.last_update) > 0);
      cJSON_AddItemToArray(items, i);
    }
  }
  const center::Status status = center::Service::instance().status();
  if (status.task_id)
    cJSON_AddItemToObject(data, "task", task_json(status));
  else
    cJSON_AddNullToObject(data, "task");
  ok(res, data);
}

/* Started -> 202 {task}; a job already runs -> 409 busy; else 400. */
void started(Response &res, center::Service::StartResult result) {
  using R = center::Service::StartResult;
  if (result == R::AlreadyRunning)
    fail(res, 409, "busy", "A catalog job is already running.");
  else if (result == R::Rejected)
    fail(res, 400, "rejected", "Unknown source or item.");
  else
    ok(res, task_json(center::Service::instance().status()), 202);
}

void refresh(Request &req, Response &res) {
  std::string source_id;
  if (!req.body.empty()) {
    Json body = json_body(req, res);
    if (!body)
      return;
    source_id = onion_cjson::string_item(body.get(), "source", "");
  }
  started(res, center::Service::instance().refresh(source_id));
}

void install(Request &req, Response &res) {
  std::string source_id, item_id;
  if (!text_param(req, res, "source", &source_id, 16) ||
      !text_param(req, res, "item", &item_id, catalog::kMaxItemName))
    return;
  bool replace = false;
  if (!req.body.empty()) {
    Json body = json_body(req, res);
    if (!body)
      return;
    replace = onion_cjson::bool_item(body.get(), "replace");
  }
  /* insecure/unsupported items are refused inside the job (like the Toolbox). */
  started(res, center::Service::instance().install(source_id, item_id, replace));
}

/* {url, name?}: the Toolbox's "Add source" (a catalog can install any ELF,
   so a trusted session only). ShellUI sees the file change and reloads. */
void add_source(Request &req, Response &res) {
  Json body = json_body(req, res);
  if (!body)
    return;
  const char *url = onion_cjson::string_item(body.get(), "url", "");
  const char *name = onion_cjson::string_item(body.get(), "name", "");
  catalog::SourcesFile file = sources();
  std::string error;
  if (!catalog::add_source(&file, name ? name : "", url ? url : "", &error)) {
    if (error == "duplicate")
      fail(res, 409, "exists", "This source is already in the list.");
    else if (error == "limit")
      fail(res, 409, "limit", "No room for another source.");
    else
      fail(res, 400, "invalid_value", "Send {\"url\": \"https://...\"}.");
    return;
  }
  if (!catalog::save_sources_file(center::kSourcesPath, file)) {
    fail(res, 500, "io", "The source list could not be saved.");
    return;
  }
  get_catalog(req, res);
  res.status = 201;
}

/* {source}: an added source's id (built-in ones stay). */
void remove_source(Request &req, Response &res) {
  std::string source_id;
  if (!text_param(req, res, "source", &source_id, 16))
    return;
  catalog::SourcesFile file = sources();
  for (const catalog::Source &source : file.sources)
    if (!source.builtin && catalog::source_hash8(source.url) == source_id) {
      if (!catalog::remove_source(&file, source.url) ||
          !catalog::save_sources_file(center::kSourcesPath, file)) {
        fail(res, 500, "io", "The source list could not be saved.");
        return;
      }
      get_catalog(req, res);
      return;
    }
  fail(res, 404, "not_found", "No such added source.");
}

} // namespace

void register_catalog() {
  route(Method::Get, "/api/v1/catalog", Authed, get_catalog);
  route(Method::Post, "/api/v1/catalog/refresh", Authed | Mutating, refresh);
  route(Method::Post, "/api/v1/catalog/sources", Authed | Mutating | Dangerous, add_source);
  route(Method::Delete, "/api/v1/catalog/sources/{source}", Authed | Mutating | Dangerous,
        remove_source);
  route(Method::Post, "/api/v1/catalog/{source}/{item}/install", Authed | Mutating,
        install);
  route(Method::Get, "/api/v1/catalog/tasks/{id}", Authed, [](Request &req, Response &res) {
    uint32_t id;
    if (task_param(req, res, center::Service::instance().status().task_id, &id))
      ok(res, task_json(center::Service::instance().status()));
  });
  route(Method::Delete, "/api/v1/catalog/tasks/{id}", Authed | Mutating,
        [](Request &req, Response &res) {
          uint32_t id;
          if (!task_param(req, res, center::Service::instance().status().task_id,
                          &id))
            return;
          if (!center::Service::instance().cancel(id)) {
            fail(res, 409, "not_running", "This task is not running.");
            return;
          }
          ok(res, task_json(center::Service::instance().status()));
        });
}

} // namespace web::api
