/* Toolbox > HEN Update Manager & Launcher.
 *
 * Two cards, drawn from our own UI3 widgets in the language of Connect from
 * PC & Phone: the HEN update card (installed/latest version, status, last
 * check, live download progress, release summary) and, under it, the
 * Aniketos HEN & Y2JB Launcher card (eligibility, installed version, last
 * check and install progress). The native rows under each card start the
 * jobs: Download / Latest release / Update options under the first, Install
 * (or Run again) under the second.
 *
 * The tiles use pictures, not UI3 glyphs: the classic round Aniketos icon for
 * HEN and the Y2JB launcher emblem for the launcher, so they look the same on
 * every firmware. A small dot on each plate follows the card's state.
 *
 * Threads: util is polled once a second while the page is open, on a worker
 * thread; the UI thread copies that snapshot (try_lock) and writes widgets.
 */

#include "update_card.hpp"

#include "external_symbols.hpp"
#include "hooked_funcs.hpp"
#include "ipc.hpp"
#include "onion_cjson.hpp"
#include "ps5_settings_ui.hpp"
#include "settings_page_refresh.hpp"
#include "shellui_state.hpp"
#include "toolbox_i18n.hpp"
#include "aniketos_ui/home_scene.hpp"
#include "aniketos_ui/mono_property_cache.hpp"
#include "aniketos_shell/core/embedded_assets.hpp"
#include "aniketos_ui/mono_reflect.hpp"
#include "aniketos_ui/pui_primitives.hpp"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <ctime>
#include <mutex>
#include <pthread.h>
#include <string>
#include <unistd.h>
#include <utility>
#include <vector>

namespace {

namespace Pui = AniketosUI::Pui;
using AniketosUI::Color;
using AniketosUI::MonoPropertyCache::Get;
using AniketosUI::MonoPropertyCache::Set;
using AniketosUI::MonoPropertyCache::SetInvoke;

constexpr float kUpdateHeight = 440.0f;
constexpr float kLauncherHeight = 290.0f;
constexpr float kFallbackWidth = 1312.0f;
constexpr int kUnreachableAfter = 3;

struct Status {
  bool known = false;
  bool unreachable = false;
  std::string state;
  std::string phase;
  std::string error;
  std::string version;
  std::string installed;
  std::string summary;
  std::string channel;
  int progress = -1;
  long long checked_at = 0;
  std::uint64_t size = 0;
  bool newer = false;
  bool downloaded = false;

