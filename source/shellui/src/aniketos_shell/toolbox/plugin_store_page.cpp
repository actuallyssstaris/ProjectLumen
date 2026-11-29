/* Free open-source plugins, downloaded by util. */
#include "aniketos_shell/toolbox/plugin_store_page.hpp"

#include "ipc.hpp"
#include "onion_cjson.hpp"
#include "onpress.hpp"
#include "ps5_settings_ui.hpp"
#include "settings_page_refresh.hpp"
#include "toolbox_i18n.hpp"

#include <string>

namespace {

constexpr const char *kPrefix = "id_pstore_";

std::string list() {
  std::string json;
  IPC_Client::getInstance(true).LumenTool("plugstore", "list", "", json);
  return json;
}

bool page_model(ps5ui::Node &model) {
  ps5ui::Page page("id_plugin_store", toolbox_i18n::tr("plugins.store"));
  page.root_restorable(false);
  page.label("id_pstore_intro", toolbox_i18n::tr("plugins.store.intro"),
             ps5ui::Style::Center);
  onion_cjson::Root root(list());
  const cJSON *items =
      root ? cJSON_GetObjectItemCaseSensitive(root.get(), "items") : nullptr;
  const cJSON *item = nullptr;
  cJSON_ArrayForEach(item, items) {
    const std::string id = onion_cjson::string_item(item, "id", "");
    const std::string state = onion_cjson::string_item(item, "state", "");
    const std::string version = onion_cjson::string_item(item, "version", "");
    const std::string title = onion_cjson::string_item(item, "title", "");
    const bool installed =
        cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(item, "installed"));
    std::string sub = toolbox_i18n::format(
        "plugins.store.by_fmt", onion_cjson::string_item(item, "author", "").c_str(),
        onion_cjson::string_item(item, "license", "").c_str());
    if (!title.empty())
      sub += " · " + title;
    if (state == "running")
      sub += std::string(" · ") + toolbox_i18n::tr("plugins.store.getting");
    else if (state == "error")
      sub += std::string(" · ") + toolbox_i18n::tr("plugins.store.failed");
    else if (installed)
      sub += " · " + toolbox_i18n::format("plugins.store.installed_fmt",
                                          version.empty() ? "?" : version.c_str());
    page.button(kPrefix + id,
                onion_cjson::string_item(item, "name", "") + " · " +
                    toolbox_i18n::tr(installed ? "plugins.store.update"
                                               : "plugins.store.get"),
                sub);
  }
  page.button("id_pstore_refresh", toolbox_i18n::tr("payload_center.refresh"));
  model = page.root();
  return true;
}

OnPressResult refresh(OnPressContext &ctx) {
  ctx.dirty = false;
  onion::shellui::settings::refresh(ctx.instance);
  return OnPressResult::Consumed;
}

OnPressResult get(OnPressContext &ctx, const std::string &id) {
  ctx.dirty = false;
  std::string json;
  if (!IPC_Client::getInstance(true).LumenTool("plugstore", "get", id, json))
    notify("notify.store.busy");
  onion::shellui::settings::refresh(ctx.instance);
  return OnPressResult::Consumed;
}

OnPressResult get_orbiskate(OnPressContext &ctx) { return get(ctx, "orbiskate"); }
OnPressResult get_turbo5(OnPressContext &ctx) { return get(ctx, "turbo5"); }
OnPressResult get_infinity(OnPressContext &ctx) { return get(ctx, "infinity_base"); }

const OnPressExactEntry kExact[] = {
    {"id_pstore_refresh", refresh},
    {"id_pstore_orbiskate", get_orbiskate},
    {"id_pstore_turbo5", get_turbo5},
    {"id_pstore_infinity_base", get_infinity},
};

} // namespace

const OnPressExactEntry *onpress_plugin_store_exact(size_t *count) {
  *count = sizeof(kExact) / sizeof(kExact[0]);
  return kExact;
}

namespace PluginStorePage {

void GenerateXml(std::string &xml) {
  ps5ui::Node model;
  page_model(model);
  xml = onion::shellui::settings::publish(model, page_model);
}

} // namespace PluginStorePage
