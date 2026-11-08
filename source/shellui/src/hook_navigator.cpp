/* Copyright (C) 2025 OnionHEN / LightningMods — P0 split. */


#include "hooked_funcs.hpp"
#include "debug_settings_route_runtime.hpp"
#include "ipc.hpp"
#include "external_symbols.hpp"
#include "x5guard/diag.hpp"
#include <chrono>
#include <string>

/*
 * 11.6+ navigation notes (NPXS40008 + Legacy UI3):
 *
 *   function=debug_settings     → RN DebugSettingsScreen  (no toolbox XML)
 *   function=debug_settings_old → DebugSettingsOldScreen → Legacy SettingPage
 *                                 (GetManifestResourceStream → toolbox XML)
 *
 * DO NOT use GoToURI / ItemzLaunchByUri for in-Settings redirects — it relaunches
 * the RN settings app and drops ps5:settings:main (Back cannot return home).
 *
 * Use BootHelper.Boot for in-session navigation:
 *   main → debug settings old → SettingPage
 *
 * Debounce only (short window). A sticky "pending" flag never cleared after a
 * successful open → 2nd GetModel no-ops + skips orig → blank RN page.
 */


/** Ignore duplicate GetModel calls within this window. */
static constexpr auto kLegacyNavDebounce = std::chrono::milliseconds(750);
static std::chrono::steady_clock::time_point g_last_legacy_nav{};

static bool within_legacy_nav_debounce() {
  const auto now = std::chrono::steady_clock::now();
  if (g_last_legacy_nav.time_since_epoch().count() != 0 &&
      (now - g_last_legacy_nav) < kLegacyNavDebounce) {
    return true;
  }
  g_last_legacy_nav = now;
  return false;
}

static void clear_legacy_nav_debounce(const char *why) {
  g_last_legacy_nav = {};
  LOG_DEBUG("[DBG-NAV] debounce cleared (%s)", why);
}

/** In-app navigate to legacy DebugSettingsOldScreen (not a full ShellUI re-launch). */
static void navigate_legacy_debug_settings(const char *reason) {
  if (within_legacy_nav_debounce()) {
    LOG_WARN("[DBG-NAV] debounce skip (%s)", reason);
    return;
  }

  MonoDomain *dom = (mono_domain_get ? mono_domain_get() : nullptr);
  if (!dom)
    dom = Root_Domain;
  if (!dom || !mono_string_new) {
    LOG_WARN("[DBG-NAV] no domain; fallback GoToURI (%s)", reason);
    GoToURI(shellui_debug_settings_toolbox_uri_simple());
    return;
  }

  MonoString *uri =
      mono_string_new(dom, shellui_debug_settings_toolbox_uri_simple());
  if (!uri) {
    LOG_ERROR("[DBG-NAV] mono_string_new failed; fallback GoToURI (%s)", reason);
    GoToURI(shellui_debug_settings_toolbox_uri_simple());
    return;
  }

  if (boot_orig) {
    const bool ok = boot_orig(uri, 0, nullptr);
    LOG_DEBUG("[DBG-NAV] BootHelper.Boot(3) → legacy (%s) ret=%d", reason, ok ? 1 : 0);
    // If BootHelper failed, allow an immediate retry on next GetModel/nav tick.
    if (!ok)
      clear_legacy_nav_debounce("Boot(3) failed");
    return;
  }
  if (boot_orig_2) {
    const bool ok = boot_orig_2(uri, 0);
    LOG_DEBUG("[DBG-NAV] BootHelper.Boot(2) → legacy (%s) ret=%d", reason, ok ? 1 : 0);
    if (!ok)
      clear_legacy_nav_debounce("Boot(2) failed");
    return;
  }

  LOG_ERROR("[DBG-NAV] BootHelper missing; fallback GoToURI (%s)", reason);
  X5Guard::Diag::Note(X5Guard::Diag::Kind::Detour, "BootHelper.Boot", false,
                      "neither overload hooked; GoToURI fallback", "Toolbox");
  GoToURI(shellui_debug_settings_toolbox_uri_simple());
}

void DebugSettings_GetModel_Hook(MonoObject *instance, MonoObject *param,
                                 MonoObject *promise) {
  X5Guard::Diag::Scope scope("Toolbox");
  if (!shellui_hooks_are_ready()) {
    if (DebugSettings_GetModel_Orig)
      DebugSettings_GetModel_Orig(instance, param, promise);
    return;
  }

  if (!shellui_debug_settings_uses_old_route()) {
    if (DebugSettings_GetModel_Orig)
      DebugSettings_GetModel_Orig(instance, param, promise);
    return;
  }

  std::string param_text;
  std::string page_id;

  if (param && mono_object_get_class) {
    MonoClass *param_class = mono_object_get_class(param);
    if (param_class) {
      MonoDomain *dom = (mono_domain_get ? mono_domain_get() : nullptr);
      if (!dom)
        dom = Root_Domain;
      MonoString *page_key =
          (dom && mono_string_new) ? mono_string_new(dom, "pageId") : nullptr;

      if (page_key) {
        MonoObject *page_token = Invoke<MonoObject *>(
            nullptr, param_class, param, "GetValue", page_key);
        /* ToString is declared on JToken, a base class Invoke does not search */
        if (page_token && mono_object_to_string) {
          MonoString *page_string = mono_object_to_string(page_token, nullptr);
          if (page_string)
            page_id = Mono_to_String(page_string);
        }
      }

      MonoString *param_string =
          mono_object_to_string ? mono_object_to_string(param, nullptr) : nullptr;
      if (param_string)
        param_text = Mono_to_String(param_string);
    }
  }

  if (!page_id.empty())
    LOG_DEBUG("[DBG-GETMODEL] pageId=%s", page_id.c_str());
  else
    LOG_DEBUG("[DBG-GETMODEL] pageId=<empty>");

  if (!param_text.empty())
    LOG_DEBUG("[DBG-GETMODEL] param=%s", param_text.c_str());
  else
    LOG_DEBUG("[DBG-GETMODEL] param=<empty>");

  // RN Debug Settings root — open legacy host; skip RN model (blank without data is OK
  // only if BootHelper actually runs). Never leave a sticky "pending" that blocks later
  // entries after the user has returned to main.
  if (page_id == "id_debug_settings" ||
      param_text.find("id_debug_settings") != std::string::npos) {
    LOG_DEBUG("[DBG-GETMODEL] id_debug_settings → BootHelper legacy");
    navigate_legacy_debug_settings("GetModel");
    return;
  }

  if (DebugSettings_GetModel_Orig)
    DebugSettings_GetModel_Orig(instance, param, promise);
}
