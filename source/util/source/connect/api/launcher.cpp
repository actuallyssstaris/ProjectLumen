/* /api/v1/launcher: installs the Aniketos HEN + Y2JB Launcher setup payload
   and runs it once. The download and the launch run on the service worker. */
#include "api_common.hpp"
#include "connect/api.hpp"
#include "update/launcher_service.hpp"

namespace web::api {
namespace {

using onion::launcher::Service;

const char *state_name(onion::launcher::Status::State state) {
  switch (state) {
  case onion::launcher::Status::State::Running:
    return "running";
  case onion::launcher::Status::State::Ok:
    return "ok";
  case onion::launcher::Status::State::Error:
    return "error";
  default:
    return "idle";
  }
}

void started(Response &res, Service::StartResult result) {
  if (result == Service::StartResult::AlreadyRunning)
    fail(res, 409, "busy", "A launcher job is already running.");
  else if (result == Service::StartResult::Rejected)
    fail(res, 422, "unsupported",
         "The launcher needs YouTube and a supported firmware.");
  else
    ok(res, launcher_json(Service::instance().status()), 202);
}

} // namespace

cJSON *launcher_json(const onion::launcher::Status &s) {
  cJSON *out = cJSON_CreateObject();
  cJSON_AddNumberToObject(out, "task_id", s.task_id);
  cJSON_AddStringToObject(out, "state", state_name(s.state));
  cJSON_AddStringToObject(out, "phase", s.phase.c_str());
  cJSON_AddNumberToObject(out, "progress", s.progress);
  cJSON_AddStringToObject(out, "error", s.error.c_str());
  cJSON_AddStringToObject(out, "version", s.version.c_str());
  cJSON_AddStringToObject(out, "installed", s.installed.c_str());
  cJSON_AddNumberToObject(out, "size", static_cast<double>(s.size));
  cJSON_AddBoolToObject(out, "youtube", s.youtube);
  cJSON_AddBoolToObject(out, "supported", s.supported);
  cJSON_AddBoolToObject(out, "downloaded", s.installed_flag);
  return out;
}

void register_launcher() {
  route(Method::Get, "/api/v1/launcher", Authed, [](Request &, Response &res) {
    ok(res, launcher_json(Service::instance().status()));
  });
  route(Method::Post, "/api/v1/launcher/install",
        Authed | Mutating | Dangerous, [](Request &, Response &res) {
          /* One job for both: a first install checks firmware and YouTube, an
             installed one re-fetches the setup and runs it again. */
          started(res, Service::instance().install());
        });
  route(Method::Delete, "/api/v1/launcher/tasks/{id}", Authed | Mutating,
        [](Request &req, Response &res) {
          uint32_t id;
          if (!task_param(req, res, Service::instance().status().task_id, &id))
            return;
          if (!Service::instance().cancel(id)) {
            fail(res, 409, "not_running", "This task is not running.");
            return;
          }
          ok(res, launcher_json(Service::instance().status()));
        });
}

} // namespace web::api
