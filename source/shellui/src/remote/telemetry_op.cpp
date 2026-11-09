/* Remote op "telemetry": the Shell Menu's console readings for the web page.
   Reader thread (no Mono): Telemetry::GetSnapshot is a mutex copy, and each
   read keeps the worker at 500 ms for 3 s (util stops reading when the last
   SSE stream closes, then the worker drops back to its own pace). Never any
   identity field; those go out only through an approval. */
#include "remote_internal.hpp"

#include "aniketos_shell/hardware/telemetry.hpp"
#include "onion_cjson.hpp"

namespace RemoteBridge::detail {

bool telemetry_op(const std::string &, std::string &result, std::string &) {
  AniketosShell::Telemetry::KeepRemoteLive();
  const AniketosShell::Telemetry::Snapshot s =
      AniketosShell::Telemetry::GetSnapshot();
  cJSON *o = cJSON_CreateObject();
  auto text = [o](const char *key, const std::string &value) {
    if (!value.empty())
      cJSON_AddStringToObject(o, key, value.c_str());
  };
  auto number = [o](bool valid, const char *key, double value) {
    if (valid)
      cJSON_AddNumberToObject(o, key, value);
  };
  text("model", s.model_valid ? s.model : "");
  text("firmware", s.firmware);
  text("kernel_build", s.kernel_build);
  text("soc", s.soc);
  number(s.cpu_threads > 0, "cpu_threads", s.cpu_threads);
  number(s.cpu_frequency_valid, "cpu_frequency_hz",
         static_cast<double>(s.cpu_frequency_hz));
  number(s.base_clock_hz > 0, "base_clock_hz",
         static_cast<double>(s.base_clock_hz));
  number(true, "swap_bytes", static_cast<double>(s.swap_bytes));
  cJSON_AddBoolToObject(o, "disc_drive", s.disc_drive);
  number(s.cpu_temperature_valid, "cpu_temperature_c", s.cpu_temperature_c);
  number(s.soc_temperature_valid, "soc_temperature_c", s.soc_temperature_c);
  number(s.fan_duty_valid, "fan_percent", s.fan_duty_percent);
  number(s.memory_valid, "memory_total_mb", s.memory_total_mb);
  number(s.memory_valid, "memory_used_mb", s.memory_used_mb);
  number(s.memory_valid, "memory_free_mb", s.memory_free_mb);
  number(s.storage_valid, "storage_total_bytes",
         static_cast<double>(s.storage_total_bytes));
  number(s.storage_valid, "storage_used_bytes",
         static_cast<double>(s.storage_used_bytes));
  number(s.storage_valid, "storage_free_bytes",
         static_cast<double>(s.storage_free_bytes));
  number(s.uptime_valid, "uptime_seconds", static_cast<double>(s.uptime_seconds));
  text("local_ip", s.local_ip_valid ? s.local_ip : "");
  number(s.shell_fps_valid, "shell_fps", s.shell_fps);
  number(true, "sampled_at_ms", static_cast<double>(s.sampled_at_ms));
  result = onion_cjson::print_owned(o);
  return true;
}

} // namespace RemoteBridge::detail
