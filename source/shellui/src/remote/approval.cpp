/* Remote op "approval": a device asks to control the console (protected
   actions and the console's identity) and the person at the TV allows or
   denies it on Home. The answer is sent when the dialog closes, or
   "expired" after 60 s. Identity leaves ShellUI only here
   (and through op "identity" while Access without approval is on). */
#include "remote_internal.hpp"

#include "account_activator.h"
#include "aniketos_shell/core/host_scene.hpp"
#include "aniketos_shell/hardware/telemetry.hpp"
#include "aniketos_shell/system_ui/system_dialogs.hpp"
#include "onion_cjson.hpp"
#include "shellui_types.hpp"
#include "toolbox_i18n.hpp"

#include <onion/log.h>
#include <onion/net.h>

#include <cinttypes>
#include <cstdio>
#include <mutex>

namespace RemoteBridge::detail {
namespace {

constexpr uint64_t kAnswerMs = 60000;

struct Request {
  uint32_t link = 0;
  uint32_t id = 0;
  uint64_t deadline_ms = 0;
  std::string ip;
};

/* From the reader thread to the UI thread: one approval at a time. */
struct Incoming {
  std::mutex mu;
  bool busy = false; /* accepted and not answered yet */
  bool fresh = false; /* waiting for the UI thread to take it */
  Request request;
};
Incoming incoming;

/* UI thread only. Abandoned: answered "expired" while the alert is still on
   the TV; it is polled until it closes so the slot is free again. */
enum class Stage { Idle, WaitForHome, Open, Abandoned };
struct Dialog {
  Stage stage = Stage::Idle;
  Request request;
  uint64_t serial = 0;
  int clear_frames = 0;
};
Dialog dialog;

/* What the dialog shows of the asker: an IPv4/IPv6 text, nothing else. */
std::string printable_ip(const char *ip) {
  std::string out;
  for (const char *p = ip; p && *p && out.size() < 45; ++p) {
    const char c = *p;
    if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') ||
          (c >= 'A' && c <= 'F') || c == '.' || c == ':'))
      return "?";
    out += c;
  }
  return out.empty() ? "?" : out;
}

cJSON *identity_json() {
  const AniketosShell::Telemetry::Snapshot s =
      AniketosShell::Telemetry::GetSnapshot();
  cJSON *id = cJSON_CreateObject();
  auto add = [id](const char *key, const std::string &value) {
    if (!value.empty())
      cJSON_AddStringToObject(id, key, value.c_str());
  };
  add("system_name", s.system_name_valid ? s.system_name : "");
  add("serial", s.serial_valid ? s.serial : "");
  add("idps", s.idps);
  add("open_psid", s.open_psid);
  char mac[ONION_NET_MAC_ADDRESS_SIZE];
  if (onion_net_get_mac_address(mac, sizeof(mac)))
    add("mac", mac);
  Activator activator(true); /* reads only; never Activate() here */
  if (activator.Valid()) {
    add("user_name", activator.currentUser.Username);
    char hex[17] = {};
    std::snprintf(hex, sizeof(hex), "%016" PRIX64,
                  static_cast<uint64_t>(activator.currentUser.accountID));
    add("account_id", hex);
  }
  return id;
}

void finish(bool allow, const char *state, Stage next) {
  cJSON *root = cJSON_CreateObject();
  cJSON_AddBoolToObject(root, "allow", allow);
  cJSON_AddStringToObject(root, "state", state);
  if (allow)
    cJSON_AddItemToObject(root, "identity", identity_json());
  reply(dialog.request.link, dialog.request.id, true,
        onion_cjson::print_owned(root));
  LOG_INFO("[remote] approval %s", state);
  dialog.stage = next;
  std::lock_guard<std::mutex> lock(incoming.mu);
  incoming.busy = false;
}

bool open_alert() {
  SystemDialogs::AlertOptions alert;
  alert.style = SystemDialogs::AlertStyle::Popup;
  alert.title = toolbox_i18n::tr("remote.approval.title");
  alert.message = toolbox_i18n::format("remote.approval.message_fmt",
                                       dialog.request.ip.c_str());
  alert.positive = toolbox_i18n::tr("remote.approval.allow");
  alert.negative = toolbox_i18n::tr("remote.approval.deny");
  std::string failure;
  if (!SystemDialogs::ShowAlert(alert, &failure)) {
    LOG_WARN("[remote] approval dialog not shown: %s", failure.c_str());
    return false;
  }
  dialog.serial = SystemDialogs::AlertSerial();
  return true;
}

} // namespace

bool approval_request(uint32_t link, uint32_t id, const std::string &args,
                      uint64_t deadline_ms, std::string &error_code) {
  onion_cjson::Root json(args);
  const uint64_t now = now_ms();
  if (deadline_ms <= now + 2000) {
    error_code = "bad_request"; /* no time left to ask anyone */
    return false;
  }
  /* answer a little before the caller gives up, and at most after 60 s */
  const uint64_t until =
      deadline_ms > now + kAnswerMs + 1000 ? now + kAnswerMs : deadline_ms - 1000;
  std::lock_guard<std::mutex> lock(incoming.mu);
  if (incoming.busy) {
    error_code = "approval_busy";
    return false;
  }
  incoming.busy = true;
  incoming.fresh = true;
  incoming.request = {link, id, until,
                      printable_ip(json ? onion_cjson::string_item(
                                              json.get(), "ip", nullptr)
                                        : nullptr)};
  return true;
}

bool identity_op(const std::string &, std::string &result,
                 std::string &error_code) {
  /* util asks only under trust_all; checked again so no other path leaks it */
  if (!g_settings.connect_server_trust_all) {
    error_code = "approval_required";
    return false;
  }
  result = onion_cjson::print_owned(identity_json());
  return true;
}

void approval_tick() {
  if (dialog.stage == Stage::Idle) {
    std::unique_lock<std::mutex> lock(incoming.mu, std::try_to_lock);
    if (!lock || !incoming.fresh)
      return;
    incoming.fresh = false;
    dialog.request = incoming.request;
    dialog.stage = Stage::WaitForHome;
    dialog.clear_frames = 0;
  }
  const bool timed_out = now_ms() >= dialog.request.deadline_ms;
  int button = -1;
  switch (dialog.stage) {
  case Stage::WaitForHome:
    if (timed_out) {
      finish(false, "expired", Stage::Idle);
      break;
    }
    /* Home only (over a game the alert may open unseen), and never over
       another feature's alert: its owner would read our answer. Two clear
       frames let an owner poll an alert answered this frame. */
    if (!AniketosShell::HomeInSight() || SystemDialogs::AlertPending()) {
      dialog.clear_frames = 0;
      break;
    }
    if (++dialog.clear_frames < 2)
      break;
    if (open_alert())
      dialog.stage = Stage::Open;
    else
      finish(false, "expired", Stage::Idle);
    break;
  case Stage::Open:
    if (SystemDialogs::AlertSerial() != dialog.serial) {
      /* another feature opened its alert: ours is no longer the one polled */
      finish(false, "denied", Stage::Idle);
    } else if (SystemDialogs::PollAlert(&button)) {
      finish(button == 0, button == 0 ? "allowed" : "denied", Stage::Idle);
    } else if (timed_out) {
      finish(false, "expired", Stage::Abandoned);
    }
    break;
  case Stage::Abandoned:
    if (SystemDialogs::AlertSerial() != dialog.serial ||
        SystemDialogs::PollAlert(&button))
      dialog.stage = Stage::Idle; /* a late answer counts for nothing */
    break;
  case Stage::Idle:
    break;
  }
}

} // namespace RemoteBridge::detail
