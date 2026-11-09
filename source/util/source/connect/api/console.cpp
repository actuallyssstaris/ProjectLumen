#include "api_common.hpp"
#include "connect/api.hpp"
#include "connect/bridge.hpp"
#include "update/update_service.hpp"

#include <onion/fps_sample.h>
#include <onion/ready.h>
#include <onion/version.h>

#include <atomic>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <map>
#include <mutex>
#include <pthread.h>
#include <string>

/* After the C++ headers: it pulls stdatomic.h (see cpp_service.cpp). */
#include "common_utils.h"
#include "util_platform.h"

namespace web::api {
namespace {

constexpr int kApprovalSeconds = 600;
constexpr int kApprovalWaitMs = 65000; /* the TV dialog expires itself at 60 s */
constexpr size_t kMaxIdentities = 4;

/* Telemetry keys that do not change while the console runs; the rest is
   the "live" object. */
const char *const kStatic[] = {"model",        "firmware",         "kernel_build",
                               "soc",          "cpu_threads",      "cpu_frequency_hz",
                               "base_clock_hz", "swap_bytes",      "disc_drive"};

/* Belt and braces: B2's telemetry never carries these, and only
   GET /console/identity may serve them, after a TV approval. */
const char *const kSensitive[] = {"system_name", "serial",    "idps",      "open_psid",
                                  "mac",         "user_name", "account_id"};

struct Approvals {
  std::mutex lock; // guards the fields below
  struct Identity {
    std::string json; /* the identity object, RAM only */
    long until = 0;
  };
  std::map<std::string, Identity> by_session;
  std::string pending_session; /* "" = no TV dialog up */
  unsigned last_request = 0;

