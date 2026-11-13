/* Themes: ShellUI's theme state (see theme_state.hpp and the themes contract,
   4.1 and 4.3). The master switches, the active theme, the snapshot the page
   scripts read and the one-time ZhiThemes import. Everything but the two
   small worker threads (ZhiThemes check, import) runs on the UI thread. */
#include "aniketos_theme/themes/theme_state.hpp"

#include "aniketos_shell/rn_scripts/rn_reload.hpp"
#include "aniketos_shell/rn_scripts/theme_injection.hpp"
#include "aniketos_theme/customization.hpp"
#include "aniketos_theme/tiles/home_tiles.hpp"
#include "aniketos_theme/themes/theme_layout.hpp"
#include "aniketos_theme/themes/look_map.hpp"
#include "aniketos_theme/themes/theme_look.hpp"
#include "aniketos_themes/theme_store.hpp"
#include "cJSON.hpp"
#include "hooked_funcs.hpp"
#include "toolbox_i18n.hpp"

#include <onion/distribution.h>
#include <onion/fs.h>
#include <onion/log.h>

#include <arpa/inet.h>
#include <atomic>
#include <cerrno>
#include <cstring>
#include <ctime>
#include <fcntl.h>
#include <map>
#include <mutex>
#include <netinet/in.h>
#include <pthread.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <unistd.h>

namespace ThemeState {
namespace {

namespace Store = AkThemes::Store;

constexpr const char kRoot[] = ONION_DIST_USER_DATA_ROOT "/themes";
constexpr const char kDataRoot[] = ONION_DIST_USER_DATA_ROOT;
constexpr const char kZhiRoot[] = "/user/data/ZhiThemes";
constexpr const char kRescue[] = ONION_DIST_USER_DATA_ROOT "/no_themes";
constexpr const char kImportedMarker[] = ONION_DIST_USER_DATA_ROOT "/themes/imported_zhithemes";
constexpr const char kAniketos[] = "Aniketos";
constexpr uint16_t kZhiThemesPort = 4444;

enum class Zhi : int { Unknown = -1, Absent = 0, Running = 1 };

/* What the theme scripts measured (themes.layout); guarded by State::mutex. */
struct Measured {
  std::string theme;
  long long theme_mtime = 0;
  long long at = 0; /* time of the last layout line */
  std::map<std::string, ThemeLook::Map::Box> boxes;
  std::vector<std::string> row_game, row_media;
  ThemeLook::Map::HomeRow home; /* round 4: the row as Home draws it */
};

struct State {
  /* UI thread */
  bool installed = false;
  bool wanted = false;          /* the switches as the last Reload saw them */
  bool rescue = false;
  bool toast_due = true;        /* the start notification, once per start or enable */
  std::string error;            /* why the active theme is not in use */
  std::string error_toasted;    /* the theme the error toast was shown for */
  std::unique_ptr<AkThemes::Theme> loaded;
  std::vector<std::string> names;
  bool need_customization = false;
  /* any thread */
  std::mutex mutex;             /* snapshot, import_notes and measured */
  std::shared_ptr<const Snapshot> snapshot;
  std::vector<std::string> import_notes;
  Measured measured;
  std::atomic<bool> active{false};
  std::atomic<int> zhithemes{static_cast<int>(Zhi::Unknown)};
  std::atomic<bool> zhi_check_started{false};
  std::atomic<bool> zhi_toast_due{false};
  std::atomic<bool> importing{false};
  std::atomic<bool> import_finished{false};
  std::atomic<bool> reload_requested{false};
  std::atomic<bool> rebuild_requested{false};
  std::atomic<bool> import_requested{false};
};

State &state() {
  static State s;
  return s;
}

const char *tr(const char *key) { return toolbox_i18n::tr(key); }

/* GET /version on 127.0.0.1:4444: ZhiThemes answers "zhithemes ..." when its
   own engine runs inside this ShellUI. 300 ms for the connect and the
   answer each; a closed port answers at once. */
bool zhithemes_answers() {
  const int fd = socket(AF_INET, SOCK_STREAM, 0);
  if (fd < 0)
    return false;
  sockaddr_in address{};
  address.sin_family = AF_INET;
  address.sin_port = htons(kZhiThemesPort);
  address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  const int flags = fcntl(fd, F_GETFL, 0);
  fcntl(fd, F_SETFL, flags | O_NONBLOCK);
  bool connected =
      connect(fd, reinterpret_cast<sockaddr *>(&address), sizeof(address)) == 0;
  if (!connected && errno == EINPROGRESS) {
    fd_set writable;
    FD_ZERO(&writable);
    FD_SET(fd, &writable);
    timeval wait{0, 300 * 1000};
    int problem = 0;
    socklen_t length = sizeof(problem);
    connected = select(fd + 1, nullptr, &writable, nullptr, &wait) == 1 &&
                getsockopt(fd, SOL_SOCKET, SO_ERROR, &problem, &length) == 0 &&
                problem == 0;
  }
  std::string answer;
  if (connected) {
    fcntl(fd, F_SETFL, flags & ~O_NONBLOCK);
    timeval wait{0, 300 * 1000};
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &wait, sizeof(wait));
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &wait, sizeof(wait));
    static constexpr char kRequest[] =
        "GET /version HTTP/1.0\r\nHost: 127.0.0.1\r\nConnection: close\r\n\r\n";
    if (send(fd, kRequest, sizeof(kRequest) - 1, 0) == ssize_t(sizeof(kRequest) - 1)) {
      char buffer[1024];
      while (answer.size() < 1024) {
        const ssize_t n = recv(fd, buffer, sizeof(buffer), 0);
        if (n <= 0)
          break;
        answer.append(buffer, size_t(n));
      }
    }
  }
  close(fd);
  const size_t body = answer.find("\r\n\r\n");
  const std::string text = body == std::string::npos ? answer : answer.substr(body + 4);
  return text.compare(0, 9, "zhithemes") == 0;
}

