/* Toolbox > Connect from PC & Phone.
 *
 * The page: a card row (<user_custom>) and two native rows, the web server
 * switch and its port. The card is our own UI3 widgets hung into the row's
 * ListPanelItem during UserCustomElementUI.Reset, drawn straight on the
 * Settings background like Sony's pairing pages: a white tile with the QR
 * code of the address (http://<host>.local:<port>/ while util announces the
 * name over mDNS, else the IP), the address in big type with the IP small
 * under it, a status dot and line, three steps, a home-screen tip and a
 * warning. Rows: switch, port, network name, PIN, access without approval
 * (turning it on asks first, in a system alert), Discord Rich Presence with
 * what it shows and the hidden games (picked on the web page: op
 * presence.hidden; the TV row shows the count and clears the list).
 *
 * Threads: the server's status comes from the util daemon over IPC on a
 * worker thread (once a second while the page is open), which also writes
 * the QR picture; the UI thread only copies that snapshot (try_lock) and
 * writes widgets. The switch and the port only change g_settings; the commit
 * reloads util, which starts, stops or moves the server.
 */

#include "connect_page.hpp"

#include "connect_core.hpp"
#include "aniketos_shell/system_ui/system_dialogs.hpp"
#include "aniketos_theme/logo_tint.hpp"
#include "external_symbols.hpp"
#include "hooked_funcs.hpp"
#include "ipc.hpp"
#include "onion_cjson.hpp"
#include "onpress.hpp"
#include "ps5_settings_ui.hpp"
#include "remote/registry.hpp"
#include "remote_presence.hpp"
#include "settings_page_refresh.hpp"
#include "shellui_state.hpp"
#include "toolbox_i18n.hpp"
#include "aniketos_ui/home_scene.hpp"
#include "aniketos_ui/mono_property_cache.hpp"
#include "aniketos_ui/mono_reflect.hpp"
#include "aniketos_ui/pui_primitives.hpp"

#include <onion/distribution.h>
#include <onion/platform.h>

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <dirent.h>
#include <mutex>
#include <pthread.h>
#include <string>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include <utility>
#include <vector>

extern "C" {
extern const unsigned char aniketos_icon_rgba_start[];
extern const unsigned char aniketos_icon_rgba_end[];
}

