/* The HEN Toolbox over the web remote (ARCH §4, research note R1).
 *
 * toolbox.page renders a page with the TV's own generators and returns its
 * XML; toolbox.press renders that page first (stateful handlers expect it,
 * as on the TV), then runs the row's own handler with a context that has no
 * Mono element. Both run on the UI thread (the registry queues them there)
 * and leave the TV's active page as they found it. */

#include "remote/toolbox_remote.hpp"

#include "remote/registry.hpp"
#include "remote/toolbox_policy.hpp"

#include "aniketos_shell/system_ui/pin_lock.hpp"
#include "dynamic_ui_runtime.hpp"
#include "hooked_funcs.hpp"
#include "ipc.hpp"
#include "onion_cjson.hpp"
#include "settings_page_refresh.hpp"
#include "shellui_state.hpp"
#include "toolbox_dispatch.hpp"
#include "toolbox_navigation.hpp"

#include <onion/platform.h>

#include <cstdlib>
#include <pthread.h>
#include <string>
#include <unistd.h>

extern std::string payloads_xml, debug_settings_xml, cheats_xml;

namespace {

namespace dynamic_ui = onion::shellui::dynamic_ui;
using remote_toolbox::RowClass;

/* A web press in progress and where it sends the web (UI thread only). */
struct Press {
  bool active = false;
  std::string open; /* a page to open next */
  int back = 0;     /* pages to close */
};
Press press;

/* The TV's page context, put back after a remote render or press. */
struct KeepActivePage {
  toolbox::Page page = g_ui.active_page;
  std::string plugin = g_ui.active_plugin;
  ~KeepActivePage() {
    g_ui.active_page = page;
    g_ui.active_plugin = plugin;
  }
};

toolbox::RouteResult route_of(const std::string &resource) {
  /* no cheat-shortcut flags: those belong to the TV's next page */
  return toolbox::resolve_resource({
      .resource = resource,
      .names = {.payloads_xml = payloads_xml,
                .debug_settings_xml = debug_settings_xml,
                .cheats_xml = cheats_xml},
  });
}

bool needs_approval(toolbox::Page page) {
  /* the account id; Remote Play's page makes a pairing PIN as it renders */
  return page == toolbox::Page::Account || page == toolbox::Page::RemotePlay;
}

bool render(const std::string &resource, bool approved, std::string &xml,
            std::string &error) {
  /* SDK plugin pages: rendered without joining the TV's page stack */
  if (dynamic_ui::render_resource_detached(resource, xml)) {
    if (!PinLock::Blocks(toolbox::Page::DynamicPlugin, true))
      return true;
    error = "pin_locked";
    return false;
  }
  const toolbox::RouteResult route = route_of(resource);
  /* Sony's own pages are opened on the console only */
  if (route.page == toolbox::Page::None ||
      route.page == toolbox::Page::SuperuserPass ||
      route.page == toolbox::Page::RedirectOgDebug) {
    error = "console_only";
    return false;
  }
  if (needs_approval(route.page) && !approved) {
    error = "approval_required";
    return false;
  }
  if (PinLock::Blocks(route.page, false)) {
    error = "pin_locked";
    return false;
  }
  KeepActivePage keep;
  g_ui.active_page = route.page;
  if (!toolbox_render_page(route, resource, false, false, xml)) {
    error = "console_only";
    return false;
  }
  return true;
}

cJSON *page_json(const std::string &requested, const std::string &xml) {
  cJSON *out = cJSON_CreateObject();
  cJSON_AddStringToObject(out, "resource", requested.c_str());
  cJSON_AddStringToObject(out, "xml", xml.c_str());
  cJSON *unsafe = cJSON_AddArrayToObject(out, "unsafe");
  cJSON *confirm = cJSON_AddArrayToObject(out, "confirm");
  cJSON *disconnects = cJSON_AddArrayToObject(out, "disconnects");
  /* rows that start code or reload Home: a trusted session only (as are
     confirm and disconnects) */
  cJSON *trusted = cJSON_AddArrayToObject(out, "trusted");
  for (const remote_toolbox::Row &row : remote_toolbox::rows(xml)) {
    if (!remote_toolbox::actionable(row.kind))
      continue;
    cJSON *list = nullptr;
    switch (remote_toolbox::classify(row.id)) {
    case RowClass::ConsoleOnly: list = unsafe; break;
    case RowClass::Confirm: list = confirm; break;
    case RowClass::Disconnects: list = disconnects; break;
    case RowClass::Trusted: list = trusted; break;
    case RowClass::Plain: break;
    }
    if (list)
      cJSON_AddItemToArray(list, cJSON_CreateString(row.id.c_str()));
  }
  return out;
}

std::string string_arg(cJSON *args, const char *name) {
  const cJSON *item = cJSON_GetObjectItemCaseSensitive(args, name);
  if (cJSON_IsString(item))
    return item->valuestring;
  if (cJSON_IsBool(item))
    return cJSON_IsTrue(item) ? "1" : "0";
  if (cJSON_IsNumber(item))
    return std::to_string(static_cast<long long>(item->valuedouble));
  return {};
}

bool approved_arg(cJSON *args) {
  return cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(args, "approved"));
}

void *reload_util_later(void *) {
  usleep(500 * 1000); /* the reply is on its way first */
  IPC_Client::getInstance(true).Reload_Daemon_Settings();
  return nullptr;
}

/* The Connect rows restart the web server this request came through: save
   now, let util pick the change up once the reply has left. */
void commit_after_reply(bool reload_main) {
  settings_commit(reload_main, false);
  pthread_t thread;
  if (pthread_create(&thread, nullptr, reload_util_later, nullptr) == 0)
    pthread_detach(thread);
  else
    IPC_Client::getInstance(true).Reload_Daemon_Settings();
}

