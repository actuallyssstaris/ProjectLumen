/* Themes: the theme page scripts and their crash guards (see
   theme_injection.hpp and the themes contract, 4.4). The guards have the
   shape of our Home script's in script_injector.cpp: a pending url, a
   restart counter per app and an unconfirmed record with a doubling pause,
   all of them the theme's own. */
#include "aniketos_shell/rn_scripts/theme_injection.hpp"

#include "aniketos_shell/rn_scripts/theme_scripts.hpp"
#include "aniketos_theme/themes/theme_actions.hpp"
#include "aniketos_theme/themes/theme_state.hpp"
#include "cJSON.hpp"
#include "x5guard/diag.hpp"

#include <onion/distribution.h>
#include <onion/log.h>
#include <onion/settings.hpp>

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstdint>
#include <cstring>
#include <ctime>
#include <fcntl.h>
#include <iterator>
#include <mutex>
#include <string>
#include <unistd.h>
#include <vector>

extern onion::Settings g_settings;

namespace ThemeInjection {
namespace {

namespace Diag = X5Guard::Diag;

constexpr const char *kPending = ONION_DIST_JS_PENDING_PATH;
/* "<count> <pause> <left>", as script_injector.cpp's kUnconfirmed: Home
   starts in a row with the theme in that never said it was running. */
constexpr const char *kUnconfirmed = ONION_DIST_USER_DATA_ROOT "/theme_unconfirmed";
constexpr int kUnconfirmedStartsAllowed = 2;
constexpr int kPauseMax = 32;
constexpr int kRestartsAllowed = 2;
constexpr const char *kComponent = "ThemeScripts";
/* An app that falls over starts again within a second or two; the hub,
   Library, Settings, Trophies and Media are also closed and opened again by
   hand, so for them only a start this soon after the last counts. */
constexpr int64_t kQuickRestartMs = 3000;
/* Themes r2 (contract r2 4.3): row lines taken per app start; round 5:
   measure lines at most kLayoutLinesPerSecond a second (the JS side sends
   one report a second, a few lines each), no cap over the start */
constexpr int kLayoutLinesPerSecond = 8;
constexpr int kRowLinesAllowed = 2;
constexpr size_t kUnknownEventsLogged = 16;

int64_t now_ms() {
  timespec now{};
  clock_gettime(CLOCK_MONOTONIC, &now);
  return int64_t(now.tv_sec) * 1000 + now.tv_nsec / 1000000;
}

struct App {
  const char *tag;
  const char *bundle; /* found in the executor's name */
  /* guarded by State::mutex */
  bool unconfirmed = false; /* in this start, not yet reported running */
  int64_t started_ms = 0;   /* this start, for the apps people close */
  int restarts = 0;
  bool left_out = false;    /* restarted kRestartsAllowed times: out until ShellUI restarts */
  bool injected = false;
  bool alive = false;
  int errors = 0;
  std::string done, off;
  int layout_lines = 0, row_lines = 0; /* layout: this second; row: this start */
  int64_t layout_second = 0;           /* round 5: start of the layout lines' second */
  bool layout_seen = false;            /* a layout line came in this start */
};

struct Unconfirmed {
  int count = 0, pause = 1, left = 0;
};

struct State {
  std::mutex mutex; /* never held over an eval or a managed call */
  App apps[6] = {{"home", "rnps-home"},           {"hub", "rnps-game-hub"},
                 {"library", "rnps-library"},     {"settings", "rnps-settings"},
                 {"trophy", "rnps-trophy"},       {"media", "monte-carlo"}};
  Unconfirmed unconfirmed;
  bool out_this_start = false; /* ShellUI died injecting it, or the pause */
  std::atomic<bool> home_themed{false};
  int logs = 0; /* js log lines this ShellUI start */
  std::vector<std::string> unknown_events; /* logged once each */
};

State &state() {
  static State s;
  return s;
}

App *app_for(const std::string &name) {
  for (App &app : state().apps)
    if (name.find(app.bundle) != std::string::npos)
      return &app;
  return nullptr;
}

App *app_by_tag(const std::string &tag) {
  for (App &app : state().apps)
    if (tag == app.tag)
      return &app;
  return nullptr;
}

Unconfirmed read_unconfirmed() {
  Unconfirmed record;
  const int fd = open(kUnconfirmed, O_RDONLY);
  if (fd < 0)
    return record;
  char text[48] = {};
  const ssize_t length = read(fd, text, sizeof(text) - 1);
  close(fd);
  int count = 0, pause = 1, left = 0;
  const int fields = length > 0 ? std::sscanf(text, "%d %d %d", &count, &pause, &left) : 0;
  record.count = fields >= 1 && count > 0 ? count : 1;
  record.pause = fields >= 2 ? std::clamp(pause, 1, kPauseMax) : 1;
  record.left = fields >= 3 ? std::clamp(left, 0, kPauseMax) : 0;
  return record;
}

void write_unconfirmed(const Unconfirmed &record) {
  const int fd = open(kUnconfirmed, O_WRONLY | O_CREAT | O_TRUNC, 0644);
  if (fd < 0) {
    LOG_WARN("[THEMES] could not record the start count");
    return;
  }
  char text[48];
  const int length = std::snprintf(text, sizeof(text), "%d %d %d\n", record.count,
                                   record.pause, record.left);
  if (write(fd, text, length) != length)
    LOG_WARN("[THEMES] could not record the start count");
  close(fd);
}

/* "key=value" out of the alive line's detail (values have no spaces). */
std::string field(const std::string &detail, const char *key) {
  const std::string wanted = std::string(key) + "=";
  size_t at = 0;
  while ((at = detail.find(wanted, at)) != std::string::npos) {
    if (at == 0 || detail[at - 1] == ' ') {
      const size_t from = at + wanted.size();
      return detail.substr(from, detail.find(' ', from) - from).substr(0, 300);
    }
    ++at;
  }
  return {};
}

/* Printable ASCII only, for the log. */
std::string printable(const std::string &text, size_t limit) {
  std::string out = text.substr(0, limit);
  for (char &c : out)
    if (c < 0x20 || c > 0x7e)
      c = '?';
  return out;
}

} // namespace

void Install(const char *pending) {
  State &s = state();
  std::lock_guard<std::mutex> lock(s.mutex);
  s.unconfirmed = read_unconfirmed();
  if (pending && std::strcmp(pending, kScriptUrl) == 0) {
    s.out_this_start = true;
    s.unconfirmed.count = std::max(s.unconfirmed.count, 1);
    LOG_WARN("[THEMES] ShellUI died putting the theme in last time; the theme "
             "stays out for this start (Home keeps its own look)");
    Diag::FeatureOff(kComponent, "ShellUI died putting the theme scripts in; "
                                 "theme out for this start");
  }
  if (s.unconfirmed.count >= kUnconfirmedStartsAllowed && s.unconfirmed.left > 0) {
    s.out_this_start = true;
    --s.unconfirmed.left;
    write_unconfirmed(s.unconfirmed);
    LOG_WARN("[THEMES] %d Home starts in a row never confirmed the theme; it "
             "stays out for this start (%d more), then is tried again (delete "
             "%s to try at once)",
             s.unconfirmed.count, s.unconfirmed.left, kUnconfirmed);
    Diag::FeatureOff(kComponent, std::to_string(s.unconfirmed.count) +
                                     " Home starts in a row never confirmed the "
                                     "theme; out for this start");
  }
}

bool Inject(MonoObject *executor, const std::string &app_name, Eval eval,
            const char *prelude) {
  State &s = state();
  App *app = app_for(app_name);
  if (!app)
    return false;
  const bool home = app == &s.apps[0];
  if (home)
    s.home_themed = false;
  {
    /* this start of the app: a restart counts when the last start with the
       theme in never said it was running */
    std::lock_guard<std::mutex> lock(s.mutex);
    app->injected = false;
    app->layout_lines = app->row_lines = 0;
    app->layout_seen = false;
    const int64_t now = now_ms();
    const bool quick = home || now - app->started_ms < kQuickRestartMs;
    app->started_ms = now;
    if (app->unconfirmed && quick && ++app->restarts >= kRestartsAllowed &&
        !app->left_out) {
      app->left_out = true;
      LOG_WARN("[THEMES] %s started %d times over before it ran with the theme; "
               "the theme stays out of it until ShellUI starts again",
               app->tag, app->restarts);
      Diag::FeatureOff(kComponent, std::string(app->tag) + " restarted " +
                                       std::to_string(app->restarts) +
                                       " times with the theme in; theme out of it");
    }
    app->unconfirmed = false;
  }
  const std::shared_ptr<const ThemeState::Snapshot> snapshot = ThemeState::Current();
  /* round 5: without a theme Home still gets the runtime and the Home
     module, measure-only (no look; the boxes, row and tabs for the editor's
     Console look), under the same guards */
  const bool measure_only = !snapshot && home;
  if ((!snapshot && !measure_only) || !eval || !executor)
    return false;
  if (!home && !g_settings.themes_system_apps)
    return false;
  {
    std::lock_guard<std::mutex> lock(s.mutex);
    if (s.out_this_start || app->left_out)
      return false;
    if (home) {
      /* this start counted, and the pause to follow should it fail too */
      Unconfirmed next = s.unconfirmed;
      ++next.count;
      if (next.count >= kUnconfirmedStartsAllowed) {
        next.left = next.pause;
        next.pause = std::min(next.pause * 2, kPauseMax);
      }
      write_unconfirmed(next);
    }
  }
  Diag::Scope scope(kComponent);
  const int fd = open(kPending, O_WRONLY | O_CREAT | O_TRUNC, 0644);
  if (fd >= 0) {
    (void)write(fd, kScriptUrl, std::strlen(kScriptUrl));
    close(fd);
  }
  /* theme names are ASCII by their rule; values_js is ASCII (JsValues),
     layout_js too (ThemeLayout::Js); the layout is Home's only */
  const std::string &layout = snapshot && home && !snapshot->layout_js.empty()
                                  ? snapshot->layout_js
                                  : std::string("null");
  const std::string config =
      std::string("globalThis.__aniketosTheme = {app: '") + app->tag + "', name: '" +
      (snapshot ? snapshot->name : std::string()) +
      "', values: " + (snapshot ? snapshot->values_js : std::string("{}")) +
      ", layout: " + layout + ", measure: " + (measure_only ? "true" : "false") +
      ", debug: false};";
  std::string error;
  if (prelude && !eval(executor, prelude, "aniketos-diag.js", &error))
    Diag::Note(Diag::Kind::Script, "aniketos-diag.js", false, error, kComponent);
  error.clear();
  bool ok = eval(executor, config.c_str(), "aniketos-theme-config.js", &error) &&
            eval(executor, ThemeScripts::Runtime(), "aniketos-theme-runtime.js", &error);
  if (ok && home)
    ok = eval(executor, ThemeScripts::Home(), "aniketos-theme-home.js", &error);
  if (ok && !measure_only)
    ok = eval(executor, ThemeScripts::Apps(), "aniketos-theme-apps.js", &error);
  unlink(kPending);
  const std::string what = std::string(kScriptUrl) + " in " + app_name.substr(0, 48);
  Diag::Note(Diag::Kind::Script, what.c_str(), ok, error, kComponent);
  LOG_INFO("[THEMES] %s '%s' into '%s' ok=%d", measure_only ? "measure-only, no theme" : "theme",
           snapshot ? snapshot->name.c_str() : "", app_name.c_str(), ok ? 1 : 0);
  {
    std::lock_guard<std::mutex> lock(s.mutex);
    app->injected = ok;
    app->alive = false;
    app->unconfirmed = ok;
    if (home && !ok)
      unlink(kUnconfirmed); /* nothing ran, so nothing to confirm */
  }
  if (home)
    s.home_themed = ok && !measure_only;
  return ok;
}

bool HandleConsole(const std::string &text) {
  static constexpr const char kPrefix[] = "ANIKETOS:theme|";
  if (!text.starts_with(kPrefix))
    return false;
  const std::string rest = text.substr(sizeof(kPrefix) - 1);
  const size_t bar = rest.find('|');
  const std::string event = rest.substr(0, bar);
  const std::string detail = bar == std::string::npos ? std::string() : rest.substr(bar + 1);
  State &s = state();
  if (event == "alive") {
    const std::string tag = field(detail, "app");
    std::lock_guard<std::mutex> lock(s.mutex);
    if (App *app = app_by_tag(tag)) {
      app->unconfirmed = false;
      app->restarts = 0;
      app->alive = true;
      app->errors = std::atoi(field(detail, "errors").c_str());
      app->done = field(detail, "done");
      app->off = field(detail, "off");
      if (app == &s.apps[0]) {
        unlink(kUnconfirmed); /* Home survived with the theme in it */
        s.unconfirmed = {};
      }
    }
    LOG_INFO("[THEMES] js alive: %s", printable(detail, 300).c_str());
    return true;
  }
  /* Themes r2 (contract r2 4.3): measured boxes and the row, stored */
  if (event == "layout" || event == "row") {
    const bool layout = event == "layout";
    const std::string tag = layout ? field(detail, "app") : std::string("home");
    bool take = false, first = false;
    {
      std::lock_guard<std::mutex> lock(s.mutex);
      if (App *app = app_by_tag(tag)) {
        if (layout) {
          const int64_t now = now_ms();
          if (now - app->layout_second >= 1000) {
            app->layout_second = now;
            app->layout_lines = 0;
          }
          take = app->layout_lines < kLayoutLinesPerSecond;
          first = !app->layout_seen;
          app->layout_seen = app->layout_seen || take;
          app->layout_lines += take ? 1 : 0;
        } else {
          take = app->row_lines < kRowLinesAllowed;
          first = app->row_lines == 0;
          app->row_lines += take ? 1 : 0;
        }
      }
    }
    if (take && layout)
      ThemeState::NoteLayout(tag, detail, first);
    else if (take)
      ThemeState::NoteRow(detail);
    return true;
  }
  if (event != "log" && event != "error") {
    /* power, folder, ...: ThemeActions' (r2-home); never an eval from here */
    if (ThemeActions::Handle(field(detail, "app"), event, detail))
      return true;
    bool first = false;
    {
      std::lock_guard<std::mutex> lock(s.mutex);
      if (s.unknown_events.size() < kUnknownEventsLogged &&
          std::find(s.unknown_events.begin(), s.unknown_events.end(), event) ==
              s.unknown_events.end()) {
        s.unknown_events.push_back(event);
        first = true;
      }
    }
    if (first)
      LOG_WARN("[THEMES] js sent an unknown event '%s'", printable(event, 40).c_str());
    return true;
  }
  {
    std::lock_guard<std::mutex> lock(s.mutex);
    if (s.logs >= 2000)
      return true; /* the JS side sends at most 200 per app start */
    ++s.logs;
  }
  if (event == "error")
    LOG_WARN("[THEMES] js error: %s", printable(detail, 300).c_str());
  else
    LOG_INFO("[THEMES] js: %s", printable(detail, 300).c_str());
  return true;
}

void NoteRequestedReload(const char *title_id) {
  if (!title_id)
    return;
  /* the themed apps the HEN reloads itself: Home, after a theme change */
  if (std::strcmp(title_id, "NPXS40002") == 0) {
    std::lock_guard<std::mutex> lock(state().mutex);
    state().apps[0].unconfirmed = false;
  }
}

bool HomeThemed() { return state().home_themed; }

void AppsJson(cJSON *apps) {
  if (!apps)
    return;
  State &s = state();
  std::lock_guard<std::mutex> lock(s.mutex);
  for (const App &app : s.apps) {
    cJSON *entry = cJSON_AddObjectToObject(apps, app.tag);
    if (!entry)
      continue;
    cJSON_AddBoolToObject(entry, "injected", app.injected);
    cJSON_AddBoolToObject(entry, "alive", app.alive);
    cJSON_AddBoolToObject(entry, "left_out", app.left_out || s.out_this_start);
    cJSON_AddNumberToObject(entry, "errors", app.errors);
    cJSON_AddStringToObject(entry, "done", app.done.c_str());
    cJSON_AddStringToObject(entry, "off", app.off.c_str());
  }
}

} // namespace ThemeInjection
