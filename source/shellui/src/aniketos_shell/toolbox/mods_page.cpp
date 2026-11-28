#include "aniketos_shell/toolbox/mods_page.hpp"

#include "ipc.hpp"
#include "onion_cjson.hpp"
#include "onpress.hpp"
#include "ps5_settings_ui.hpp"
#include "settings_page_refresh.hpp"
#include "shellui_payload_state.hpp"
#include "shellui_payloads.hpp"
#include "toolbox_i18n.hpp"

#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>
#include <vector>

namespace {

/* The engine is downloaded only when someone wants mods. */
constexpr const char *kEngineUrl =
    "https://github.com/illusionyy/ps-patch-system/releases/download/"
    "38108724867/patch-bundle-loader-prospero.elf";
constexpr const char *kEngineFile = "patch-bundle-loader-prospero.elf";
constexpr const char *kNeoUrl =
    "https://github.com/gasb07/NeoEnabler/releases/download/0.7.0/neo-manager.elf";
constexpr const char *kNeoFile = "neo-manager.elf";
constexpr const char *kTogglePrefix = "id_mods_t_";

std::mutex s_mutex;
std::vector<std::string> s_keys; /* "<TITLEID>/<mod>" per toggle row */

bool find_payload(const char *file, PayloadEntry *out) {
  for (const PayloadEntry &entry : shellui_scan_payloads()) {
    const size_t at = entry.path.rfind('/');
    if (entry.path.compare(at == std::string::npos ? 0 : at + 1,
                           std::string::npos, file) == 0) {
      *out = entry;
      return true;
    }
  }
  return false;
}

std::string engine_state(const char *file) {
  PayloadEntry entry;
  if (!find_payload(file, &entry))
    return toolbox_i18n::tr("mods.engine.missing");
  return shellui_payload_is_running(entry.tid.c_str())
             ? toolbox_i18n::tr("mods.engine.running")
             : toolbox_i18n::tr("mods.engine.stopped");
}

void add_engine(ps5ui::Group &g) {
  g.label("id_mods_engine_state",
          toolbox_i18n::format("mods.engine.state_fmt", engine_state(kEngineFile).c_str()))
      .button("id_mods_engine_get", toolbox_i18n::tr("mods.engine.get"),
              toolbox_i18n::tr("mods.engine.get.sub"))
      .button("id_mods_engine_start", toolbox_i18n::tr("mods.engine.start"))
      .button("id_mods_engine_stop", toolbox_i18n::tr("mods.engine.stop"),
              toolbox_i18n::tr("mods.engine.stop.sub"))
      .button("id_download_patches", toolbox_i18n::tr("patches.download"),
              toolbox_i18n::tr("patches.download.sub"))
      .button("id_mods_neo_get", toolbox_i18n::tr("mods.neo.get"),
              toolbox_i18n::format("mods.engine.state_fmt",
                                   engine_state(kNeoFile).c_str()));
}

bool page_model(ps5ui::Node &model) {
  std::string json;
  IPC_Client::getInstance(true).LumenTool("mods", "list", "", json);
  onion_cjson::Root root(json);
  const cJSON *games =
      root ? cJSON_GetObjectItemCaseSensitive(root.get(), "games") : nullptr;

  ps5ui::Page page("id_mods_page", toolbox_i18n::tr("mods.title"));
  page.root_restorable(false);
  page.group("id_mods_engine", toolbox_i18n::tr("mods.engine"), add_engine,
             toolbox_i18n::tr("mods.engine.sub"));

  std::vector<std::string> keys;
  if (!cJSON_IsArray(games) || cJSON_GetArraySize(games) == 0)
    page.label("id_mods_none", toolbox_i18n::tr("mods.empty"));
  const cJSON *game = nullptr;
  cJSON_ArrayForEach(game, games) {
    const std::string titleid = onion_cjson::string_item(game, "id", "");
    const cJSON *mods = cJSON_GetObjectItemCaseSensitive(game, "mods");
    page.label("id_mods_game_" + titleid, "★ " + titleid);
    const cJSON *mod = nullptr;
    cJSON_ArrayForEach(mod, mods) {
      const std::string id = onion_cjson::string_item(mod, "id", "");
      const std::string name = onion_cjson::string_item(mod, "name", id.c_str());
      const bool on = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(mod, "enabled"));
      std::string sub = toolbox_i18n::tr(on ? "mods.on" : "mods.off");
      const std::string version = onion_cjson::string_item(mod, "version", "");
      const std::string author = onion_cjson::string_item(mod, "author", "");
      if (!version.empty())
        sub += " · " + version;
      if (!author.empty())
        sub += " · " + author;
      page.button(kTogglePrefix + std::to_string(keys.size()), name, sub,
                  std::string(onion_cjson::string_item(mod, "about", "")));
      keys.push_back(titleid + "/" + id);
    }
  }
  {
    std::lock_guard<std::mutex> lock(s_mutex);
    s_keys = std::move(keys);
  }
  model = page.root();
  return true;
}

