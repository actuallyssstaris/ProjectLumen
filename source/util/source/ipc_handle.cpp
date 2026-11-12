/* Copyright (C) 2025 OnionHEN / LightningMods
 * Util daemon IPC command dispatch.
 * Transport (listen/accept/thread) stays in msg.cpp.
 */
#include <onion/distribution.h>
#include <onion/platform.h>
#include <onion/payload.h>
#include <onion/proc_query.h>
#include "ipc.hpp"
#include "util_language.h"
#include <msg.hpp>
#include <onion/settings.hpp>
#include "common_utils.h"
#include <signal.h>
#include <stdint.h>
#include <unistd.h>
extern "C" {
#include <sys/mount.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <sys/ioctl.h>
}
#include "onion_cjson.hpp"
#include <elfldr_remote.h>
#include "cheats/cheat_service.hpp"
#include "cheats/runtime.h"
#include "cheats/sync/cheat_sync_service.hpp"
#include "payload_center/payload_center_service.hpp"
#include "payload_center/payload_center_install.hpp"
#include "update/launcher_service.hpp"
#include "update/update_service.hpp"
#include "web_tile_icon.hpp"
#include "connect_server.hpp"
#include "bt_audio/service.hpp"
#include "connect/bridge.hpp"
#include "connect/http.hpp"
#include "report_sender.hpp"
#include "dump_upload.hpp"
#include <cstdio>
#include <cstring>
#include <cerrno>
#include <cstdlib>
#include <dirent.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <fstream>
#include <memory>
#include <sfo.hpp>
#include <sstream>
#include <string>
#include <vector>
#include <atomic>

extern bool is_handler_enabled;
extern "C" int sceKernelGetProcessName(int pid, char *name);

