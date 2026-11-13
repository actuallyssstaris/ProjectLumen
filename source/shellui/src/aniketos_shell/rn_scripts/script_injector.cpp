#include "aniketos_shell/rn_scripts/script_injector.hpp"

#include "aniketos_shell/core/embedded_assets.hpp"
#include "aniketos_shell/games/content_info.hpp"
#include "aniketos_shell/games/trophy_tools.hpp"
#include "aniketos_shell/home/hen_menu.hpp"
#include "aniketos_shell/home/home_tabs_store.hpp"
#include "aniketos_shell/home/home_rows.hpp"
#include "aniketos_shell/home/home_tabs.hpp"
#include "aniketos_shell/home/web_tiles.hpp"
#include "aniketos_shell/system_ui/game_icons.hpp"
#include "aniketos_shell/rn_scripts/js_string.hpp"
#include "aniketos_shell/rn_scripts/rn_reload.hpp"
#include "aniketos_shell/rn_scripts/theme_injection.hpp" /* Themes */
#include "aniketos_theme/themes/theme_state.hpp"            /* Themes */
#include "aniketos_theme/clock/shell_clock.hpp"
#include "aniketos_theme/customization.hpp"
#include "aniketos_ui/mono_reflect.hpp"
#include "hooked_funcs.hpp"
#include "homeui_top_nav_patch.hpp"
#include "toolbox_i18n.hpp"
#include "x5guard/diag.hpp"
#include "x5guard/dumper.hpp"
#include "x5guard/guard.hpp"
#include "x5guard/psn_shield.hpp"

#include <onion/detour.h>
#include <onion/distribution.h>
#include <onion/fs.h>
#include <onion/log.h>

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <fcntl.h>
#include <iterator>
#include <mutex>
#include <optional>
#include <string>
#include <unistd.h>