namespace {

namespace Pui = AniketosUI::Pui;
using AniketosUI::Color;
using AniketosUI::MonoPropertyCache::Get;
using AniketosUI::MonoPropertyCache::Set;
using AniketosUI::MonoPropertyCache::SetInvoke;

constexpr const char *kCardId = "id_connect_card";
constexpr const char *kQrDir = ONION_DIST_USER_DATA_ROOT "/connect";
constexpr float kRowHeight = 460.0f;
constexpr float kFallbackWidth = 1312.0f;
constexpr int kUnreachableAfter = 3; /* failed status queries in a row */

constexpr const char *kDevicesOnlineIcon =
    ONION_DIST_USER_DATA_ROOT "/assets/icon_xml_devices_online.png";
constexpr const char *kDevicesOfflineIcon =
    ONION_DIST_USER_DATA_ROOT "/assets/icon_xml_devices_offline.png";
constexpr const char *kDeviceRevokeIcon =
    ONION_DIST_USER_DATA_ROOT "/assets/icon_xml_devices_revoke.png";
constexpr const char *kAccessIcon =
    ONION_DIST_USER_DATA_ROOT "/assets/icon_xml_account.png";
constexpr const char *kDiscordIcon =
    ONION_DIST_USER_DATA_ROOT "/assets/icon_xml_social_discord.png";
constexpr const char *kAdvancedIcon =
    ONION_DIST_USER_DATA_ROOT "/assets/icon_xml_settings.png";

struct PairedRow {
  std::string id;
  std::string label;
  std::string ip;
  long long expires_in = 0;
  bool online = false;
};

/* ---- server status (worker thread -> UI thread) ------------------------ */

struct Status {
  bool known = false;       /* util has answered at least once */
  bool unreachable = false; /* util stopped answering */
  std::string state;        /* off | running | port_busy | failed */
  int port = 0;
  std::string ip;
  std::string host;    /* mDNS name without ".local"; "" = none announced */
  std::string qr_path; /* picture of the address shown */
  int qr_side = 0;
  std::vector<PairedRow> devices;
  bool devices_known = false;
};

std::mutex s_status_mu;
Status s_status;
std::atomic<uint64_t> s_generation{0};
/* g_settings.connect_server_port as the UI thread last saw it: the address
   the QR shows while the server is off. */
std::atomic<int> s_wanted_port{5055};
/* The QR's ink, 0xRRGGBB: the custom background's colour, black without one
   (UI thread writes it from g_settings, the worker draws with it). */
std::atomic<uint32_t> s_qr_ink{0};

/* The ink the settings ask for. UI thread. */
uint32_t wanted_ink() {
  if (!g_settings.shell_background_enabled)
    return 0x000000;
  const auto c = [](int v) { return static_cast<uint32_t>(std::clamp(v, 0, 255)); };
  return connect_qr_ink(c(g_settings.shell_background_glow_r) << 16 |
                        c(g_settings.shell_background_glow_g) << 8 |
                        c(g_settings.shell_background_glow_b));
}

uint64_t now_ms() {
  timespec ts{};
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return static_cast<uint64_t>(ts.tv_sec) * 1000u +
         static_cast<uint64_t>(ts.tv_nsec / 1000000);
}

/* The worker's generation while it runs, 0 when none does. */
std::atomic<uint64_t> s_alive_generation{0};
/* Last frame the card was on screen: the worker stops a few seconds after,
   also when the page was left without a pop (PS button, rest mode). */
std::atomic<uint64_t> s_last_tick_ms{0};
constexpr uint64_t kIdleStopMs = 5000;

bool generation_current(uint64_t generation) {
  return s_generation.load(std::memory_order_acquire) == generation &&
         now_ms() - s_last_tick_ms.load(std::memory_order_relaxed) < kIdleStopMs;
}

bool s_devices_refreshed = false;

/* The QR picture for `url` under kQrDir, written once per address and ink;
   older ones are deleted first (the system caches pictures by path, hence a
   new name). The ink shades the modules diagonally into a darker tone of
   itself and tints the Aniketos logo in the middle. */
std::string ensure_qr_file(const std::string &address, int port, uint32_t ink,
                           int *side) {
  char suffix[16];
  std::snprintf(suffix, sizeof(suffix), "_%06x.png", ink);
  std::string name = connect_qr_name(address, port);
  name.replace(name.size() - 4, 4, suffix);
  const std::string path = std::string(kQrDir) + "/" + name;

  std::vector<uint8_t> logo(aniketos_icon_rgba_start, aniketos_icon_rgba_end);
  constexpr int kLogoSide = 128;
  QrLook look;
  look.from = ink;
  look.max_side = 312;
  look.quiet = 1; /* the picture is the white plate: only a thin white edge */
  look.corner = 12;
  const auto darker = [&](int shift) {
    return static_cast<uint32_t>(((ink >> shift) & 0xff) * 45 / 100) << shift;
  };
  look.to = darker(16) | darker(8) | darker(0);
  if (logo.size() == kLogoSide * kLogoSide * 4) {
    LogoTint::Apply(logo.data(), logo.size() / 4, (ink >> 16) & 0xff,
                    (ink >> 8) & 0xff, ink & 0xff);
    look.logo_rgba = logo.data();
    look.logo_side = kLogoSide;
  }
  int made_side = 0;
  const std::vector<uint8_t> png =
      connect_qr_png(connect_url(address, port), look, &made_side);
  if (png.empty() || made_side <= 0)
    return {};
  *side = made_side;
  struct stat st {};
  if (stat(path.c_str(), &st) == 0 && st.st_size == (off_t)png.size())
    return path;

  (void)mkdir(ONION_DIST_USER_DATA_ROOT, 0777);
  (void)mkdir(kQrDir, 0777);
  if (DIR *dir = opendir(kQrDir)) {
    while (dirent *entry = readdir(dir)) {
      const char *file = entry->d_name;
      if (std::strncmp(file, "qr_", 3) == 0 && std::strstr(file, ".png"))
        (void)unlink((std::string(kQrDir) + "/" + file).c_str());
    }
    closedir(dir);
  }
  const std::string tmp = path + ".tmp";
  FILE *out = std::fopen(tmp.c_str(), "wb");
  if (!out)
    return {};
  const bool written = std::fwrite(png.data(), 1, png.size(), out) == png.size();
  const bool closed = std::fclose(out) == 0;
  if (!written || !closed || std::rename(tmp.c_str(), path.c_str()) != 0) {
    (void)unlink(tmp.c_str());
    LOG_WARN("connect: QR picture %s not written (errno %d)", path.c_str(),
             errno);
    return {};
  }
  LOG_INFO("connect: QR for %s written (%d px, ink %06x)",
           connect_url(address, port).c_str(), made_side, ink);
  return path;
}

bool read_paired(const std::string &json, std::vector<PairedRow> *rows) {
  onion_cjson::Root root(json);
  if (!root)
    return false;
  rows->clear();
  const cJSON *items = onion_cjson::item(root.get(), "items");
  const cJSON *item = nullptr;
  cJSON_ArrayForEach(item, items) {
    PairedRow row;
    row.id = onion_cjson::string_item(item, "id", "");
    row.label = onion_cjson::string_item(item, "label", "");
    row.ip = onion_cjson::string_item(item, "ip", "");
    row.expires_in =
        static_cast<long long>(onion_cjson::int_item(item, "expires_in", 0));
    row.online = onion_cjson::bool_item(item, "online");
    if (!row.id.empty())
      rows->push_back(std::move(row));
  }
  return true;
}

void *poll_worker(void *raw) {
  const uint64_t generation = static_cast<uint64_t>(reinterpret_cast<uintptr_t>(raw));
  IPC_Client &ipc = IPC_Client::getInstance(true);
  int failures = 0;
  while (generation_current(generation)) {
    Status next;
    std::string json;
    onion_cjson::Root root(ipc.ConnectStatus(json) ? json : std::string());
    if (root) {
      failures = 0;
      next.known = true;
      next.state = onion_cjson::string_item(root.get(), "state", "off");
      next.port = onion_cjson::int_item(root.get(), "port", 0);
      next.ip = onion_cjson::string_item(root.get(), "ip", "");
      next.host = onion_cjson::string_item(root.get(), "host", "");
      std::string devices_json;
      if (ipc.ConnectDevices(devices_json) &&
          read_paired(devices_json, &next.devices))
        next.devices_known = true;
      else {
        std::lock_guard<std::mutex> lock(s_status_mu);
        next.devices = s_status.devices;
        next.devices_known = s_status.devices_known;
      }
    } else {
      ++failures;
      std::lock_guard<std::mutex> lock(s_status_mu);
      next = s_status; /* keep the last answer while util is busy */
      next.unreachable = failures >= kUnreachableAfter;
    }
    if (root && !next.ip.empty()) {
      const int port = next.state == "running" && next.port > 0
                           ? next.port
                           : s_wanted_port.load(std::memory_order_relaxed);
      next.qr_path = ensure_qr_file(connect_address(next.host, next.ip), port,
                                    s_qr_ink.load(std::memory_order_relaxed),
                                    &next.qr_side);
    }
    {
      std::lock_guard<std::mutex> lock(s_status_mu);
      if (generation_current(generation))
        s_status = next;
    }
    for (int i = 0; i < 10 && generation_current(generation); ++i)
      usleep(100 * 1000);
  }
  uint64_t mine = generation;
  s_alive_generation.compare_exchange_strong(mine, 0);
  return nullptr;
}

void start_poll() {
  const uint64_t generation =
      s_generation.fetch_add(1, std::memory_order_acq_rel) + 1;
  {
    std::lock_guard<std::mutex> lock(s_status_mu);
    s_status = {};
  }
  s_devices_refreshed = false;
  s_last_tick_ms.store(now_ms(), std::memory_order_relaxed);
  s_alive_generation.store(generation);
  pthread_t thread;
  if (pthread_create(&thread, nullptr, poll_worker,
                     reinterpret_cast<void *>(static_cast<uintptr_t>(generation))) ==
      0) {
    pthread_detach(thread);
  } else {
    s_alive_generation.store(0);
    LOG_ERROR("connect: status thread not started");
  }
}

void stop_poll() { s_generation.fetch_add(1, std::memory_order_acq_rel); }

/* ---- the card (UI thread) ----------------------------------------------- */

struct Card {
  uint32_t item_handle = 0;
  MonoObject *item = nullptr;
  std::vector<uint32_t> handles; /* every widget below, pinned */
  Pui::Runtime rt;
  MonoObject *root = nullptr;
  MonoObject *tile = nullptr;
  MonoObject *qr = nullptr;
  MonoObject *tile_label = nullptr;
  MonoObject *net_glyph = nullptr;
  MonoObject *caption = nullptr;
  MonoObject *glyph_pc = nullptr;
  MonoObject *glyph_phone = nullptr;
  MonoObject *heading = nullptr;
  MonoObject *url = nullptr;
  MonoObject *ip = nullptr;
  MonoObject *dot = nullptr;
  MonoObject *status = nullptr;
  MonoObject *steps[3] = {};
  MonoObject *tip_icon = nullptr;
  MonoObject *tip = nullptr;
  MonoObject *tip_ios = nullptr;
  MonoObject *tip_android = nullptr;
  MonoObject *warn_icon = nullptr;
  MonoObject *warn = nullptr;
  float width = 0.0f;
  std::string qr_loaded;
  int qr_side = 0;
  int url_size = 0; /* the address's font size */
  float qr_opacity = 0.0f;
  float qr_target = 0.0f;
  bool pulse = false;
  uint64_t last_refresh_ms = 0;
  uint64_t last_frame_ms = 0;
};

Card s_card;
uint32_t s_page_handle = 0;
MonoObject *s_page = nullptr;

constexpr Color rgb(uint32_t hex, float alpha = 1.0f) {
  return {((hex >> 16) & 0xff) / 255.0f, ((hex >> 8) & 0xff) / 255.0f,
          (hex & 0xff) / 255.0f, alpha};
}

constexpr Color kWhite = rgb(0xFFFFFF);
constexpr Color kInk = rgb(0x1B1D23);
constexpr Color kGreen = rgb(0x2ECC71);
constexpr Color kAmber = rgb(0xF5B841);
constexpr Color kRed = rgb(0xE5484D);
constexpr Color kGrey = rgb(0x8A8F98);

bool retain_widget(MonoObject *object, void *context) {
  if (!object || !mono_gchandle_new)
    return false;
  const uint32_t handle = mono_gchandle_new(object, /*pinned=*/1);
  if (!handle)
    return false;
  static_cast<std::vector<uint32_t> *>(context)->push_back(handle);
  return true;
}

/* PUI's widget calls with the UI3 classes, as Home's widgets use them. */
bool ui3_runtime(Pui::Runtime &rt) {
  if (!Pui::Resolve(rt, pui_img, retain_widget, &s_card.handles))
    return false;
  constexpr const char *kUI3 = "Sce.PlayStation.PUI.UI3";
  rt.widget = mono_class_from_name(pui_img, kUI3, "Widget");
  rt.panel = mono_class_from_name(pui_img, kUI3, "Panel");
  rt.label = mono_class_from_name(pui_img, kUI3, "Label");
  rt.image_box = mono_class_from_name(pui_img, kUI3, "ImageBox");
  return rt.widget && rt.panel && rt.label && rt.image_box;
}

/* Fonts live for the whole session: a handful, made on first use. */
MonoObject *font(int size, int weight) {
  struct Entry {
    int size, weight;
    uint32_t handle;
  };
  static Entry fonts[8];
  static int count = 0;
  for (int i = 0; i < count; ++i)
    if (fonts[i].size == size && fonts[i].weight == weight)
      return AniketosUI::Reflect::Target(fonts[i].handle);
  MonoObject *made = CreateUIFont(size, 0, weight);
  if (!made || !mono_gchandle_new || count == 8)
    return made;
  fonts[count] = {size, weight, mono_gchandle_new(made, /*pinned=*/1)};
  return AniketosUI::Reflect::Target(fonts[count++].handle);
}

MonoObject *panel(const char *name, Color fill, float radius) {
  MonoObject *p = Pui::CreatePanel(s_card.rt, s_card.root, name);
  if (!p)
    return nullptr;
  Pui::PanelColor(s_card.rt, p, fill);
  if (radius > 0.0f)
    Set(s_card.rt.panel, p, "BorderRadius", radius);
  return p;
}

MonoObject *label(const char *name, int size, int weight, Color color,
                  int horizontal = 0) {
  MonoObject *l = Pui::CreateLabel(s_card.rt, s_card.root, name, horizontal);
  if (!l)
    return nullptr;
  if (MonoObject *f = font(size, weight))
    SetInvoke(s_card.rt.label, l, "Font", f);
  /* a UI3 label draws its text asynchronously; keep it with the panels */
  Set(s_card.rt.label, l, "RenderSync", true);
  Pui::SetColor(s_card.rt.label, l, "TextColor", color);
  return l;
}

MonoObject *glyph(const char *name, const char *uri) {
  MonoObject *image = Pui::CreateSystemImage(s_card.rt, s_card.root, name, uri);
  /* ours: the icon colour theme must not tint it */
  Pui::Adopt(image);
  return image;
}

void set_opacity(MonoObject *object, float opacity) {
  if (object)
    Set(s_card.rt.widget, object, "Opacity", opacity);
}

void release_card() {
  for (uint32_t &handle : s_card.handles) {
    if (MonoObject *object = AniketosUI::Reflect::Target(handle)) {
      Pui::Forget(object);
      Pui::Disown(object);
    }
    AniketosUI::Reflect::Release(handle);
  }
  AniketosUI::Reflect::Release(s_card.item_handle);
  s_card = {};
}

/* Geometry, like Sony's own pairing pages: no card, the QR on the left, plain
   system text on the right, straight on the Settings background. */
constexpr float kTileX = 40.0f, kTileY = 40.0f, kTile = 312.0f;
constexpr float kColX = 416.0f;

/* The white plate is exactly the QR picture once there is one. */
void place_tile() {
  const float side = s_card.qr_side > 0 ? static_cast<float>(s_card.qr_side) : kTile;
  const float at = (kTile - side) * 0.5f;
  Pui::PanelGeometry(s_card.rt, s_card.tile, kTileX + at, kTileY + at, side, side);
}

/* Everything whose place depends on the row's width. */
void layout(float w) {
  const Pui::Runtime &rt = s_card.rt;
  s_card.width = w;
  const float col = w - kColX - 40.0f;
  Pui::PanelGeometry(rt, s_card.root, 0, 0, w, kRowHeight);
  place_tile();
  Pui::LabelGeometry(rt, s_card.tile_label, kTileX, kTileY + 136, kTile, 40);
  Pui::LabelGeometry(rt, s_card.caption, kTileX, kTileY + kTile + 10, kTile, 32);
  Pui::ImageGeometry(rt, s_card.glyph_pc, kColX, 46, 32, 32);
  Pui::ImageGeometry(rt, s_card.glyph_phone, kColX + 38, 46, 32, 32);
  Pui::LabelGeometry(rt, s_card.heading, kColX + 82, 44, col - 82, 36);
  Pui::LabelGeometry(rt, s_card.url, kColX, 86, col, 60);
  Pui::LabelGeometry(rt, s_card.ip, kColX, 144, col, 28);
  Pui::PanelGeometry(rt, s_card.dot, kColX + 2, 191, 12, 12);
  Pui::LabelGeometry(rt, s_card.status, kColX + 26, 180, col - 26, 34);
  for (int i = 0; i < 3; ++i)
    Pui::LabelGeometry(rt, s_card.steps[i], kColX, 226 + 34.0f * i, col, 34);
  Pui::ImageGeometry(rt, s_card.tip_icon, kColX, 336, 24, 24);
  Pui::LabelGeometry(rt, s_card.tip, kColX + 38, 331, col - 38, 32);
  Pui::LabelGeometry(rt, s_card.tip_ios, kColX + 38, 361, col - 38, 28);
  Pui::LabelGeometry(rt, s_card.tip_android, kColX + 38, 389, col - 38, 28);
  Pui::ImageGeometry(rt, s_card.warn_icon, kColX, 428, 24, 24);
  Pui::LabelGeometry(rt, s_card.warn, kColX + 38, 423, col - 38, 32);
}

float item_width(MonoObject *item) {
  const float w = Get<float>(s_card.rt.widget, item, "Width");
  return w >= 900.0f && w <= 4000.0f ? w : kFallbackWidth;
}

bool build_card(MonoObject *item) {
  if (!ui3_runtime(s_card.rt)) {
    LOG_ERROR("connect: PUI UI3 classes not found; no card");
    return false;
  }
  const Pui::Runtime &rt = s_card.rt;
  s_card.root = Pui::CreatePanel(rt, item, "id_connect_card_root");
  if (!s_card.root)
    return false;
  s_card.tile = panel("id_connect_qr_tile", kWhite, 12.0f);
  s_card.qr = glyph("id_connect_qr", "");
  s_card.net_glyph = glyph("id_connect_net", "cxml://ui3/iconid_network");
  Pui::SetColor(rt.image_box, s_card.net_glyph, "FilterColor", kInk);
  s_card.tile_label = label("id_connect_tile_text", 26, 700, kInk, 1);
  s_card.caption = label("id_connect_scan", 22, 400, rgb(0xFFFFFF, 0.6f), 1);
  s_card.glyph_pc = glyph("id_connect_pc", "cxml://ui3/iconid_pc");
  s_card.glyph_phone = glyph("id_connect_phone", "cxml://ui3/iconid_smartphone");
  s_card.heading = label("id_connect_heading", 26, 400, rgb(0xFFFFFF, 0.6f));
  s_card.url = label("id_connect_url", 48, 400, kWhite);
  s_card.url_size = 48;
  s_card.ip = label("id_connect_ip", 22, 400, rgb(0xFFFFFF, 0.5f));
  s_card.dot = panel("id_connect_dot", kGrey, 6.0f);
  s_card.status = label("id_connect_status", 26, 400, rgb(0xFFFFFF, 0.85f));
  static const char *const kSteps[3] = {"connect.card.step1",
                                        "connect.card.step2",
                                        "connect.card.step3"};
  for (int i = 0; i < 3; ++i) {
    char name[32];
    std::snprintf(name, sizeof(name), "id_connect_step_%d", i);
    s_card.steps[i] = label(name, 24, 400, rgb(0xFFFFFF, 0.6f));
    if (i < 2) { /* step 3 depends on the PIN: refresh() writes it */
      char line[192];
      std::snprintf(line, sizeof(line), "%d.  %s", i + 1, toolbox_i18n::tr(kSteps[i]));
      Pui::LabelText(rt, s_card.steps[i], line);
    }
  }
  s_card.tip_icon = glyph("id_connect_tip_icon", "cxml://ui3/iconid_smartphone");
  s_card.tip = label("id_connect_tip", 22, 400, rgb(0xFFFFFF, 0.6f));
  s_card.tip_ios = label("id_connect_tip_ios", 20, 400, rgb(0xFFFFFF, 0.45f));
  s_card.tip_android =
      label("id_connect_tip_android", 20, 400, rgb(0xFFFFFF, 0.45f));
  Pui::LabelText(rt, s_card.tip, toolbox_i18n::tr("connect.card.home_tip"));
  Pui::LabelText(rt, s_card.tip_ios, toolbox_i18n::tr("connect.card.home_ios"));
  Pui::LabelText(rt, s_card.tip_android,
                 toolbox_i18n::tr("connect.card.home_android"));
  s_card.warn_icon =
      glyph("id_connect_warn_icon", "cxml://ui3/iconid_error_message_caution");
  s_card.warn = label("id_connect_warn", 22, 400, rgb(0xFFFFFF, 0.5f));

  if (!s_card.tile || !s_card.url || !s_card.status || !s_card.dot) {
    LOG_ERROR("connect: card widgets not made");
    return false;
  }
  Pui::LabelText(rt, s_card.caption, toolbox_i18n::tr("connect.card.scan"));
  Pui::LabelText(rt, s_card.heading, toolbox_i18n::tr("connect.card.heading"));
  Pui::LabelText(rt, s_card.warn, toolbox_i18n::tr("connect.card.warning"));
  layout(item_width(item));
  set_opacity(s_card.qr, 0.0f);
  set_opacity(s_card.net_glyph, 0.0f);
  return true;
}

/* What the card says for the snapshot. */
struct View {
  Color dot = kGrey;
  bool pulse = false;
  std::string status;
  std::string url;
  std::string ip; /* the IP address, small under a .local one */
  float url_alpha = 1.0f;
  float qr = 0.0f;           /* QR opacity */
  const char *tile = nullptr; /* text over the tile */
  bool network_glyph = false;
};

View view_of(const Status &s) {
  View v;
  const int wanted = g_settings.connect_server_port;
  const bool enabled = g_settings.connect_server_enabled;
  if (s.unreachable) {
    v.dot = kRed;
    v.status = toolbox_i18n::tr("connect.status.failed");
    v.tile = toolbox_i18n::tr("connect.card.off_overlay");
    return v;
  }
  if (!s.known) {
    v.status = enabled ? toolbox_i18n::tr("connect.status.starting")
                       : toolbox_i18n::tr("connect.status.off");
    v.pulse = enabled;
    v.dot = enabled ? kAmber : kGrey;
    return v;
  }
  const bool running = s.state == "running";
  const int port = running && s.port > 0 ? s.port : wanted;
  if (s.ip.empty()) {
    v.dot = kRed;
    v.status = toolbox_i18n::tr("connect.status.no_network");
    v.network_glyph = true;
    return v;
  }
  v.url = connect_url(connect_address(s.host, s.ip), port);
  if (!s.host.empty())
    v.ip = connect_url(s.ip, port);
  if (running) {
    v.dot = kGreen;
    v.status = toolbox_i18n::format("connect.status.running_fmt", port);
    v.qr = 1.0f;
  } else if (s.state == "port_busy") {
    v.dot = kRed;
    v.status = toolbox_i18n::format("connect.status.port_busy_fmt", wanted);
  } else if (s.state == "failed") {
    v.dot = kRed;
    v.status = toolbox_i18n::tr("connect.status.failed");
  } else if (enabled) { /* switched on, util not there yet */
    v.dot = kAmber;
    v.pulse = true;
    v.status = toolbox_i18n::tr("connect.status.starting");
    v.qr = 0.35f;
  } else {
    v.status = toolbox_i18n::tr("connect.status.off");
  }
  if (!running) {
    v.url_alpha = 0.4f;
    if (v.qr == 0.0f) {
      v.qr = 0.12f;
      v.tile = toolbox_i18n::tr("connect.card.off_overlay");
    }
  }
  return v;
}

void refresh() {
  Status snapshot;
  {
    std::unique_lock<std::mutex> lock(s_status_mu, std::try_to_lock);
    if (!lock.owns_lock())
      return;
    snapshot = s_status;
  }
  const Pui::Runtime &rt = s_card.rt;
  const float w = item_width(s_card.item);
  if (std::fabs(w - s_card.width) > 0.5f)
    layout(w);

  const View v = view_of(snapshot);
  char step3[192];
  std::snprintf(step3, sizeof(step3), "3.  %s",
                toolbox_i18n::tr(g_settings.connect_server_pin.empty()
                                     ? "connect.card.step3"
                                     : "connect.card.step3_pin"));
  Pui::LabelText(rt, s_card.steps[2], step3);
  Pui::LabelText(rt, s_card.status, v.status);
  /* a long network name: smaller type so the address stays in the column
     (about 0.55 em a character) */
  const float col = s_card.width - kColX - 40.0f;
  const float chars = static_cast<float>(v.url.size()) * 0.55f;
  const int url_size = chars * 48 <= col ? 48 : chars * 36 <= col ? 36 : 28;
  if (url_size != s_card.url_size) {
    if (MonoObject *f = font(url_size, 400)) {
      SetInvoke(rt.label, s_card.url, "Font", f);
      s_card.url_size = url_size;
    }
  }
  Pui::LabelText(rt, s_card.url, v.url);
  Pui::SetColor(rt.label, s_card.url, "TextColor", rgb(0xFFFFFF, v.url_alpha));
  Pui::LabelText(rt, s_card.ip, v.ip);
  Pui::PanelColor(rt, s_card.dot, v.dot);
  Pui::LabelText(rt, s_card.tile_label, v.tile ? v.tile : "");
  set_opacity(s_card.net_glyph, v.network_glyph ? 1.0f : 0.0f);
  /* zero size too: the system picture's late load showed it at opacity 0 */
  const float net = v.network_glyph ? 96.0f : 0.0f;
  Pui::ImageGeometry(rt, s_card.net_glyph, kTileX + 108, kTileY + 108, net, net);
  s_card.pulse = v.pulse;
  if (!v.pulse)
    set_opacity(s_card.dot, 1.0f);

  if (!snapshot.qr_path.empty() && snapshot.qr_path != s_card.qr_loaded) {
    Pui::LoadSystemImage(rt, s_card.qr, snapshot.qr_path.c_str());
    s_card.qr_loaded = snapshot.qr_path;
    s_card.qr_side = snapshot.qr_side;
    s_card.qr_opacity = 0.0f; /* fades in */
    const float side = static_cast<float>(snapshot.qr_side);
    Pui::ImageGeometry(rt, s_card.qr, kTileX + (kTile - side) * 0.5f,
                       kTileY + (kTile - side) * 0.5f, side, side);
    place_tile();
    set_opacity(s_card.qr, 0.0f);
  }
  s_card.qr_target = s_card.qr_loaded.empty() || v.network_glyph ? 0.0f : v.qr;
}

/* Per frame, only while something moves: the QR fade and the status pulse. */
void animate(uint64_t now) {
  const float dt =
      s_card.last_frame_ms ? std::min((now - s_card.last_frame_ms) / 1000.0f, 0.1f)
                           : 0.0f;
  s_card.last_frame_ms = now;
  if (std::fabs(s_card.qr_opacity - s_card.qr_target) > 0.001f) {
    const float step = dt / 0.3f; /* full fade in 300 ms */
    s_card.qr_opacity =
        s_card.qr_opacity < s_card.qr_target
            ? std::min(s_card.qr_target, s_card.qr_opacity + step)
            : std::max(s_card.qr_target, s_card.qr_opacity - step);
    set_opacity(s_card.qr, s_card.qr_opacity);
  }
  if (s_card.pulse)
    set_opacity(s_card.dot,
                0.55f + 0.45f * std::sin(static_cast<float>(now % 1200) /
                                         1200.0f * 6.2831853f));
}

/* ---- rows ---------------------------------------------------------------- */

OnPressResult id_connect_server(OnPressContext &ctx) {
  const bool on = std::atol(ctx.value.c_str()) != 0;
  if (on == g_settings.connect_server_enabled)
    return OnPressResult::EarlyReturn;
  g_settings.connect_server_enabled = on;
  ctx.reload_util = true; /* util starts or stops the server on the reload */
  LOG_INFO("connect: web server %s (port %d)", on ? "on" : "off",
           g_settings.connect_server_port);
  return OnPressResult::Handled;
}

OnPressResult id_connect_port(OnPressContext &ctx) {
  char *end = nullptr;
  const long port = std::strtol(ctx.value.c_str(), &end, 10);
  if (end == ctx.value.c_str() || *end != '\0' || !connect_port_allowed(port)) {
    LOG_WARN("connect: rejected port '%s'", ctx.value.c_str());
    notify("notify.connect.port_invalid");
    return OnPressResult::EarlyReturn;
  }
  if (port == g_settings.connect_server_port)
    return OnPressResult::EarlyReturn;
  g_settings.connect_server_port = static_cast<int>(port);
  ctx.reload_util = true; /* a running server moves to the new port */
  LOG_INFO("connect: port %ld", port);
  return OnPressResult::Handled;
}

/* "" (no PIN) or 4-8 digits */
bool pin_valid(const std::string &pin) {
  if (pin.empty())
    return true;
  if (pin.size() < 4 || pin.size() > 8)
    return false;
  for (char c : pin)
    if (c < '0' || c > '9')
      return false;
  return true;
}

OnPressResult id_connect_pin(OnPressContext &ctx) {
  if (!pin_valid(ctx.value)) {
    LOG_WARN("connect: rejected PIN (%zu characters)", ctx.value.size());
    notify("notify.connect.pin_invalid");
    return OnPressResult::EarlyReturn;
  }
  if (ctx.value == g_settings.connect_server_pin)
    return OnPressResult::EarlyReturn;
  g_settings.connect_server_pin = ctx.value;
  ctx.reload_util = true; /* util drops the old sessions on the reload */
  LOG_INFO("connect: PIN %s", ctx.value.empty() ? "off" : "set");
  return OnPressResult::Handled;
}

/* "Network name": the mDNS host name, "" = automatic (util derives it).
   Lower-cased first: names are case-blind and the keyboard may shift. */
OnPressResult id_connect_hostname(OnPressContext &ctx) {
  std::string name = ctx.value;
  for (char &c : name)
    if (c >= 'A' && c <= 'Z')
      c = static_cast<char>(c - 'A' + 'a');
  if (!connect_hostname_valid(name)) {
    LOG_WARN("connect: rejected network name '%s'", ctx.value.c_str());
    notify("notify.connect.hostname_invalid");
    return OnPressResult::EarlyReturn;
  }
  if (name == g_settings.connect_server_hostname)
    return OnPressResult::EarlyReturn;
  g_settings.connect_server_hostname = name;
  ctx.reload_util = true; /* util announces the new name on the reload */
  LOG_INFO("connect: network name '%s'", name.empty() ? "(automatic)" : name.c_str());
  return OnPressResult::Handled;
}

/* "Access without approval": on, every browser is trusted and approved
   without the TV dialog. Turning it on asks first in a system alert (the
   builder's confirm attribute is only proven on buttons); the answer is read
   in ConnectPage::Tick. The row shows On while the alert is up and goes back
   to Off when it is not confirmed. UI thread only. */
constexpr const char *kTrustAllId = "id_connect_trust_all";
struct TrustConfirm {
  bool asking = false; /* our alert is up */
  bool revert = false; /* put the row back to Off on the next frame */
  uint64_t serial = 0; /* SystemDialogs::AlertSerial() of our alert */
};
TrustConfirm trust_confirm;

bool ask_trust_all() {
  if (trust_confirm.asking || SystemDialogs::AlertPending())
    return false; /* never take over another alert: its owner reads it */
  MonoObject *scene = SystemDialogs::FocusedScene();
  if (!scene)
    return false;
  SystemDialogs::AlertOptions alert;
  alert.style = SystemDialogs::AlertStyle::Popup;
  alert.title = toolbox_i18n::tr("connect.trust_all.confirm.title");
  alert.message = toolbox_i18n::tr("connect.trust_all.confirm");
  alert.positive = toolbox_i18n::tr("connect.trust_all.confirm.on");
  alert.negative = toolbox_i18n::tr("pkg.msg.cancel");
  std::string failure;
  if (!SystemDialogs::ShowAlert(alert, &failure, scene)) {
    LOG_WARN("connect: access confirm not shown: %s", failure.c_str());
    return false;
  }
  trust_confirm.asking = true;
  trust_confirm.serial = SystemDialogs::AlertSerial();
  return true;
}

void poll_trust_all() {
  int button = -1;
  if (trust_confirm.asking) {
    /* another feature's alert replaced ours: not confirmed */
    if (SystemDialogs::AlertSerial() == trust_confirm.serial &&
        !SystemDialogs::PollAlert(&button))
      return;
    trust_confirm.asking = false;
    if (button == 0) {
      g_settings.connect_server_trust_all = true;
      settings_commit(false, true); /* util trusts every session on reload */
      LOG_INFO("connect: access without approval on");
      return;
    }
    trust_confirm.revert = true;
  }
  if (trust_confirm.revert && s_page &&
      !onion::shellui::settings::set_value(s_page, kTrustAllId, "0"))
    LOG_WARN("connect: access row not reset");
  trust_confirm.revert = false;
}

OnPressResult id_connect_trust_all(OnPressContext &ctx) {
  const bool on = std::atol(ctx.value.c_str()) != 0;
  if (on == g_settings.connect_server_trust_all)
    return OnPressResult::EarlyReturn;
  if (on) {
    /* the setting changes only once the alert is confirmed */
    if (!ask_trust_all())
      trust_confirm.revert = true;
    return OnPressResult::EarlyReturn;
  }
  g_settings.connect_server_trust_all = false;
  ctx.reload_util = true; /* util asks for approval again on the reload */
  LOG_INFO("connect: access without approval off");
  return OnPressResult::Handled;
}

OnPressResult id_connect_device_days(OnPressContext &ctx) {
  char *end = nullptr;
  const long days = std::strtol(ctx.value.c_str(), &end, 10);
  const bool allowed = days == 0 || days == 7 || days == 30 || days == 90 ||
                       days == 365;
  if (end == ctx.value.c_str() || *end != '\0' || !allowed)
    return OnPressResult::EarlyReturn;
  if (days == g_settings.connect_server_device_days)
    return OnPressResult::EarlyReturn;
  g_settings.connect_server_device_days = static_cast<int>(days);
  ctx.reload_util = true;
  LOG_INFO("connect: device expiry %ld days", days);
  return OnPressResult::Handled;
}

bool revoke_paired_device(const std::string &id, std::vector<PairedRow> *rows) {
  std::string reply;
  return IPC_Client::getInstance(true).ConnectDeviceRevoke(id, reply) &&
         read_paired(reply, rows);
}

bool revoke_paired_devices(std::vector<PairedRow> *rows) {
  std::string reply;
  return IPC_Client::getInstance(true).ConnectDevicesRevokeAll(reply) &&
         read_paired(reply, rows);
}

void store_paired(const std::vector<PairedRow> &rows) {
  std::lock_guard<std::mutex> lock(s_status_mu);
  s_status.devices = rows;
  s_status.devices_known = true;
}

std::vector<PairedRow> paired_rows() {
  std::lock_guard<std::mutex> lock(s_status_mu);
  return s_status.devices;
}

OnPressResult id_connect_device_revoke_prefix(OnPressContext &ctx) {
  constexpr const char *kPrefix = "id_connect_device_revoke_";
  if (ctx.id.rfind(kPrefix, 0) != 0)
    return OnPressResult::NotMine;
  const std::string id = ctx.id.substr(std::char_traits<char>::length(kPrefix));
  if (id.empty())
    return OnPressResult::EarlyReturn;
  std::vector<PairedRow> rows;
  if (!revoke_paired_device(id, &rows)) {
    notify("notify.connect.devices.failed");
    return OnPressResult::EarlyReturn;
  }
  store_paired(rows);
  notify("notify.connect.devices.revoked");
  onion::shellui::settings::refresh(ctx.instance);
  return OnPressResult::Consumed;
}

const OnPressPrefixEntry kConnectPrefix[] = {
    {"id_connect_device_revoke_", id_connect_device_revoke_prefix},
};

OnPressResult id_connect_devices_revoke_all(OnPressContext &ctx) {
  std::vector<PairedRow> rows;
  if (!revoke_paired_devices(&rows)) {
    notify("notify.connect.devices.failed");
    return OnPressResult::EarlyReturn;
  }
  store_paired(rows);
  notify("notify.connect.devices.revoked_all");
  onion::shellui::settings::refresh(ctx.instance);
  return OnPressResult::Consumed;
}

/* "Discord Rich Presence": util tells PC companion apps the running title. */
OnPressResult id_discord_presence(OnPressContext &ctx) {
  const bool on = std::atol(ctx.value.c_str()) != 0;
  if (on == g_settings.discord_presence_enabled)
    return OnPressResult::EarlyReturn;
  g_settings.discord_presence_enabled = on;
  ctx.reload_util = true; /* util opens or closes TCP 8000 on the reload */
  LOG_INFO("connect: Discord Rich Presence %s", on ? "on" : "off");
  return OnPressResult::Handled;
}

/* "Show": game and trophies, game only, or just "Playing on PS5". */
OnPressResult id_discord_show(OnPressContext &ctx) {
  char *end = nullptr;
  const long show = std::strtol(ctx.value.c_str(), &end, 10);
  if (end == ctx.value.c_str() || *end != '\0' ||
      show < remote_presence::kShowFull || show > remote_presence::kShowMinimal)
    return OnPressResult::EarlyReturn;
  if (show == g_settings.discord_presence_show)
    return OnPressResult::EarlyReturn;
  g_settings.discord_presence_show = static_cast<int>(show);
  ctx.reload_util = true; /* util drops what this hides at once */
  LOG_INFO("connect: Discord shows %ld", show);
  return OnPressResult::Handled;
}

/* "Hidden games": asked to confirm by the button; shows every game again. */
OnPressResult id_discord_hidden(OnPressContext &ctx) {
  if (g_settings.discord_presence_hidden.empty())
    return OnPressResult::EarlyReturn;
  g_settings.discord_presence_hidden.clear();
  ctx.reload_util = true;
  LOG_INFO("connect: Discord hidden games cleared");
  onion::shellui::settings::refresh(ctx.instance); /* the count */
  return OnPressResult::Consumed;
}

/* Op presence.hidden {"title_id","hidden"} from util (PATCH
   /api/v1/presence/hidden): the web page's per-game switch. UI thread. */
bool presence_hidden_op(const std::string &args, std::string &result,
                        std::string &code) {
  onion_cjson::Root root(args);
  const std::string id = onion_cjson::string_item(root.get(), "title_id", "");
  const cJSON *hidden = onion_cjson::item(root.get(), "hidden");
  std::string list = g_settings.discord_presence_hidden;
  if (!cJSON_IsBool(hidden) ||
      !remote_presence::set_hidden(&list, id, cJSON_IsTrue(hidden))) {
    code = "bad_request";
    return false;
  }
  if (list != g_settings.discord_presence_hidden) {
    g_settings.discord_presence_hidden = list;
    settings_commit(false, true); /* util applies it on the reload */
    onion::shellui::settings::refresh_shown();
    LOG_INFO("connect: Discord %s %s", cJSON_IsTrue(hidden) ? "hides" : "shows",
             id.c_str());
  }
  result = "{}";
  return true;
}

const OnPressExactEntry kExact[] = {
    {"id_connect_server", id_connect_server},
    {"id_connect_port", id_connect_port},
    {"id_connect_hostname", id_connect_hostname},
    {"id_connect_pin", id_connect_pin},
    {kTrustAllId, id_connect_trust_all},
    {"id_connect_device_days", id_connect_device_days},
    {"id_connect_devices_revoke_all", id_connect_devices_revoke_all},
    {"id_discord_presence", id_discord_presence},
    {"id_discord_show", id_discord_show},
    {"id_discord_hidden", id_discord_hidden},
};

} // namespace

