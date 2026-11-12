#include "aniketos_shell/toolbox/bt_audio_page.hpp"

#include "bt_audio_status.hpp"
#include "hooked_funcs.hpp"
#include "ipc.hpp"
#include "onpress.hpp"
#include "ps5_settings_ui.hpp"
#include "settings_page_refresh.hpp"
#include "shellui_state.hpp"
#include "toolbox_i18n.hpp"

#include <onion/distribution.h>
#include <onion/platform.h>

#include <atomic>
#include <ctime>
#include <mutex>
#include <pthread.h>
#include <string>
#include <unistd.h>

namespace {

using bt_audio_status::Device;
using bt_audio_status::Status;

constexpr const char *kPairPrefix = "id_bt_audio_pair_";
constexpr const char *kUsePrefix = "id_bt_audio_use_";
constexpr const char *kForgetPrefix = "id_bt_audio_forget_";

struct PageState {
  std::mutex mutex;
  Status status;      /* util's last answer */
  std::string shown;  /* the answer the rows on the TV were built from */
  std::string latest; /* the answer the poll read last */
};
PageState s_page;
std::atomic<bool> s_poll_alive{false};
std::atomic<time_t> s_last_tick{0};

/* util's answer, kept for the rows; false when util did not answer. */
bool store(const std::string &json) {
  Status status;
  if (!bt_audio_status::unpack(json, &status))
    return false;
  std::lock_guard<std::mutex> lock(s_page.mutex);
  s_page.status = std::move(status);
  s_page.latest = json;
  return true;
}

Status current() {
  std::lock_guard<std::mutex> lock(s_page.mutex);
  return s_page.status;
}

/* While the page is on the TV: util's state once a second. */
void *poll_worker(void *) {
  IPC_Client &ipc = IPC_Client::getInstance(true);
  while (std::time(nullptr) - s_last_tick.load(std::memory_order_relaxed) < 3) {
    std::string json;
    if (ipc.BtAudioStatus(json))
      store(json);
    usleep(1000 * 1000);
  }
  s_poll_alive.store(false, std::memory_order_release);
  return nullptr;
}

/* The engine's state as a line for the TV. */
std::string status_text(const Status &status) {
  if (!g_settings.bt_audio_enabled)
    return toolbox_i18n::tr("bt_audio.state.off");
  /* "pairing NAME", "connecting NAME": the name is the rest of the line */
  const size_t space = status.detail.find(' ');
  const std::string rest =
      space == std::string::npos ? std::string() : status.detail.substr(space + 1);
  const std::string name = !status.device.empty() ? status.device : rest;
  if (!status.running || status.state == "off" || status.state == "starting" ||
      status.state == "stopped")
    return toolbox_i18n::tr("bt_audio.state.starting");
  if (status.state == "streaming" || status.state == "connected") {
    std::string text =
        toolbox_i18n::format("bt_audio.state.playing_fmt", name.c_str());
    if (status.battery >= 0)
      text += " · " + toolbox_i18n::format("bt_audio.battery_fmt", status.battery);
    return text;
  }
  if (status.state == "scanning")
    return toolbox_i18n::tr("bt_audio.state.scanning");
  if (status.state == "waiting-selection")
    return toolbox_i18n::tr("bt_audio.state.choose");
  if (status.state == "pairing")
    return toolbox_i18n::format("bt_audio.state.pairing_fmt", name.c_str());
  if (status.state == "connecting")
    return toolbox_i18n::format("bt_audio.state.connecting_fmt", name.c_str());
  if (status.state == "reconnecting")
    return toolbox_i18n::tr("bt_audio.state.reconnecting");
  if (status.state == "error") /* the engine's own word for what failed */
    return toolbox_i18n::format("bt_audio.state.error_fmt", rest.c_str());
  return toolbox_i18n::tr("bt_audio.state.disconnected");
}

const char *adapter_text() {
  switch (g_settings.bt_audio_adapter) {
  case 1:
    return toolbox_i18n::tr("bt_audio.adapter.console");
  case 2:
    return toolbox_i18n::tr("bt_audio.adapter.usb");
  default:
    return toolbox_i18n::tr("bt_audio.adapter.auto");
  }
}

std::string device_title(const Device &device) {
  return device.name.empty() ? device.address : device.name;
}

/* Labels, toggles and buttons only, so the page can be redrawn in place. */
bool page_model(ps5ui::Node &model) {
  const Status status = current();
  const bool on = g_settings.bt_audio_enabled;
  const bool linked = status.state == "streaming" ||
                      status.state == "connected" ||
                      status.state == "connecting" || status.state == "pairing";
  ps5ui::Page page("id_bt_audio_page", toolbox_i18n::tr("bt_audio.title"));
  page.root_restorable(false).root_focus("id_bt_audio_enabled");
  page.label("id_bt_audio_info", toolbox_i18n::tr("bt_audio.info"),
             ps5ui::Style::Center)
      .toggle("id_bt_audio_enabled", toolbox_i18n::tr("bt_audio.enabled"), on,
              toolbox_i18n::tr("bt_audio.enabled.sub"))
      .label("id_bt_audio_status",
             std::string(toolbox_i18n::tr("bt_audio.status")) + ": " +
                 status_text(status));
  if (on && status.running) {
    page.button("id_bt_audio_scan", toolbox_i18n::tr("bt_audio.scan"),
                toolbox_i18n::tr("bt_audio.scan.sub"));
    for (const Device &device : status.found)
      page.button(kPairPrefix + bt_audio_status::address_key(device.address),
                  device_title(device), toolbox_i18n::tr("bt_audio.pair.sub"));
    for (const Device &device : status.saved)
      page.button(kUsePrefix + bt_audio_status::address_key(device.address),
                  device_title(device),
                  toolbox_i18n::tr(device.current && linked
                                       ? "bt_audio.use.current"
                                       : "bt_audio.use.sub"));
    /* The Toolbox has no slider: two buttons step the volume and show it.
       Only while headphones play; the rows follow the headphones' own
       volume buttons with the page's next look at util. */
    if (status.volume >= 0) {
      const std::string volume = std::to_string(status.volume) + "%";
      page.button("id_bt_audio_volume_up",
                  toolbox_i18n::tr("bt_audio.volume.up"), volume)
          .button("id_bt_audio_volume_down",
                  toolbox_i18n::tr("bt_audio.volume.down"), volume);
    }
    if (linked)
      page.button("id_bt_audio_disconnect",
                  toolbox_i18n::tr("bt_audio.disconnect"));
    for (const Device &device : status.saved)
      page.button(kForgetPrefix + bt_audio_status::address_key(device.address),
                  toolbox_i18n::format("bt_audio.forget_fmt",
                                       device_title(device).c_str()),
                  std::nullopt, std::nullopt, std::nullopt, ps5ui::Style::None,
                  toolbox_i18n::tr("bt_audio.forget.confirm"),
                  toolbox_i18n::confirm_phrase());
  }
  page.button("id_bt_audio_adapter", toolbox_i18n::tr("bt_audio.adapter"),
              adapter_text())
      .label("id_bt_audio_adapter_info", toolbox_i18n::tr("bt_audio.adapter.info"))
      .label("id_bt_audio_firmware",
             std::string(toolbox_i18n::tr("bt_audio.adapter.firmware")) + ": " +
                 ONION_DIST_DATA_ROOT "/bt_audio/firmware");
  model = page.root();
  return true;
}

/* A command for the engine; its answer is the new state. */
OnPressResult send(OnPressContext &ctx, const char *command,
                   const std::string &argument) {
  ctx.dirty = false;
  std::string json;
  const bool done =
      IPC_Client::getInstance(true).BtAudioCommand(command, argument, json);
  LOG_INFO("bt_audio: %s %s", command, done ? "sent" : "refused");
  if (!done)
    notify("notify.bt_audio.command_failed");
  if (store(json))
    onion::shellui::settings::refresh(ctx.instance);
  return OnPressResult::Consumed;
}

OnPressResult id_bt_audio_enabled(OnPressContext &ctx) {
  const bool on = std::atol(ctx.value.c_str()) != 0;
  if (on == g_settings.bt_audio_enabled)
    return OnPressResult::EarlyReturn;
  g_settings.bt_audio_enabled = on;
  ctx.reload_util = true; /* util starts or stops the engine on the reload */
  LOG_INFO("bt_audio: switched %s", on ? "on" : "off");
  return OnPressResult::Handled;
}

OnPressResult id_bt_audio_scan(OnPressContext &ctx) {
  return send(ctx, "scan", "");
}

OnPressResult id_bt_audio_disconnect(OnPressContext &ctx) {
  return send(ctx, "disconnect", "");
}

/* One step up or down from what the row shows. */
OnPressResult step_volume(OnPressContext &ctx, bool up) {
  const int now = current().volume;
  if (now < 0) { /* the headphones went away since the row was drawn */
    ctx.dirty = false;
    onion::shellui::settings::refresh(ctx.instance);
    return OnPressResult::Consumed;
  }
  return send(ctx, "volume",
              std::to_string(bt_audio_status::volume_step(now, up)));
}

OnPressResult id_bt_audio_volume_up(OnPressContext &ctx) {
  return step_volume(ctx, true);
}

OnPressResult id_bt_audio_volume_down(OnPressContext &ctx) {
  return step_volume(ctx, false);
}

/* Automatic, the console's chip, a USB adapter, and round again. */
OnPressResult id_bt_audio_adapter(OnPressContext &ctx) {
  g_settings.bt_audio_adapter = (g_settings.bt_audio_adapter + 1) % 3;
  ctx.reload_util = true; /* a running engine reopens Bluetooth */
  LOG_INFO("bt_audio: adapter choice %d", g_settings.bt_audio_adapter);
  onion::shellui::settings::refresh(ctx.instance);
  return OnPressResult::Consumed;
}

/* id_bt_audio_<what>_AABBCCDDEEFF */
OnPressResult with_address(OnPressContext &ctx, const char *prefix,
                           const char *command) {
  const std::string address = bt_audio_status::address_from_key(
      ctx.id.substr(std::char_traits<char>::length(prefix)));
  if (address.empty())
    return OnPressResult::NotMine;
  return send(ctx, command, address);
}

OnPressResult id_bt_audio_pair(OnPressContext &ctx) {
  return with_address(ctx, kPairPrefix, "connect");
}

OnPressResult id_bt_audio_use(OnPressContext &ctx) {
  return with_address(ctx, kUsePrefix, "connect");
}

OnPressResult id_bt_audio_forget(OnPressContext &ctx) {
  return with_address(ctx, kForgetPrefix, "forget");
}

const OnPressExactEntry kExact[] = {
    {"id_bt_audio_enabled", id_bt_audio_enabled},
    {"id_bt_audio_scan", id_bt_audio_scan},
    {"id_bt_audio_disconnect", id_bt_audio_disconnect},
    {"id_bt_audio_volume_up", id_bt_audio_volume_up},
    {"id_bt_audio_volume_down", id_bt_audio_volume_down},
    {"id_bt_audio_adapter", id_bt_audio_adapter},
};

const OnPressPrefixEntry kPrefix[] = {
    {kPairPrefix, id_bt_audio_pair},
    {kUsePrefix, id_bt_audio_use},
    {kForgetPrefix, id_bt_audio_forget},
};

} // namespace

