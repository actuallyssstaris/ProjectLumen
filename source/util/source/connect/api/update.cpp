/* /api/v1/update: the AniketosHEN update check and download, the same
   update::Service calls as the Toolbox's HEN update page. The download only
   stages the new build; it runs after a restart (POST /system/power). */
#include "api_common.hpp"
#include "connect/api.hpp"
#include "update/update_service.hpp"

namespace web::api {
namespace {

using onion::update::Service;

/* The Toolbox's only release channel. */
constexpr const char *kChannel = "stable";

const char *state_name(onion::update::Status::State state) {
  switch (state) {
  case onion::update::Status::State::Running:
    return "running";
  case onion::update::Status::State::Ok:
    return "ok";
  case onion::update::Status::State::Error:
    return "error";
  default:
    return "idle";
  }
}

/* Started -> 202 {status}; a job runs already -> 409 busy. */
void started(Response &res, Service::StartResult result) {
  if (result == Service::StartResult::AlreadyRunning)
    fail(res, 409, "busy", "An update job is already running.");
  else if (result == Service::StartResult::Rejected)
    fail(res, 422, "failed", "The update service refused.");
  else
    ok(res, update_json(Service::instance().status()), 202);
}

} // namespace

/* Same fields as the Toolbox IPC's make_update_status_json. */
cJSON *update_json(const onion::update::Status &s) {
  cJSON *out = cJSON_CreateObject();
  cJSON_AddNumberToObject(out, "task_id", s.task_id);
  cJSON_AddStringToObject(out, "state", state_name(s.state));
  cJSON_AddStringToObject(out, "phase", s.phase.c_str());
  cJSON_AddNumberToObject(out, "progress", s.progress);
  cJSON_AddStringToObject(out, "error", s.error.c_str());
  cJSON_AddStringToObject(out, "installed", s.installed.c_str());
  cJSON_AddStringToObject(out, "version", s.version.c_str());
  cJSON_AddStringToObject(out, "summary", s.summary.c_str());
  cJSON_AddStringToObject(out, "channel", s.channel.c_str());
  cJSON_AddNumberToObject(out, "size", static_cast<double>(s.size));
  cJSON_AddNumberToObject(out, "checked_at",
                          static_cast<double>(s.checked_at));
  cJSON_AddBoolToObject(out, "newer", s.newer);
  cJSON_AddBoolToObject(out, "downloaded", s.downloaded);
  return out;
}

void register_update() {
  route(Method::Get, "/api/v1/update", Authed, [](Request &, Response &res) {
    ok(res, update_json(Service::instance().status()));
  });
  route(Method::Post, "/api/v1/update/check", Authed | Mutating,
        [](Request &, Response &res) {
          started(res, Service::instance().check(kChannel, false));
        });
  /* the staged build runs at the next start: a trusted session only */
  route(Method::Post, "/api/v1/update/download", Authed | Mutating | Dangerous,
        [](Request &, Response &res) {
          started(res, Service::instance().download(kChannel));
        });
  route(Method::Delete, "/api/v1/update/tasks/{id}", Authed | Mutating,
        [](Request &req, Response &res) {
          uint32_t id;
          if (!task_param(req, res, Service::instance().status().task_id, &id))
            return;
          if (!Service::instance().cancel(id)) {
            fail(res, 409, "not_running", "This task is not running.");
            return;
          }
          ok(res, update_json(Service::instance().status()));
        });
}

} // namespace web::api
