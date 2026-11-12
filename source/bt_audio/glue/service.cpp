/* Runs the Bluetooth audio engine for the util daemon: see
 * ../include/bt_audio/service.hpp. */
#include "bt_audio/service.hpp"

#include "bt_audio_status.hpp"

extern "C" {
#include "ctl.h"
#include "engine.h"
#include "stop.h"
#include "util.h"
#include "volume.h"
}

#include <onion/log.h>
#include <onion/notify.h>

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <pthread.h>
#include <unistd.h>
#include <vector>

/* The engine's writable statics, all of them (engine/bta_statics.h). */
extern "C" {
extern char __start_bta_bss[], __stop_bta_bss[];
extern char __start_bta_data[], __stop_bta_data[];
}

namespace bt_audio {
namespace {

struct Service {
  std::mutex mutex;
  bool wanted = false;
  int adapter = 0;
  bool thread_alive = false;
  /* bta_shared is set up and the engine runs: status and commands may use it */
  bool live = false;
  /* Bluetooth could not start: the run is tried again every half minute,
     the toast is shown once per switch-on */
  std::string failure_toast;
  /* the engine's initialised statics as the loader left them */
  std::vector<char> data_image;
  bool data_saved = false;
};
Service s_service;
std::atomic<bool> s_stop{false};

/* The engine was written to run once per process; a new run starts with the
 * statics a new process has. Only while no engine thread runs. */
void fresh_statics(Service &service) {
  const size_t data = static_cast<size_t>(__stop_bta_data - __start_bta_data);
  if (!service.data_saved) {
    service.data_image.assign(__start_bta_data, __stop_bta_data);
    service.data_saved = true;
  } else {
    std::memcpy(__start_bta_data, service.data_image.data(), data);
  }
  std::memset(__start_bta_bss, 0,
              static_cast<size_t>(__stop_bta_bss - __start_bta_bss));
}

void *engine_thread(void *) {
  Service &service = s_service;
  /* runs that ended by themselves (Bluetooth could not start), in a row */
  int failures = 0;
  for (;;) {
    {
      std::lock_guard<std::mutex> lock(service.mutex);
      if (!service.wanted) {
        service.thread_alive = false;
        return nullptr;
      }
      s_stop.store(false, std::memory_order_release);
      fresh_statics(service);
      bta_engine_prepare(service.adapter);
      service.live = true;
    }
    LOG_INFO("[BTAUDIO] on: engine starting");
    bta_engine_run();
    {
      std::lock_guard<std::mutex> lock(service.mutex);
      service.live = false;
    }
    LOG_INFO("[BTAUDIO] off: engine closed");
    /* It returns for a stop, or half a minute after Bluetooth could not
       start: tried again, less and less often (5 s, 10 s, ... 10 minutes). */
    if (s_stop.load(std::memory_order_acquire)) {
      failures = 0;
      continue;
    }
    ++failures;
    const int wait_seconds = std::min(5 << std::min(failures - 1, 7), 600);
    for (int i = 0; i < wait_seconds * 10 &&
                    !s_stop.load(std::memory_order_acquire);
         ++i)
      usleep(100 * 1000);
  }
}

std::string read_small_file(const char *path) {
  std::string text;
  if (FILE *file = std::fopen(path, "r")) {
    char buffer[4096];
    size_t got;
    while ((got = std::fread(buffer, 1, sizeof(buffer), file)) > 0 &&
           text.size() < 64 * 1024)
      text.append(buffer, got);
    std::fclose(file);
  }
  return text;
}

} // namespace

void apply(bool enabled, int adapter) {
  Service &service = s_service;
  std::lock_guard<std::mutex> lock(service.mutex);
  adapter = adapter == 1 || adapter == 2 ? adapter : 0;
  const bool adapter_changed = adapter != service.adapter;
  service.adapter = adapter;
  const bool was_wanted = service.wanted;
  service.wanted = enabled;
  if (!enabled) {
    if (was_wanted) {
      s_stop.store(true, std::memory_order_release);
      LOG_INFO("[BTAUDIO] switched off");
    }
    return;
  }
  if (!was_wanted)
    service.failure_toast.clear();
  if (service.live && adapter_changed && !bta_engine_set_adapter(adapter))
    LOG_WARN("[BTAUDIO] the adapter choice could not be saved");
  if (service.thread_alive)
    return; /* running, or closing: its loop sees `wanted` and starts again */
  service.thread_alive = true;
  /* the engine was a program's main thread: it gets a stack of that size */
  pthread_attr_t attr;
  pthread_attr_init(&attr);
  pthread_attr_setstacksize(&attr, 2 * 1024 * 1024);
  pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
  pthread_t thread{};
  const int created = pthread_create(&thread, &attr, engine_thread, nullptr);
  pthread_attr_destroy(&attr);
  if (created != 0) {
    service.thread_alive = false;
    LOG_ERROR("[BTAUDIO] the engine thread could not be started (%d)", created);
  }
}

std::string status_json() {
  Service &service = s_service;
  bt_audio_status::Status status;
  std::string saved_path, found_path;
  {
    std::lock_guard<std::mutex> lock(service.mutex);
    status.running = service.live;
    if (service.live) {
      CTL_LOCK(&bta_shared);
      status.state = bta_shared.state;
      status.detail = bta_shared.detail;
      status.device = bta_shared.device;
      status.codec = bta_shared.codec;
      status.battery = bta_shared.batt_pct;
      status.usb_adapter = bta_shared.bt_external != 0;
      if (status.state == "streaming")
        status.volume = bta_volume_now(
            bta_volume_mode(bta_shared.avrcp, bta_shared.frames),
            bta_shared.hs_volume, bta_shared.gain_pct);
      saved_path = bta_shared.saved_path;
      found_path = bta_shared.devices_path;
      /* as the original's web page did by asking for its status */
      bta_shared.page_seen_ms = now_ms();
      bta_shared.status_polls++;
      CTL_UNLOCK(&bta_shared);
    }
  }
  if (!status.running)
    status.state = "off";
  if (!saved_path.empty())
    status.saved = bt_audio_status::devices_from(
        read_small_file(saved_path.c_str()), bt_audio_status::kMaxSaved);
  if (!found_path.empty()) {
    /* a search also sees the saved headsets: those have their own rows */
    for (bt_audio_status::Device &device : bt_audio_status::devices_from(
             read_small_file(found_path.c_str()), 64)) {
      bool saved = false;
      for (const bt_audio_status::Device &known : status.saved)
        saved = saved || known.address == device.address;
      if (!saved)
        status.found.push_back(std::move(device));
    }
  }
  return bt_audio_status::pack(status);
}

bool command(const std::string &name, const std::string &argument) {
  Service &service = s_service;
  if (name == "stop") { /* the HEN is being unloaded: util is killed next */
    shutdown(bt_audio_status::kUnloadWaitMs);
    return true;
  }
  std::lock_guard<std::mutex> lock(service.mutex);
  if (!service.live)
    return false;
  if (name == "scan")
    return bta_engine_scan() != 0;
  if (name == "disconnect")
    return bta_engine_disconnect() != 0;
  if (name == "reconnect")
    return bta_engine_reconnect() != 0;
  if (name == "volume") {
    const int percent = bt_audio_status::volume_from_text(argument);
    return percent >= 0 && bta_engine_set_volume(percent) != 0;
  }
  if (!bt_audio_status::address_ok(argument))
    return false;
  if (name == "connect")
    return bta_engine_connect(argument.c_str()) != 0;
  if (name == "forget")
    return bta_engine_forget(argument.c_str()) != 0;
  return false;
}

void shutdown(int wait_ms) {
  Service &service = s_service;
  {
    std::lock_guard<std::mutex> lock(service.mutex);
    if (!service.thread_alive)
      return;
    service.wanted = false;
    s_stop.store(true, std::memory_order_release);
  }
  for (int waited = 0; waited < wait_ms; waited += 50) {
    {
      std::lock_guard<std::mutex> lock(service.mutex);
      if (!service.thread_alive)
        return;
    }
    usleep(50 * 1000);
  }
  LOG_WARN("[BTAUDIO] the engine did not close within %d ms", wait_ms);
}

} // namespace bt_audio

extern "C" int bta_stop_requested(void) {
  return bt_audio::s_stop.load(std::memory_order_acquire) ? 1 : 0;
}

extern "C" void bta_notify(const char *key, const char *text) {
  if (std::strstr(key, "adapter")) { /* no_adapter, adapter_failed */
    std::lock_guard<std::mutex> lock(bt_audio::s_service.mutex);
    if (bt_audio::s_service.failure_toast == key)
      return;
    bt_audio::s_service.failure_toast = key;
  }
  onion_notify(true, key, text ? text : "");
}