const OnPressExactEntry *onpress_connect_exact(size_t *count) {
  *count = sizeof(kExact) / sizeof(kExact[0]);
  return kExact;
}

const OnPressPrefixEntry *onpress_connect_prefix(size_t *count) {
  *count = sizeof(kConnectPrefix) / sizeof(kConnectPrefix[0]);
  return kConnectPrefix;
}

void connect_presence_register() {
  remote_register("presence.hidden", presence_hidden_op, true);
}

std::string expiry_text(long long seconds) {
  if (seconds <= 0)
    return toolbox_i18n::tr("connect.devices.expiry.never");
  const long long days = (seconds + 86399) / 86400;
  return toolbox_i18n::format("connect.devices.expiry.days",
                              static_cast<int>(days));
}

std::string connect_summary(const std::vector<PairedRow> &paired) {
  Status status;
  {
    std::lock_guard<std::mutex> lock(s_status_mu);
    status = s_status;
  }
  std::string head;
  if (!status.known)
    head = g_settings.connect_server_enabled
               ? toolbox_i18n::tr("connect.status.starting")
               : toolbox_i18n::tr("connect.status.off");
  else if (status.unreachable || status.state == "failed")
    head = toolbox_i18n::tr("connect.status.failed");
  else if (status.state == "port_busy")
    head = toolbox_i18n::format("connect.status.port_busy_fmt",
                                g_settings.connect_server_port);
  else if (status.state == "running")
    head = toolbox_i18n::format(
        "connect.status.running_fmt",
        status.port > 0 ? status.port : g_settings.connect_server_port);
  else
    head = toolbox_i18n::tr("connect.status.off");
  std::string tail =
      paired.empty()
          ? std::string(toolbox_i18n::tr("connect.devices.none"))
          : toolbox_i18n::format("connect.devices.count",
                                 static_cast<int>(paired.size()));
  if (!paired.empty() &&
      std::any_of(paired.begin(), paired.end(),
                  [](const PairedRow &row) { return row.online; }))
    tail += std::string(" · ") + toolbox_i18n::tr("connect.devices.online");
  return head + " · " + tail;
}