void *zhi_check_thread(void *) {
  const bool running = zhithemes_answers();
  state().zhithemes = static_cast<int>(running ? Zhi::Running : Zhi::Absent);
  state().zhi_toast_due = running;
  if (running)
    LOG_WARN("[THEMES] ZhiThemes is running on its own in this ShellUI; Themes "
             "stay off until the console restarts without it");
  return nullptr;
}

void start_zhi_check() {
  State &s = state();
  if (s.zhi_check_started.exchange(true))
    return;
  pthread_t thread;
  if (pthread_create(&thread, nullptr, zhi_check_thread, nullptr) == 0) {
    pthread_detach(thread);
  } else {
    LOG_WARN("[THEMES] could not start the ZhiThemes check; assuming it is not running");
    s.zhithemes = static_cast<int>(Zhi::Absent);
  }
}

void *import_thread(void *) {
  State &s = state();
  const Store::ImportReport report = Store::ImportZhiThemes(kRoot, kDataRoot, kZhiRoot);
  char date[32] = {};
  const time_t now = time(nullptr);
  struct tm at {};
  gmtime_r(&now, &at);
  std::strftime(date, sizeof(date), "%Y-%m-%dT%H:%M:%SZ\n", &at);
  if (!write_file_atomic(kImportedMarker, date, std::strlen(date)))
    LOG_WARN("[THEMES] could not write %s", kImportedMarker);
  LOG_INFO("[THEMES] ZhiThemes import: %d themes, %d skipped, %d files, %d "
           "failed (copied, the ZhiThemes folder is untouched)",
           report.themes, report.skipped, report.files, report.failed);
  for (const std::string &note : report.notes)
    LOG_INFO("[THEMES] import: %s", note.c_str());
  {
    std::lock_guard<std::mutex> lock(s.mutex);
    s.import_notes = report.notes;
  }
  s.importing = false;
  s.import_finished = true;
  return nullptr;
}

