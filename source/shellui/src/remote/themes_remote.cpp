/* Themes: the remote ops util's /api/v1/themes routes call (themes contract,
 * 5.4). All of them run on the UI thread and answer ThemeState's status. */
#include "remote_internal.hpp"

#include "aniketos_theme/themes/theme_state.hpp"
#include "aniketos_themes/theme_store.hpp"
#include "onion_cjson.hpp"

#include <string>

namespace RemoteBridge::detail {
namespace {

bool status(std::string &result) {
  cJSON *out = ThemeState::StatusJson();
  if (!out)
    return false;
  result = onion_cjson::print_owned(out);
  return true;
}

bool state_op(const std::string &, std::string &result, std::string &error_code) {
  if (status(result))
    return true;
  error_code = "no_memory";
  return false;
}

bool set_enabled_op(const std::string &args, std::string &result,
                    std::string &error_code) {
  onion_cjson::Root root(args);
  const cJSON *on = root ? cJSON_GetObjectItemCaseSensitive(root.get(), "on") : nullptr;
  if (!cJSON_IsBool(on)) {
    error_code = "bad_request";
    return false;
  }
  ThemeState::SetEnabled(cJSON_IsTrue(on));
  return state_op(args, result, error_code);
}

bool use_op(const std::string &args, std::string &result, std::string &error_code) {
  onion_cjson::Root root(args);
  const cJSON *name = root ? cJSON_GetObjectItemCaseSensitive(root.get(), "name") : nullptr;
  if (!cJSON_IsString(name) || !AkThemes::ValidThemeName(name->valuestring)) {
    error_code = "bad_request";
    return false;
  }
  const std::string wanted = name->valuestring;
  std::string error;
  if (!AkThemes::Store::Read(ThemeState::ThemesRoot(), wanted, nullptr, nullptr, &error)) {
    error_code = error == "no such theme" ? "not_found" : "unreadable";
    return false;
  }
  ThemeState::Use(wanted);
  return state_op(args, result, error_code);
}

bool reload_op(const std::string &args, std::string &result, std::string &error_code) {
  ThemeState::RequestReload();
  return state_op(args, result, error_code);
}

bool rebuild_op(const std::string &args, std::string &result, std::string &error_code) {
  ThemeState::RequestRebuild();
  return state_op(args, result, error_code);
}

bool import_op(const std::string &args, std::string &result, std::string &error_code) {
  ThemeState::RequestImport();
  if (!state_op(args, result, error_code))
    return false;
  /* the worker starts on the next frame: say so now */
  onion_cjson::Root root(result);
  if (root) {
    cJSON_ReplaceItemInObjectCaseSensitive(root.get(), "importing", cJSON_CreateTrue());
    result = onion_cjson::Printed(root.get()).str();
  }
  return true;
}

/* Themes r2 (contract r2 4.4): the boxes and row the theme scripts measured */
bool layout_op(const std::string &, std::string &result, std::string &error_code) {
  cJSON *out = ThemeState::LayoutJson();
  if (!out) {
    error_code = "no_memory";
    return false;
  }
  result = onion_cjson::print_owned(out);
  return true;
}

} // namespace

void themes_register() {
  remote_register("themes.state", state_op, true);
  remote_register("themes.set_enabled", set_enabled_op, true);
  remote_register("themes.use", use_op, true);
  remote_register("themes.reload", reload_op, true);
  remote_register("themes.rebuild", rebuild_op, true);
  remote_register("themes.import_zhithemes", import_op, true);
  remote_register("themes.layout", layout_op, true);
}

} // namespace RemoteBridge::detail
