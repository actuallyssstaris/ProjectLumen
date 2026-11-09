/* Remote ops for the web's game library: what runs, start a title, close the
   running one. ShellUI is the system's own launcher; util lost the
   SystemService rights when it took PTRACE_AUTHID. Bridge reader thread:
   native LncUtil/SystemService calls only, no Mono. */
#include "remote_internal.hpp"

#include "onion_cjson.hpp"
#include "remote_apps.hpp"

#include <onion/lnc.h>
#include <onion/log.h>
#include <onion/proc_query.h>

#include <string>

/* external_symbols.hpp would clash with onion/lnc.h (another LncAppParam). */
extern int (*sceSystemServiceGetAppIdOfRunningBigApp)(void);
extern int (*sceSystemServiceGetAppTitleId)(int appid, char *titleid);
bool Get_Running_App_TID(std::string &title_id, int &BigAppid);

namespace RemoteBridge::detail {
namespace {

bool running_app(std::string &title_id, int &app_id) {
  app_id = -1;
  return sceSystemServiceGetAppIdOfRunningBigApp && sceSystemServiceGetAppTitleId &&
         Get_Running_App_TID(title_id, app_id);
}

std::string answer(const std::string &title_id, int app_id, bool already) {
  cJSON *o = cJSON_CreateObject();
  if (title_id.empty())
    cJSON_AddNullToObject(o, "title_id");
  else
    cJSON_AddStringToObject(o, "title_id", title_id.c_str());
  cJSON_AddNumberToObject(o, "app_id", app_id);
  if (already)
    cJSON_AddTrueToObject(o, "already_running");
  return onion_cjson::print_owned(o);
}

/* {"title_id"} from the args, checked again here (util checked it first). */
bool title_arg(const std::string &args, std::string &id, bool optional) {
  onion_cjson::Root root(args);
  id = onion_cjson::string_item(root.get(), "title_id", "");
  return (optional && id.empty()) || remote_apps::valid_title_id(id);
}

bool op_running(const std::string &, std::string &result, std::string &) {
  std::string title_id;
  int app_id = -1;
  if (!running_app(title_id, app_id))
    title_id.clear();
  result = answer(title_id, title_id.empty() ? -1 : app_id, false);
  return true;
}

/* {"title_id"} -> {"title_id","app_id"[,"already_running"]}. */
bool op_launch(const std::string &args, std::string &result, std::string &code) {
  std::string id, running;
  int app_id = -1;
  if (!title_arg(args, id, false)) {
    code = "bad_request";
    return false;
  }
  if (running_app(running, app_id)) {
    if (running != id) {
      code = "other_running"; /* the PS5 runs one game at a time */
      return false;
    }
    result = answer(id, app_id, true);
    return true;
  }
  int user = -1;
  if (sceUserServiceGetForegroundUser(&user) != 0 || user < 0) {
    code = "failed";
    return false;
  }
  LncAppParam param{sizeof(LncAppParam), user, 0, 0, Flag_None};
  const int ret = sceLncUtilLaunchApp(id.c_str(), nullptr, &param);
  LOG_INFO("[remote] launch %s -> 0x%x", id.c_str(), static_cast<unsigned>(ret));
  if (ret >= 0) {
    result = answer(id, ret, false);
    return true;
  }
  switch (static_cast<uint32_t>(ret)) {
  case SCE_LNC_UTIL_ERROR_ALREADY_RUNNING:
    result = answer(id, -1, true);
    return true;
  case SCE_LNC_UTIL_ERROR_ALREADY_RUNNING_KILL_NEEDED:
  case SCE_LNC_UTIL_ERROR_ALREADY_RUNNING_SUSPEND_NEEDED:
    code = "other_running";
    return false;
  case SCE_LNC_ERROR_APP_NOT_FOUND:
    code = "not_found";
    return false;
  default:
    code = "failed";
    return false;
  }
}

/* {"title_id"?} -> {"title_id","app_id"}: closes the running big app, only
   when it is that title if one is named. */
bool op_close(const std::string &args, std::string &result, std::string &code) {
  std::string id, running;
  int app_id = -1;
  if (!title_arg(args, id, true)) {
    code = "bad_request";
    return false;
  }
  if (!running_app(running, app_id) || (!id.empty() && running != id)) {
    code = "not_running";
    return false;
  }
  const int ret = static_cast<int>(sceLncUtilKillApp(static_cast<uint32_t>(app_id)));
  LOG_INFO("[remote] close %s (app %d) -> 0x%x", running.c_str(), app_id,
           static_cast<unsigned>(ret));
  if (ret < 0) {
    code = "failed";
    return false;
  }
  result = answer(running, app_id, false);
  return true;
}

/* {} -> {"title_id","app_id","pid","process","generation"}: the running big
   app's main process, as the TV cheats menu resolves it (cheats_list.cpp
   fetch_job); util's cheat engine needs it for a live cheat session. */
bool op_process(const std::string &, std::string &result, std::string &code) {
  std::string title_id;
  int app_id = -1;
  onion_bigapp_process_t process{};
  if (!running_app(title_id, app_id)) {
    code = "not_running";
    return false;
  }
  const int found = onion_resolve_running_bigapp(&process);
  if ((found != 0 && found != -2) || process.pid <= 0 ||
      process.session_generation == 0 || !process.process_name[0]) {
    code = "no_process";
    return false;
  }
  cJSON *o = cJSON_CreateObject();
  cJSON_AddStringToObject(o, "title_id", title_id.c_str());
  cJSON_AddNumberToObject(o, "app_id", process.appid);
  cJSON_AddNumberToObject(o, "pid", process.pid);
  cJSON_AddStringToObject(o, "process", process.process_name);
  cJSON_AddStringToObject(o, "generation", std::to_string(process.session_generation).c_str());
  result = onion_cjson::print_owned(o);
  return true;
}

} // namespace

void apps_register() {
  remote_register("apps.running", op_running, false);
  remote_register("apps.launch", op_launch, false);
  remote_register("apps.close", op_close, false);
  remote_register("apps.process", op_process, false);
}

} // namespace RemoteBridge::detail
