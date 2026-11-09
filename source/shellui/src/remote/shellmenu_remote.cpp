/* The Shell Menu over the web remote (ARCH §4, research note R2). The pages
 * and changes themselves live with the menu (shell_menu/remote.inc); this
 * reads the requests and says what changed. */

#include "remote/shellmenu_remote.hpp"

#include "remote/registry.hpp"

#include "aniketos_shell/shell_menu/shell_menu.hpp"
#include "onion_cjson.hpp"

#include <cstdio>
#include <string>

namespace {

namespace Menu = AniketosShell::ShellMenu;

std::string text_arg(const cJSON *args, const char *name) {
  const cJSON *item = cJSON_GetObjectItemCaseSensitive(args, name);
  if (cJSON_IsString(item))
    return item->valuestring;
  if (cJSON_IsBool(item))
    return cJSON_IsTrue(item) ? "1" : "0";
  if (cJSON_IsNumber(item)) {
    char number[32];
    std::snprintf(number, sizeof(number), "%.17g", item->valuedouble);
    return number;
  }
  return {};
}

bool flag_arg(const cJSON *args, const char *name) {
  return cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(args, name));
}

bool op_page(const std::string &args_json, std::string &result,
             std::string &error) {
  onion_cjson::Root args(args_json);
  if (!args || !cJSON_IsObject(args.get())) {
    error = "bad_request";
    return false;
  }
  return Menu::RemotePage(text_arg(args.get(), "page"), result, error);
}

bool op_apply(const std::string &args_json, std::string &result,
              std::string &error) {
  onion_cjson::Root args(args_json);
  if (!args || !cJSON_IsObject(args.get())) {
    error = "bad_request";
    return false;
  }
  Menu::RemoteChange change;
  change.page = text_arg(args.get(), "page");
  change.row = text_arg(args.get(), "row");
  if (change.row.empty())
    change.row = text_arg(args.get(), "id");
  change.value = text_arg(args.get(), "value");
  change.action = flag_arg(args.get(), "action");
  change.trusted = flag_arg(args.get(), "trusted");
  /* the longest value is a Home tab name (cut to 40 bytes by the store) */
  if (change.row.empty() || change.value.size() > 256) {
    error = "bad_request";
    return false;
  }
  if (!Menu::RemoteApply(change, result, error))
    return false;
  cJSON *event = cJSON_CreateObject();
  cJSON_AddStringToObject(event, "domain", "shellmenu");
  cJSON_AddStringToObject(event, "page",
                          change.page.empty() ? "root" : change.page.c_str());
  remote_emit("changed", onion_cjson::print_owned(event));
  return true;
}

/* util saved a file into a media folder (api/media_upload.cpp). */
bool op_rescan(const std::string &args_json, std::string &result,
               std::string &error) {
  onion_cjson::Root args(args_json);
  if (!args || !cJSON_IsObject(args.get()) ||
      !Menu::RemoteRescan(text_arg(args.get(), "kind"))) {
    error = "bad_request";
    return false;
  }
  result = "{}";
  return true;
}

/* POST /system/power: util has asked for confirm:true already. */
bool op_power(const std::string &args_json, std::string &result,
              std::string &error) {
  onion_cjson::Root args(args_json);
  const std::string action =
      args && cJSON_IsObject(args.get()) ? text_arg(args.get(), "action") : "";
  Menu::RemotePowerAction what;
  if (action == "reboot")
    what = Menu::RemotePowerAction::Reboot;
  else if (action == "shutdown")
    what = Menu::RemotePowerAction::PowerOff;
  else if (action == "rest")
    what = Menu::RemotePowerAction::Rest;
  else if (action == "restart_ui")
    what = Menu::RemotePowerAction::RestartUi;
  else {
    error = "bad_request";
    return false;
  }
  if (!Menu::RemotePower(what, error))
    return false;
  result = "{\"action\":\"" + action + "\"}";
  return true;
}

} // namespace

void shellmenu_remote_register() {
  remote_register("shellmenu.page", op_page, true);
  remote_register("shellmenu.apply", op_apply, true);
  remote_register("shellmenu.rescan", op_rescan, true);
  remote_register("system.power", op_power, true);
}