void generate_connect_xml(std::string &xml) {
  const size_t hidden =
      remote_presence::hidden_ids(g_settings.discord_presence_hidden).size();
  const std::vector<PairedRow> paired = paired_rows();
  const bool online = std::any_of(paired.begin(), paired.end(),
                                  [](const PairedRow &row) { return row.online; });
  const std::string devices_state =
      paired.empty() ? toolbox_i18n::tr("connect.devices.none")
                     : toolbox_i18n::format("connect.devices.count",
                                            static_cast<int>(paired.size())) +
                           " · " +
                           toolbox_i18n::tr(online ? "connect.devices.online"
                                                   : "connect.devices.offline");
  ps5ui::Page page("id_connect_page", toolbox_i18n::tr("connect.title"));
  page.root_restorable(false).root_focus("id_connect_server");
  page.user_custom(kCardId, "460");
  page.label("id_connect_summary", connect_summary(paired),
             ps5ui::Style::Center);
  page.toggle("id_connect_server", toolbox_i18n::tr("connect.server"),
              g_settings.connect_server_enabled,
              toolbox_i18n::tr("connect.server.sub"));
  page.group(
      "id_connect_access", toolbox_i18n::tr("connect.access"),
      [](ps5ui::Group &group) {
        group.text_field("id_connect_pin", toolbox_i18n::tr("connect.pin"),
                         toolbox_i18n::tr("connect.pin.sub"), "number", "0",
                         "8", std::nullopt, std::nullopt, std::nullopt,
                         g_settings.connect_server_pin);
        group.toggle(kTrustAllId, toolbox_i18n::tr("connect.trust_all"),
                     g_settings.connect_server_trust_all,
                     toolbox_i18n::tr("connect.trust_all.sub"));
      },
      toolbox_i18n::tr("connect.access.sub"), kAccessIcon);
  page.group(
      "id_connect_devices", toolbox_i18n::tr("connect.devices.entry"),
      [&paired](ps5ui::Group &group) {
        group.list(
            "id_connect_device_days", toolbox_i18n::tr("connect.devices.expiry"),
            [](ps5ui::ListBuilder &L) {
              L.item("id_connect_device_days_never",
                     toolbox_i18n::tr("connect.devices.days.never"), "0")
                  .item("id_connect_device_days_7",
                        toolbox_i18n::tr("connect.devices.days.7"), "7")
                  .item("id_connect_device_days_30",
                        toolbox_i18n::tr("connect.devices.days.30"), "30")
                  .item("id_connect_device_days_90",
                        toolbox_i18n::tr("connect.devices.days.90"), "90")
                  .item("id_connect_device_days_365",
                        toolbox_i18n::tr("connect.devices.days.365"), "365");
            },
            toolbox_i18n::tr("connect.devices.expiry.sub"),
            std::to_string(g_settings.connect_server_device_days));
        if (paired.empty()) {
          group.label("id_connect_devices_none",
                      toolbox_i18n::tr("connect.devices.none"));
          return;
        }
        for (const PairedRow &row : paired) {
          std::string title =
              row.label.empty()
                  ? std::string(toolbox_i18n::tr("connect.devices.browser"))
                  : row.label;
          if (!row.ip.empty())
            title += " (" + row.ip + ")";
          const std::string expires = expiry_text(row.expires_in);
          group.button("id_connect_device_revoke_" + row.id, title, expires,
                       std::nullopt, kDeviceRevokeIcon, ps5ui::Style::None,
                       toolbox_i18n::tr("connect.devices.confirm"),
                       toolbox_i18n::confirm_phrase());
        }
        group.button("id_connect_devices_revoke_all",
                     toolbox_i18n::tr("connect.devices.revoke_all"),
                     std::nullopt, std::nullopt, std::nullopt,
                     ps5ui::Style::None,
                     toolbox_i18n::tr("connect.devices.revoke_all.confirm"),
                     toolbox_i18n::confirm_phrase());
      },
      devices_state, online ? kDevicesOnlineIcon : kDevicesOfflineIcon);
  page.group(
      "id_connect_discord", toolbox_i18n::tr("connect.discord.group"),
      [&hidden](ps5ui::Group &group) {
        group.toggle("id_discord_presence",
                     toolbox_i18n::tr("connect.discord"),
                     g_settings.discord_presence_enabled,
                     toolbox_i18n::tr("connect.discord.sub"));
        group.list("id_discord_show", toolbox_i18n::tr("connect.discord.show"),
                   [](ps5ui::ListBuilder &L) {
                     L.item("id_discord_show_full",
                            toolbox_i18n::tr("connect.discord.show.full"), "0")
                         .item("id_discord_show_game",
                               toolbox_i18n::tr("connect.discord.show.game"),
                               "1")
                         .item("id_discord_show_minimal",
                               toolbox_i18n::tr("connect.discord.show.minimal"),
                               "2");
                   },
                   toolbox_i18n::tr("connect.discord.show.sub"),
                   std::to_string(g_settings.discord_presence_show));
        group.button(
            "id_discord_hidden", toolbox_i18n::tr("connect.discord.hidden"),
            hidden ? toolbox_i18n::format("connect.discord.hidden.count",
                                          static_cast<int>(hidden))
                   : std::string(
                         toolbox_i18n::tr("connect.discord.hidden.none")),
            std::nullopt, std::nullopt, ps5ui::Style::None,
            hidden ? std::optional<std::string>(
                         toolbox_i18n::tr("connect.discord.hidden.confirm"))
                   : std::nullopt,
            hidden ? std::optional<std::string>(toolbox_i18n::confirm_phrase())
                   : std::nullopt);
      },
      toolbox_i18n::tr("connect.discord.sub"), kDiscordIcon);
  page.group(
      "id_connect_advanced", toolbox_i18n::tr("connect.advanced"),
      [](ps5ui::Group &group) {
        group.text_field("id_connect_port", toolbox_i18n::tr("connect.port"),
                         toolbox_i18n::tr("connect.port.sub"), "number", "4",
                         "5", std::nullopt, std::nullopt, std::nullopt,
                         std::to_string(g_settings.connect_server_port));
        group.text_field("id_connect_hostname",
                         toolbox_i18n::tr("connect.hostname"),
                         toolbox_i18n::tr("connect.hostname.sub"),
                         "basic_latin", "0", "40", std::nullopt, std::nullopt,
                         std::nullopt, g_settings.connect_server_hostname);
      },
      toolbox_i18n::tr("connect.advanced.sub"), kAdvancedIcon);
  xml = page.build();
}

