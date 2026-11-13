#include "api_common.hpp"
#include "connect/api.hpp"
#include "connect/bridge.hpp"

#include <onion/notify_i18n.h>
#include <onion/version.h>

namespace web::api {

void register_health() {
  route(Method::Get, "/api/v1/health", Public, [](Request &, Response &res) {
    cJSON *data = cJSON_CreateObject();
    cJSON_AddStringToObject(data, "name", "AniketosHEN");
    cJSON_AddStringToObject(data, "version", ONIONHEN_VERSION);
    cJSON_AddNumberToObject(data, "api", 1);
    cJSON_AddBoolToObject(data, "pin", pin_set());
    cJSON_AddBoolToObject(data, "trust_all", trust_all());
    cJSON_AddBoolToObject(data, "shellui", bridge_connected());
    /* The Toolbox language (or the console's): the site shows itself in it. */
    cJSON_AddStringToObject(data, "lang", onion_notify_locale_tag());
    ok(res, data);
  });
}

} // namespace web::api

void web::register_api_routes() {
  using namespace web::api;
  register_health();
  register_auth();
  register_devices();
  register_console();
  register_payloads();
  register_catalog();
  register_update();
  register_launcher();
  register_cheats();
  register_plugins();
  register_toolbox();
  register_shellmenu();
  register_logs();
  register_system();
  register_apps();
  register_packages();
  register_images();
  register_trophies();
  register_sysicons();
  register_look();
  register_consoles();
  register_presence();
  register_saves();
  register_files();
  register_memdbg();
  register_themes(); /* Themes */
  start_live_events();
}
