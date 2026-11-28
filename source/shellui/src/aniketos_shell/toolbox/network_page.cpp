#include "aniketos_shell/toolbox/network_page.hpp"

#include "external_symbols.hpp"
#include "ipc.hpp"
#include "onion_cjson.hpp"
#include "onpress.hpp"
#include "ps5_settings_ui.hpp"
#include "settings_page_refresh.hpp"
#include "shellui_state.hpp"
#include "toolbox_i18n.hpp"

#include <atomic>
#include <ctime>
#include <mutex>
#include <pthread.h>
#include <string>
#include <unistd.h>

namespace {

struct Test {
  std::string state = "idle", kind, error;
  int progress = -1, latency_ms = -1;
  double mbps = -1;
};

std::mutex s_mutex;
Test s_test;
std::string s_latest, s_shown; /* util's last answer, and the one on the TV */
std::atomic<bool> s_poll_alive{false};
std::atomic<time_t> s_last_tick{0};

void store(const std::string &json) {
  onion_cjson::Root root(json);
  if (!root || !cJSON_IsObject(root.get()))
    return;
  Test t;
  t.state = onion_cjson::string_item(root.get(), "state", "idle");
  t.kind = onion_cjson::string_item(root.get(), "kind", "");
  t.error = onion_cjson::string_item(root.get(), "error", "");
  t.progress = onion_cjson::int_item(root.get(), "progress", -1);
  t.latency_ms = onion_cjson::int_item(root.get(), "latency_ms", -1);
  const cJSON *mbps = cJSON_GetObjectItemCaseSensitive(root.get(), "mbps");
  t.mbps = cJSON_IsNumber(mbps) ? mbps->valuedouble : -1;
  std::lock_guard<std::mutex> lock(s_mutex);
  s_test = t;
  s_latest = json;
}

Test current() {
  std::lock_guard<std::mutex> lock(s_mutex);
  return s_test;
}

void *poll_worker(void *) {
  IPC_Client &ipc = IPC_Client::getInstance(true);
  while (std::time(nullptr) - s_last_tick.load(std::memory_order_relaxed) < 3) {
    std::string json;
    if (ipc.LumenTool("net", "status", "", json))
      store(json);
    usleep(1000 * 1000);
  }
  s_poll_alive.store(false, std::memory_order_release);
  return nullptr;
}

std::string info(int code) {
  SceNetCtlInfo value{};
  if (sceNetCtlGetInfo(code, &value) != 0)
    return {};
  switch (code) {
  case SCE_NET_CTL_INFO_SSID:
    return value.ssid;
  case SCE_NET_CTL_INFO_IP_ADDRESS:
    return value.ip_address;
  case SCE_NET_CTL_INFO_DEFAULT_ROUTE:
    return value.default_route;
  case SCE_NET_CTL_INFO_PRIMARY_DNS:
    return value.primary_dns;
  default:
    return {};
  }
}

std::string connection_text() {
  SceNetCtlInfo device{};
  if (sceNetCtlGetInfo(SCE_NET_CTL_INFO_DEVICE, &device) != 0)
    return toolbox_i18n::tr("net.offline");
  if (device.device == 0)
    return toolbox_i18n::tr("net.wired");
  SceNetCtlInfo signal{};
  const int percent =
      sceNetCtlGetInfo(SCE_NET_CTL_INFO_RSSI_PERCENTAGE, &signal) == 0
          ? signal.rssi_percentage
          : -1;
  const std::string ssid = info(SCE_NET_CTL_INFO_SSID);
  return percent >= 0
             ? toolbox_i18n::format("net.wifi_signal_fmt", ssid.c_str(), percent)
             : toolbox_i18n::format("net.wifi_fmt", ssid.c_str());
}

void add_info(ps5ui::Page &page, const char *id, const char *key, int code) {
  const std::string value = info(code);
  if (!value.empty())
    page.label(id, toolbox_i18n::format(key, value.c_str()));
}

std::string error_text(const std::string &error) {
  if (error == "tls")
    return toolbox_i18n::tr("net.error.tls");
  if (error == "clock")
    return toolbox_i18n::tr("net.error.clock");
  if (error == "cancelled")
    return toolbox_i18n::tr("net.error.cancelled");
  return toolbox_i18n::tr("net.error.network");
}

/* The line under a test's button: what it found or how far it is. */
std::string result_text(const Test &t, const char *kind) {
  if (t.kind != kind)
    return {};
  if (t.state == "running")
    return t.progress >= 0
               ? toolbox_i18n::format("net.running_pct_fmt", t.progress)
               : toolbox_i18n::tr("net.running");
  if (t.state == "error")
    return error_text(t.error);
  if (t.state != "ok")
    return {};
  if (t.kind == "speed")
    return toolbox_i18n::format("net.speed_fmt", t.mbps);
  return toolbox_i18n::format("net.internet_ok_fmt", t.latency_ms);
}

bool page_model(ps5ui::Node &model) {
  const Test t = current();
  const bool running = t.state == "running";
  ps5ui::Page page("id_net_page", toolbox_i18n::tr("net.title"));
  page.root_restorable(false).root_focus("id_net_check");
  page.label("id_net_connection",
             toolbox_i18n::format("net.connection_fmt", connection_text().c_str()));
  add_info(page, "id_net_ip", "net.ip_fmt", SCE_NET_CTL_INFO_IP_ADDRESS);
  add_info(page, "id_net_gateway", "net.gateway_fmt",
           SCE_NET_CTL_INFO_DEFAULT_ROUTE);
  add_info(page, "id_net_dns", "net.dns_fmt", SCE_NET_CTL_INFO_PRIMARY_DNS);
  const std::string check = result_text(t, "internet");
  const std::string speed = result_text(t, "speed");
  page.button("id_net_check", toolbox_i18n::tr("net.check"),
              check.empty() ? toolbox_i18n::tr("net.check.sub") : check)
      .button("id_net_speed", toolbox_i18n::tr("net.speed"),
              speed.empty() ? toolbox_i18n::tr("net.speed.sub") : speed);
  if (running)
    page.button("id_net_cancel", toolbox_i18n::tr("net.cancel"));
  model = page.root();
  return true;
}

OnPressResult send(OnPressContext &ctx, const char *command,
                   const char *argument) {
  ctx.dirty = false;
  std::string json;
  if (!IPC_Client::getInstance(true).LumenTool("net", command, argument, json) &&
      std::string(command) == "start")
    notify("notify.net.busy");
  store(json);
  onion::shellui::settings::refresh(ctx.instance);
  return OnPressResult::Consumed;
}

OnPressResult id_net_check(OnPressContext &ctx) {
  return send(ctx, "start", "internet");
}

OnPressResult id_net_speed(OnPressContext &ctx) {
  return send(ctx, "start", "speed");
}

OnPressResult id_net_cancel(OnPressContext &ctx) {
  return send(ctx, "cancel", "");
}

const OnPressExactEntry kExact[] = {
    {"id_net_check", id_net_check},
    {"id_net_speed", id_net_speed},
    {"id_net_cancel", id_net_cancel},
};

} // namespace

const OnPressExactEntry *onpress_net_tools_exact(size_t *count) {
  *count = sizeof(kExact) / sizeof(kExact[0]);
  return kExact;
}

namespace NetworkPage {

void GenerateXml(std::string &xml) {
  std::string json;
  if (IPC_Client::getInstance(true).LumenTool("net", "status", "", json))
    store(json);
  {
    std::lock_guard<std::mutex> lock(s_mutex);
    s_shown = s_latest;
  }
  ps5ui::Node model;
  page_model(model);
  xml = onion::shellui::settings::publish(model, page_model);
}

void Tick() {
  if (g_ui.active_page != toolbox::Page::Network)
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
    std::lock_guard<std::mutex> lock(s_mutex);
    changed = s_latest != s_shown;
    s_shown = s_latest;
  }
  if (changed)
    onion::shellui::settings::refresh_shown();
}

} // namespace NetworkPage
