#include "lumen_tools/net_test.hpp"

#include "cheats/sync/http_transport_ps5.hpp"
#include "onion_cjson.hpp"

#include <onion/log.h>

#include <atomic>
#include <chrono>
#include <mutex>
#include <pthread.h>
#include <string>

namespace lumen::net_test {
namespace {

using onion::cheats::sync::HttpRequest;
using onion::cheats::sync::Ps5HttpTransport;
using onion::cheats::sync::SyncStatus;

/* The internet check asks Lumen's own update host. The speed test reads
   25 MB from Cloudflare's public test endpoint. */
constexpr const char *kCheckUrl = "https://git.etawen.dev/";
constexpr const char *kCheckHost = "git.etawen.dev";
constexpr const char *kSpeedUrl = "https://speed.cloudflare.com/__down?bytes=25000000";
constexpr const char *kSpeedHost = "speed.cloudflare.com";
constexpr size_t kSpeedBytes = 25000000;

struct State {
  std::string state = "idle";
  std::string kind;
  std::string error;
  int progress = -1;
  int latency_ms = -1;
  double mbps = -1;
};

std::mutex s_mutex;
State s_state;
std::atomic<bool> s_running{false};
std::atomic<bool> s_cancel{false};

const char *error_name(SyncStatus status) {
  switch (status) {
  case SyncStatus::Tls:
    return "tls";
  case SyncStatus::Clock:
    return "clock";
  case SyncStatus::Cancelled:
    return "cancelled";
  case SyncStatus::Protocol:
  case SyncStatus::NotFound:
    return "protocol";
  default:
    return "network";
  }
}

bool should_cancel(void *) { return s_cancel.load(std::memory_order_relaxed); }

void progress(size_t received, size_t, void *) {
  std::lock_guard<std::mutex> lock(s_mutex);
  s_state.progress = static_cast<int>(received * 100 / kSpeedBytes);
}

void finish(SyncStatus status, int latency_ms, double mbps) {
  std::lock_guard<std::mutex> lock(s_mutex);
  if (status == SyncStatus::Ok) {
    s_state.state = "ok";
    s_state.latency_ms = latency_ms;
    s_state.mbps = mbps;
    s_state.progress = 100;
  } else {
    s_state.state = "error";
    s_state.error = error_name(status);
  }
}

void *worker(void *raw) {
  const bool speed = raw != nullptr;
  Ps5HttpTransport transport;
  HttpRequest req;
  req.url = speed ? kSpeedUrl : kCheckUrl;
  req.host_allow = speed ? kSpeedHost : kCheckHost;
  req.timeout_ms = speed ? 30000 : 8000;
  req.status_max = 399; /* any answer from the host means it can be reached */
  req.should_cancel = should_cancel;
  if (speed)
    req.on_progress = progress;

  size_t bytes = 0;
  const auto begin = std::chrono::steady_clock::now();
  const SyncStatus status = transport.perform(
      req, [&bytes](const void *, size_t size) {
        bytes += size;
        return SyncStatus::Ok;
      });
  const double seconds = std::chrono::duration<double>(
                              std::chrono::steady_clock::now() - begin)
                              .count();
  const int latency = static_cast<int>(seconds * 1000.0 + 0.5);
  const double mbps =
      speed && seconds > 0 ? static_cast<double>(bytes) * 8.0 / seconds / 1e6 : -1;
  LOG_INFO("net test %s: status=%d bytes=%zu time=%.2fs", speed ? "speed" : "internet",
           static_cast<int>(status), bytes, seconds);
  finish(status, latency, mbps);
  s_running.store(false, std::memory_order_release);
  return nullptr;
}

} // namespace

bool start(const std::string &kind) {
  const bool speed = kind == "speed";
  if (!speed && kind != "internet")
    return false;
  if (s_running.exchange(true, std::memory_order_acq_rel))
    return false;
  s_cancel.store(false, std::memory_order_relaxed);
  {
    std::lock_guard<std::mutex> lock(s_mutex);
    s_state = {};
    s_state.state = "running";
    s_state.kind = kind;
    s_state.progress = speed ? 0 : -1;
  }
  pthread_t thread{};
  if (pthread_create(&thread, nullptr, worker,
                     speed ? reinterpret_cast<void *>(1) : nullptr) != 0) {
    finish(SyncStatus::Unavailable, -1, -1);
    s_running.store(false, std::memory_order_release);
    return false;
  }
  pthread_detach(thread);
  return true;
}

void cancel() { s_cancel.store(true, std::memory_order_relaxed); }

std::string status_json() {
  State s;
  {
    std::lock_guard<std::mutex> lock(s_mutex);
    s = s_state;
  }
  cJSON *o = cJSON_CreateObject();
  cJSON_AddStringToObject(o, "state", s.state.c_str());
  cJSON_AddStringToObject(o, "kind", s.kind.c_str());
  cJSON_AddStringToObject(o, "error", s.error.c_str());
  cJSON_AddNumberToObject(o, "progress", s.progress);
  cJSON_AddNumberToObject(o, "latency_ms", s.latency_ms);
  cJSON_AddNumberToObject(o, "mbps", s.mbps);
  return onion_cjson::print_owned(o);
}

} // namespace lumen::net_test