  void prune() {
    const long now = static_cast<long>(time(nullptr));
    for (auto it = by_session.begin(); it != by_session.end();)
      it = it->second.until <= now ? by_session.erase(it) : std::next(it);
  }
};
Approvals approvals;

std::string firmware_text() {
  const uint32_t major = util_system_fw_major(); /* 0x1140 -> "11.40" */
  if (!major)
    return {};
  char out[16];
  std::snprintf(out, sizeof(out), "%x.%02x", (major >> 8) & 0xff, major & 0xff);
  return out;
}

void get_console(Request &, Response &res) {
  cJSON *data = cJSON_CreateObject();
  /* Hardware and live numbers come from ShellUI; the rest works without. */
  cJSON *live = read_telemetry(data, 3000);
  if (!onion_cjson::item(data, "firmware"))
    cJSON_AddStringToObject(data, "firmware", firmware_text().c_str());
  cJSON_AddStringToObject(data, "hen_version", ONIONHEN_VERSION);
  char ip[64] = "";
  if (get_ip_address(ip, sizeof(ip)) < 0)
    ip[0] = '\0';
  cJSON_AddStringToObject(data, "ip", ip);

  game_context_t game{};
  if (util_get_running_bigapp(&game) == 0 && game.title_id[0]) {
    cJSON *g = cJSON_AddObjectToObject(data, "game");
    cJSON_AddStringToObject(g, "title_id", game.title_id);
    cJSON_AddStringToObject(g, "version", game.version);
    cJSON_AddStringToObject(g, "platform", game.platform);
    /* published by the daemon only while the game OSD shows FPS */
    OnionFpsSample fps{};
    if (onion_fps_read(&fps) == 0 && std::strncmp(fps.title_id, game.title_id,
                                                  sizeof(fps.title_id)) == 0)
      cJSON_AddNumberToObject(g, "fps", fps.fps);
  } else {
    cJSON_AddNullToObject(data, "game");
  }
  cJSON *services = cJSON_AddObjectToObject(data, "services");
  for (const char *name : {ONION_READY_DAEMON, ONION_READY_KSTUFF, ONION_READY_TOOLBOX})
    cJSON_AddBoolToObject(services, name, onion_ready_is_set(name));
  const onion::update::Status update = onion::update::Service::instance().status();
  cJSON *u = cJSON_AddObjectToObject(data, "update");
  cJSON_AddStringToObject(u, "installed", update.installed.c_str());
  cJSON_AddStringToObject(u, "available", update.version.c_str());
  cJSON_AddBoolToObject(u, "newer", update.newer);
  cJSON_AddBoolToObject(u, "downloaded", update.downloaded);
  cJSON_AddBoolToObject(u, "running", update.state == onion::update::Status::State::Running);
  if (live)
    cJSON_AddItemToObject(data, "live", live);
  else
    cJSON_AddNullToObject(data, "live");
  cJSON_AddBoolToObject(data, "shellui", bridge_connected());
  ok(res, data);
}

/* Access without approval: ShellUI's "identity" op, no TV dialog, nothing
   cached (it refuses unless its own copy of the setting is on too). */
void open_identity(Response &res) {
  cJSON *data = nullptr;
  if (!bridge_json(res, "identity", nullptr, 3000, &data))
    return;
  cJSON_AddNumberToObject(data, "expires_in", 0);
  ok(res, data);
}

void get_identity(Request &req, Response &res) {
  if (!identity_allowed(req, res))
    return;
  if (trust_all() && req.approved) {
    open_identity(res);
    return;
  }
  bool cached = false;
  {
    std::lock_guard<std::mutex> g(approvals.lock);
    approvals.prune();
    cached = req.approved && !req.session_id.empty() &&
             approvals.by_session.count(req.session_id) != 0;
  }
  if (req.device_trusted && !cached) {
    open_identity(res);
    return;
  }
  std::lock_guard<std::mutex> g(approvals.lock);
  const auto it = approvals.by_session.find(req.session_id);
  if (it == approvals.by_session.end()) { /* expired just now */
    fail(res, 403, "approval_required", "Approve this device on your PS5 first.");
    return;
  }
  cJSON *data =
      onion_cjson::parse_exact(it->second.json.data(), it->second.json.size());
  if (!data)
    data = cJSON_CreateObject();
  cJSON_AddNumberToObject(data, "expires_in",
                          static_cast<double>(it->second.until - time(nullptr)));
  ok(res, data);
}

struct ApprovalJob {
  std::string session_id, ip;
  unsigned request_id;
};

void approval_event(unsigned request_id, const char *state) {
  cJSON *root = cJSON_CreateObject();
  cJSON_AddNumberToObject(root, "request_id", request_id);
  cJSON_AddStringToObject(root, "state", state);
  sse_broadcast("approval", onion_cjson::print_owned(root));
}

void *approval_thread(void *arg) {
  ApprovalJob *job = static_cast<ApprovalJob *>(arg);
  cJSON *args = cJSON_CreateObject();
  cJSON_AddStringToObject(args, "ip", job->ip.c_str());
  std::string reply;
  std::string state;
  if (bridge_call("approval", onion_cjson::print_owned(args), reply, kApprovalWaitMs)) {
    Json root = json(onion_cjson::parse_exact(reply.data(), reply.size()));
    const cJSON *identity = onion_cjson::item(root.get(), "identity");
    if (onion_cjson::bool_item(root.get(), "allow") && cJSON_IsObject(identity)) {
      std::lock_guard<std::mutex> g(approvals.lock);
      approvals.prune();
      if (approvals.by_session.size() >= kMaxIdentities)
        approvals.by_session.erase(approvals.by_session.begin());
      approvals.by_session[job->session_id] = {
          onion_cjson::Printed(identity).str(),
          static_cast<long>(time(nullptr)) + kApprovalSeconds};
      session_approve(job->session_id, kApprovalSeconds);
      state = "allowed";
    } else {
      state = onion_cjson::string_item(root.get(), "state", "denied");
    }
  } else {
    state = reply == "shellui_timeout" ? "timeout" : "unavailable";
  }
  {
    std::lock_guard<std::mutex> g(approvals.lock);
    approvals.pending_session.clear();
  }
  approval_event(job->request_id, state.c_str());
  delete job;
  return nullptr;
}

void post_approval(Request &req, Response &res) {
  if (trust_all() && req.approved) { /* nothing to ask on the TV */
    cJSON *data = cJSON_CreateObject();
    cJSON_AddStringToObject(data, "state", "allowed");
    ok(res, data);
    return;
  }
  if (req.session_id.empty()) {
    fail(res, 403, "no_session", "Sign in first (POST /api/v1/session).");
    return;
  }
  if (!bridge_connected()) {
    bridge_fail(res, "shellui_unavailable");
    return;
  }
  auto *job = new ApprovalJob{req.session_id, req.client_ip, 0};
  {
    std::lock_guard<std::mutex> g(approvals.lock);
    approvals.prune();
    if (!approvals.pending_session.empty()) {
      delete job;
      bridge_fail(res, "approval_busy");
      return;
    }
    if (req.approved && approvals.by_session.count(req.session_id)) {
      delete job;
      cJSON *data = cJSON_CreateObject();
      cJSON_AddStringToObject(data, "state", "allowed");
      ok(res, data);
      return;
    }
    approvals.pending_session = req.session_id;
    job->request_id = ++approvals.last_request;
  }
  const unsigned request_id = job->request_id; /* the thread frees job */
  pthread_t thread;
  if (pthread_create(&thread, nullptr, approval_thread, job) != 0) {
    {
      std::lock_guard<std::mutex> g(approvals.lock);
      approvals.pending_session.clear();
    }
    delete job;
    fail(res, 500, "thread_failed", "The request could not be started.");
    return;
  }
  pthread_detach(thread);
  cJSON *data = cJSON_CreateObject();
  cJSON_AddStringToObject(data, "state", "pending");
  cJSON_AddNumberToObject(data, "request_id", request_id);
  cJSON_AddNumberToObject(data, "expires_in", 60);
  ok(res, data, 202);
}

} // namespace

bool identity_allowed(const Request &req, Response &res) {
  if (req.device_trusted)
    return true;
  if (trust_all() && req.approved)
    return true;
  std::lock_guard<std::mutex> g(approvals.lock);
  approvals.prune();
  if (req.approved && !req.session_id.empty() && approvals.by_session.count(req.session_id))
    return true;
  if (!req.session_id.empty() && approvals.pending_session == req.session_id)
    fail(res, 403, "approval_pending", "Answer the request on your PS5.");
  else
    fail(res, 403, "approval_required", "Approve this device on your PS5 first.");
  return false;
}

cJSON *read_telemetry(cJSON *statics, int timeout_ms) {
  std::string reply;
  if (!bridge_call("telemetry", "{}", reply, timeout_ms))
    return nullptr;
  cJSON *live = onion_cjson::parse_exact(reply.data(), reply.size());
  if (!cJSON_IsObject(live)) {
    cJSON_Delete(live);
    return nullptr;
  }
  for (const char *key : kSensitive)
    cJSON_DeleteItemFromObjectCaseSensitive(live, key);
  for (const char *key : kStatic) {
    cJSON *item = cJSON_DetachItemFromObjectCaseSensitive(live, key);
    if (item && statics)
      cJSON_AddItemToObject(statics, key, item);
    else
      cJSON_Delete(item);
  }
  return live;
}

void register_console() {
  route(Method::Get, "/api/v1/console", Authed, get_console);
  route(Method::Get, "/api/v1/console/identity", Authed, get_identity);
  route(Method::Post, "/api/v1/console/identity/approval", Authed | Mutating,
        post_approval);
}

} // namespace web::api
