/* Live pushes for open /api/v1/events streams: SSE `telemetry` once a second,
   and SSE `task` / `update` / `launcher` / `cheats` when the Payload Center
   job, the HEN update job, the launcher install or the cheat download moves.
   Nothing is read while no stream is open (the ShellUI telemetry worker idles
   then). */
#include "api_common.hpp"
#include "cheats/sync/cheat_sync_service.hpp"
#include "connect/bridge.hpp"
#include "update/launcher_service.hpp"
#include "update/update_service.hpp"

#include <pthread.h>
#include <string>
#include <unistd.h>

namespace web::api {
namespace {

/* Sends @json as @event when it differs from what was sent last. */
void push(const char *event, uint32_t task_id, cJSON *json, std::string &last) {
  if (!task_id) { /* no job since util started */
    cJSON_Delete(json);
    return;
  }
  std::string text = onion_cjson::print_owned(json);
  if (text != last) {
    sse_broadcast(event, text);
    last = std::move(text);
  }
}

void *ticker(void *) {
  std::string last_task, last_update, last_launcher, last_cheats;
  for (;;) {
    sleep(1);
    if (sse_stream_count() <= 0) {
      /* a new page gets the current jobs again */
      last_task.clear();
      last_update.clear();
      last_launcher.clear();
      last_cheats.clear();
      continue;
    }
    if (bridge_connected())
      if (cJSON *live = read_telemetry(nullptr, 900))
        sse_broadcast("telemetry", onion_cjson::print_owned(live));
    const auto task = onion::payload_center::Service::instance().status();
    push("task", task.task_id, task_json(task), last_task);
    const auto update = onion::update::Service::instance().status();
    push("update", update.task_id, update_json(update), last_update);
    const auto launcher = onion::launcher::Service::instance().status();
    push("launcher", launcher.task_id, launcher_json(launcher), last_launcher);
    const auto cheats = onion::cheats::sync::CheatSyncService::instance().status();
    push("cheats", cheats.task_id, cheats_json(cheats), last_cheats);
  }
  return nullptr;
}

} // namespace

void start_live_events() {
  static bool started = false; /* register_api_routes runs once */
  pthread_t thread;
  if (started || pthread_create(&thread, nullptr, ticker, nullptr) != 0)
    return;
  pthread_detach(thread);
  started = true;
}

} // namespace web::api