void reply(int sender_socket, bool error, std::string out_var = "Nothing");
extern "C" {
int launchApp(const char *titleId);
}
namespace {

std::atomic<uint64_t> g_cheat_request_id{1};

bool is_payload_path_identity(const std::string &id) {
  if (id.size() != ONION_PAYLOAD_IDENTITY_SIZE - 1 || id[0] != 'p')
    return false;
  for (size_t i = 1; i < id.size(); ++i) {
    const char c = id[i];
    if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f')))
      return false;
  }
  return true;
}

std::string make_state_json(const char *state, uint32_t task_id = 0) {
  cJSON *root = cJSON_CreateObject();
  if (!root || !cJSON_AddStringToObject(root, "state", state) ||
      !cJSON_AddNumberToObject(root, "task_id", task_id)) {
    cJSON_Delete(root);
    return {};
  }
  return onion_cjson::print_owned(root);
}

const char *payload_state_name(onion::payload_center::Status::State state) {
  using State = onion::payload_center::Status::State;
  switch (state) {
  case State::Running:
    return "running";
  case State::Ok:
    return "ok";
  case State::Error:
    return "error";
  case State::Idle:
  default:
    return "idle";
  }
}

std::string make_payload_status_json(
    const onion::payload_center::Status &status) {
  cJSON *root = cJSON_CreateObject();
  if (!root ||
      !cJSON_AddNumberToObject(root, "task_id", status.task_id) ||
      !cJSON_AddStringToObject(root, "state",
                               payload_state_name(status.state)) ||
      !cJSON_AddStringToObject(root, "phase", status.phase.c_str()) ||
      !cJSON_AddNumberToObject(root, "progress", status.progress) ||
      !cJSON_AddNumberToObject(root, "completed",
                               static_cast<double>(status.completed)) ||
      !cJSON_AddNumberToObject(root, "total",
                               static_cast<double>(status.total)) ||
      !cJSON_AddStringToObject(root, "error", status.error.c_str()) ||
      !cJSON_AddStringToObject(root, "item", status.item.c_str()) ||
      !cJSON_AddStringToObject(root, "identity", status.identity.c_str())) {
    cJSON_Delete(root);
    return {};
  }
  return onion_cjson::print_owned(root);
}

const char *update_state_name(onion::update::Status::State state) {
  using State = onion::update::Status::State;
  switch (state) {
  case State::Running:
    return "running";
  case State::Ok:
    return "ok";
  case State::Error:
    return "error";
  case State::Idle:
  default:
    return "idle";
  }
}

std::string make_update_status_json(const onion::update::Status &status) {
  cJSON *root = cJSON_CreateObject();
  if (!root ||
      !cJSON_AddNumberToObject(root, "task_id", status.task_id) ||
      !cJSON_AddStringToObject(root, "state",
                               update_state_name(status.state)) ||
      !cJSON_AddStringToObject(root, "phase", status.phase.c_str()) ||
      !cJSON_AddNumberToObject(root, "progress", status.progress) ||
      !cJSON_AddStringToObject(root, "error", status.error.c_str()) ||
      !cJSON_AddStringToObject(root, "version", status.version.c_str()) ||
      !cJSON_AddStringToObject(root, "installed", status.installed.c_str()) ||
      !cJSON_AddStringToObject(root, "summary", status.summary.c_str()) ||
      !cJSON_AddStringToObject(root, "channel", status.channel.c_str()) ||
      !cJSON_AddNumberToObject(root, "size",
                               static_cast<double>(status.size)) ||
      !cJSON_AddNumberToObject(root, "checked_at",
                               static_cast<double>(status.checked_at)) ||
      !cJSON_AddBoolToObject(root, "newer", status.newer) ||
      !cJSON_AddBoolToObject(root, "downloaded", status.downloaded)) {
    cJSON_Delete(root);
    return {};
  }
  return onion_cjson::print_owned(root);
}

const char *launcher_state_name(onion::launcher::Status::State state) {
  using State = onion::launcher::Status::State;
  switch (state) {
  case State::Running:
    return "running";
  case State::Ok:
    return "ok";
  case State::Error:
    return "error";
  case State::Idle:
  default:
    return "idle";
  }
}

std::string make_launcher_status_json(const onion::launcher::Status &status) {
  cJSON *root = cJSON_CreateObject();
  if (!root ||
      !cJSON_AddNumberToObject(root, "task_id", status.task_id) ||
      !cJSON_AddStringToObject(root, "state",
                               launcher_state_name(status.state)) ||
      !cJSON_AddStringToObject(root, "phase", status.phase.c_str()) ||
      !cJSON_AddNumberToObject(root, "progress", status.progress) ||
      !cJSON_AddStringToObject(root, "error", status.error.c_str()) ||
      !cJSON_AddStringToObject(root, "version", status.version.c_str()) ||
      !cJSON_AddStringToObject(root, "installed", status.installed.c_str()) ||
      !cJSON_AddNumberToObject(root, "size",
                               static_cast<double>(status.size)) ||
      !cJSON_AddBoolToObject(root, "youtube", status.youtube) ||
      !cJSON_AddBoolToObject(root, "supported", status.supported) ||
      !cJSON_AddBoolToObject(root, "downloaded", status.installed_flag)) {
    cJSON_Delete(root);
    return {};
  }
  return onion_cjson::print_owned(root);
}

std::string make_sync_status_json(
    const onion::cheats::sync::CheatSyncStatus &status, const char *state) {  cJSON *root = cJSON_CreateObject();
  const char *mirror = status.mirror == onion::cheats::sync::CheatMirrorId::Cnb
                           ? "cnb"
                           : "github";
  if (!root || !cJSON_AddStringToObject(root, "state", state) ||
      !cJSON_AddNumberToObject(root, "task_id", status.task_id) ||
      !cJSON_AddStringToObject(root, "mirror", mirror) ||
      !cJSON_AddStringToObject(root, "catalog", status.catalog_id.c_str()) ||
      !cJSON_AddStringToObject(root, "error", status.error.c_str()) ||
      !cJSON_AddStringToObject(root, "phase", status.phase.c_str()) ||
      !cJSON_AddNumberToObject(root, "progress", status.progress_percent) ||
      !cJSON_AddNumberToObject(root, "completed", status.completed) ||
      !cJSON_AddNumberToObject(root, "total", status.total)) {
    cJSON_Delete(root);
    return {};
  }
  return onion_cjson::print_owned(root);
}

} // namespace

