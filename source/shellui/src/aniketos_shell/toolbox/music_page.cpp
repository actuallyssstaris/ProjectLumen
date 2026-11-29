/* Music during games: librespot-ps5 plays Spotify Connect over games and
 * Kabuki (L3 + R3) controls it. Both are stupiditytries' payloads, GPL-3.0,
 * downloaded only when asked for. */
#include "aniketos_shell/toolbox/music_page.hpp"

#include "aniketos_shell/hardware/firmware_version.hpp"
#include "ipc.hpp"
#include "onion_cjson.hpp"
#include "onpress.hpp"
#include "ps5_settings_ui.hpp"
#include "settings_page_refresh.hpp"
#include "shellui_payload_state.hpp"
#include "shellui_payloads.hpp"
#include "toolbox_i18n.hpp"

#include <onion/payload_config.h>

#include <pthread.h>
#include <string>
#include <unistd.h>

namespace {

constexpr const char *kKabuki = "kabuki-ps5.elf";
constexpr const char *kPlayer = "librespot-ps5.elf";
/* The only firmware the player has been tested on. */
constexpr const char *kTestedFirmware = "13.20";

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

bool at_boot() {
  PayloadEntry entry;
  return find_payload(kPlayer, &entry) &&
         access((entry.shellui_path + ".auto_start").c_str(), F_OK) == 0;
}

std::string state_text(std::string *version) {
  std::string json;
  IPC_Client::getInstance(true).LumenTool("music", "status", "", json);
  onion_cjson::Root root(json);
  if (root)
    *version = onion_cjson::string_item(root.get(), "version", "");
  if (root && std::string(onion_cjson::string_item(root.get(), "state", "")) == "running")
    return toolbox_i18n::tr("music.state.getting");
  PayloadEntry player;
  if (!find_payload(kPlayer, &player))
    return toolbox_i18n::tr("mods.engine.missing");
  return toolbox_i18n::tr(shellui_payload_is_running(player.tid.c_str())
                              ? "mods.engine.running"
                              : "mods.engine.stopped");
}

bool page_model(ps5ui::Node &model) {
  ps5ui::Page page("id_music_page", toolbox_i18n::tr("music.title"));
  page.root_restorable(false);
  std::string version;
  const std::string state = state_text(&version);
  std::string line = toolbox_i18n::format("mods.engine.state_fmt", state.c_str());
  if (!version.empty())
    line += " · " + version;
  page.label("id_music_state", line);

  OrbisKernelSwVersion fw{};
  const std::string firmware =
      AniketosShell::Firmware::Read(fw) ? AniketosShell::Firmware::Short(fw) : "";
  if (!firmware.empty() && firmware != kTestedFirmware)
    page.label("id_music_fw",
               toolbox_i18n::format("music.fw_fmt", firmware.c_str()));

  page.button("id_music_get",
              toolbox_i18n::tr(version.empty() ? "music.get" : "music.update"),
              toolbox_i18n::tr("music.get.sub"))
      .button("id_music_start", toolbox_i18n::tr("music.start"),
              toolbox_i18n::tr("music.start.sub"))
      .button("id_music_stop", toolbox_i18n::tr("music.stop"))
      .button("id_music_boot", toolbox_i18n::tr("mods.engine.boot"),
              toolbox_i18n::tr(at_boot() ? "mods.on" : "mods.off"))
      .label("id_music_howto", toolbox_i18n::tr("music.howto"))
      .label("id_music_credit", toolbox_i18n::tr("music.credit"));
  model = page.root();
  return true;
}

/* librespot-ps5 refuses to start without Kabuki, so it waits for it. */
void *start_player_later(void *) {
  for (int i = 0; i < 20; ++i) {
    PayloadEntry kabuki;
    if (find_payload(kKabuki, &kabuki) &&
        shellui_payload_is_running(kabuki.tid.c_str()))
      break;
    usleep(500 * 1000);
  }
  PayloadEntry player;
  if (find_payload(kPlayer, &player) &&
      !shellui_payload_is_running(player.tid.c_str()))
    shellui_payload_start(player);
  return nullptr;
}

OnPressResult id_music_get(OnPressContext &ctx) {
  ctx.dirty = false;
  std::string json;
  notify(IPC_Client::getInstance(true).LumenTool("music", "get", "", json)
             ? "notify.mods.engine_getting"
             : "notify.mods.engine_failed");
  return OnPressResult::Consumed;
}

OnPressResult id_music_start(OnPressContext &ctx) {
  ctx.dirty = false;
  PayloadEntry kabuki, player;
  if (!find_payload(kKabuki, &kabuki) || !find_payload(kPlayer, &player)) {
    notify("notify.mods.engine_missing");
    return OnPressResult::Consumed;
  }
  if (!shellui_payload_is_running(kabuki.tid.c_str()))
    shellui_payload_start(kabuki);
  pthread_t thread{};
  if (pthread_create(&thread, nullptr, start_player_later, nullptr) == 0)
    pthread_detach(thread);
  onion::shellui::settings::refresh(ctx.instance);
  return OnPressResult::Consumed;
}

OnPressResult id_music_stop(OnPressContext &ctx) {
  ctx.dirty = false;
  PayloadEntry entry;
  if (find_payload(kPlayer, &entry))
    shellui_payload_stop(entry);
  if (find_payload(kKabuki, &entry))
    shellui_payload_stop(entry);
  onion::shellui::settings::refresh(ctx.instance);
  return OnPressResult::Consumed;
}

/* Kabuki is enabled first so it gets the higher priority and loads first;
   the player also waits a few seconds after it. */
OnPressResult id_music_boot(OnPressContext &ctx) {
  ctx.dirty = false;
  PayloadEntry kabuki, player;
  if (!find_payload(kKabuki, &kabuki) || !find_payload(kPlayer, &player)) {
    notify("notify.mods.engine_missing");
    return OnPressResult::Consumed;
  }
  const bool enable = !at_boot();
  shellui_payload_set_autostart(kabuki, enable);
  shellui_payload_set_autostart(player, enable);
  if (enable) {
    OnionPayloadConfig config;
    onion_payload_config_load(player.shellui_path.c_str(), &config);
    if (config.delay_seconds < 5) {
      config.delay_seconds = 5;
      onion_payload_config_save(player.shellui_path.c_str(), &config);
    }
  }
  onion::shellui::settings::refresh(ctx.instance);
  return OnPressResult::Consumed;
}

const OnPressExactEntry kExact[] = {
    {"id_music_get", id_music_get},
    {"id_music_start", id_music_start},
    {"id_music_stop", id_music_stop},
    {"id_music_boot", id_music_boot},
};

} // namespace

const OnPressExactEntry *onpress_music_exact(size_t *count) {
  *count = sizeof(kExact) / sizeof(kExact[0]);
  return kExact;
}

namespace MusicPage {

void GenerateXml(std::string &xml) {
  ps5ui::Node model;
  page_model(model);
  xml = onion::shellui::settings::publish(model, page_model);
}

} // namespace MusicPage