const OnPressExactEntry *onpress_bt_audio_exact(size_t *count) {
  *count = sizeof(kExact) / sizeof(kExact[0]);
  return kExact;
}

const OnPressPrefixEntry *onpress_bt_audio_prefix(size_t *count) {
  *count = sizeof(kPrefix) / sizeof(kPrefix[0]);
  return kPrefix;
}

namespace BtAudioPage {

void GenerateXml(std::string &xml) {
  /* the first picture is util's state now, not the one of the last visit */
  std::string json;
  if (!IPC_Client::getInstance(true).BtAudioStatus(json) || !store(json)) {
    std::lock_guard<std::mutex> lock(s_page.mutex);
    s_page.status = {};
    s_page.latest.clear();
  }
  {
    std::lock_guard<std::mutex> lock(s_page.mutex);
    s_page.shown = s_page.latest;
  }
  ps5ui::Node model;
  page_model(model);
  xml = onion::shellui::settings::publish(model, page_model);
}

void Tick() {
  if (g_ui.active_page != toolbox::Page::BtAudio)
    return;
  s_last_tick.store(std::time(nullptr), std::memory_order_relaxed);
  if (!s_poll_alive.exchange(true, std::memory_order_acq_rel)) {
    pthread_t thread{};
    if (pthread_create(&thread, nullptr, poll_worker, nullptr) == 0)
      pthread_detach(thread);
    else
      s_poll_alive.store(false, std::memory_order_release);
  }
  bool changed = false;
  {
    std::lock_guard<std::mutex> lock(s_page.mutex);
    changed = s_page.latest != s_page.shown;
    s_page.shown = s_page.latest;
  }
  if (changed)
    onion::shellui::settings::refresh_shown();
}

} // namespace BtAudioPage
