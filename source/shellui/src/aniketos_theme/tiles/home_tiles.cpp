/* Copyright (C) 2026 AniketosHEN — native HomeUI tile focus theming. */

#include "aniketos_theme/tiles/home_tiles.hpp"
#include "home_tiles_internal.hpp"

#include "aniketos_shell/core/host_scene.hpp"
#include "aniketos_theme/animation.hpp"
#include "aniketos_theme/color.hpp"
#include "aniketos_theme/customization.hpp"
#include "aniketos_theme/global_theme.hpp"
#include "aniketos_theme/panel_tint.hpp"
#include "aniketos_theme/theme_config.hpp"
#include "aniketos_ui/monotonic_clock.hpp"
#include "aniketos_ui/ui_color.hpp"
#include "external_symbols.hpp"
#include "homeui_top_nav_patch.hpp"
#include "hooked_funcs.hpp"
#include "x5guard/diag.hpp"

#include <onion/detour.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <iterator>
#include <string>
#include <vector>

namespace AniketosTheme::HomeTiles {

MonoClass *s_pui_widget_class = nullptr;
MonoClass *s_focus_settings_class = nullptr;
StringGetter s_get_test_id = nullptr;

namespace {

using AniketosUI::MonotonicMs;
using AniketosUI::NullableUIColor;
using AniketosUI::UIColor;

constexpr const char *kReactNamespace = "ReactNative.Views.UI3.View";
constexpr const char *kTileFocusTestId = "tile-item-focus-layer";
constexpr uint64_t kFrameIntervalMs = 50;
constexpr uint64_t kReassertMs = 1000;
constexpr size_t kMaxTrackedLayers = 1024;

struct NullableFloat {
  uint8_t has_value;
  uint8_t padding[3];
  float value;
};
static_assert(sizeof(NullableFloat) == 8);

using ObjectGetter = MonoObject *(*)(MonoObject *);
using FocusColorSetter = void (*)(MonoObject *, NullableUIColor);
using ThemeColorSetter = void (*)(MonoObject *, UIColor);
using RadiusSetter = void (*)(MonoObject *, NullableFloat);
using OnUpdate = void (*)(MonoObject *);
using SyncRenderParam = void (*)(MonoObject *);
using ManagerSyncRenderParam = void (*)(MonoObject *, MonoObject *);

struct TrackedLayer {
  uint32_t handle = 0; // weak, to the layer's FocusCustomSettings
  bool tile = false;
};

ObjectGetter s_get_focus_settings = nullptr;
FocusColorSetter s_set_focus_image_color = nullptr;
FocusColorSetter s_set_line_color = nullptr;
/* The focus shader's line and area children of a FocusRenderWidget and their
   colour setter: FocusElement.ThemeColor (11.40 on), or
   FocusElementRenderWidgetBase.FilterColor (5.50, where the render widget
   also keeps a Line/AreaFilterColor of its own). */
MonoClassField *s_render_line_element_field = nullptr;
MonoClassField *s_render_area_element_field = nullptr;
ThemeColorSetter s_set_theme_color = nullptr;
ThemeColorSetter s_set_render_line_color = nullptr;
ThemeColorSetter s_set_render_area_color = nullptr;
RadiusSetter s_set_rounded_radius = nullptr;
OnUpdate s_on_update_original = nullptr;
SyncRenderParam s_sync_render_param_original = nullptr;
ManagerSyncRenderParam s_manager_sync_render_param_original = nullptr;
std::vector<TrackedLayer> s_layers;
uint64_t s_animation_started_ms = 0;
AnimationMode s_outline_animation_mode = AnimationMode::Count;
uint64_t s_last_frame_ms = 0;
uint64_t s_last_config_signature = UINT64_MAX;
/* What the layers were last given (setting, colour, corner) and when; a
   layer added since is given it too. */
uint64_t s_applied_look = 0;
uint64_t s_applied_ms = 0;
bool s_layer_added = false;
bool s_last_enabled = false;
bool s_installed = false;

template <typename Fn>
Fn method_thunk(MonoImage *image, MonoClass *klass, const char *name,
                int argc) {
  return reinterpret_cast<Fn>(Get_Address_of_Method(image, klass, name, argc));
}

/* Without background colours (5.50) the outline keeps its own colour. */
bool outline_synced() {
  return g_settings.shell_tiles_outline_sync_background &&
         NativeShellBackground::ColorsSupported();
}

bool outline_enabled() {
  if (!(CustomizationOn() && g_settings.shell_tiles_outline_enabled))
    return false;
  // In synchronized mode, Original PS5 restores Sony's native focus color.
  // Independent mode works even when the custom ShellUI background is off.
  return !outline_synced() || g_settings.shell_background_enabled;
}

ThemeConfig outline_config() {
  return outline_synced()
             ? ConfigFromSettings(g_settings)
             : OutlineConfigFromSettings(g_settings);
}

RGB current_outline_color() {
  const uint64_t now = MonotonicMs();
  if (GlobalTheme::Active())
    return GlobalTheme::Color(now);
  const ThemeConfig config = outline_config();
  if (!s_animation_started_ms ||
      config.animation != s_outline_animation_mode) {
    s_animation_started_ms = now;
    s_outline_animation_mode = config.animation;
  }
  const float elapsed =
      static_cast<float>(now - s_animation_started_ms) / 1000.0f;
  return EvaluateAnimation(config, elapsed).glow;
}

UIColor opaque(RGB color) {
  return {std::clamp(color.r, 0.0f, 1.0f), std::clamp(color.g, 0.0f, 1.0f),
          std::clamp(color.b, 0.0f, 1.0f), 1.0f, 0};
}

void tint_render_widget(MonoObject *render_widget) {
  if (!render_widget || !shellui_hooks_are_ready() || !outline_enabled() ||
      !mono_field_get_value)
    return;

  MonoObject *line = nullptr;
  MonoObject *area = nullptr;
  mono_field_get_value(render_widget, s_render_line_element_field, &line);
  mono_field_get_value(render_widget, s_render_area_element_field, &area);
  if (!line && !area)
    return;

  const UIColor color = opaque(current_outline_color());
  if (s_set_render_line_color)
    s_set_render_line_color(render_widget, color);
  if (s_set_render_area_color)
    s_set_render_area_color(render_widget, color);
  if (line)
    s_set_theme_color(line, color);
  if (area)
    s_set_theme_color(area, color);
}

void sync_render_param_hook(MonoObject *instance) {
  if (s_sync_render_param_original)
    s_sync_render_param_original(instance);
  tint_render_widget(instance);
}

/* 5.50: the manager syncs each render widget */
void manager_sync_render_param_hook(MonoObject *manager,
                                    MonoObject *render_widget) {
  if (s_manager_sync_render_param_original)
    s_manager_sync_render_param_original(manager, render_widget);
  tint_render_widget(render_widget);
}

/* The tile focus outline's corner: the focus frame the HomeUI patch left
   the tiles with (homeui_tile_patch.inc), so the outline also stays Sony's
   when a HomeUI could not be rounded. Before a Home bundle was seen, the
   setting's: the 106px icon's whole-pixel radius scaled to the 168px focus
   frame. */
float focus_radius() {
  const float patched = homeui_tile_focus_radius();
  if (patched >= 0.0f)
    return patched;
  constexpr float kFocusScale = 168.0f / 106.0f;
  const int rounding = TileRoundingPercent();
  const float icon_radius =
      rounding < 0 ? 16.0f : std::round(rounding * 53 / 100.0f);
  return icon_radius * kFocusScale;
}

void apply_radius(MonoObject *settings) {
  if (!settings || !s_set_rounded_radius)
    return;
  const NullableFloat radius{1, {0, 0, 0}, focus_radius()};
  s_set_rounded_radius(settings, radius);
}

// ReactFocusLayer directly derives from Sce.PlayStation.PUI.UI3.FocusLayer,
// so the hooked instance itself is the native PUI Widget.
/* Focus layers update every frame (57 a frame on Home); one seen lately
   was registered already, so only the list-item wash, which is applied on
   every update, runs again. Forgotten every 4096 updates (about a second) so
   a new widget at a reused address is registered soon. */
struct SeenLayer {
  MonoObject *widget;
  bool list_item;
};
SeenLayer s_seen_layers[64];
size_t s_seen_count = 0;
unsigned s_updates_since_forget = 0;

bool seen_lately(MonoObject *widget) {
  if (++s_updates_since_forget >= 4096) {
    s_updates_since_forget = 0;
    s_seen_count = 0;
  }
  for (size_t i = 0; i < s_seen_count; ++i) {
    if (s_seen_layers[i].widget != widget)
      continue;
    if (s_seen_layers[i].list_item) {
      static const std::string kListItem = "fc-list-item-";
      PanelTint::ApplyFocusHierarchy(widget, kListItem);
    }
    return true;
  }
  return false;
}

void register_layer(MonoObject *widget) {
  if (!widget || !s_get_test_id || !s_get_focus_settings ||
      seen_lately(widget))
    return;
  /* most layers carry no test id: those are tracked without a copy */
  MonoString *managed_id = s_get_test_id(widget);
  const std::string test_id =
      managed_id && managed_id->length > 0 ? Mono_to_String(managed_id)
                                           : std::string();
  if (s_seen_count < std::size(s_seen_layers))
    s_seen_layers[s_seen_count++] = {widget,
                                     test_id.rfind("fc-list-item-", 0) == 0};
  SpaceSwitcherLabels::RememberFocusLayer(widget, test_id);
  PanelTint::ApplyFocusHierarchy(widget, test_id);
  MonoObject *settings = s_get_focus_settings(widget);
  SpaceSwitcherLabels::RememberFocusPadding(settings, test_id);
  if (!settings || find_live(s_layers, settings) ||
      s_layers.size() >= kMaxTrackedLayers)
    return;
  const uint32_t handle = weak_handle(settings);
  if (!handle)
    return;
  const bool tile = test_id == kTileFocusTestId;
  s_layers.push_back({handle, tile});
  s_layer_added = true;
  if (tile)
    apply_radius(settings);
  if (s_layers.size() <= 8) {
    LOG_INFO("[SHELL-FOCUS:THEME] tracked test_id='%s' layer=%p count=%zu",
             test_id.c_str(), static_cast<void *>(settings), s_layers.size());
  }
}

void on_update_hook(MonoObject *instance) {
  if (s_on_update_original)
    s_on_update_original(instance);
  if (shellui_hooks_are_ready())
    register_layer(instance);
}

void apply_color(MonoObject *settings, RGB color, bool enabled) {
  if (!settings || !s_set_focus_image_color || !s_set_line_color)
    return;
  NullableUIColor value{};
  if (enabled) {
    value.has_value = 1;
    value.value = opaque(color);
  }
  // FocusImageFilterColor tints the visible animated focus asset.  The
  // separate line filter only affects its thin line component, so both must
  // be updated to recolor the complete Home tile outline.
  s_set_focus_image_color(settings, value);
  s_set_line_color(settings, value);
}

/* The focus shader draws a colour of its own, so its line and area are
   tinted after every sync as well. Without this part the FocusCustomSettings
   tint above still works. */
void install_shader_tint(MonoImage *pui) {
  constexpr const char *kUi3 = "Sce.PlayStation.PUI.UI3";
  MonoClass *render_widget =
      mono_class_from_name(pui, kUi3, "FocusRenderWidget");
  uint64_t sync = 0;
  {
    X5Guard::Diag::Probe probe; /* FocusRenderManager's (5.50) is the fallback */
    sync = Get_Address_of_Method(pui, render_widget, "SyncRenderParam", 0);
  }
  MonoClass *element = nullptr;
  const char *color_setter = "set_ThemeColor";
  const char *line_field = "lineFocusElement";
  const char *area_field = "areaFocusElement";
  void *hook = reinterpret_cast<void *>(&sync_render_param_hook);
  void **original = reinterpret_cast<void **>(&s_sync_render_param_original);
  if (sync) {
    element = mono_class_from_name(pui, kUi3, "FocusElement");
  } else {
    MonoClass *manager = mono_class_from_name(pui, kUi3, "FocusRenderManager");
    sync = Get_Address_of_Method(pui, manager, "SyncRenderParam", 1);
    element = mono_class_from_name(pui, kUi3, "FocusElementRenderWidgetBase");
    color_setter = "set_FilterColor";
    line_field = "lineFocusWidget";
    area_field = "areaFocusWidget";
    hook = reinterpret_cast<void *>(&manager_sync_render_param_hook);
    original =
        reinterpret_cast<void **>(&s_manager_sync_render_param_original);
    s_set_render_line_color = method_thunk<ThemeColorSetter>(
        pui, render_widget, "set_LineFilterColor", 1);
    s_set_render_area_color = method_thunk<ThemeColorSetter>(
        pui, render_widget, "set_AreaFilterColor", 1);
  }
  s_set_theme_color =
      method_thunk<ThemeColorSetter>(pui, element, color_setter, 1);
  if (mono_class_get_field_from_name && render_widget) {
    s_render_line_element_field =
        mono_class_get_field_from_name(render_widget, line_field);
    s_render_area_element_field =
        mono_class_get_field_from_name(render_widget, area_field);
  }
  const bool fields =
      s_render_line_element_field && s_render_area_element_field;
  X5Guard::Diag::Note(X5Guard::Diag::Kind::Field,
                      "UI3.FocusRenderWidget line/area focus fields", fields,
                      std::string("looked for ") + line_field + ", " +
                          area_field);
  const bool installed = sync && s_set_theme_color && fields &&
                         InstallDetour(sync, hook, original);
  LOG_INFO("[HOME-TILES:FOCUS] shader tint=%d sync=0x%llx setter=%s",
           installed ? 1 : 0, static_cast<unsigned long long>(sync),
           color_setter);
  if (!installed)
    X5Guard::Diag::FeatureOff(
        "HomeTiles",
        std::string("focus shader tint off, outline tint stays:") +
            (render_widget ? "" : " FocusRenderWidget") +
            (sync ? "" : " SyncRenderParam") +
            (s_set_theme_color ? "" : std::string(" ") + color_setter) +
            (fields ? "" : std::string(" ") + line_field + "/" + area_field) +
            (sync && s_set_theme_color && fields ? " detour" : ""));
}

} // namespace

void Install(MonoImage *react_pui, MonoImage *pui) {
  if (s_installed)
    return;
  X5Guard::Diag::Scope scope("HomeTiles");
  if (!react_pui || !pui) {
    X5Guard::Diag::FeatureOff("HomeTiles", !pui ? "PUI image not loaded"
                                                : "ReactPUI image not loaded");
    return;
  }
  MonoClass *react_focus_class =
      mono_class_from_name(react_pui, kReactNamespace, "ReactFocusLayer");
  s_pui_widget_class =
      mono_class_from_name(pui, "Sce.PlayStation.PUI.UI3", "Widget");
  s_focus_settings_class = mono_class_from_name(pui, "Sce.PlayStation.PUI.UI3",
                                                "FocusCustomSettings");
  s_get_test_id =
      method_thunk<StringGetter>(pui, s_pui_widget_class, "get_TestId", 0);
  s_get_focus_settings = method_thunk<ObjectGetter>(
      pui, s_pui_widget_class, "get_FocusCustomSettings", 0);
  s_set_focus_image_color = method_thunk<FocusColorSetter>(
      pui, s_focus_settings_class, "set_FocusImageFilterColor", 1);
  s_set_line_color = method_thunk<FocusColorSetter>(
      pui, s_focus_settings_class, "set_LineFilterColor", 1);
  s_set_rounded_radius = method_thunk<RadiusSetter>(
      pui, s_focus_settings_class, "set_RoundedCornerRadius", 1);
  const uint64_t update =
      Get_Address_of_Method(react_pui, react_focus_class, "OnUpdate", 0);
  const bool resolved = react_focus_class && s_pui_widget_class &&
                        s_focus_settings_class && s_get_test_id &&
                        s_get_focus_settings && s_set_focus_image_color &&
                        s_set_line_color && s_set_rounded_radius && update;
  if (!resolved) {
    LOG_ERROR("[HOME-TILES:FOCUS] runtime resolve failed react=%d widget=%d "
              "settings=%d testId=%d getSettings=%d focusColor=%d "
              "lineColor=%d radius=%d update=%d",
              react_focus_class ? 1 : 0, s_pui_widget_class ? 1 : 0,
              s_focus_settings_class ? 1 : 0, s_get_test_id ? 1 : 0,
              s_get_focus_settings ? 1 : 0,
              s_set_focus_image_color ? 1 : 0, s_set_line_color ? 1 : 0,
              s_set_rounded_radius ? 1 : 0, update ? 1 : 0);
    X5Guard::Diag::FeatureOff(
        "HomeTiles",
        std::string("focus members missing:") +
            (react_focus_class ? "" : " ReactFocusLayer") +
            (s_pui_widget_class ? "" : " UI3.Widget") +
            (s_focus_settings_class ? "" : " FocusCustomSettings") +
            (s_get_test_id ? "" : " get_TestId") +
            (s_get_focus_settings ? "" : " get_FocusCustomSettings") +
            (s_set_focus_image_color ? "" : " set_FocusImageFilterColor") +
            (s_set_line_color ? "" : " set_LineFilterColor") +
            (s_set_rounded_radius ? "" : " set_RoundedCornerRadius") +
            (update ? "" : " ReactFocusLayer.OnUpdate"));
    return;
  }
  s_installed =
      InstallDetour(update, reinterpret_cast<void *>(&on_update_hook),
                    reinterpret_cast<void **>(&s_on_update_original));
  LOG_INFO("[HOME-TILES:FOCUS] hooks update=%d update_addr=0x%llx",
           s_installed ? 1 : 0, static_cast<unsigned long long>(update));
  if (!s_installed) {
    X5Guard::Diag::FeatureOff("HomeTiles",
                              "detour not installed: ReactFocusLayer.OnUpdate");
    return;
  }
  install_shader_tint(pui);
}

void Tick() {
  if (!s_installed || s_layers.empty())
    return;
  const uint64_t now = MonotonicMs();
  if (s_last_frame_ms && now - s_last_frame_ms < kFrameIntervalMs)
    return;
  s_last_frame_ms = now;
  const bool enabled = outline_enabled();
  if (!enabled && !s_last_enabled)
    return;
  /* no outline is seen while a game has the screen */
  if (AniketosShell::CurrentFocusLayer() == AniketosShell::FocusLayer::Game)
    return;

  uint64_t signature = 1469598103934665603ULL;
  const ThemeConfig config = outline_config();
  const bool synced = outline_synced();
  const int preset = static_cast<int>(config.preset);
  const int animation = static_cast<int>(config.animation);
  const int speed =
      static_cast<int>(std::lround(config.animation_speed * 100.0f));
  const int red = static_cast<int>(std::lround(config.glow.r * 255.0f));
  const int green = static_cast<int>(std::lround(config.glow.g * 255.0f));
  const int blue = static_cast<int>(std::lround(config.glow.b * 255.0f));
  const int signature_values[] = {
      enabled ? 1 : 0, synced ? 1 : 0, preset, animation,
      speed,           red,            green,  blue,
  };
  for (int value : signature_values) {
    signature ^= static_cast<uint32_t>(value);
    signature *= 1099511628211ULL;
  }
  if (signature != s_last_config_signature) {
    LOG_INFO("[HOME-TILES:COLOR] enabled=%d source=%s "
             "preset=%d animation=%d speed=%d rgb=(%d,%d,%d) "
             "phase=shader-sync layers=%zu",
             enabled ? 1 : 0,
             synced ? "shell-background" : "independent-outline", preset,
             animation, speed, red, green, blue, s_layers.size());
    s_last_config_signature = signature;
  }
  const RGB color = current_outline_color();
  /* The layers are written when the setting, the colour (to the byte) or the
     corner changed or a layer was added, and once a second besides in case
     anything else wrote them. */
  uint64_t look = signature;
  for (const uint32_t value :
       {RGBBytes(color),
        static_cast<uint32_t>(std::lround(focus_radius() * 1000.0f))}) {
    look ^= value;
    look *= 1099511628211ULL;
  }
  if (look == s_applied_look && !s_layer_added &&
      now - s_applied_ms < kReassertMs)
    return;
  s_applied_look = look;
  s_applied_ms = now;
  s_layer_added = false;
  visit_live(s_layers, [&](const TrackedLayer &layer, MonoObject *settings) {
    if (layer.tile)
      apply_radius(settings);
    apply_color(settings, color, enabled);
    return false;
  });
  s_last_enabled = enabled;
}

} // namespace AniketosTheme::HomeTiles
