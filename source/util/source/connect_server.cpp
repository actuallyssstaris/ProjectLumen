/* Facade for LoadSettings and the Toolbox IPC: start/stop/move the connect
   web server (util/source/connect/) and report its state. */
#include "connect_server.hpp"

#include "connect/mdns.hpp"
#include "connect/server_internal.hpp"

#include <onion/log.h>

#include <onion_cjson.hpp>

#include <cerrno>
#include <cstdio>
#include <ctime>
#include <mutex>

/* After the C++ headers: it pulls stdatomic.h (see cpp_service.cpp). */
#include "common_utils.h"

namespace {

enum class State { Off, Running, PortBusy, Failed };

struct Status {
  std::mutex lock; // guards everything below; apply calls are serialised by it
  State state = State::Off;
  int port = 0;      // port of the running/attempted server
  bool live = false; // the listener runs
  bool local = false; // the listener only answers the console itself
  time_t started = 0;
} status;

bool port_allowed(int port) {
  return port >= 1024 && port <= 65535 && port != 9020 && port != 9021 &&
         port != 9047 && port != 9048;
}

void register_routes_once() {
  static std::once_flag once;
  std::call_once(once, [] {
    web::route(web::Method::Get, "/api/v1/events", web::Authed,
                   web::sse_handler);
    web::register_api_routes();
  });
}

/* Caller holds status.lock. */
void apply_server(bool enabled, int port, const std::string &pin, bool trust_all,
                  int device_days) {
  web::devices().set_default_days(device_days);
  web::sessions().set_trust_all(trust_all);
  if (!pin.empty() && web::valid_pin(pin).empty())
    LOG_WARN("[connect] PIN must be 4-8 digits; no PIN");
  web::sessions().set_pin(pin); /* a new PIN logs every browser out */
  if (!port_allowed(port)) {
    if (enabled)
      LOG_WARN("[connect] port %d not allowed; server stays off", port);
    enabled = false;
    port = 5055;
  }
  /* Off still serves the console's own browser, for the home-screen tiles. */
  const bool local = !enabled;
  if (status.live && port == status.port && local == status.local &&
      status.state != State::Failed)
    return; // already serving
  if (status.live) {
    if (!web::server_stop()) { // accept thread still busy; keep its state
      LOG_WARN("[connect] server thread did not stop in time");
      status.state = State::Failed;
      return;
    }
    status.live = false;
  }
  status.state = State::Off;
  status.port = port;
  status.started = 0;
  status.local = local;

  register_routes_once();
  const int err = web::server_start(port, local);
  if (err != 0) {
    if (!local)
      status.state = err == EADDRINUSE ? State::PortBusy : State::Failed;
    LOG_WARN("[connect] port %d: start failed (errno %d)", port, err);
    return;
  }
  web::site_reset_page_loads();
  status.live = true;
  status.state = local ? State::Off : State::Running;
  status.started = time(nullptr);
  LOG_INFO("[connect] server listening on port %d%s%s", port,
           local ? " (this console only)" : "", web::pin_set() ? " (PIN on)" : "");
}

} // namespace

void connect_server_apply(bool enabled, int port, const std::string &pin,
                          bool trust_all, const std::string &hostname,
                          int device_days) {
  std::lock_guard<std::mutex> lk(status.lock);
  apply_server(enabled, port, pin, trust_all, device_days);
  web::mdns_apply(status.state == State::Running, status.port, hostname);
}

std::string connect_server_status_json() {
  State state;
  int port;
  time_t started;
  {
    std::lock_guard<std::mutex> g(status.lock);
    state = status.state;
    port = status.port;
    started = status.started;
  }
  char ip[64] = "";
  if (get_ip_address(ip, sizeof(ip)) < 0)
    ip[0] = '\0';
  const long uptime =
      state == State::Running && started ? static_cast<long>(time(nullptr) - started) : 0;
  static const char *const kNames[] = {"off", "running", "port_busy", "failed"};
  const std::string host = state == State::Running ? web::mdns_host() : std::string();
  char out[288];
  std::snprintf(out, sizeof(out),
                "{\"state\":\"%s\",\"port\":%d,\"ip\":\"%s\",\"requests\":%u,"
                "\"uptime\":%ld,\"pin\":%s,\"host\":\"%s\"}",
                kNames[static_cast<int>(state)], port, ip, web::site_page_loads(),
                uptime, web::pin_set() ? "true" : "false", host.c_str());
  return out;
}

std::string connect_server_devices_json() {
  const long long now = static_cast<long long>(time(nullptr));
  cJSON *root = cJSON_CreateObject();
  cJSON *items = cJSON_AddArrayToObject(root, "items");
  for (const web::DeviceTable::Device &device : web::devices().list(now)) {
    cJSON *item = cJSON_CreateObject();
    cJSON_AddStringToObject(item, "id", device.id.c_str());
    cJSON_AddStringToObject(item, "label", device.label.c_str());
    cJSON_AddStringToObject(item, "ip", device.ip.c_str());
    cJSON_AddNumberToObject(item, "created",
                            static_cast<double>(device.created));
    cJSON_AddNumberToObject(
        item, "expires_in",
        static_cast<double>(device.expires == 0 ? 0 : device.expires - now));
    cJSON_AddBoolToObject(
        item, "online",
        device.last_seen > 0 &&
            now - device.last_seen <= web::DeviceTable::kOnlineSec);
    cJSON_AddItemToArray(items, item);
  }
  cJSON_AddNumberToObject(
      root, "online_count",
      static_cast<double>(web::devices().online_count(now)));
  return onion_cjson::print_owned(root);
}

bool connect_server_device_revoke(const std::string &id) {
  return !id.empty() && web::devices().revoke(id);
}

bool connect_server_devices_revoke_all() {
  web::devices().revoke_all();
  return true;
}