namespace ScriptInjector {
namespace {

namespace Diag = X5Guard::Diag;

/* Present while an injection is in flight, holding the script's url. If
   ShellUI dies inside it the file stays, and the next start counts that as a
   failed start and leaves that script out, unless it is Home's. */
constexpr const char *kPending = ONION_DIST_JS_PENDING_PATH;
constexpr const char *kHomeScriptUrl = "aniketos-home.js";
/* Present from an injection until the script reports, eight seconds on,
   that Home is running with it. Still there at the next start: Home did not
   get that far. It holds how many starts in a row that has happened, since
   one alone is as likely a HEN reload or a power-off inside those eight
   seconds as a script that brings Home down, and the pause that follows:
   after kUnconfirmedStartsAllowed such starts the script is left out for
   `left` ShellUI starts, then tried again, each further failure doubling
   the pause (up to kPauseMax). So a script that keeps bringing Home down
   costs one Home restart in many, and two restarts for some other reason
   (a HEN reload, a power cut, another module) cost one start, not the
   script for good. "<count> <pause> <left>"; an older file holds the count
   alone. The daemon removes it before a restart it asks for itself. */
constexpr const char *kUnconfirmed = ONION_DIST_JS_UNCONFIRMED_PATH;
/* Starts in a row that may end unconfirmed before the script is left out. */
constexpr int kUnconfirmedStartsAllowed = 2;
constexpr int kPauseMax = 32;
struct Unconfirmed {
  int count = 0; /* starts in a row that never confirmed the script */
  int pause = 1; /* starts to leave the script out after the next failure */
  int left = 0;  /* starts still to leave it out now */
};
/* Create this file to keep the JavaScript side untouched. */
constexpr const char *kOff = ONION_DIST_USER_DATA_ROOT "/no_home_js";

using RunScript = void (*)(MonoObject *, MonoObject *);
RunScript s_run_script_original = nullptr;
using ConsoleLog = void (*)(MonoString *, int, void *, void *);
ConsoleLog s_console_log_original = nullptr;
/* JSJavaScriptExecutor from 11.40 on, JSCJavaScriptExecutor on 5.50: the
   first name found wins. */
constexpr const char *kExecutorNamespace = "ReactNative.JavaScriptCore.Executor";
constexpr const char *const kExecutorNames[] = {"JSJavaScriptExecutor",
                                                "JSCJavaScriptExecutor"};
MonoClass *s_executor_class = nullptr;
std::string s_executor_name = kExecutorNames[0];
/* EvalScript(source, url), or on 5.50 EvalScript(source, url, isJsModule). */
MonoMethod *s_eval_method = nullptr;
std::atomic<bool> s_disabled{false};
/* The script found in kPending at this start. Set before the hooks go in. */
char s_left_out_script[64] = {};
/* s_unconfirmed, the AppStarts and kUnconfirmed: each app runs these hooks on
   its own JS thread. Never held over an eval: the script's console.log comes
   back on the same thread. No managed call under it either. */
std::mutex s_state_mutex;
/* The record kept in kUnconfirmed, as read at this start. */
Unconfirmed s_unconfirmed;
/* An app (Home, the Control Center) with the script in it, not yet
   reported running. An app that falls over starts again within a second,
   inside the same ShellUI, so the markers above never see it: after
   kRestartsAllowed such restarts the script stays out until ShellUI starts
   again. */
struct AppStarts {
  bool unconfirmed = false;
  int restarts = 0;
};
AppStarts s_home_starts;
AppStarts s_control_center_starts;
AppStarts s_browser_starts;
/* The browser's script is left out on its own: it costs Home nothing. */
std::atomic<bool> s_browser_disabled{false};
constexpr int kRestartsAllowed = 2;
/* The last line a script sent; when an app falls over, the clue to why. */
std::string s_last_js;

void note_app_start(AppStarts &starts, const char *app,
                    std::atomic<bool> &disabled = s_disabled) {
  std::lock_guard<std::mutex> lock(s_state_mutex);
  if (starts.unconfirmed && ++starts.restarts >= kRestartsAllowed &&
      !disabled) {
    disabled = true;
    LOG_WARN("[HOMEJS] %s started %d times over before it was running with "
             "the script; it stays out until ShellUI starts again",
             app, starts.restarts);
    Diag::FeatureOff("ScriptInjector",
                     std::string(app) + " started " +
                         std::to_string(starts.restarts) +
                         " times before it ran with the script; scripts out "
                         "until ShellUI starts again; last: " +
                         s_last_js);
  }
}

std::string describe(MonoObject *object) {
  MonoObject *exception = nullptr;
  MonoString *shown = mono_object_to_string(object, &exception);
  return exception ? std::string() : Mono_to_String(shown);
}

/* The record in kUnconfirmed; a file written before it held one counts once. */
Unconfirmed read_unconfirmed() {
  Unconfirmed record;
  const int fd = open(kUnconfirmed, O_RDONLY);
  if (fd < 0)
    return record;
  char text[48] = {};
  const ssize_t length = read(fd, text, sizeof(text) - 1);
  close(fd);
  int count = 0, pause = 1, left = 0;
  const int fields =
      length > 0 ? std::sscanf(text, "%d %d %d", &count, &pause, &left) : 0;
  record.count = fields >= 1 && count > 0 ? count : 1;
  record.pause = fields >= 2 ? std::clamp(pause, 1, kPauseMax) : 1;
  record.left = fields >= 3 ? std::clamp(left, 0, kPauseMax) : 0;
  return record;
}

bool write_unconfirmed(const Unconfirmed &record) {
  const int fd = open(kUnconfirmed, O_WRONLY | O_CREAT | O_TRUNC, 0644);
  if (fd < 0)
    return false;
  char text[48];
  const int length = std::snprintf(text, sizeof(text), "%d %d %d\n",
                                   record.count, record.pause, record.left);
  const bool ok = write(fd, text, length) == length;
  close(fd);
  return ok;
}

/* The component a script names in its diag line, as a literal that
   outlives the note; an unknown name counts as "Script". */
const char *script_component(const std::string &name) {
  static const char *const kKnown[] = {"HomeScript",  "ControlCenterScript",
                                       "TrophyTools", "ContentInfo",
                                       "WebTiles",    "PsnShield",
                                       /* Themes */
                                       "ThemeRuntime", "ThemeScripts"};
  for (const char *known : kKnown)
    if (name == known)
      return known;
  return "Script";
}

/* "ANIKETOS:diag|<component>|<what>|<0|1>|<detail>": a shape a page script
   looked for. Diag logs the misses itself. */
void note_script_shape(const std::string &line) {
  const size_t c = line.find('|', 14);
  const size_t w = c == std::string::npos ? c : line.find('|', c + 1);
  if (w == std::string::npos || w + 1 >= line.size() || w == c + 1)
    return;
  const size_t d = line.find('|', w + 1);
  Diag::Note(Diag::Kind::Script, line.substr(c + 1, w - c - 1).c_str(),
             line[w + 1] == '1',
             d == std::string::npos ? std::string() : line.substr(d + 1, 120),
             script_component(line.substr(14, c - 14)));
}

/* The JS side reports through the executor's own logging hook. */
void console_log_hook(MonoString *message, int level, void *a, void *b) {
  const std::string text = Mono_to_String(message);
  /* the pages the user keeps stay out of the log */
  if (text.starts_with("ANIKETOS")) {
    std::lock_guard<std::mutex> lock(s_state_mutex);
    s_last_js = text.substr(text.starts_with("ANIKETOS:diag|") ? 14 : 9, 60);
  }
  /* Themes: "ANIKETOS:theme|<event>|<detail>", the theme scripts' own line.
     Never passed on to the system's console log: tile, focus, home and row
     lines carry title ids, game names and paths, and that log can reach
     klog (readable on the LAN); HandleConsole logs what is meant for the log. */
  if (ThemeInjection::HandleConsole(text))
    return;
  const bool web_tile = text.starts_with("ANIKETOS:web|");
  if (web_tile)
    WebTiles::HandleScriptMessage(text.substr(13));
  const bool diag = text.starts_with("ANIKETOS:diag|");
  if (diag)
    note_script_shape(text);
  if (text.starts_with("ANIKETOS") && !web_tile && !diag) {
    LOG_INFO("[HOMEJS] js: %s", text.substr(0, 400).c_str());
    if (text.starts_with("ANIKETOS web alive")) {
      std::lock_guard<std::mutex> lock(s_state_mutex);
      s_browser_starts = {};
    }
    if (text.starts_with("ANIKETOS alive")) {
      std::lock_guard<std::mutex> lock(s_state_mutex);
      unlink(kUnconfirmed); /* Home survived with the script in it */
      s_unconfirmed = {};
      AppStarts &starts = text.find("app=control-center") != std::string::npos
                              ? s_control_center_starts
                              : s_home_starts;
      starts = {};
    }
    /* the top-bar icon the script added was pressed */
    if (text.starts_with("ANIKETOS:menu"))
      HenMenu::Request();
    /* x5Guard: a sign-in or an update the PSN script stopped,
       "ANIKETOS:x5guard|<event>|<detail>" */
    if (text.starts_with("ANIKETOS:x5guard|")) {
      const std::string rest = text.substr(17);
      const size_t bar = rest.find('|');
      if (bar != std::string::npos && bar > 0)
        X5Guard::Report(X5Guard::Shield::PsnBlocker,
                        rest.substr(0, bar).c_str(),
                        rest.substr(bar + 1, 120));
    }
    /* a choice in the Trophies app's options menu */
    if (text.starts_with("ANIKETOS:trophy|"))
      TrophyTools::HandleScriptMessage(text.substr(16));
  }
  if (s_console_log_original)
    s_console_log_original(message, level, a, b);
}

/* `error`, when given, gets a one-line summary of why the eval failed. */
bool eval(MonoObject *executor, const char *source, const char *url,
          std::string *error = nullptr) {
  if (!s_eval_method) {
    LOG_WARN("[HOMEJS] EvalScript(string, string[, bool]) not found");
    if (error)
      *error = s_executor_name + ".EvalScript not found";
    return false;
  }
  bool js_module = false; /* 5.50's third argument: plain script, not a module */
  void *args[3] = {mono_string_new(mono_domain_get(), source),
                   mono_string_new(mono_domain_get(), url), &js_module};
  MonoObject *exception = nullptr;
  mono_runtime_invoke(s_eval_method, executor, args, &exception);
  if (exception) {
    std::string message = describe(exception).substr(0, 1500);
    for (char &c : message)
      if (c == '\n' || c == '\r')
        c = ' ';
    for (size_t off = 0; off < message.size(); off += 400)
      LOG_WARN("[HOMEJS] eval failed: %s", message.substr(off, 400).c_str());
    if (error)
      *error = std::string("eval of ") + url + " failed: " +
               message.substr(0, 100);
    return false;
  }
  return true;
}

/* Themes: theme_injection.cpp evaluates through the same EvalScript call */
bool eval_for_theme(MonoObject *executor, const char *source, const char *url,
                    std::string *error) {
  return eval(executor, source, url, error);
}

const char kInjectedScript[] =
#include "home_inject_js.inc"
    ;

/* The diagnostics reporter every page script asks for (see the file). */
const char kDiagPrelude[] =
#include "diag_prelude_js.inc"
    ;

const char *presence_name() {
  switch ((AniketosTheme::CustomizationOn() ? g_settings.home_presence_dot : 0)) {
  case 1: return "online";
  case 2: return "busy";
  case 3: return "appearOffline";
  default: return "";
  }
}

std::string tabs_config(bool home) {
  std::string out = "[";
  bool first = true;
  if (home) {
    for (const HomeTabsStore::TabView &tab : HomeTabsStore::Tabs(true)) {
      if (!first)
        out += ",";
      first = false;
      const std::string caption = HomeTabs::Caption(tab.icon, tab.name);
      out += "{id: " + JsString(tab.space) + ", caption: " + JsString(caption) +
             ", label: " + JsString(tab.name) +
             ", limit: " + std::to_string(tab.limit) +
             ", slot: " + std::to_string(tab.slot) + "}"; /* Themes r3: the tab's icon field */
    }
  }
  out += "]";
  return out;
}

std::string home_script_config(bool home, bool theme = false) {
  /* Themes: what the theme that went into this Home start adds */
  const std::shared_ptr<const ThemeState::Snapshot> snapshot =
      theme ? ThemeState::Current() : nullptr;
  theme = theme && snapshot;
  std::string games_name, games_icon, media_name, media_icon;
  HomeTabs::ScriptCaption(HomeTabs::StockTab::Games, &games_name, &games_icon);
  HomeTabs::ScriptCaption(HomeTabs::StockTab::Media, &media_name, &media_icon);
  return std::string("globalThis.__aniketosConfig = {app: ") +
         (home ? "'home'" : "'control-center'") + ", tabs: " +
         tabs_config(home) +
         ", theme: " + (theme ? "true" : "false") +
         ", tabsWatch: " +
         (home ? "true" : "false") +
         ", icon: " + JsString(home ? AniketosIconPath() : "") +
         ", glyph: " + JsString(home ? HenButtonGlyph() : "") +
         ", presence: " + JsString(presence_name()) +
         ", clock: " + ShellClock::ScriptConfig() +
         ", stockCaptions: {game: [" + JsString(games_name) + ", " +
         JsString(games_icon) + "], media: [" + JsString(media_name) + ", " +
         JsString(media_icon) + "]}" +
         ", tileRounding: " +
         std::to_string(home && !theme ? AniketosTheme::TileRoundingPercent() : -1) +
         ", webTiles: " + WebTiles::HomeState() +
         ", gameIcons: " + GameIcons::ScriptConfig() + "};";
}

bool scripts_allowed() { return !s_disabled && !if_exists(kOff); }

void read_left_out_script() {
  const int fd = open(kPending, O_RDONLY);
  if (fd < 0)
    return;
  char url[sizeof(s_left_out_script)] = {};
  const ssize_t length = read(fd, url, sizeof(url) - 1);
  close(fd);
  if (length > 0 && std::strcmp(url, kHomeScriptUrl) != 0)
    std::memcpy(s_left_out_script, url, sizeof(url));
}

/* The config is built with the in-flight marker up, as the evals are: it
   reads other modules' state, and dying there counts the same. */
template <typename BuildConfig>
bool inject(MonoObject *executor, const std::string &app,
            BuildConfig build_config, const char *config_url,
            const char *script, const char *script_url,
            bool with_diag = true) {
  /* not over the bundle's run: other modules' notes from it are theirs */
  Diag::Scope scope("ScriptInjector");
  /* one report entry per script and app: "aniketos-trophy.js in rnps-trophy" */
  const std::string what = std::string(script_url) + " in " + app.substr(0, 48);
  if (std::strcmp(script_url, s_left_out_script) == 0) {
    LOG_WARN("[HOMEJS] %s is left out: ShellUI died injecting it last time",
             script_url);
    Diag::Note(Diag::Kind::Script, what.c_str(), false,
               "left out: ShellUI died injecting it at the last start",
               "ScriptInjector");
    return false;
  }
  const int fd = open(kPending, O_WRONLY | O_CREAT | O_TRUNC, 0644);
  if (fd >= 0) {
    (void)write(fd, script_url, std::strlen(script_url));
    close(fd);
  }
  const std::string config = build_config();
  std::string error;
  /* without it the scripts run as before, only unreported; the Information
     screen gets its own capture and no prelude, whose traps upset it. */
  if (with_diag &&
      !eval(executor, kDiagPrelude, "aniketos-diag.js", &error))
    Diag::Note(Diag::Kind::Script, "aniketos-diag.js", false, error,
               "ScriptInjector");
  error.clear();
  const bool ok = eval(executor, config.c_str(), config_url, &error) &&
                  eval(executor, script, script_url, &error);
  unlink(kPending);
  LOG_INFO("[HOMEJS] injected into '%s' ok=%d", app.c_str(), ok ? 1 : 0);
  Diag::Note(Diag::Kind::Script, what.c_str(), ok, error, "ScriptInjector");
  return ok;
}

void run_script_hook(MonoObject *executor, MonoObject *bundle) {
  MonoMethod *name_getter =
      mono_class_get_method_from_name(s_executor_class, "get_Name", 0);
  MonoObject *exception = nullptr;
  MonoObject *name = name_getter ? mono_runtime_invoke(name_getter, executor,
                                                       nullptr, &exception)
                                 : nullptr;
  const std::string app =
      exception ? std::string()
                : Mono_to_String(reinterpret_cast<MonoString *>(name));
  const auto is_app = [&app](const char *bundle_name) {
    return app.find(bundle_name) != std::string::npos;
  };
  bool injected = false;
  LOG_INFO("[HOMEJS] RunScript in '%s'", app.c_str());
  const bool home = is_app("rnps-home");
  /* Home, when the new tab's tile row can be filled; Control Center for the
     presence dot, the custom clock and the browser's full screen. */
  const bool control_center = is_app("rnps-control-center");
  if (home) {
    shellui_note_home_start();
    note_app_start(s_home_starts, "Home");
  } else if (control_center) {
    shellui_note_control_center_start();
    note_app_start(s_control_center_starts, "Control Center");
  }
  if (is_app("rnps-notification-overlay"))
    shellui_note_overlay_start();
  /* Themes: the theme scripts go in first, with their own guards; while
     they are in, a Home that falls over counts against the theme, not
     against our Home script. */
  const bool theme_in =
      home && scripts_allowed() &&
      ThemeInjection::Inject(executor, app, eval_for_theme, kDiagPrelude);
  /* the custom tabs of the Home that is starting */
  if (scripts_allowed() && ((home && HomeRows::Ready()) || control_center) &&
      !theme_in) {
    {
      /* this start counted, and the pause to follow should it fail too */
      std::lock_guard<std::mutex> lock(s_state_mutex);
      Unconfirmed next = s_unconfirmed;
      ++next.count;
      if (next.count >= kUnconfirmedStartsAllowed) {
        next.left = next.pause;
        next.pause = std::min(next.pause * 2, kPauseMax);
      }
      if (!write_unconfirmed(next))
        LOG_WARN("[HOMEJS] could not record the start count");
    }
    injected = inject(
        executor, app, [=] { return home_script_config(home); },
        "aniketos-config.js", kInjectedScript, kHomeScriptUrl);
    std::lock_guard<std::mutex> lock(s_state_mutex);
    if (injected)
      (home ? s_home_starts : s_control_center_starts).unconfirmed = true;
    else
      unlink(kUnconfirmed); /* nothing went in, so nothing to confirm */
  } else if (theme_in && HomeRows::Ready()) {
    /* Themes: our Home script after the theme (the prelude is in already) */
    injected = inject(
        executor, app, [=] { return home_script_config(home, true); },
        "aniketos-config.js", kInjectedScript, kHomeScriptUrl,
        /*with_diag=*/false);
  }
  /* Before the bundle runs and asks for its rows: the titles moved to a
     custom tab leave the stock rows only while a visible tab holds them. */
  if (home)
    HomeTabsStore::SetHome(injected);
  /* The web browser's card: full screen and the Home tile row. */
  const bool browser = is_app("rnps-action-cards");
  if (browser)
    note_app_start(s_browser_starts, "The action cards", s_browser_disabled);
  if (browser && !s_browser_disabled && scripts_allowed()) {
    const bool browser_injected =
        inject(executor, app, WebTiles::ScriptConfig, "aniketos-web-config.js",
               WebTiles::InjectedScript(), "aniketos-web.js");
    std::lock_guard<std::mutex> lock(s_state_mutex);
    s_browser_starts.unconfirmed = browser_injected;
  }
  /* x5Guard PlayStation Network Blocker: sign-ins and system updates
     stopped. First, so it sees each module before the Trophies and
     Information scripts do. */
  if (scripts_allowed() &&
      X5Guard::Enabled(X5Guard::Shield::PsnBlocker) &&
      X5Guard::PsnShield::WantsApp(app))
    inject(executor, app,
           [&app] { return X5Guard::PsnShield::ScriptConfig(app); },
           "aniketos-x5guard-psn-config.js",
           X5Guard::PsnShield::InjectedScript(), "aniketos-x5guard-psn.js");
  /* Themes: the game hub, Library, Settings, Trophies and Media, after
     x5Guard and before our Trophies script */
  if (!home && scripts_allowed())
    ThemeInjection::Inject(executor, app, eval_for_theme, kDiagPrelude);
  /* The Trophies app: View, Unlock and Lock in its options menus. A failure
     there costs that app alone, so the start counters stay out of it. */
  if (scripts_allowed() && g_settings.onionhen_game_opts &&
      is_app("rnps-trophy"))
    inject(executor, app, TrophyTools::ScriptConfig,
           "aniketos-trophy-config.js", TrophyTools::InjectedScript(),
           "aniketos-trophy.js");
  /* The Information screen of a game or app: AniketosHEN's rows under the
     system's. Guarded like the Trophies app. */
  if (scripts_allowed() && g_settings.onionhen_game_opts &&
      is_app("rnps-content-information"))
    inject(executor, app, ContentInfo::ScriptConfig, "aniketos-info-config.js",
           ContentInfo::InjectedScript(), "aniketos-info.js",
           /*with_diag=*/false);
  /* the bundle is decrypted while the original reads it: its dump gets the
     app's name */
  X5Guard::Dumper::SetLoadingApp(&app);
  if (s_run_script_original)
    s_run_script_original(executor, bundle);
  X5Guard::Dumper::SetLoadingApp(nullptr);
  /* The bundle is patched while the original reads it, so only now is it
     known whether the byte patch put the icon in the bar itself. */
  if (injected && homeui_top_nav_patched()) {
    const bool cleared = eval(executor, "globalThis.__aniketosConfig.icon = '';",
                              "aniketos-icon.js");
    LOG_INFO("[HOMEJS] top-bar icon left to the byte patch ok=%d",
             cleared ? 1 : 0);
  }
}

template <typename Detour>
bool hook_executor(MonoImage *react_pui, const char *method, int parameters,
                   Detour detour, Detour *original) {
  const uint64_t address =
      s_executor_class ? Get_Address_of_Method(react_pui, s_executor_class,
                                               method, parameters)
                       : 0;
  const bool ok =
      address && InstallDetour(address, reinterpret_cast<void *>(detour),
                               reinterpret_cast<void **>(original));
  Diag::Note(Diag::Kind::Method,
             (s_executor_name + "." + method + "/" + std::to_string(parameters))
                 .c_str(),
             ok,
             ok                  ? std::string()
             : !s_executor_class ? "no script executor class found"
             : !address          ? "class found, method not found"
                                 : "method found, detour not installed");
  return ok;
}

/* The executor class, by the names it has had. */
void find_executor(MonoImage *react_pui) {
  for (const char *name : kExecutorNames) {
    /* a name before the last has the next one as its fallback */
    std::optional<Diag::Probe> probe;
    if (name != kExecutorNames[std::size(kExecutorNames) - 1])
      probe.emplace();
    s_executor_class = mono_class_from_name(react_pui, kExecutorNamespace, name);
    Diag::Note(Diag::Kind::Class,
               (std::string(kExecutorNamespace) + "." + name).c_str(),
               s_executor_class != nullptr,
               "mono_class_from_name: not in ReactPUI");
    if (s_executor_class) {
      s_executor_name = name;
      return;
    }
  }
}

/* EvalScript(string, string); on 5.50 EvalScript(string, string, bool). */
void find_eval() {
  if (!s_executor_class)
    return;
  const std::string what = s_executor_name + ".EvalScript/";
  {
    Diag::Probe probe; /* the three-argument form below is the fallback */
    s_eval_method =
        AniketosUI::Reflect::DeclaredMethod(s_executor_class, "EvalScript", 2);
    Diag::Note(Diag::Kind::Method, (what + "2").c_str(), s_eval_method != nullptr,
               "not declared");
  }
  if (s_eval_method)
    return;
  MonoMethod *three =
      AniketosUI::Reflect::DeclaredMethod(s_executor_class, "EvalScript", 3);
  MonoMethodSignature *signature = three ? mono_method_signature(three) : nullptr;
  bool shape = signature != nullptr;
  void *iter = nullptr;
  for (const char *wanted : {"System.String", "System.String", "System.Boolean"}) {
    MonoType *type = shape ? mono_signature_get_params(signature, &iter) : nullptr;
    char *name = type ? mono_type_get_name(type) : nullptr;
    shape = name && std::strcmp(name, wanted) == 0;
    if (name && mono_free)
      mono_free(name);
  }
  if (Diag::Note(Diag::Kind::Method, (what + "3").c_str(), shape,
                 three ? "not (string, string, bool)" : "neither /2 nor /3 declared"))
    s_eval_method = three;
}

} // namespace

void NoteRequestedReload(const char *title_id) {
  if (!title_id)
    return;
  ThemeInjection::NoteRequestedReload(title_id); /* Themes */
  std::lock_guard<std::mutex> lock(s_state_mutex);
  if (std::strcmp(title_id, "NPXS40002") == 0)
    s_home_starts.unconfirmed = false;
  else if (std::strcmp(title_id, "NPXS40003") == 0)
    s_control_center_starts.unconfirmed = false;
}

void Install(MonoImage *react_pui) {
  Diag::Scope scope("ScriptInjector");
  if (!react_pui) {
    Diag::FeatureOff("ScriptInjector", "ReactPUI image missing; no page "
                                       "script goes in");
    return;
  }
  if (s_run_script_original)
    return;
  /* Unconfirmed twice running: the script is left out for a pause of starts,
     then tried again (see kUnconfirmed). */
  s_unconfirmed = read_unconfirmed();
  if (if_exists(kPending)) {
    /* ShellUI died with the injection in flight: a failed start as well */
    read_left_out_script();
    unlink(kPending);
    /* Themes: a death inside the theme's scripts is the theme's alone */
    if (s_unconfirmed.count < 1 &&
        std::strcmp(s_left_out_script, ThemeInjection::kScriptUrl) != 0)
      s_unconfirmed.count = 1;
  }
  ThemeInjection::Install(s_left_out_script); /* Themes */
  if (s_unconfirmed.count >= kUnconfirmedStartsAllowed &&
      s_unconfirmed.left > 0) {
    s_disabled = true;
    --s_unconfirmed.left;
    write_unconfirmed(s_unconfirmed);
    LOG_WARN("[HOMEJS] %d starts in a row never confirmed the script; left "
             "out for this start (%d more), then tried again (delete %s to "
             "try at once)",
             s_unconfirmed.count, s_unconfirmed.left, kUnconfirmed);
    Diag::FeatureOff("ScriptInjector",
                     std::to_string(s_unconfirmed.count) +
                         " starts in a row never confirmed the Home script; "
                         "scripts out for this start (" +
                         std::to_string(s_unconfirmed.left) + " more)");
  } else if (s_unconfirmed.count > 0) {
    LOG_WARN("[HOMEJS] the last %d start(s) never confirmed the script; "
             "trying again%s",
             s_unconfirmed.count,
             s_unconfirmed.count >= kUnconfirmedStartsAllowed
                 ? " after the pause"
                 : "");
  }
  find_executor(react_pui);
  find_eval();
  const bool run_hooked = hook_executor(react_pui, "RunScript", 1,
                                        run_script_hook, &s_run_script_original);
  /* static ConsoleLog(string msg, int level, IntPtr error, IntPtr userarg),
     the same on 5.50 and 11.40+ */
  const bool log_hooked = hook_executor(react_pui, "ConsoleLog", 4,
                                        console_log_hook,
                                        &s_console_log_original);
  if (!run_hooked)
    Diag::FeatureOff("ScriptInjector", "RunScript not hooked; no page script "
                                       "goes in");
  else if (!log_hooked)
    Diag::FeatureOff("ScriptInjector",
                     "ConsoleLog not hooked; scripts run but nothing they "
                     "report arrives (menus, alive, diag)");
  LOG_INFO("[HOMEJS] hooks RunScript=%d ConsoleLog=%d", run_hooked ? 1 : 0,
           log_hooked ? 1 : 0);
}

} // namespace ScriptInjector