void start_import() {
  State &s = state();
  if (s.importing.exchange(true))
    return;
  pthread_t thread;
  if (pthread_create(&thread, nullptr, import_thread, nullptr) == 0) {
    pthread_detach(thread);
  } else {
    s.importing = false;
    LOG_WARN("[THEMES] could not start the ZhiThemes import");
  }
}

void refresh_names() {
  State &s = state();
  s.names.clear();
  for (const Store::Summary &summary : Store::List(kRoot))
    s.names.push_back(summary.name);
}

void publish(std::shared_ptr<const Snapshot> next) {
  State &s = state();
  std::shared_ptr<const Snapshot> before;
  {
    std::lock_guard<std::mutex> lock(s.mutex);
    before = s.snapshot;
    s.snapshot = next;
  }
  s.active = next != nullptr;
  const bool changed =
      !before != !next ||
      (before && next &&
       (before->name != next->name || before->values_js != next->values_js ||
        before->layout_js != next->layout_js));
  /* Home takes the theme as it starts; the other apps when they next open */
  if (changed && (next || ThemeInjection::HomeThemed()))
    shellui_request_home_reload_after(300);
}

void deactivate() {
  State &s = state();
  if (ThemeLook::Active())
    ThemeLook::Clear();
  s.loaded.reset();
  publish(nullptr);
}

/* The switches that decide whether a theme is in use (contract 4.1); the
   rescue file is looked at in Reload only. */
bool switches_on() {
  return g_settings.themes_enabled && AniketosTheme::CustomizationOn() &&
         state().zhithemes == static_cast<int>(Zhi::Absent);
}

void reload() {
  State &s = state();
  s.wanted = switches_on();
  s.rescue = if_exists(kRescue);
  s.need_customization = g_settings.themes_enabled && !AniketosTheme::CustomizationOn();
  refresh_names();
  if (!s.wanted || s.rescue) {
    if (s.rescue && g_settings.themes_enabled)
      LOG_INFO("[THEMES] %s is there: Themes off for this session", kRescue);
    s.error.clear();
    deactivate();
    return;
  }
  std::string name = Store::ActiveName(kRoot);
  if (name.empty())
    name = kAniketos;
  auto theme = std::make_unique<AkThemes::Theme>();
  AkThemes::ParseReport report;
  std::string error;
  if (!Store::Read(kRoot, name, theme.get(), &report, &error)) {
    s.error = name + ": " + error;
    LOG_WARN("[THEMES] the theme '%s' could not be read (%s); Home keeps its own look",
             name.c_str(), error.c_str());
    deactivate();
    if (s.error_toasted != name) {
      s.error_toasted = name;
      notify("%s", toolbox_i18n::format("vsh.themes.toast.error", name.c_str()).c_str());
    }
    return;
  }
  s.error.clear();
  s.error_toasted.clear();
  LOG_INFO("[THEMES] theme '%s': %d values, %d not plain or not valid (stock), %d "
           "clamped, %d kept for later, %d tokens (not applied)",
           name.c_str(), report.taken, report.unsafe, report.clamped, report.unknown,
           int(theme->tokens.size()));
  for (const std::string &note : report.notes)
    LOG_INFO("[THEMES] refused (stock instead): %s", note.c_str());
  ThemeLook::Apply(*theme, std::string(kRoot) + "/" + name);
  auto snapshot = std::make_shared<Snapshot>();
  snapshot->name = name;
  snapshot->values_js = AkThemes::JsValues(*theme);
  snapshot->system_apps = g_settings.themes_system_apps;
  /* Themes r2 (contract r2 4.1) */
  snapshot->folder_menu = theme->Bool("folderMenu");
  snapshot->theme_tabs = theme->Bool("tabsIconsOn") || theme->Bool("tabsGroup");
  snapshot->layout_js = ThemeLayout::Js(*theme);
  struct stat file {};
  if (stat((std::string(kRoot) + "/" + name + ".ztheme").c_str(), &file) == 0)
    snapshot->theme_mtime = file.st_mtime;
  s.loaded = std::move(theme);
  publish(snapshot);
  if (s.toast_due) {
    s.toast_due = false;
    /* the start notification GPL 7(b) asks for: the credit goes with it */
    notify("%s\n%s", toolbox_i18n::format("vsh.themes.toast.started", name.c_str()).c_str(),
           AkThemes::kCredit);
  }
}