void emit_changed(const std::string &requested) {
  cJSON *event = cJSON_CreateObject();
  cJSON_AddStringToObject(event, "domain", "toolbox");
  cJSON_AddStringToObject(event, "resource", requested.c_str());
  remote_emit("changed", onion_cjson::print_owned(event));
}

bool op_page(const std::string &args_json, std::string &result,
             std::string &error) {
  onion_cjson::Root args(args_json);
  if (!args || !cJSON_IsObject(args.get())) {
    error = "bad_request";
    return false;
  }
  const std::string requested = string_arg(args.get(), "resource");
  const std::string resource =
      remote_toolbox::resource_for(requested, debug_settings_xml);
  if (resource.empty()) {
    error = "bad_request";
    return false;
  }
  std::string xml;
  if (!render(resource, approved_arg(args.get()), xml, error))
    return false;
  result = onion_cjson::print_owned(page_json(requested, xml));
  return true;
}

bool op_press(const std::string &args_json, std::string &result,
              std::string &error) {
  onion_cjson::Root args(args_json);
  if (!args || !cJSON_IsObject(args.get())) {
    error = "bad_request";
    return false;
  }
  const std::string requested = string_arg(args.get(), "resource");
  const std::string resource =
      remote_toolbox::resource_for(requested, debug_settings_xml);
  const std::string id = string_arg(args.get(), "id");
  const std::string value = string_arg(args.get(), "value");
  if (resource.empty() || id.empty() || value.size() > 4096) {
    error = "bad_request";
    return false;
  }
  const bool approved = approved_arg(args.get());
  std::string xml;
  if (!render(resource, approved, xml, error))
    return false;
  const remote_toolbox::Row *row = nullptr;
  const std::vector<remote_toolbox::Row> rows = remote_toolbox::rows(xml);
  for (const remote_toolbox::Row &candidate : rows)
    if (candidate.id == id) {
      row = &candidate;
      break;
    }
  if (!row) {
    error = "not_found";
    return false;
  }
  if (!remote_toolbox::actionable(row->kind)) {
    error = "not_actionable";
    return false;
  }
  const RowClass row_class = remote_toolbox::classify(id);
  if (row_class == RowClass::ConsoleOnly) {
    error = "console_only";
    return false;
  }
  /* rows that start code, one-shot actions and the server's own rows only
     for a PIN session or one approved on the TV */
  if (row_class != RowClass::Plain &&
      !cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(args.get(), "trusted"))) {
    error = "approval_required";
    return false;
  }
  if (id.starts_with(remote_toolbox::kPluginUiPrefix)) {
    /* the plugin answers with a new snapshot (plugin_ui_bridge_client) */
    if (dynamic_ui::dispatch_control_on(resource, id, value) !=
        dynamic_ui::DispatchResult::Accepted) {
      error = "unavailable";
      return false;
    }
  } else if (toolbox_remote_press(resource, id, value, row->title) ==
             OnPressResult::NotMine) {
    error = "console_only"; /* a stock row: only Sony's page acts on it */
    return false;
  }
  emit_changed(requested);
  const Press moved = std::move(press);
  press = {};
  if (moved.back > 0) {
    /* the page is gone (a KBM item was deleted): no render, the web closes
       it and the pages above */
    cJSON *out = cJSON_CreateObject();
    cJSON_AddStringToObject(out, "resource", requested.c_str());
    cJSON_AddNumberToObject(out, "back", moved.back);
    result = onion_cjson::print_owned(out);
    return true;
  }
  xml.clear();
  if (!render(resource, approved, xml, error))
    return false;
  cJSON *out = page_json(requested, xml);
  if (!moved.open.empty())
    cJSON_AddStringToObject(out, "open", moved.open.c_str());
  result = onion_cjson::print_owned(out);
  return true;
}

} // namespace

bool toolbox_remote_pressing() { return press.active; }

void toolbox_remote_open(const std::string &file) { press.open = file; }

void toolbox_remote_back(int pages) { press.back = pages; }

OnPressResult toolbox_remote_press(const std::string &resource,
                                   const std::string &id,
                                   const std::string &value,
                                   const std::string &title) {
  /* The TV's handler reloads Home straight away; from the web Home may be
     starting an app, so it goes through the guarded reload. */
  if (id == "id_disp_titleids") {
    const bool on = std::atol(value.c_str()) != 0;
    if (on == g_settings.display_tids)
      return OnPressResult::EarlyReturn;
    g_settings.display_tids = on;
    settings_commit(false, false);
    shellui_request_home_reload();
    return OnPressResult::Handled;
  }
  const toolbox::RouteResult route = route_of(resource);
  OnPressResult result;
  OnPressContext ctx;
  press = {};
  {
    KeepActivePage keep;
    g_ui.active_page = route.page;
    ctx.id = id;
    ctx.value = value;
    ctx.title = title;
    press.active = true;
    result = dispatch_toolbox_press(
        toolbox::onpress_domain_for_page(route.page), ctx);
    press.active = false;
  }
  LOG_INFO("remote: toolbox press %s -> %d", id.c_str(),
           static_cast<int>(result));
  if ((result == OnPressResult::Handled ||
       result == OnPressResult::Consumed) &&
      ctx.dirty) {
    if (remote_toolbox::classify(id) == RowClass::Disconnects)
      commit_after_reply(ctx.reload_main);
    else
      settings_commit(ctx.reload_main, ctx.reload_util);
  }
  /* the TV shows the change too, unless it is between two pages */
  if (result != OnPressResult::NotMine && !toolbox_is_stack_under_transition())
    onion::shellui::settings::refresh_shown();
  return result;
}

void toolbox_remote_register() {
  remote_register("toolbox.page", op_page, true);
  remote_register("toolbox.press", op_press, true);
}
