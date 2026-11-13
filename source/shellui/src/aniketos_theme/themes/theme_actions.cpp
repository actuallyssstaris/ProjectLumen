/* Contains code ported from ZhiThemes (https://github.com/itsRealZhi/ZhiThemes),
   Copyright (C) 2026 Zhi (ZhiThemes author), GNU GPL v3 or later, with the
   GPL 7(b) attribution term in docs/licenses/ZhiThemes-NOTICE.txt.
   ZhiThemes by Zhi - modified for AniketosHEN. */
/* Themes r2: what the theme page scripts ask ShellUI to do (contract r2,
 * 4.3). The console log hook hands us its events on the JS thread; they
 * are only stored here, and acted on from ThemeLayout::Tick on the UI
 * thread.
 *
 * Power is Zhi's zt_power.cpp (Rest mode / Restart / Turn off through
 * ShellUI's own PowerManager, so its normal steps run), changed for
 * AniketosHEN: the methods are found by name and parameter count only
 * (no libSceSystemStateMgr), every Mono call is checked, and it only logs
 * until /data/AniketosHEN/themes_power_on exists (contract r2, 8.5). */
#include "aniketos_theme/themes/theme_actions.hpp"
#include "aniketos_theme/themes/theme_state.hpp"

#include "aniketos_ui/mono_symbols.hpp"
#include "hooked_funcs.hpp"

#include <onion/distribution.h>
#include <onion/log.h>

#include <chrono>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <unistd.h>