void handleIPC(clientArgs *client, std::string &inputStr,
               DaemonCommands command) {

  int sender_app = client->socket;

  std::string path_buf, path_buf2, json_path;

  char temp[0x255];
  std::string out_var = "Nothing"; // default send var

  LOG_DEBUG("Received IPC command 0x%X", command);

  onion_cjson::Root my_json(inputStr);
  if (!my_json) {
    LOG_ERROR("Error parsing JSON");
    onion_notify(true, "notify.ipc.json_parse");
    reply(sender_app, true);
    return;
  }

  switch (command) {
  case BREW_UTIL_TEST_CONNECTION: {
    reply(sender_app, false, out_var);
    break;
  }
  case BREW_UTIL_UNUSED_LEGACY_SERVICE_SCAN:
  case BREW_UTIL_UNUSED_LEGACY_SERVICE_TOGGLE:
  case BREW_UTIL_UNUSED_KLOG:
  case BREW_UTIL_UNUSED_SHELLUI_ON_STANDBY:
  case BREW_UTIL_UNUSED_SHADOWMOUNT_TOGGLE:
  case BREW_UTIL_UNUSED_SHADOWMOUNT_STATUS:
  case BREW_UTIL_UNUSED_DPI_TOGGLE:
  case BREW_UTIL_UNUSED_DPI_STATUS:
    /* Removed scan-now / Klog / rest-standby IPC; ordinals stay stable. */
    LOG_WARN("Removed-service toggle: unsupported (cmd=%u)", static_cast<unsigned>(command));
    reply(sender_app, true);
    break;
  case BREW_UTIL_DAEMON_PID: {
    snprintf(temp, sizeof(temp), "%d", getpid());
    reply(sender_app, false, temp);
    break;
  }
  case BREW_UTIL_GET_GAME_VER: {
    auto tid = std::string(onion_cjson::string_item(my_json.get(), "tid", ""));
    if (tid.empty()) {
      onion_notify(true, "notify.game.tid_failed");
      reply(sender_app, true);
      break;
    }

    char game_version[32] = {0};
    if (util_resolve_game_version(tid.c_str(), game_version,
                                  sizeof(game_version)) < 0 ||
        game_version[0] == '\0') {
      onion_notify(true, "notify.game.version_failed");
      LOG_ERROR("Failed to get game version for %s", tid.c_str());
      reply(sender_app, true);
      break;
    }

    LOG_DEBUG("Resolved %s version: %s", tid.c_str(), game_version);
    reply(sender_app, false, game_version);

    break;
  }
  case BREW_UTIL_LAUNCH_PAYLOAD: {
    std::string payload_path =
        std::string(onion_cjson::string_item(my_json.get(), "payload_path", ""));
    std::string title_id =
        std::string(onion_cjson::string_item(my_json.get(), "title_id", ""));
    LOG_INFO("Launching payload %s (key: %s)", payload_path.c_str(),
                 title_id.c_str());
    const bool has_path_identity = is_payload_path_identity(title_id);
    if (!(has_path_identity
              ? load_payload_with_key(payload_path.c_str(), title_id.c_str())
              : load_payload(payload_path.c_str()))) {
      onion_notify(true, "notify.payload.load_failed",
                   payload_path.c_str(), title_id.c_str());
      reply(sender_app, true);
      break;
    }
    onion_notify(true, "notify.payload.launched",
                 payload_path.c_str(), title_id.c_str());
    reply(sender_app, false);
    break;
  }

  case BREW_UTIL_GET_GAME_CHEAT: {
    std::string title_id =
        std::string(onion_cjson::string_item(my_json.get(), "tid", ""));
    int pid = onion_cjson::int_item(my_json.get(), "pid");
    int appid = onion_cjson::int_item(my_json.get(), "appid");
    const char *mode = onion_cjson::string_item(my_json.get(), "mode", "browse");
    if (std::strcmp(mode, "browse") != 0 && std::strcmp(mode, "runtime") != 0) {
      LOG_ERROR("[cheats] invalid list mode '%s'", mode);
      reply(sender_app, true);
      break;
    }
    char resolved_version[32] = {};
    if (util_resolve_game_version(title_id.c_str(), resolved_version,
                                  sizeof(resolved_version)) < 0) {
      reply(sender_app, true);
      break;
    }
    const std::string request_id = std::to_string(
        static_cast<unsigned long long>(g_cheat_request_id.fetch_add(1)));
    std::string shm_path = ONION_DIST_USER_DATA_ROOT "/" + title_id + "_cheats_" +
                           request_id;

    onion::cheats::CheatRequest request;
    request.mode = std::strcmp(mode, "runtime") == 0
                       ? onion::cheats::CheatViewMode::Runtime
                       : onion::cheats::CheatViewMode::Browse;
    request.game = {title_id, resolved_version};
    if (request.mode == onion::cheats::CheatViewMode::Runtime) {
      onion::cheats::ProcessIdentity process;
      process.pid = pid;
      process.appid = appid;
      process.process_name = onion_cjson::string_item(
          my_json.get(), "process", "");
      if (process.process_name.empty() && process.pid > 0) {
        char name[ONION_PROC_PROCESS_NAME_LEN] = {};
        if (sceKernelGetProcessName(process.pid, name) == 0) {
          process.process_name = name;
        }
      }
      const char *generation =
          onion_cjson::string_item(my_json.get(), "generation", "");
      if (generation[0] != '\0') {
        char *end = nullptr;
        errno = 0;
        process.session_generation = std::strtoull(generation, &end, 10);
        if (errno == ERANGE || end == generation || *end != '\0') {
          process.session_generation = 0;
        }
      }
      if (!process.valid()) {
        reply(sender_app, true);
        break;
      }
      request.process = process;
    }

    auto &cheats = onion::cheats::CheatService::instance();
    cheats.ensureDir();
    if (cheats.exportList(request, shm_path) == 0) {
      reply(sender_app, false, shm_path);
    } else {
      /* A quiet request (the in-game cheats menu probing the title) leaves
         the "no cheats" banner out. */
      if (!onion_cjson::bool_item(my_json.get(), "quiet"))
        onion_notify(true, "notify.cheats.none", title_id.c_str());
      reply(sender_app, true);
    }
    break;
  }

  case BREW_UTIL_TOGGLE_CHEAT: {
    const std::string session_id = onion_cjson::string_item(
        my_json.get(), "session_id", "");
    const std::string cheat_key = onion_cjson::string_item(
        my_json.get(), "cheat_key", "");
    const bool enabled = onion_cjson::bool_item(my_json.get(), "enabled");
    std::string status;

    auto &cheats = onion::cheats::CheatService::instance();
    if (cheats.toggle(session_id, cheat_key, enabled, status) == 0) {
      LOG_DEBUG("Cheat toggle reply: %s", status.c_str());
      web::sse_broadcast("changed", "{\"domain\":\"cheats\"}"); /* open web pages refetch */
      reply(sender_app, false, status);
    } else {
      LOG_ERROR("Cheat toggle failed: %s", status.c_str());
      reply(sender_app, true, status);
    }
    break;
  }
  case BREW_UTIL_LAUNCH_ELFLDR:
    /* Manual elfldr launch removed; embedded 9020 is bootstrapper-managed. */
    LOG_WARN("BREW_UTIL_LAUNCH_ELFLDR: unsupported (bootstrapper-managed)");
    reply(sender_app, true);
    break;
  case BREW_UTIL_DOWNLOAD_CHEATS: {
    const char *catalog = onion_cjson::string_item(my_json.get(), "catalog", "");
    const char *mirror = onion_cjson::string_item(my_json.get(), "mirror", "");
    using onion::cheats::sync::CheatSyncService;
    uint32_t task_id = 0;
    const auto started = CheatSyncService::instance().start(
        g_settings.snapshot(),
        (catalog && catalog[0]) ? catalog : nullptr,
        (mirror && mirror[0]) ? mirror : nullptr, &task_id);
    if (started == CheatSyncService::StartResult::AlreadyRunning) {
      onion_notify(true, "notify.cheats.sync.busy");
      const std::string body = make_state_json("already_running", task_id);
      reply(sender_app, body.empty(), body);
    } else if (started == CheatSyncService::StartResult::Rejected) {
      const std::string body = make_state_json("rejected", task_id);
      reply(sender_app, true, body);
    } else {
      const std::string body = make_state_json("started", task_id);
      reply(sender_app, body.empty(), body);
    }
    break;
  }
  case BREW_UTIL_CHEAT_SYNC_STATUS: {
    const auto st = onion::cheats::sync::CheatSyncService::instance().status();
    const char *state = "idle";
    switch (st.state) {
    case onion::cheats::sync::CheatSyncStatus::State::Running:
      state = "running";
      break;
    case onion::cheats::sync::CheatSyncStatus::State::Ok:
      state = "ok";
      break;
    case onion::cheats::sync::CheatSyncStatus::State::Error:
      state = "error";
      break;
    case onion::cheats::sync::CheatSyncStatus::State::Idle:
    default:
      state = "idle";
      break;
    }
    const std::string body = make_sync_status_json(st, state);
    reply(sender_app, body.empty(), body);
    break;
  }
  case BREW_UTIL_CANCEL_CHEAT_SYNC: {
    const int requested_task_id =
        onion_cjson::int_item(my_json.get(), "task_id", 0);
    const bool requested =
        requested_task_id > 0 &&
        onion::cheats::sync::CheatSyncService::instance().cancel(
            static_cast<uint32_t>(requested_task_id));
    const std::string body = make_state_json(
        requested ? "cancel_requested" : "cancel_ignored",
        requested_task_id > 0 ? static_cast<uint32_t>(requested_task_id) : 0);
    reply(sender_app, body.empty(), body);
    break;
  }
  case BREW_UTIL_PAYLOAD_CATALOG_REFRESH: {
    const std::string source_id = onion_cjson::string_item(
        my_json.get(), "source_id", "");
    uint32_t task_id = 0;
    const auto started =
        onion::payload_center::Service::instance().refresh(source_id, &task_id);
    const std::string body = make_state_json(
        started == onion::payload_center::Service::StartResult::Started
            ? "started"
            : started ==
                      onion::payload_center::Service::StartResult::AlreadyRunning
                  ? "already_running"
                  : "rejected",
        task_id);
    reply(sender_app, started ==
                              onion::payload_center::Service::StartResult::Rejected,
          body);
    break;
  }
  case BREW_UTIL_PAYLOAD_INSTALL: {
    using onion::payload_center::Service;
    const std::string source_id = onion_cjson::string_item(
        my_json.get(), "source_id", "");
    const std::string item_id =
        onion_cjson::string_item(my_json.get(), "item_id", "");
    const std::string url = onion_cjson::string_item(my_json.get(), "url", "");
    const bool replace = onion_cjson::bool_item(my_json.get(), "replace");
    uint32_t task_id = 0;
    const auto started = url.empty()
                             ? Service::instance().install(source_id, item_id,
                                                           replace, &task_id)
                             : Service::instance().install_url(url, replace,
                                                               &task_id);
    const std::string body = make_state_json(
        started == Service::StartResult::Started
            ? "started"
            : started == Service::StartResult::AlreadyRunning ? "already_running"
                                                              : "rejected",
        task_id);
    reply(sender_app, started == Service::StartResult::Rejected, body);
    break;
  }
  case BREW_UTIL_PAYLOAD_STATUS: {
    const auto status = onion::payload_center::Service::instance().status();
    const std::string body = make_payload_status_json(status);
    reply(sender_app, body.empty(), body);
    break;
  }
  case BREW_UTIL_PAYLOAD_CANCEL: {
    const int requested_task_id =
        onion_cjson::int_item(my_json.get(), "task_id", 0);
    const bool requested =
        requested_task_id > 0 &&
        onion::payload_center::Service::instance().cancel(
            static_cast<uint32_t>(requested_task_id));
    const std::string body = make_state_json(
        requested ? "cancel_requested" : "cancel_ignored",
        requested_task_id > 0 ? static_cast<uint32_t>(requested_task_id) : 0);
    reply(sender_app, body.empty(), body);
    break;
  }
  case BREW_UTIL_PAYLOAD_REMOVE: {
    const std::string identity =
        onion_cjson::string_item(my_json.get(), "identity", "");
    const auto removed =
        onion::payload_center::remove_payload_by_identity(identity);
    cJSON *root = cJSON_CreateObject();
    if (!root || !cJSON_AddStringToObject(root, "state",
                                          removed.ok ? "ok" : "error") ||
        !cJSON_AddStringToObject(root, "error", removed.error.c_str()) ||
        !cJSON_AddStringToObject(root, "item", identity.c_str())) {
      cJSON_Delete(root);
      reply(sender_app, true);
      break;
    }
    const std::string body = onion_cjson::print_owned(root);
    reply(sender_app, !removed.ok, body);
    break;
  }
  case BREW_UTIL_UPDATE_CHECK: {
    using onion::update::Service;
    const std::string channel =
        onion_cjson::string_item(my_json.get(), "channel", "");
    uint32_t task_id = 0;
    const auto started = Service::instance().check(channel, false, &task_id);
    const std::string body = make_state_json(
        started == Service::StartResult::Started
            ? "started"
            : started == Service::StartResult::AlreadyRunning ? "already_running"
                                                              : "rejected",
        task_id);
    reply(sender_app, started == Service::StartResult::Rejected, body);
    break;
  }
  case BREW_UTIL_UPDATE_DOWNLOAD: {
    using onion::update::Service;
    const std::string channel =
        onion_cjson::string_item(my_json.get(), "channel", "");
    uint32_t task_id = 0;
    const auto started = Service::instance().download(channel, &task_id);
    const std::string body = make_state_json(
        started == Service::StartResult::Started
            ? "started"
            : started == Service::StartResult::AlreadyRunning ? "already_running"
                                                              : "rejected",
        task_id);
    reply(sender_app, started == Service::StartResult::Rejected, body);
    break;
  }
  case BREW_UTIL_UPDATE_STATUS: {
    const auto status = onion::update::Service::instance().status();
    const std::string body = make_update_status_json(status);
    reply(sender_app, body.empty(), body);
    break;
  }
  case BREW_UTIL_UPDATE_CANCEL: {
    const int requested_task_id =
        onion_cjson::int_item(my_json.get(), "task_id", 0);
    const bool requested =
        requested_task_id > 0 &&
        onion::update::Service::instance().cancel(
            static_cast<uint32_t>(requested_task_id));
    const std::string body = make_state_json(
        requested ? "cancel_requested" : "cancel_ignored",
        requested_task_id > 0 ? static_cast<uint32_t>(requested_task_id) : 0);
    reply(sender_app, body.empty(), body);
    break;
  }
  case BREW_UTIL_LAUNCHER_INSTALL: {
    using onion::launcher::Service;
    uint32_t task_id = 0;
    LOG_INFO("launcher install: starting the job");
    const auto started = Service::instance().install(&task_id);
    LOG_INFO("launcher install: result=%d task=%u", static_cast<int>(started),
             task_id);
    const std::string body = make_state_json(
        started == Service::StartResult::Started
            ? "started"
            : started == Service::StartResult::AlreadyRunning ? "already_running"
                                                              : "rejected",
        task_id);
    reply(sender_app, started == Service::StartResult::Rejected, body);
    break;
  }
  case BREW_UTIL_LAUNCHER_RUN: {
    using onion::launcher::Service;
    uint32_t task_id = 0;
    LOG_INFO("launcher run: fetching the setup again and starting it");
    const auto started = Service::instance().run_again(&task_id);
    LOG_INFO("launcher run: result=%d task=%u", static_cast<int>(started),
             task_id);
    const std::string body = make_state_json(
        started == Service::StartResult::Started
            ? "started"
            : started == Service::StartResult::AlreadyRunning ? "already_running"
                                                              : "rejected",
        task_id);
    reply(sender_app, started == Service::StartResult::Rejected, body);
    break;
  }
  case BREW_UTIL_LAUNCHER_STATUS: {
    const auto status = onion::launcher::Service::instance().status();
    const std::string body = make_launcher_status_json(status);
    reply(sender_app, body.empty(), body);
    break;
  }
  case BREW_UTIL_LAUNCHER_CANCEL: {
    const int requested_task_id =
        onion_cjson::int_item(my_json.get(), "task_id", 0);
    const bool requested =
        requested_task_id > 0 &&
        onion::launcher::Service::instance().cancel(
            static_cast<uint32_t>(requested_task_id));
    const std::string body = make_state_json(
        requested ? "cancel_requested" : "cancel_ignored",
        requested_task_id > 0 ? static_cast<uint32_t>(requested_task_id) : 0);
    reply(sender_app, body.empty(), body);
    break;
  }
  case BREW_UTIL_WEB_TILE_ICON:
    /* the fetch can take seconds: this thread serves every other client */
    reply(sender_app,
          !web_tile_icon_start(onion_cjson::string_item(my_json.get(), "id", ""),
                               onion_cjson::string_item(my_json.get(), "url", ""),
                               onion_cjson::string_item(my_json.get(), "title", "")));
    break;
  case BREW_UTIL_SEND_X5GUARD_DIAG: {
    /* writes one small file, the sending runs on its own thread */
    const char *state = report_send_x5guard_diag();
    reply(sender_app, std::strcmp(state, "failed") == 0, state);
    break;
  }
  case BREW_UTIL_SEND_DUMPS: {
    /* the run is on its own thread; its toast says how it went */
    const char *state = dump_upload_start();
    reply(sender_app, std::strcmp(state, "failed") == 0, state);
    break;
  }
  case BREW_UTIL_CONNECT_STATUS: {
    const std::string body = connect_server_status_json();
    reply(sender_app, false, body);
    break;
  }
  case BREW_UTIL_CONNECT_DEVICES: {
    const std::string body = connect_server_devices_json();
    reply(sender_app, body.empty(), body);
    break;
  }
  case BREW_UTIL_CONNECT_DEVICE_REVOKE: {
    const std::string id = onion_cjson::string_item(my_json.get(), "id", "");
    const bool revoked = connect_server_device_revoke(id);
    const std::string body = connect_server_devices_json();
    reply(sender_app, !revoked, body);
    break;
  }
  case BREW_UTIL_CONNECT_DEVICES_REVOKE_ALL: {
    connect_server_devices_revoke_all();
    const std::string body = connect_server_devices_json();
    reply(sender_app, false, body);
    break;
  }
  case BREW_UTIL_BT_AUDIO_STATUS: {
    const std::string body = bt_audio::status_json();
    reply(sender_app, body.empty(), body);
    break;
  }
  case BREW_UTIL_BT_AUDIO_COMMAND: {
    const bool done = bt_audio::command(
        onion_cjson::string_item(my_json.get(), "command", ""),
        onion_cjson::string_item(my_json.get(), "argument", ""));
    const std::string body = bt_audio::status_json();
    reply(sender_app, !done, body);
    break;
  }
  case BREW_UTIL_REMOTE_ATTACH:
    /* this client thread now serves the bridge until ShellUI goes away */
    reply(sender_app, false);
    web::bridge_serve(sender_app);
    break;
  case BREW_UTIL_UNUSED_DOWNLOAD_KSTUFF:
    LOG_WARN("DOWNLOAD_KSTUFF: unsupported (online download removed)");
    reply(sender_app, true);
    break;
  case BREW_UTIL_UNUSED_RELOAD_CHEATS:
    /* Old full-tree index rebuild removed; load uses file signature hot-reload. */
    LOG_WARN("RELOAD_CHEATS: unsupported (hot-reload only)");
    reply(sender_app, true);
    break;
  case BREW_UTIL_UNUSED_LEGACY_CMD_SERVER:
    LOG_WARN("LEGACY_CMD_SERVER: unsupported (TCP 9028 removed)");
    reply(sender_app, true);
    break;
  case BREW_KILL_DAEMON:{
    /* Reply before exiting — the previous order put exit(1337) first, so the
     * kill() and reply() below it were unreachable and the caller never got a
     * response. Matches the daemon's handler. */
    is_handler_enabled = false;
    reply(sender_app, false);
    usleep(50 * 1000);
    /* Bluetooth headphones: close the headset link and the controller */
    bt_audio::shutdown(3000);
    exit(1337);
    break;
  }
  case BREW_UTIL_SET_SYSTEM_LANG: {
    /* Daemon can query the SystemService at runtime; util cannot (PTRACE).
     * Re-store the raw SCE language so every consumer (notify, webui code,
     * cheat-mirror, later ui_lang re-applies) follows it. */
    const cJSON *lang = cJSON_GetObjectItemCaseSensitive(my_json.get(),
                                                         "lang");
    if (lang && cJSON_IsNumber(lang)) {
      util_store_system_language(lang->valueint);
      util_apply_ui_language(g_settings.snapshot().ui_lang);
    }
    reply(sender_app, false);
    break;
  }
  case BREW_RELOAD_SETTINGS: {
    LoadSettings();
    //onion_notify(true, "notify.settings.reloaded");
    reply(sender_app, false);
    break;
  }
  default:
    onion_notify(true, "notify.ipc.unknown_command", command);
    reply(sender_app, true);
    break;
  }
}