/* The user's settings as a theme, written as Aniketos.ztheme (a backup of the
   one before is kept by the store). */
bool build_aniketos() {
  AkThemes::Theme theme;
  ThemeLook::BuildFromSettings(g_settings, &theme); /* takes the user's values */
  theme.name = kAniketos;
  std::string error;
  if (!Store::Write(kRoot, theme, &error)) {
    LOG_WARN("[THEMES] the Aniketos theme could not be written: %s", error.c_str());
    return false;
  }
  LOG_INFO("[THEMES] the Aniketos theme was written from the settings");
  return true;
}

/* The first enable (and every enable after): our own theme, the active
   name, the one-time copy of ZhiThemes' themes. Nothing is moved or deleted. */
void prepare() {
  mkdir_tree(kRoot);
  if (!if_exists((std::string(kRoot) + "/" + kAniketos + ".ztheme").c_str()))
    build_aniketos();
  std::string error;
  if (Store::ActiveName(kRoot).empty() && !Store::SetActiveName(kRoot, kAniketos, &error))
    LOG_WARN("[THEMES] could not set the active theme: %s", error.c_str());
  if (!if_exists(kImportedMarker))
    start_import();
}

} // namespace

void Install() {
  State &s = state();
  if (s.installed)
    return;
  s.installed = true;
  /* the GPL 7(b) credit at the start of our ShellUI log */
  LOG_INFO("[THEMES] %s (Home themes ported from %s)", AkThemes::kCredit,
           AkThemes::kZhiUrl);
  /* Themes r2 (F6): only ShellUI's own temp folder; util cleans .tmp/util */
  const std::string temp = std::string(kRoot) + "/.tmp/shellui";
  if (if_exists(temp.c_str()))
    rmtree(temp.c_str());
  if (g_settings.themes_enabled)
    start_zhi_check();
  s.reload_requested = true;
}

void Tick() {
  State &s = state();
  if (!s.installed)
    return;
  if (s.import_finished.exchange(false))
    refresh_names();
  if (s.import_requested.exchange(false))
    start_import();
  if (g_settings.themes_enabled)
    start_zhi_check();
  if (s.zhi_toast_due.exchange(false) && g_settings.themes_enabled)
    notify("%s", tr("vsh.themes.toast.zhithemes"));
  if (s.rebuild_requested.exchange(false) && build_aniketos() &&
      ActiveName() == kAniketos)
    s.reload_requested = true;
  /* a switch changed elsewhere (Settings reloaded, Customization off) or a
     reload was asked for */
  const bool wanted = switches_on();
  if (s.reload_requested.exchange(false) || wanted != s.wanted)
    reload();
}

bool Active() { return state().active; }

std::shared_ptr<const Snapshot> Current() {
  State &s = state();
  std::lock_guard<std::mutex> lock(s.mutex);
  return s.snapshot;
}

const AkThemes::Theme *Loaded() { return state().loaded.get(); }

bool HomeThemed() { return ThemeInjection::HomeThemed(); }

void SetEnabled(bool on) {
  State &s = state();
  if (on && !AniketosTheme::CustomizationOn()) {
    g_settings.themes_enabled = false;
    s.need_customization = true;
    notify("%s", tr("vsh.themes.need_customization"));
    return;
  }
  if (g_settings.themes_enabled != on) {
    g_settings.themes_enabled = on;
    if (!SaveSettings())
      LOG_WARN("[THEMES] the Themes switch could not be saved");
  }
  LOG_INFO("[THEMES] Themes %s", on ? "on" : "off");
  if (on) {
    s.toast_due = true;
    prepare();
    start_zhi_check();
  }
  reload();
}

void Use(const std::string &name) {
  std::string error;
  if (!Store::SetActiveName(kRoot, name, &error)) {
    LOG_WARN("[THEMES] cannot use '%s': %s", name.c_str(), error.c_str());
    return;
  }
  LOG_INFO("[THEMES] theme '%s' chosen", name.c_str());
  reload();
}

