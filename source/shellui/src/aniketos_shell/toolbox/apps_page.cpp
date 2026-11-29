#include "aniketos_shell/toolbox/apps_page.hpp"

#include "ipc.hpp"
#include "onion_cjson.hpp"
#include "onpress.hpp"
#include "ps5_settings_ui.hpp"
#include "settings_page_refresh.hpp"
#include "shellui_state.hpp"
#include "toolbox_i18n.hpp"

#include <cstdlib>
#include <cstring>
#include <ctime>
#include <mutex>
#include <string>
#include <vector>

namespace {

constexpr const char *kPrefix = "id_apps_get_";
constexpr size_t kMaxShown = 60;

struct App {
  std::string id, name, category, version;
  bool featured = false, installed = false;
};

std::mutex s_mutex;
std::vector<App> s_apps;
std::string s_status, s_shown_status;
time_t s_last_poll = 0;

std::string str(const cJSON *object, const char *key) {
  return onion_cjson::string_item(object, key, "");
}

void load_list() {
  std::string json;
  IPC_Client::getInstance(true).LumenTool("apps", "list", "", json);
  onion_cjson::Root root(json);
  const cJSON *list =
      root ? cJSON_GetObjectItemCaseSensitive(root.get(), "apps") : nullptr;
  std::vector<App> apps;
  const cJSON *item = nullptr;
  cJSON_ArrayForEach(item, list) {
    App app;
    app.id = str(item, "id");
    app.name = str(item, "name");
    app.category = str(item, "category");
    app.version = str(item, "version");
    app.featured = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(item, "featured"));
    app.installed = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(item, "installed"));
    if (!app.id.empty())
      apps.push_back(std::move(app));
    if (apps.size() >= kMaxShown)
      break;
  }
  std::lock_guard<std::mutex> lock(s_mutex);
  s_apps = std::move(apps);
}

std::string status_text(const std::string &json) {
  onion_cjson::Root root(json);
  if (!root)
    return {};
  const std::string state = str(root.get(), "state");
  const std::string id = str(root.get(), "id");
  if (state == "running")
    return toolbox_i18n::format("apps.installing_fmt", id.c_str(),
                                onion_cjson::int_item(root.get(), "progress", 0));
  if (state == "ok")
    return toolbox_i18n::format("apps.installed_fmt", id.c_str());
  if (state == "error")
    return toolbox_i18n::format("apps.failed_fmt", id.c_str(),
                                str(root.get(), "error").c_str());
  return {};
}

bool page_model(ps5ui::Node &model) {
  std::vector<App> apps;
  std::string status;
  {
    std::lock_guard<std::mutex> lock(s_mutex);
    apps = s_apps;
    status = s_status;
  }
  ps5ui::Page page("id_apps_page", toolbox_i18n::tr("apps.title"));
  page.root_restorable(false);
  page.label("id_apps_status",
             status.empty() ? toolbox_i18n::tr("apps.source") : status,
             ps5ui::Style::Center);
  if (apps.empty())
    page.label("id_apps_none", toolbox_i18n::tr("apps.empty"),
               ps5ui::Style::Center);
  for (size_t i = 0; i < apps.size(); ++i) {
    const App &app = apps[i];
    std::string sub = app.category + " · " + app.version;
    if (app.installed)
      sub += std::string(" · ") + toolbox_i18n::tr("apps.is_installed");
    page.button(kPrefix + std::to_string(i),
                (app.featured ? "★ " : "") + app.name, sub);
  }
  model = page.root();
  return true;
}

OnPressResult on_get(OnPressContext &ctx, const std::string &suffix) {
  ctx.dirty = false;
  std::string id;
  {
    std::lock_guard<std::mutex> lock(s_mutex);
    const size_t index = std::strtoul(suffix.c_str(), nullptr, 10);
    if (index < s_apps.size())
      id = s_apps[index].id;
  }
  std::string json;
  if (id.empty() ||
      !IPC_Client::getInstance(true).LumenTool("apps", "install", id, json))
    notify("notify.apps.busy");
  {
    std::lock_guard<std::mutex> lock(s_mutex);
    s_status = status_text(json);
  }
  onion::shellui::settings::refresh(ctx.instance);
  return OnPressResult::Consumed;
}

OnPressResult id_apps_get(OnPressContext &ctx) {
  return on_get(ctx, ctx.id.substr(std::strlen(kPrefix)));
}

const OnPressPrefixEntry kPrefixTable[] = {{kPrefix, id_apps_get}};

} // namespace

const OnPressPrefixEntry *onpress_apps_prefix(size_t *count) {
  *count = sizeof(kPrefixTable) / sizeof(kPrefixTable[0]);
  return kPrefixTable;
}

namespace AppsPage {

void GenerateXml(std::string &xml) {
  load_list();
  ps5ui::Node model;
  page_model(model);
  xml = onion::shellui::settings::publish(model, page_model);
}

void Tick() {
  if (g_ui.active_page != toolbox::Page::Apps)
    return;
  const time_t now = std::time(nullptr);
  if (now == s_last_poll)
    return;
  s_last_poll = now;
  std::string json;
  IPC_Client::getInstance(true).LumenTool("apps", "status", "", json);
  const std::string text = status_text(json);
  bool changed = false;
  {
    std::lock_guard<std::mutex> lock(s_mutex);
    s_status = text;
    changed = s_status != s_shown_status;
    s_shown_status = s_status;
  }
  if (changed)
    onion::shellui::settings::refresh_shown();
}

} // namespace AppsPage

namespace {

OnPressResult id_download_patches(OnPressContext &ctx) {
  ctx.dirty = false;
  std::string json;
  notify(IPC_Client::getInstance(true).LumenTool("patches", "sync", "", json)
             ? "notify.patches.started"
             : "notify.patches.busy");
  return OnPressResult::Consumed;
}

const OnPressExactEntry kStoreExact[] = {
    {"id_download_patches", id_download_patches},
};

} // namespace

const OnPressExactEntry *onpress_store_exact(size_t *count) {
  *count = sizeof(kStoreExact) / sizeof(kStoreExact[0]);
  return kStoreExact;
}
