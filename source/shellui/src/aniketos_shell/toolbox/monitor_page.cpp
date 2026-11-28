#include "aniketos_shell/toolbox/monitor_page.hpp"

#include "aniketos_shell/hardware/telemetry.hpp"
#include "ps5_settings_ui.hpp"
#include "settings_page_refresh.hpp"
#include "shellui_state.hpp"
#include "toolbox_i18n.hpp"

#include <cstdio>
#include <ctime>
#include <string>

namespace {

namespace Telemetry = AniketosShell::Telemetry;

time_t s_last_refresh = 0;

std::string uptime_text(uint64_t seconds) {
  char text[32];
  const uint64_t days = seconds / 86400, hours = seconds / 3600 % 24,
                 minutes = seconds / 60 % 60;
  if (days > 0)
    std::snprintf(text, sizeof(text), "%llud %lluh %02llum",
                  static_cast<unsigned long long>(days),
                  static_cast<unsigned long long>(hours),
                  static_cast<unsigned long long>(minutes));
  else
    std::snprintf(text, sizeof(text), "%lluh %02llum",
                  static_cast<unsigned long long>(hours),
                  static_cast<unsigned long long>(minutes));
  return text;
}

double gigabytes(uint64_t bytes) {
  return static_cast<double>(bytes) / (1024.0 * 1024.0 * 1024.0);
}

/* Labels only, so the page can be redrawn in place. */
bool page_model(ps5ui::Node &model) {
  const Telemetry::Snapshot s = Telemetry::GetSnapshot();
  ps5ui::Page page("id_monitor_page", toolbox_i18n::tr("monitor.title"));
  page.root_restorable(false);
  if (s.sampled_at_ms == 0) {
    page.label("id_monitor_wait", toolbox_i18n::tr("monitor.waiting"),
               ps5ui::Style::Center);
    model = page.root();
    return true;
  }
  if (s.cpu_temperature_valid)
    page.label("id_monitor_cpu_temp",
               toolbox_i18n::format("monitor.cpu_temp_fmt", s.cpu_temperature_c));
  if (s.soc_temperature_valid)
    page.label("id_monitor_soc_temp",
               toolbox_i18n::format("monitor.soc_temp_fmt", s.soc_temperature_c));
  if (s.fan_duty_valid)
    page.label("id_monitor_fan",
               toolbox_i18n::format("monitor.fan_fmt",
                                    static_cast<int>(s.fan_duty_percent + 0.5f)));
  if (s.cpu_frequency_valid)
    page.label("id_monitor_clock",
               toolbox_i18n::format("monitor.clock_fmt",
                                    static_cast<double>(s.cpu_frequency_hz) / 1e9));
  if (s.memory_valid)
    page.label("id_monitor_memory",
               toolbox_i18n::format("monitor.memory_fmt", s.memory_used_mb,
                                    s.memory_total_mb));
  if (s.storage_valid)
    page.label("id_monitor_storage",
               toolbox_i18n::format("monitor.storage_fmt",
                                    gigabytes(s.storage_free_bytes),
                                    gigabytes(s.storage_total_bytes)));
  if (s.uptime_valid)
    page.label("id_monitor_uptime",
               toolbox_i18n::format("monitor.uptime_fmt",
                                    uptime_text(s.uptime_seconds).c_str()));
  if (s.shell_fps_valid)
    page.label("id_monitor_fps",
               toolbox_i18n::format("monitor.fps_fmt",
                                    static_cast<int>(s.shell_fps + 0.5f)));
  model = page.root();
  return true;
}

} // namespace

namespace MonitorPage {

void GenerateXml(std::string &xml) {
  Telemetry::KeepRemoteLive(); /* fresh readings for the first picture */
  ps5ui::Node model;
  page_model(model);
  xml = onion::shellui::settings::publish(model, page_model);
}

void Tick() {
  if (g_ui.active_page != toolbox::Page::Monitor)
    return;
  const time_t now = std::time(nullptr);
  if (now == s_last_refresh)
    return;
  s_last_refresh = now;
  Telemetry::KeepRemoteLive(); /* the worker samples every 500 ms meanwhile */
  onion::shellui::settings::refresh_shown();
}

} // namespace MonitorPage