namespace ThemeActions {
namespace {

constexpr const char *kPowerOn = ONION_DIST_USER_DATA_ROOT "/themes_power_on";
constexpr int64_t kPowerDelayMs = 400;
constexpr int64_t kMenuValidMs = 30000;

int64_t now_ms() {
  return std::chrono::duration_cast<std::chrono::milliseconds>(
             std::chrono::steady_clock::now().time_since_epoch())
      .count();
}

struct State {
  std::mutex mutex;
  std::string open_folder;
  /* the folder tile whose Options menu the script built last */
  int menu_index = -1;
  std::string menu_name;
  int64_t menu_at = 0;
  /* the game whose Options menu the Home asked for last */
  std::string game, space;
  int game_folder = -1;
  int64_t game_at = 0;
  /* power: 0 none, 1 rest, 2 restart, 3 off */
  int power = 0;
  int64_t power_at = 0;
  int unknown_logs = 0;
};
State state;

/* "key=value" in a space separated detail; a value up to the next " key=" */
std::string field(const std::string &detail, const char *key) {
  const std::string want = std::string(key) + "=";
  size_t at = detail.compare(0, want.size(), want) == 0 ? 0 : detail.find(" " + want);
  if (at == std::string::npos)
    return {};
  if (at)
    ++at;
  at += want.size();
  size_t end = detail.find(' ', at);
  /* a folder name has spaces: up to the next " n=" */
  if (std::strcmp(key, "menu") == 0)
    end = detail.rfind(" n=");
  return detail.substr(at, end == std::string::npos || end < at ? std::string::npos : end - at);
}

int what_of(const std::string &what) {
  return what == "rest" ? 1 : what == "restart" ? 2 : what == "off" ? 3 : 0;
}

/* PowerManager.<name> with `params` parameters, static (Zhi's pm_method) */
MonoMethod *power_method(MonoClass *pm, const char *name, uint32_t params) {
  if (!mono_class_get_methods || !mono_method_get_name || !mono_method_get_flags ||
      !mono_method_signature || !mono_signature_get_param_count)
    return nullptr;
  void *iter = nullptr;
  while (MonoMethod *m = mono_class_get_methods(pm, &iter)) {
    const char *n = mono_method_get_name(m);
    if (!n || std::strcmp(n, name) != 0)
      continue;
    uint32_t iflags = 0;
    if (!(mono_method_get_flags(m, &iflags) & 0x0010)) /* static */
      continue;
    MonoMethodSignature *sig = mono_method_signature(m);
    if (sig && mono_signature_get_param_count(sig) == params)
      return m;
  }
  return nullptr;
}

/* UI thread */
void run_power(int what) {
  MonoImage *image = getDLLimage("Sce.Vsh.ShellUI.AppSystem.dll");
  MonoClass *pm = image ? mono_class_from_name(image, "Sce.Vsh.ShellUI.AppSystem",
                                               "PowerManager")
                        : nullptr;
  if (!pm) {
    LOG_WARN("[THEMES] power: no PowerManager");
    return;
  }
  int32_t app_id = -1, user_id = -1, boot = 0, off_state = 3;
  void *args[5] = {nullptr, nullptr, nullptr, nullptr, nullptr};
  MonoMethod *method = nullptr;
  const char *label = "";
  if (what == 3) {
    method = power_method(pm, "RequestStateChange", 5);
    args[0] = &off_state; /* 3 = off (Zhi, tested on 9.60) */
    args[2] = &boot;
    args[3] = &user_id;
    args[4] = &app_id;
    label = "RequestStateChange(3)";
  } else {
    method = power_method(pm, what == 2 ? "RequestReboot" : "RequestShutdown", 2);
    args[1] = &app_id;
    label = what == 2 ? "RequestReboot" : "RequestShutdown (rest)";
  }
  if (!method) {
    LOG_WARN("[THEMES] power: PowerManager.%s not found", label);
    return;
  }
  MonoObject *exception = nullptr;
  MonoObject *ret = mono_runtime_invoke(method, nullptr, args, &exception);
  const bool ok = ret && !exception && mono_object_unbox &&
                  *static_cast<bool *>(mono_object_unbox(ret));
  LOG_INFO("[THEMES] power: PowerManager.%s -> %s%s", label, ok ? "true" : "false",
           exception ? " (exception)" : "");
}

} // namespace

bool Handle(const std::string &, const std::string &event, const std::string &detail) {
  if (event == "power") {
    Power(detail);
    return true;
  }
  /* round 4: the row as Home draws it, for the editor (stored only) */
  if (event == "tile" || event == "focus" || event == "home") {
    ThemeState::NoteRowEvent(event, detail);
    return true;
  }
  if (event != "folder")
    return false;
  std::lock_guard<std::mutex> lock(state.mutex);
  if (detail.compare(0, 5, "open=") == 0) {
    state.open_folder = detail.substr(5, 80);
  } else if (detail == "close") {
    state.open_folder.clear();
  } else if (detail.compare(0, 5, "menu=") == 0) {
    state.menu_name = field(detail, "menu").substr(0, 80);
    state.menu_index = std::atoi(field(detail, "n").c_str());
    state.menu_at = now_ms();
  } else if (detail.compare(0, 5, "game=") == 0) {
    state.game = field(detail, "game").substr(0, 9);
    state.space = field(detail, "space") == "media" ? "media" : "game";
    const std::string in = field(detail, "in");
    state.game_folder = in.size() > 1 && in[0] == 'n' ? std::atoi(in.c_str() + 1) : -1;
    state.game_at = now_ms();
  } else if (state.unknown_logs++ < 5) {
    LOG_INFO("[THEMES] folder event not known: %.80s", detail.c_str());
  }
  return true;
}

void Power(const std::string &what) {
  const int w = what_of(what);
  if (!w) {
    LOG_WARN("[THEMES] power: unknown action '%.20s'", what.c_str());
    return;
  }
  if (access(kPowerOn, F_OK) != 0) {
    LOG_INFO("[THEMES] power %s (log only)", what.c_str());
    return;
  }
  std::lock_guard<std::mutex> lock(state.mutex);
  if (state.power) {
    LOG_INFO("[THEMES] power: %s ignored, another one is waiting", what.c_str());
    return;
  }
  state.power = w;
  state.power_at = now_ms() + kPowerDelayMs;
  LOG_INFO("[THEMES] power: %s in 0.4 s", what.c_str());
}

void Tick() {
  int w = 0;
  {
    std::lock_guard<std::mutex> lock(state.mutex);
    if (!state.power || now_ms() < state.power_at)
      return;
    w = state.power;
    state.power = 0;
  }
  run_power(w);
}

std::string OpenFolder() {
  std::lock_guard<std::mutex> lock(state.mutex);
  return state.open_folder;
}

bool MenuFolder(int *index, std::string *ascii_name) {
  std::lock_guard<std::mutex> lock(state.mutex);
  if (state.menu_index < 0 || now_ms() - state.menu_at > kMenuValidMs)
    return false;
  *index = state.menu_index;
  *ascii_name = state.menu_name;
  return true;
}

bool MenuGame(const std::string &title, std::string *space, int *folder) {
  std::lock_guard<std::mutex> lock(state.mutex);
  if (state.game != title || now_ms() - state.game_at > kMenuValidMs)
    return false;
  *space = state.space;
  *folder = state.game_folder;
  return true;
}

} // namespace ThemeActions