void RequestReload() { state().reload_requested = true; }
void RequestRebuild() { state().rebuild_requested = true; }
void RequestImport() { state().import_requested = true; }

cJSON *StatusJson() {
  State &s = state();
  cJSON *out = cJSON_CreateObject();
  if (!out)
    return nullptr;
  cJSON_AddBoolToObject(out, "enabled", g_settings.themes_enabled);
  cJSON_AddBoolToObject(out, "system_apps", g_settings.themes_system_apps);
  cJSON_AddBoolToObject(out, "customization", AniketosTheme::CustomizationOn());
  cJSON_AddBoolToObject(out, "rescue", s.rescue);
  cJSON_AddBoolToObject(out, "zhithemes_running",
                        s.zhithemes == static_cast<int>(Zhi::Running));
  cJSON_AddBoolToObject(out, "importing", s.importing);
  cJSON_AddBoolToObject(out, "active", s.active);
  cJSON_AddStringToObject(out, "active_name", Store::ActiveName(kRoot).c_str());
  if (s.loaded)
    cJSON_AddStringToObject(out, "loaded", s.loaded->name.c_str());
  else
    cJSON_AddNullToObject(out, "loaded");
  cJSON_AddStringToObject(out, "error", s.error.c_str());
  cJSON_AddStringToObject(out, "credit", AkThemes::kCredit);
  cJSON_AddBoolToObject(out, "home_themed", ThemeInjection::HomeThemed());
  ThemeInjection::AppsJson(cJSON_AddObjectToObject(out, "apps"));
  return out;
}

std::string ThemesRoot() { return kRoot; }

/* "app=home tabs=12,40,300,60 tiles=..." (contract r2 4.3) */
void NoteLayout(const std::string &, const std::string &detail, bool new_start) {
  State &s = state();
  const std::shared_ptr<const Snapshot> snapshot = Current();
  std::lock_guard<std::mutex> lock(s.mutex);
  Measured &m = s.measured;
  if (new_start || m.boxes.empty()) {
    m.boxes.clear();
    m.home.home_known = false; /* this Home start reports its own */
    m.home.home_extra.clear();
    m.theme = snapshot ? snapshot->name : std::string();
    m.theme_mtime = snapshot ? snapshot->theme_mtime : 0;
  }
  m.at = static_cast<long long>(time(nullptr));
  ThemeLook::Map::ParseBoxes(detail, &m.boxes);
}

/* "game=PPSA01234,F:Shooters;media=..." */
void NoteRow(const std::string &detail) {
  State &s = state();
  std::lock_guard<std::mutex> lock(s.mutex);
  ThemeLook::Map::ParseRow(detail, &s.measured.row_game, &s.measured.row_media);
}