void install(const char *url) {
  std::string out;
  notify(IPC_Client::getInstance(true).InstallPayloadFromUrl(url, true, out)
             ? "notify.mods.engine_getting"
             : "notify.mods.engine_failed");
}

OnPressResult id_mods_engine_get(OnPressContext &ctx) {
  ctx.dirty = false;
  install(kEngineUrl);
  return OnPressResult::Consumed;
}

OnPressResult id_mods_neo_get(OnPressContext &ctx) {
  ctx.dirty = false;
  install(kNeoUrl);
  return OnPressResult::Consumed;
}

/* NeoEnabler has to start after the engine, so it starts with it. */
OnPressResult id_mods_engine_start(OnPressContext &ctx) {
  ctx.dirty = false;
  PayloadEntry engine, neo;
  if (!find_payload(kEngineFile, &engine)) {
    notify("notify.mods.engine_missing");
    return OnPressResult::Consumed;
  }
  if (!shellui_payload_is_running(engine.tid.c_str()))
    shellui_payload_start(engine);
  if (find_payload(kNeoFile, &neo) && !shellui_payload_is_running(neo.tid.c_str()))
    shellui_payload_start(neo);
  onion::shellui::settings::refresh(ctx.instance);
  return OnPressResult::Consumed;
}

OnPressResult id_mods_engine_stop(OnPressContext &ctx) {
  ctx.dirty = false;
  PayloadEntry entry;
  if (find_payload(kNeoFile, &entry))
    shellui_payload_stop(entry);
  if (find_payload(kEngineFile, &entry))
    shellui_payload_stop(entry);
  onion::shellui::settings::refresh(ctx.instance);
  return OnPressResult::Consumed;
}

OnPressResult id_mods_toggle(OnPressContext &ctx) {
  ctx.dirty = false;
  std::string key;
  {
    std::lock_guard<std::mutex> lock(s_mutex);
    const size_t index =
        std::strtoul(ctx.id.c_str() + std::strlen(kTogglePrefix), nullptr, 10);
    if (index < s_keys.size())
      key = s_keys[index];
  }
  std::string json;
  if (key.empty() ||
      !IPC_Client::getInstance(true).LumenTool("mods", "toggle", key, json))
    notify("notify.mods.toggle_failed");
  onion::shellui::settings::refresh(ctx.instance);
  return OnPressResult::Consumed;
}

const OnPressExactEntry kExact[] = {
    {"id_mods_engine_get", id_mods_engine_get},
    {"id_mods_neo_get", id_mods_neo_get},
    {"id_mods_engine_start", id_mods_engine_start},
    {"id_mods_engine_stop", id_mods_engine_stop},
};

const OnPressPrefixEntry kPrefix[] = {{kTogglePrefix, id_mods_toggle}};

} // namespace

const OnPressExactEntry *onpress_mods_exact(size_t *count) {
  *count = sizeof(kExact) / sizeof(kExact[0]);
  return kExact;
}

const OnPressPrefixEntry *onpress_mods_prefix(size_t *count) {
  *count = sizeof(kPrefix) / sizeof(kPrefix[0]);
  return kPrefix;
}

namespace ModsPage {

void GenerateXml(std::string &xml) {
  ps5ui::Node model;
  page_model(model);
  xml = onion::shellui::settings::publish(model, page_model);
}

} // namespace ModsPage
