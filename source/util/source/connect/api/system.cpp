/* /api/v1/system/power: Shell Menu's power actions, run by ShellUI so it
   saves its settings first (op "system.power"). */
#include "api_common.hpp"
#include "connect/api.hpp"
#include "connect/bridge.hpp"

#include <onion/ipc_client.hpp>

#include <cstring>

namespace web::api {
namespace {

void power(Request &req, Response &res) {
  Json body = json_body(req, res);
  if (!body)
    return;
  const char *action = onion_cjson::string_item(body.get(), "action", "");
  static const char *const kActions[] = {"reboot", "shutdown", "rest", "restart_ui"};
  bool known = false;
  for (const char *a : kActions)
    known = known || std::strcmp(a, action) == 0;
  if (!known) {
    fail(res, 400, "invalid_action", "action is reboot, shutdown, rest or restart_ui.");
    return;
  }
  if (!cJSON_IsTrue(onion_cjson::item(body.get(), "confirm"))) {
    fail(res, 400, "confirm_required", "Send \"confirm\": true.");
    return;
  }
  cJSON *args = cJSON_CreateObject();
  cJSON_AddStringToObject(args, "action", action);
  std::string reply;
  if (!bridge_call("system.power", onion_cjson::print_owned(args), reply, 5000)) {
    /* A hung ShellUI is exactly when a restart is wanted: the daemon can. */
    const bool down = reply == "shellui_unavailable" || reply == "shellui_timeout";
    if (!(down && std::strcmp(action, "restart_ui") == 0 &&
          IPC_Client::getInstance(false).RestartShellUI())) {
      bridge_fail(res, reply);
      return;
    }
  }
  cJSON *data = cJSON_CreateObject();
  cJSON_AddStringToObject(data, "action", action);
  ok(res, data, 202);
}

} // namespace

void register_system() {
  route(Method::Post, "/api/v1/system/power", Authed | Mutating | Dangerous, power);
}

} // namespace web::api