cJSON *LayoutJson() {
  State &s = state();
  cJSON *out = cJSON_CreateObject();
  if (!out)
    return nullptr;
  std::lock_guard<std::mutex> lock(s.mutex);
  const Measured &m = s.measured;
  cJSON_AddBoolToObject(out, "measured", !m.boxes.empty());
  cJSON_AddStringToObject(out, "theme", m.theme.c_str());
  /* round 5: Home measures without a theme too (measure-only) */
  cJSON_AddBoolToObject(out, "themed", !m.theme.empty());
  cJSON_AddNumberToObject(cJSON_AddObjectToObject(out, "focus_frame"), "line_px",
                          AniketosTheme::HomeTiles::FrameLinePixels());
  cJSON_AddNumberToObject(out, "theme_mtime", static_cast<double>(m.theme_mtime));
  cJSON_AddNumberToObject(out, "at", static_cast<double>(m.at));
  cJSON *boxes = cJSON_AddObjectToObject(out, "boxes");
  for (const auto &[id, box] : m.boxes)
    cJSON_AddItemToObject(boxes, id.c_str(), cJSON_CreateDoubleArray(box.data(), 4));
  cJSON *row = cJSON_AddObjectToObject(out, "row");
  for (const auto &[key, list] : {std::pair{"game", &m.row_game}, std::pair{"media", &m.row_media}}) {
    cJSON *items = cJSON_AddArrayToObject(row, key);
    for (const std::string &item : *list)
      cJSON_AddItemToArray(items, cJSON_CreateString(item.c_str()));
  }
  /* round 4 (r4-row API): every tile as Home draws it, per row */
  cJSON *tiles = cJSON_AddObjectToObject(out, "tiles");
  cJSON_AddStringToObject(tiles, "space", m.home.space.c_str());
  cJSON_AddStringToObject(tiles, "stock_bg", m.home.stock_bg.c_str());
  if (m.home.tab_font > 0)
    cJSON_AddNumberToObject(tiles, "tab_font", m.home.tab_font);
  /* round 5: which look drew it, stock sizes, glyphs, battery, row values */
  if (cJSON *extra = m.home.home_extra.empty() ? nullptr : cJSON_Parse(m.home.home_extra.c_str())) {
    while (cJSON *item = extra->child)
      cJSON_AddItemToObject(tiles, item->string, cJSON_DetachItemViaPointer(extra, item));
    cJSON_Delete(extra);
  }
  cJSON *spaces = cJSON_AddObjectToObject(tiles, "spaces");
  for (const auto &[name, space] : m.home.spaces) {
    cJSON *o = cJSON_AddObjectToObject(spaces, name.c_str());
    cJSON_AddNumberToObject(o, "at", static_cast<double>(space.at));
    cJSON_AddStringToObject(o, "focus", space.focus.c_str());
    cJSON_AddStringToObject(o, "open", space.open.c_str());
    cJSON *items = cJSON_AddArrayToObject(o, "items");
    for (const ThemeLook::Map::RowTile &t : space.items) {
      if (t.id.empty())
        continue; /* a line that never came */
      cJSON *item = cJSON_CreateObject();
      cJSON_AddStringToObject(item, "id", t.id.c_str());
      cJSON_AddStringToObject(item, "name", t.name.c_str());
      cJSON_AddStringToObject(item, "kind", t.kind.c_str());
      cJSON_AddStringToObject(item, "icon", t.icon.c_str());
      cJSON_AddStringToObject(item, "bg", t.bg.c_str());
      cJSON_AddItemToArray(items, item);
    }
  }
  return out;
}

void NoteRowEvent(const std::string &event, const std::string &detail) {
  State &s = state();
  std::lock_guard<std::mutex> lock(s.mutex);
  ThemeLook::Map::NoteRowEvent(event, detail, static_cast<long long>(time(nullptr)),
                               &s.measured.home);
}

bool HomeTabsDrawn(std::vector<std::string> *ids) {
  State &s = state();
  if (!s.active || !ThemeInjection::HomeThemed())
    return false;
  std::lock_guard<std::mutex> lock(s.mutex);
  const ThemeLook::Map::HomeRow &home = s.measured.home;
  if (!home.home_known)
    return false;
  if (ids)
    *ids = home.home_script ? home.home_tabs : std::vector<std::string>();
  return true;
}

const std::vector<std::string> &Names() { return state().names; }

std::string ActiveName() {
  State &s = state();
  return s.loaded ? s.loaded->name : Store::ActiveName(kRoot);
}

std::string StatusText() {
  State &s = state();
  if (s.need_customization || (g_settings.themes_enabled && !AniketosTheme::CustomizationOn()))
    return tr("vsh.themes.need_customization");
  if (!g_settings.themes_enabled)
    return tr("vsh.themes.status.off");
  if (s.rescue)
    return tr("vsh.themes.status.rescue");
  if (s.zhithemes == static_cast<int>(Zhi::Running))
    return tr("vsh.themes.status.zhithemes");
  if (s.importing)
    return tr("vsh.themes.status.importing");
  if (!s.error.empty())
    return tr("vsh.themes.status.error");
  return tr("vsh.themes.status.edit_hint");
}

} // namespace ThemeState