  bool launcher_known = false;
  bool launcher_supported = true;
  bool launcher_youtube = true;
  std::string launcher_state;
  std::string launcher_phase;
  std::string launcher_error;
  std::string launcher_version;
  std::string launcher_installed;
  int launcher_progress = -1;
  std::uint64_t launcher_size = 0;
};

std::mutex s_status_mu;
Status s_status;
std::atomic<uint64_t> s_generation{0};
std::atomic<uint64_t> s_alive_generation{0};
std::atomic<uint64_t> s_last_tick_ms{0};
std::atomic<uint64_t> s_last_refresh_ms{0};
constexpr uint64_t kIdleStopMs = 5000;

uint64_t now_ms() {
  timespec ts{};
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return static_cast<uint64_t>(ts.tv_sec) * 1000u +
         static_cast<uint64_t>(ts.tv_nsec / 1000000);
}

bool generation_current(uint64_t generation) {
  return s_generation.load(std::memory_order_acquire) == generation &&
         now_ms() - s_last_tick_ms.load(std::memory_order_relaxed) < kIdleStopMs;
}

std::string format_time(long long stamp) {
  if (stamp <= 0)
    return {};
  struct tm value {};
  const time_t raw = static_cast<time_t>(stamp);
  localtime_r(&raw, &value);
  char text[32] = {};
  std::snprintf(text, sizeof(text), "%04d-%02d-%02d %02d:%02d",
                value.tm_year + 1900, value.tm_mon + 1, value.tm_mday,
                value.tm_hour, value.tm_min);
  return text;
}

std::string update_error_text(const std::string &error) {
  static const char *const kKnown[] = {
      "network", "protocol", "tls",      "clock",     "hash",
      "signature", "unsigned", "elf",    "io",        "space",
      "busy",    "rejected", "cancelled", "not_found"};
  for (const char *key : kKnown) {
    if (error == key)
      return toolbox_i18n::tr((std::string("hen_update.error.") + key).c_str());
  }
  return toolbox_i18n::tr("hen_update.error.unknown");
}

std::string launcher_error_text(const std::string &error) {
  if (error == "launch")
    return toolbox_i18n::tr("launcher.error.launch");
  if (error == "unsupported")
    return toolbox_i18n::tr("launcher.unsupported");
  if (error == "no_youtube")
    return toolbox_i18n::tr("launcher.no_youtube");
  if (error == "busy")
    return toolbox_i18n::tr("notify.launcher.busy");
  return update_error_text(error);
}

std::string launcher_phase_text(const std::string &phase) {
  if (phase == "download")
    return toolbox_i18n::tr("launcher.phase.download");
  if (phase == "verify")
    return toolbox_i18n::tr("launcher.phase.verify");
  if (phase == "save")
    return toolbox_i18n::tr("launcher.phase.save");
  if (phase == "run")
    return toolbox_i18n::tr("launcher.phase.run");
  if (phase == "check")
    return toolbox_i18n::tr("launcher.phase.check");
  return toolbox_i18n::tr("launcher.phase.start");
}

std::string last_check_text(const Status &s) {
  return s.checked_at
             ? toolbox_i18n::format("hen_update.card.last_check_fmt",
                                    format_time(s.checked_at).c_str())
             : toolbox_i18n::tr("hen_update.card.never");
}

// The release summary can be a long paragraph: keep it inside the card.
std::string shortened(const std::string &text, std::size_t maximum) {
  if (text.size() <= maximum)
    return text;
  std::size_t at = text.rfind(' ', maximum);
  if (at == std::string::npos)
    at = maximum;
  return text.substr(0, at) + "…";
}

void parse_update(const std::string &json, Status *next) {
  onion_cjson::Root root(json);
  if (!root || !cJSON_IsObject(root.get()))
    return;
  next->known = true;
  next->state = onion_cjson::string_item(root.get(), "state", "idle");
  next->phase = onion_cjson::string_item(root.get(), "phase", "");
  next->error = onion_cjson::string_item(root.get(), "error", "");
  next->version = onion_cjson::string_item(root.get(), "version", "");
  next->installed = onion_cjson::string_item(root.get(), "installed", "");
  next->summary = onion_cjson::string_item(root.get(), "summary", "");
  next->channel = onion_cjson::string_item(root.get(), "channel", "");
  next->progress = onion_cjson::int_item(root.get(), "progress", -1);
  next->checked_at = static_cast<long long>(
      onion_cjson::int_item(root.get(), "checked_at", 0));
  next->size = static_cast<std::uint64_t>(
      onion_cjson::int_item(root.get(), "size", 0));
  next->newer = onion_cjson::bool_item(root.get(), "newer");
  next->downloaded = onion_cjson::bool_item(root.get(), "downloaded");
}

void parse_launcher(const std::string &json, Status *next) {
  onion_cjson::Root root(json);
  if (!root || !cJSON_IsObject(root.get()))
    return;
  next->launcher_known = true;
  next->launcher_supported =
      onion_cjson::bool_item(root.get(), "supported", true);
  next->launcher_youtube = onion_cjson::bool_item(root.get(), "youtube", true);
  next->launcher_state =
      onion_cjson::string_item(root.get(), "state", "idle");
  next->launcher_phase =
      onion_cjson::string_item(root.get(), "phase", "");
  next->launcher_error =
      onion_cjson::string_item(root.get(), "error", "");
  next->launcher_version =
      onion_cjson::string_item(root.get(), "version", "");
  next->launcher_installed =
      onion_cjson::string_item(root.get(), "installed", "");
  next->launcher_progress =
      onion_cjson::int_item(root.get(), "progress", -1);
  next->launcher_size = static_cast<std::uint64_t>(
      onion_cjson::int_item(root.get(), "size", 0));
}

void *poll_worker(void *raw) {
  const uint64_t generation =
      static_cast<uint64_t>(reinterpret_cast<uintptr_t>(raw));
  IPC_Client &ipc = IPC_Client::getInstance(true);
  int failures = 0;
  while (generation_current(generation)) {
    Status next;
    {
      std::lock_guard<std::mutex> lock(s_status_mu);
      next = s_status;
    }
    next.unreachable = false;
    std::string json;
    if (ipc.UpdateStatus(json)) {
      failures = 0;
      parse_update(json, &next);
    } else {
      ++failures;
      next.unreachable = failures >= kUnreachableAfter;
    }
    std::string launcher_json;
    if (ipc.LauncherStatus(launcher_json))
      parse_launcher(launcher_json, &next);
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
  s_last_tick_ms.store(now_ms(), std::memory_order_relaxed);
  s_alive_generation.store(generation);
  pthread_t thread;
  if (pthread_create(&thread, nullptr, poll_worker,
                     reinterpret_cast<void *>(
                         static_cast<uintptr_t>(generation))) == 0) {
    pthread_detach(thread);
  } else {
    s_alive_generation.store(0);
    LOG_ERROR("update card: status thread not started");
  }
}

void stop_poll() { s_generation.fetch_add(1, std::memory_order_acq_rel); }

/* ---- widgets ------------------------------------------------------------- */

constexpr Color rgb(uint32_t hex, float alpha = 1.0f) {
  return {((hex >> 16) & 0xff) / 255.0f, ((hex >> 8) & 0xff) / 255.0f,
          (hex & 0xff) / 255.0f, alpha};
}

constexpr Color kWhite = rgb(0xFFFFFF);
constexpr Color kGreen = rgb(0x2ECC71);
constexpr Color kAmber = rgb(0xF5B841);
constexpr Color kRed = rgb(0xE5484D);
constexpr Color kGrey = rgb(0x8A8F98);

struct Card {
  uint32_t item_handle = 0;
  MonoObject *item = nullptr;
  std::vector<uint32_t> handles;
  Pui::Runtime rt;
  MonoObject *root = nullptr;
  MonoObject *tile = nullptr;
  MonoObject *tile_image = nullptr;
  MonoObject *tile_dot = nullptr;
  MonoObject *heading = nullptr;
  MonoObject *status = nullptr;
  MonoObject *dot = nullptr;
  MonoObject *last = nullptr;
  MonoObject *track = nullptr;
  MonoObject *fill = nullptr;
  MonoObject *percent = nullptr;
  MonoObject *phase = nullptr;
  MonoObject *version = nullptr; /* HEN card */
  MonoObject *latest = nullptr;
  MonoObject *note = nullptr;
  MonoObject *detail = nullptr; /* launcher card */
  float width = 0.0f;
  bool pulse = false;
  uint64_t last_frame_ms = 0;
};

Card s_update;
Card s_launcher;
uint32_t s_page_handle = 0;
MonoObject *s_page = nullptr;
std::string s_rows_signature;

bool retain_widget(MonoObject *object, void *context) {
  if (!object || !mono_gchandle_new)
    return false;
  const uint32_t handle = mono_gchandle_new(object, /*pinned=*/1);
  if (!handle)
    return false;
  static_cast<std::vector<uint32_t> *>(context)->push_back(handle);
  return true;
}

bool ui3_runtime(Card &card) {
  if (!Pui::Resolve(card.rt, pui_img, retain_widget, &card.handles))
    return false;
  constexpr const char *kUI3 = "Sce.PlayStation.PUI.UI3";
  card.rt.widget = mono_class_from_name(pui_img, kUI3, "Widget");
  card.rt.panel = mono_class_from_name(pui_img, kUI3, "Panel");
  card.rt.label = mono_class_from_name(pui_img, kUI3, "Label");
  card.rt.image_box = mono_class_from_name(pui_img, kUI3, "ImageBox");
  return card.rt.widget && card.rt.panel && card.rt.label &&
         card.rt.image_box;
}

MonoObject *font(int size, int weight) {
  struct Entry {
    int size, weight;
    uint32_t handle;
  };
  static Entry fonts[16];
  static int count = 0;
  for (int i = 0; i < count; ++i)
    if (fonts[i].size == size && fonts[i].weight == weight)
      return AniketosUI::Reflect::Target(fonts[i].handle);
  MonoObject *made = CreateUIFont(size, 0, weight);
  if (!made || !mono_gchandle_new || count == 16)
    return made;
  fonts[count] = {size, weight, mono_gchandle_new(made, /*pinned=*/1)};
  return AniketosUI::Reflect::Target(fonts[count++].handle);
}

MonoObject *panel(Card &card, const char *name, Color fill, float radius) {
  MonoObject *p = Pui::CreatePanel(card.rt, card.root, name);
  if (!p)
    return nullptr;
  Pui::PanelColor(card.rt, p, fill);
  if (radius > 0.0f)
    Set(card.rt.panel, p, "BorderRadius", radius);
  return p;
}

MonoObject *image(Card &card, const char *name, const char *path) {
  MonoObject *img = Pui::CreateSystemImage(card.rt, card.root, name, "");
  if (!img)
    return nullptr;
  Pui::Adopt(img);
  if (path && path[0])
    Pui::LoadSystemImage(card.rt, img, path);
  return img;
}

MonoObject *label(Card &card, const char *name, int size, int weight,
                  Color color, int horizontal = 0, int lines = 1) {
  MonoObject *l =
      Pui::CreateLabel(card.rt, card.root, name, horizontal, lines);
  if (!l)
    return nullptr;
  if (MonoObject *f = font(size, weight))
    SetInvoke(card.rt.label, l, "Font", f);
  Set(card.rt.label, l, "RenderSync", true);
  Pui::SetColor(card.rt.label, l, "TextColor", color);
  return l;
}

void set_opacity(Card &card, MonoObject *object, float opacity) {
  if (object)
    Set(card.rt.widget, object, "Opacity", opacity);
}

void release_card(Card &card) {
  for (uint32_t &handle : card.handles) {
    if (MonoObject *object = AniketosUI::Reflect::Target(handle)) {
      Pui::Forget(object);
      Pui::Disown(object);
    }
    AniketosUI::Reflect::Release(handle);
  }
  AniketosUI::Reflect::Release(card.item_handle);
  card = {};
}

/* ---- geometry ------------------------------------------------------------ */

constexpr float kUTileX = 40.0f, kUTileY = 40.0f, kUTile = 240.0f;
constexpr float kUColX = 320.0f;
constexpr float kLTileX = 40.0f, kLTileY = 40.0f, kLTile = 160.0f;
constexpr float kLColX = 240.0f;

void layout_update(Card &c, float w) {
  const Pui::Runtime &rt = c.rt;
  c.width = w;
  const float col = w - kUColX - 40.0f;
  Pui::PanelGeometry(rt, c.root, 0, 0, w, kUpdateHeight);
  Pui::PanelGeometry(rt, c.tile, kUTileX, kUTileY, kUTile, kUTile);
  Pui::ImageGeometry(rt, c.tile_image, kUTileX + 20, kUTileY + 20, 200, 200);
  Pui::PanelGeometry(rt, c.tile_dot, kUTileX + kUTile - 26, kUTileY + 14, 14,
                     14);
  Pui::LabelGeometry(rt, c.heading, kUColX, 38, col, 36);
  Pui::LabelGeometry(rt, c.version, kUColX, 72, col, 60);
  Pui::LabelGeometry(rt, c.latest, kUColX, 132, col, 34);
  Pui::PanelGeometry(rt, c.dot, kUColX + 2, 184, 12, 12);
  Pui::LabelGeometry(rt, c.status, kUColX + 26, 172, col - 26, 36);
  Pui::PanelGeometry(rt, c.track, kUColX, 220, col, 10);
  Pui::LabelGeometry(rt, c.percent, kUColX, 240, col, 28);
  Pui::LabelGeometry(rt, c.phase, kUColX, 270, col, 28);
  Pui::LabelGeometry(rt, c.last, kUColX, 298, col, 26);
  Pui::LabelGeometry(rt, c.note, kUColX, 326, col, 96);
}

void layout_launcher(Card &c, float w) {
  const Pui::Runtime &rt = c.rt;
  c.width = w;
  const float col = w - kLColX - 40.0f;
  Pui::PanelGeometry(rt, c.root, 0, 0, w, kLauncherHeight);
  Pui::PanelGeometry(rt, c.tile, kLTileX, kLTileY, kLTile, kLTile);
  Pui::ImageGeometry(rt, c.tile_image, kLTileX, kLTileY, kLTile, kLTile);
  Pui::PanelGeometry(rt, c.tile_dot, kLTileX + kLTile - 26, kLTileY + 14, 14,
                     14);
  Pui::LabelGeometry(rt, c.heading, kLColX, 38, col, 36);
  Pui::PanelGeometry(rt, c.dot, kLColX + 2, 92, 12, 12);
  Pui::LabelGeometry(rt, c.status, kLColX + 26, 80, col - 26, 34);
  Pui::LabelGeometry(rt, c.detail, kLColX, 120, col, 28);
  Pui::LabelGeometry(rt, c.last, kLColX, 150, col, 26);
  Pui::PanelGeometry(rt, c.track, kLColX, 182, col, 8);
  Pui::LabelGeometry(rt, c.percent, kLColX, 196, col, 24);
  Pui::LabelGeometry(rt, c.phase, kLColX, 222, col, 28);
}

float item_width(Card &c, MonoObject *item) {
  const float w = Get<float>(c.rt.widget, item, "Width");
  return w >= 900.0f && w <= 4000.0f ? w : kFallbackWidth;
}

bool build_update_card(Card &c, MonoObject *item) {
  if (!ui3_runtime(c)) {
    LOG_ERROR("update card: PUI UI3 classes not found");
    return false;
  }
  const Pui::Runtime &rt = c.rt;
  c.root = Pui::CreatePanel(rt, item, "id_update_card_root");
  if (!c.root)
    return false;
  c.tile = panel(c, "id_update_tile", kWhite, 12.0f);
  c.tile_image = image(c, "id_update_tile_image", AniketosIconPath());
  c.tile_dot = panel(c, "id_update_tile_dot", kGrey, 7.0f);
  c.heading = label(c, "id_update_heading", 26, 400, rgb(0xFFFFFF, 0.6f));
  c.version = label(c, "id_update_version", 48, 400, kWhite);
  c.latest = label(c, "id_update_latest", 24, 400, rgb(0xFFFFFF, 0.55f));
  c.dot = panel(c, "id_update_dot", kGrey, 6.0f);
  c.status = label(c, "id_update_status", 26, 400, rgb(0xFFFFFF, 0.85f));
  c.track = panel(c, "id_update_track", rgb(0xFFFFFF, 0.14f), 5.0f);
  c.fill = panel(c, "id_update_fill", kWhite, 5.0f);
  c.percent = label(c, "id_update_percent", 22, 400, rgb(0xFFFFFF, 0.85f));
  c.phase = label(c, "id_update_phase", 20, 400, rgb(0xFFFFFF, 0.5f));
  c.last = label(c, "id_update_last", 20, 400, rgb(0xFFFFFF, 0.45f));
  c.note = label(c, "id_update_note", 20, 400, rgb(0xFFFFFF, 0.55f), 0, 4);
  if (!c.tile || !c.tile_image || !c.version || !c.status || !c.dot ||
      !c.note) {
    LOG_ERROR("update card: widgets not made");
    return false;
  }
  Pui::LabelText(rt, c.heading, toolbox_i18n::tr("hen_update.title"));
  layout_update(c, item_width(c, item));
  set_opacity(c, c.track, 0.0f);
  set_opacity(c, c.fill, 0.0f);
  set_opacity(c, c.percent, 0.0f);
  set_opacity(c, c.phase, 0.0f);
  set_opacity(c, c.note, 0.0f);
  return true;
}

bool build_launcher_card(Card &c, MonoObject *item) {
  if (!ui3_runtime(c)) {
    LOG_ERROR("launcher card: PUI UI3 classes not found");
    return false;
  }
  const Pui::Runtime &rt = c.rt;
  c.root = Pui::CreatePanel(rt, item, "id_launcher_card_root");
  if (!c.root)
    return false;
  c.tile = panel(c, "id_launcher_tile", rgb(0x0B0B0B), 12.0f);
  c.tile_image =
      image(c, "id_launcher_tile_image", LauncherIconPath());
  c.tile_dot = panel(c, "id_launcher_tile_dot", kGrey, 7.0f);
  c.heading = label(c, "id_launcher_heading", 26, 400, rgb(0xFFFFFF, 0.85f));
  c.dot = panel(c, "id_launcher_dot", kGrey, 6.0f);
  c.status = label(c, "id_launcher_status", 24, 400, rgb(0xFFFFFF, 0.7f));
  c.detail =
      label(c, "id_launcher_detail", 22, 400, rgb(0xFFFFFF, 0.55f));
  c.last = label(c, "id_launcher_last", 20, 400, rgb(0xFFFFFF, 0.45f));
  c.track = panel(c, "id_launcher_track", rgb(0xFFFFFF, 0.14f), 4.0f);
  c.fill = panel(c, "id_launcher_fill", kWhite, 4.0f);
  c.percent = label(c, "id_launcher_percent", 20, 400,
                    rgb(0xFFFFFF, 0.7f));
  c.phase = label(c, "id_launcher_phase", 20, 400, rgb(0xFFFFFF, 0.5f));
  if (!c.tile || !c.tile_image || !c.status || !c.dot || !c.detail) {
    LOG_ERROR("launcher card: widgets not made");
    return false;
  }
  Pui::LabelText(rt, c.heading, toolbox_i18n::tr("launcher.section"));
  layout_launcher(c, item_width(c, item));
  set_opacity(c, c.track, 0.0f);
  set_opacity(c, c.fill, 0.0f);
  set_opacity(c, c.percent, 0.0f);
  set_opacity(c, c.phase, 0.0f);
  return true;
}

/* ---- views --------------------------------------------------------------- */

struct UpdateView {
  Color dot = kGrey;
  bool pulse = false;
  std::string status;
  std::string version;
  std::string latest;
  std::string phase;
  std::string note;
  std::string last;
  float progress = -1.0f;
  bool show_progress = false;
};

UpdateView update_view(const Status &s) {
  UpdateView v;
  v.version = s.installed;
  v.last = last_check_text(s);
  v.latest = s.version.empty()
                 ? toolbox_i18n::tr("hen_update.card.latest_none")
                 : toolbox_i18n::format("hen_update.card.latest_fmt",
                                        s.version.c_str());
  if (s.unreachable) {
    v.dot = kRed;
    v.status = toolbox_i18n::tr("hen_update.card.unreachable");
    v.latest = toolbox_i18n::tr("hen_update.card.latest_none");
    return v;
  }
  if (!s.known) {
    v.dot = kAmber;
    v.pulse = true;
    v.status = toolbox_i18n::tr("hen_update.card.loading");
    v.latest = toolbox_i18n::tr("hen_update.card.latest_none");
    return v;
  }
  if (s.state == "running") {
    v.dot = kAmber;
    v.pulse = true;
    if (s.phase == "download") {
      v.status = toolbox_i18n::tr("hen_update.card.downloading");
      v.phase = toolbox_i18n::tr("hen_update.phase.download");
      v.progress = static_cast<float>(std::clamp(s.progress, 0, 100)) / 100.0f;
      v.show_progress = true;
    } else if (s.phase == "verify") {
      v.status = toolbox_i18n::tr("hen_update.card.verifying");
      v.phase = toolbox_i18n::tr("hen_update.phase.verify");
      v.progress = 1.0f;
      v.show_progress = true;
    } else if (s.phase == "save") {
      v.status = toolbox_i18n::tr("hen_update.card.saving");
      v.phase = toolbox_i18n::tr("hen_update.phase.save");
      v.progress = 1.0f;
      v.show_progress = true;
    } else {
      v.status = toolbox_i18n::tr("hen_update.card.checking");
      v.phase = toolbox_i18n::tr("hen_update.phase.check");
    }
    return v;
  }
  if (s.state == "error") {
    v.dot = s.error == "cancelled" ? kGrey : kRed;
    v.status = s.error == "cancelled"
                   ? toolbox_i18n::tr("hen_update.card.cancelled")
                   : toolbox_i18n::tr("hen_update.card.failed");
    if (s.error != "cancelled")
      v.note = update_error_text(s.error);
    return v;
  }
  if (s.downloaded) {
    v.dot = kGreen;
    v.status = toolbox_i18n::tr("hen_update.card.restart");
    v.note = s.summary;
    return v;
  }
  if (s.newer) {
    v.dot = kAmber;
    v.status = toolbox_i18n::tr("hen_update.card.available");
    v.note = s.summary;
    return v;
  }
  if (s.version.empty()) {
    v.dot = kGrey;
    v.status = toolbox_i18n::tr("hen_update.card.never");
    return v;
  }
  v.dot = kGreen;
  v.status = toolbox_i18n::tr("hen_update.card.up_to_date");
  return v;
}

struct LauncherView {
  Color dot = kGrey;
  bool pulse = false;
  std::string status;
  std::string detail;
  std::string last;
  std::string phase;
  std::string percent;
  float progress = -1.0f;
  bool show_progress = false;
};

LauncherView launcher_view(const Status &s) {
  LauncherView v;
  if (!s.launcher_known) {
    v.dot = kGrey;
    v.status = toolbox_i18n::tr("launcher.card.loading");
    v.detail = toolbox_i18n::tr("launcher.install.sub");
    return v;
  }
  if (s.launcher_state == "running") {
    v.dot = kAmber;
    v.pulse = true;
    v.detail = launcher_phase_text(s.launcher_phase);
    if (s.launcher_phase == "download") {
      v.status = toolbox_i18n::tr("launcher.card.downloading");
      v.progress =
          static_cast<float>(std::clamp(s.launcher_progress, 0, 100)) / 100.0f;
      v.show_progress = true;
      if (s.launcher_progress >= 0)
        v.percent = toolbox_i18n::format("hen_update.card.percent_fmt",
                                         s.launcher_progress);
    } else if (s.launcher_phase == "run") {
      v.status = toolbox_i18n::tr("launcher.card.running");
    } else {
      v.status = toolbox_i18n::tr("launcher.card.installing");
    }
    return v;
  }
  if (s.launcher_state == "error") {
    v.dot = kRed;
    v.status = toolbox_i18n::tr("launcher.failed");
    v.detail = s.launcher_error.empty()
                   ? toolbox_i18n::tr("launcher.install.sub")
                   : launcher_error_text(s.launcher_error);
    return v;
  }
  if (!s.launcher_installed.empty()) {
    v.dot = kGreen;
    v.status = toolbox_i18n::format("launcher.installed_fmt",
                                    s.launcher_installed.c_str());
    v.detail = toolbox_i18n::tr("launcher.ok.sub");
    return v;
  }
  if (!s.launcher_supported) {
    v.dot = kRed;
    v.status = toolbox_i18n::tr("launcher.unsupported");
    v.detail = toolbox_i18n::tr("launcher.install.sub");
    return v;
  }
  if (!s.launcher_youtube) {
    v.dot = kRed;
    v.status = toolbox_i18n::tr("launcher.no_youtube");
    v.detail = toolbox_i18n::tr("launcher.install.sub");
    return v;
  }
  v.dot = kAmber;
  v.status = toolbox_i18n::tr("launcher.card.ready");
  v.detail = toolbox_i18n::tr("launcher.install.sub");
  return v;
}

void maybe_refresh_rows(const Status &s) {
  const std::string signature =
      s.state + "|" + s.phase + "|" + s.version + "|" +
      std::to_string(s.newer) + "|" + std::to_string(s.downloaded) + "|" +
      s.launcher_state + "|" + s.launcher_installed;
  if (s_rows_signature.empty()) {
    s_rows_signature = signature;
    return;
  }
  if (signature == s_rows_signature)
    return;
  s_rows_signature = signature;
  if (s_page && s.state != "running" && s.launcher_state != "running")
    onion::shellui::settings::refresh(s_page);
}

void refresh_update(const Status &s, const UpdateView &v) {
  Card &c = s_update;
  if (!c.root)
    return;
  const Pui::Runtime &rt = c.rt;
  const float w = item_width(c, c.item);
  if (std::fabs(w - c.width) > 0.5f)
    layout_update(c, w);
  Pui::LabelText(rt, c.version, v.version);
  Pui::LabelText(rt, c.latest, v.latest);
  Pui::LabelText(rt, c.status, v.status);
  Pui::LabelText(rt, c.last, v.last);
  Pui::PanelColor(rt, c.dot, v.dot);
  Pui::PanelColor(rt, c.tile_dot, v.dot);

  const float col = c.width - kUColX - 40.0f;
  if (v.show_progress) {
    set_opacity(c, c.track, 1.0f);
    set_opacity(c, c.fill, 1.0f);
    set_opacity(c, c.percent, 1.0f);
    set_opacity(c, c.phase, v.phase.empty() ? 0.0f : 1.0f);
    const float visible = std::clamp(v.progress, 0.0f, 1.0f);
    Pui::PanelGeometry(rt, c.fill, kUColX, 220,
                       std::max(0.0f, col * visible), 10);
    const int percent =
        v.progress >= 0.0f ? static_cast<int>(std::lround(v.progress * 100.0f))
                           : -1;
    std::string text;
    if (percent >= 0) {
      const double done = static_cast<double>(s.size) * visible /
                          (1024.0 * 1024.0);
      const double total =
          static_cast<double>(s.size) / (1024.0 * 1024.0);
      text = toolbox_i18n::format("hen_update.card.progress_fmt", percent, done,
                                  total);
    } else {
      text = toolbox_i18n::tr("hen_update.progress.waiting");
    }
    Pui::LabelText(rt, c.percent, text);
    Pui::LabelText(rt, c.phase, v.phase);
  } else {
    set_opacity(c, c.track, 0.0f);
    set_opacity(c, c.fill, 0.0f);
    set_opacity(c, c.percent, 0.0f);
    set_opacity(c, c.phase, 0.0f);
    Pui::LabelText(rt, c.percent, "");
    Pui::LabelText(rt, c.phase, "");
  }
  Pui::LabelText(rt, c.note, shortened(v.note, 260));
  set_opacity(c, c.note, v.note.empty() ? 0.0f : 1.0f);
  c.pulse = v.pulse;
}

void refresh_launcher(const Status &s, const LauncherView &v) {
  Card &c = s_launcher;
  if (!c.root)
    return;
  const Pui::Runtime &rt = c.rt;
  const float w = item_width(c, c.item);
  if (std::fabs(w - c.width) > 0.5f)
    layout_launcher(c, w);
  Pui::LabelText(rt, c.status, v.status);
  Pui::LabelText(rt, c.detail, v.detail);
  Pui::LabelText(rt, c.last, v.last);
  Pui::PanelColor(rt, c.dot, v.dot);
  Pui::PanelColor(rt, c.tile_dot, v.dot);

  const float col = c.width - kLColX - 40.0f;
  if (v.show_progress) {
    set_opacity(c, c.track, 1.0f);
    set_opacity(c, c.fill, 1.0f);
    set_opacity(c, c.percent, 1.0f);
    set_opacity(c, c.phase, v.phase.empty() ? 0.0f : 1.0f);
    const float visible = std::clamp(v.progress, 0.0f, 1.0f);
    Pui::PanelGeometry(rt, c.fill, kLColX, 182,
                       std::max(0.0f, col * visible), 8);
    Pui::LabelText(rt, c.percent, v.percent);
    Pui::LabelText(rt, c.phase, v.phase);
  } else {
    set_opacity(c, c.track, 0.0f);
    set_opacity(c, c.fill, 0.0f);
    set_opacity(c, c.percent, 0.0f);
    set_opacity(c, c.phase, 0.0f);
    Pui::LabelText(rt, c.percent, "");
    Pui::LabelText(rt, c.phase, "");
  }
  c.pulse = v.pulse;
}

void refresh_cards() {
  Status snapshot;
  {
    std::unique_lock<std::mutex> lock(s_status_mu, std::try_to_lock);
    if (!lock.owns_lock())
      return;
    snapshot = s_status;
  }
  const UpdateView uv = update_view(snapshot);
  const LauncherView lv = launcher_view(snapshot);
  refresh_update(snapshot, uv);
  refresh_launcher(snapshot, lv);
  maybe_refresh_rows(snapshot);
  if (!uv.pulse) {
    if (s_update.dot)
      set_opacity(s_update, s_update.dot, 1.0f);
    if (s_update.tile_dot)
      set_opacity(s_update, s_update.tile_dot, 1.0f);
  }
  if (!lv.pulse) {
    if (s_launcher.dot)
      set_opacity(s_launcher, s_launcher.dot, 1.0f);
    if (s_launcher.tile_dot)
      set_opacity(s_launcher, s_launcher.tile_dot, 1.0f);
  }
}

/* Per frame, only while something moves: the status dots breathe. */
void animate(uint64_t now) {
  const bool pulse = s_update.pulse || s_launcher.pulse;
  if (!pulse)
    return;
  const float value =
      0.55f + 0.45f * std::sin(static_cast<float>(now % 1200) / 1200.0f *
                               6.2831853f);
  if (s_update.pulse) {
    set_opacity(s_update, s_update.dot, value);
    set_opacity(s_update, s_update.tile_dot, value);
  }
  if (s_launcher.pulse) {
    set_opacity(s_launcher, s_launcher.dot, value);
    set_opacity(s_launcher, s_launcher.tile_dot, value);
  }
}

void attach_card(Card &card, bool update, MonoObject *item) {
  if (item == card.item && card.root &&
      !AniketosUI::HomeScene::IsDisposed(card.root))
    return;
  if (card.root && !AniketosUI::HomeScene::IsDisposed(card.root))
    Pui::Remove(card.rt, card.root);
  release_card(card);

  card.item_handle = mono_gchandle_new ? mono_gchandle_new(item, 1) : 0;
  if (!card.item_handle)
    return;
  card.item = item;
  if (!(update ? build_update_card(card, item)
               : build_launcher_card(card, item))) {
    if (card.root)
      Pui::Remove(card.rt, card.root);
    release_card(card);
    return;
  }
  refresh_cards();
}

} // namespace

void update_bind_page(MonoObject *page) {
  if (!page || page == s_page || !mono_gchandle_new)
    return;
  s_rows_signature.clear(); /* the first paint of a page only seeds it */
  AniketosUI::Reflect::Release(s_page_handle);
  s_page_handle = mono_gchandle_new(page, 1);
  s_page = s_page_handle ? page : nullptr;
}

bool update_handle_popping(MonoObject *outgoing) {
  if (!outgoing || outgoing != s_page)
    return false;
  stop_poll();
  release_card(s_update);
  release_card(s_launcher);
  s_rows_signature.clear();
  AniketosUI::Reflect::Release(s_page_handle);
  s_page = nullptr;
  return true;
}

void update_attach_card(const std::string &id, MonoObject *item) {
  if (!item)
    return;
  if (id == kUpdateCardId)
    attach_card(s_update, true, item);
  else if (id == kLauncherCardId)
    attach_card(s_launcher, false, item);
}

namespace UpdateCard {

void Tick() {
  if (g_ui.active_page != toolbox::Page::HenUpdate)
    return;
  if (s_update.root && AniketosUI::HomeScene::IsDisposed(s_update.root))
    release_card(s_update);
  if (s_launcher.root && AniketosUI::HomeScene::IsDisposed(s_launcher.root))
    release_card(s_launcher);
  if (!s_update.root && !s_launcher.root)
    return;
  const uint64_t now = now_ms();
  s_last_tick_ms.store(now, std::memory_order_relaxed);
  if (s_alive_generation.load() == 0)
    start_poll();
  if (now - s_last_refresh_ms.load(std::memory_order_relaxed) >= 250) {
    s_last_refresh_ms.store(now, std::memory_order_relaxed);
    refresh_cards();
  }
  animate(now);
}

} // namespace UpdateCard
