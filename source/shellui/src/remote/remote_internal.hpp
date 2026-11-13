#pragma once

/* Shared by the files of the remote bridge module (shellui/src/remote). */

#include "remote/registry.hpp"

#include <cstdint>
#include <string>

namespace RemoteBridge::detail {

uint64_t now_ms();

/* bridge_client.cpp: starts the reader and writer threads; once. */
bool start_threads();

/* Sends the answer to request `id` of link `link` (dropped if that link is
   gone). body: the result JSON, or an error code when !ok. Any thread. */
void reply(uint32_t link, uint32_t id, bool ok, const std::string &body);

/* ui_queue.cpp: UI-thread ops waiting for RemoteBridge::Tick. */
bool queue_push(uint32_t link, uint32_t id, RemoteFn fn, std::string args,
                uint64_t deadline_ms); /* false: full */
void queue_clear();

/* approval.cpp: the TV dialog. Reader thread; false: error_code is set. */
bool approval_request(uint32_t link, uint32_t id, const std::string &args,
                      uint64_t deadline_ms, std::string &error_code);
void approval_tick(); /* UI thread */
/* "identity" {}: the identity without the dialog; util asks only for a
   session it approved on the TV or a paired browser. UI thread. */
bool identity_op(const std::string &args, std::string &result,
                 std::string &error_code);

/* apps_remote.cpp: "apps.running", "apps.launch", "apps.close",
   "apps.process". */
void apps_register();

/* trophies_remote.cpp: "trophies.titles|title|icon|unlock|job|progress". */
void trophies_register();

/* packages_remote.cpp: "packages.install". */
void packages_register();

/* look_remote.cpp: "look.get", "account.get|avatars|set_avatar"; the tick
   sends SSE `look` / `account` when what they answer changes. UI thread. */
void look_register();
void look_remote_tick();

/* Themes: themes_remote.cpp, "themes.state|set_enabled|use|reload|rebuild|
   import_zhithemes" (UI thread). */
void themes_register();

/* Themes r2: home_tabs_remote.cpp, "home_tabs.get|set" (UI thread). */
void home_tabs_register();

/* telemetry_op.cpp */
bool telemetry_op(const std::string &args, std::string &result,
                  std::string &error_code);

} // namespace RemoteBridge::detail