void connect_bind_page(MonoObject *page) {
  if (!page || page == s_page || !mono_gchandle_new)
    return;
  AniketosUI::Reflect::Release(s_page_handle);
  s_page_handle = mono_gchandle_new(page, 1);
  s_page = s_page_handle ? page : nullptr;
}

bool connect_handle_popping(MonoObject *outgoing) {
  if (!outgoing || outgoing != s_page)
    return false;
  stop_poll();
  release_card();
  AniketosUI::Reflect::Release(s_page_handle);
  s_page = nullptr;
  return true;
}

void connect_attach_card(const std::string &id, MonoObject *item) {
  if (id != kCardId || !item)
    return;
  if (item == s_card.item && s_card.root &&
      !AniketosUI::HomeScene::IsDisposed(s_card.root))
    return; /* Reset runs again on scroll: the card is already there */
  if (s_card.root && !AniketosUI::HomeScene::IsDisposed(s_card.root))
    Pui::Remove(s_card.rt, s_card.root);
  release_card();

  s_card.item_handle = mono_gchandle_new ? mono_gchandle_new(item, 1) : 0;
  if (!s_card.item_handle)
    return;
  s_card.item = item;
  MonoClass *widget_class =
      mono_class_from_name(pui_img, "Sce.PlayStation.PUI.UI3", "Widget");
  LOG_INFO("connect: card row item=%p width=%.0f height=%.0f", (void *)item,
           Get<float>(widget_class, item, "Width"),
           Get<float>(widget_class, item, "Height"));
  if (!build_card(item)) {
    if (s_card.root)
      Pui::Remove(s_card.rt, s_card.root);
    release_card();
    return;
  }
  LOG_INFO("connect: card built (%zu widgets, width %.0f)",
           s_card.handles.size(), s_card.width);
  refresh();
}

namespace ConnectPage {

void Tick() {
  poll_trust_all();
  if (!s_card.root || g_ui.active_page != toolbox::Page::Connect)
    return;
  s_wanted_port.store(g_settings.connect_server_port, std::memory_order_relaxed);
  s_qr_ink.store(wanted_ink(), std::memory_order_relaxed);
  if (AniketosUI::HomeScene::IsDisposed(s_card.root)) {
    release_card(); /* the row went away; Reset builds it again */
    return;
  }
  const uint64_t now = now_ms();
  s_last_tick_ms.store(now, std::memory_order_relaxed);
  if (s_alive_generation.load() == 0)
    start_poll(); /* first frame of the card, or back on the page */
  if (!s_devices_refreshed) {
    bool known = false;
    {
      std::lock_guard<std::mutex> lock(s_status_mu);
      known = s_status.devices_known;
    }
    if (known && s_page) {
      s_devices_refreshed = true;
      onion::shellui::settings::refresh(s_page);
    }
  }
  if (now - s_card.last_refresh_ms >= 250) {
    s_card.last_refresh_ms = now;
    refresh();
  }
  animate(now);
}

} // namespace ConnectPage
