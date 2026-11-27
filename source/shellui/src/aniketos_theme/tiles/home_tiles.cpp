/* Copyright (C) 2026 AniketosHEN — native HomeUI tile focus theming. */
/* Contains code ported from ZhiThemes (https://github.com/itsRealZhi/ZhiThemes),
   Copyright (C) 2026 Zhi (ZhiThemes author), GNU GPL v3 or later, with the
   GPL 7(b) attribution term in docs/licenses/ZhiThemes-NOTICE.txt.
   ZhiThemes by Zhi - modified for AniketosHEN.
   Ported (Themes r2): the frame shape (SyncRenderParam/SyncTransform hooks),
   the shimmer colour table and the shimmer speed hooks, all found by name
   here instead of FW 9.60 field offsets. */

#include "aniketos_theme/tiles/home_tiles.hpp"
#include "home_tiles_internal.hpp"

#include "aniketos_shell/core/host_scene.hpp"
#include "aniketos_theme/animation.hpp"
#include "aniketos_theme/color.hpp"
#include "aniketos_theme/customization.hpp"
#include "aniketos_theme/global_theme.hpp"
#include "aniketos_theme/panel_tint.hpp"
#include "aniketos_theme/theme_config.hpp"
#include "aniketos_theme/themes/theme_look.hpp"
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
#include <cstring>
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
float s_applied_radius = -1.0f;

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
  if (GlobalTheme::OwnsLook())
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

UIColor opaque(RGB color, float alpha = 1.0f) {
  return {std::clamp(color.r, 0.0f, 1.0f), std::clamp(color.g, 0.0f, 1.0f),
          std::clamp(color.b, 0.0f, 1.0f), std::clamp(alpha, 0.0f, 1.0f), 0};
}

/* Themes: what the frame line and its glow are given. Without a theme both
   take the outline colour, opaque, whenever the outline is on (as before).
   A theme can hide either (alpha 0), give the line an opacity and the glow
   a colour of its own (hideFocus, hideGlow, focusLineAlpha,
   focusGlowColorOn). */
struct FocusLook {
  bool line = false, glow = false;
  UIColor line_color{}, glow_color{};
};

FocusLook focus_look(bool outline) {
  const ThemeLook::Extras &theme = ThemeLook::Current();
  FocusLook look;
  const RGB color = outline ? current_outline_color() : RGB{1, 1, 1};
  look.line = outline || theme.hide_focus;
  look.line_color = opaque(
      color, theme.hide_focus ? 0.0f : static_cast<float>(theme.focus_line_alpha));
  look.glow = look.line || theme.hide_glow || theme.glow_on;
  const RGB glow = theme.glow_on ? RGB{theme.glow_r / 255.0f,
                                       theme.glow_g / 255.0f,
                                       theme.glow_b / 255.0f}
                                 : color;
  look.glow_color = opaque(
      glow, theme.hide_focus || theme.hide_glow
                ? 0.0f
                : theme.glow_on ? static_cast<float>(theme.glow_alpha)
                                : look.line_color.a);
  return look;
}

/* ---- Themes r2: the frame's colour table, shape and the way back ----
   Every FocusRenderWidget (one per scene) runs SyncRenderParam and
   SyncTransform once a frame on the UI thread, right before it is drawn:
   what is set after the original ran is what gets rendered. Members are
   found by name on the object's own class (Reflect), never by offset; a
   missing one turns its feature off with one log line. Whatever a frame
   was given is remembered per widget and written back once when nothing
   asks for it any more (Themes off, another theme, outline off: F7). */

namespace Reflect = AniketosUI::Reflect;
namespace Shape = FocusShape;
using Shape::Box;

struct Vec2 {
  float x, y;
};
using SyncTransform = void (*)(MonoObject *);
using ShimmerCalc = Vec2 (*)(double, float, float);
using NoiseCalc = Vec2 (*)(double, float);

/* 11.40 on: FocusRenderWidget.SyncRenderParam is hooked (UI3 elements with
   ThemeColor, ColorTableTexture and the line's shape). 5.50 keeps colours
   only. */
bool s_ui3_frame = false;
MonoImage *s_pui_image = nullptr;
MonoClass *s_render_widget_class = nullptr;
MonoClass *s_focus_manager_class = nullptr;
SyncTransform s_sync_transform_original = nullptr;
ShimmerCalc s_shimmer_original = nullptr;
NoiseCalc s_noise_original = nullptr;
bool s_transform_tried = false;
bool s_speed_tried = false;
double s_shimmer_speed = 1.0;

/* The line's stock pixel thickness, FocusRenderWidget's own constant
   LineThickness read by name; 0 = unknown (the thickness then adds no
   growth). The shader Thickness is read from the first line before any
   write (the widget writes it every frame). */
float s_line_pixel_stock = 0.0f;
float s_line_thickness_stock = -1.0f;

enum class ShapeMembers { Unknown, Ok, Missing };
ShapeMembers s_shape_members = ShapeMembers::Unknown;
bool s_shape_550_logged = false;
uint64_t s_shape_signature = 0;

struct StockColour {
  bool known = false;
  /* Sony's ThemeColor on 11.40 on: white with alpha 0 = "draw the colour
     table" (proven at runtime). Not read back, because a HEN reload would
     read the colour the last HEN left there. */
  UIColor value{1, 1, 1, 0, 0};
};
StockColour s_stock_element;     // FocusElement.ThemeColor / 5.50 FilterColor
StockColour s_stock_widget_line; // 5.50 FocusRenderWidget.LineFilterColor
StockColour s_stock_widget_area; // 5.50 FocusRenderWidget.AreaFilterColor
const char *s_element_colour_getter = "get_ThemeColor";

/* The shimmer colour tables (port of Zhi's apply_color_table): the static
   FocusRenderManager.DefaultColorTable recoloured, made into a texture by
   GenerateColorTableTexture and set on the elements. Held strongly; the
   stock one is FocusRenderManager.ColorTableTexture.Value. */
struct Tables {
  uint64_t signature = 0; // 0 = none wanted
  bool failed = false;
  uint32_t line = 0, area = 0, stock = 0;
  std::vector<uint8_t> stock_entries;
  int entries = 0, entry_size = 0;
};
Tables s_tables;

struct ElementTouch {
  bool coloured = false, hidden = false, table = false;
  bool dirty() const { return coloured || hidden || table; }
};
struct WidgetTouch {
  uint32_t handle = 0; // weak, to the FocusRenderWidget
  ElementTouch line, area;
  bool thickness = false;
  bool clip = false, clip_stock = false;
  bool grown = false;
  float growth = 0;
  Box written, base;
  float line_w = 0, line_h = 0, area_x = 0, area_y = 0;
  bool dirty() const {
    return line.dirty() || area.dirty() || thickness || clip || grown;
  }
};
std::vector<WidgetTouch> s_touched;
constexpr size_t kMaxTouched = 32;
unsigned s_restore_logs = 0;

void erase_touch(MonoObject *widget) {
  for (auto it = s_touched.begin(); it != s_touched.end(); ++it)
    if (Reflect::Target(it->handle) == widget) {
      Reflect::Release(it->handle);
      s_touched.erase(it);
      return;
    }
}

WidgetTouch *touch_of(MonoObject *widget, bool create) {
  WidgetTouch *touch =
      s_touched.empty() ? nullptr : find_live(s_touched, widget);
  if (touch || !create || s_touched.size() >= kMaxTouched)
    return touch;
  const uint32_t handle = weak_handle(widget);
  if (!handle)
    return nullptr;
  s_touched.push_back({});
  s_touched.back().handle = handle;
  return &s_touched.back();
}

void learn(StockColour &stock, MonoObject *object, const char *getter) {
  if (stock.known)
    return;
  stock.known = true;
  MonoObject *boxed = nullptr;
  if (Reflect::Call(object, getter, 0, nullptr, &boxed) && boxed)
    std::memcpy(&stock.value, mono_object_unbox(boxed), sizeof(UIColor));
}

/* A float constant of a class, by name (a C# const lives in the metadata;
   the runtime reads it for a literal field). 0 when it is not there. */
float const_float(MonoClass *klass, const char *name) {
  MonoClassField *field = klass && mono_class_get_field_from_name
                              ? mono_class_get_field_from_name(klass, name)
                              : nullptr;
  char *type = field && mono_field_get_type && mono_type_get_name
                   ? mono_type_get_name(mono_field_get_type(field))
                   : nullptr;
  const bool single = type && std::strcmp(type, "System.Single") == 0;
  if (type && mono_free)
    mono_free(type);
  constexpr uint32_t kStatic = 0x10, kLiteral = 0x40; // FieldAttributes
  const uint32_t flags =
      single && mono_field_get_flags ? mono_field_get_flags(field) : 0;
  MonoVTable *vtable = (flags & (kStatic | kLiteral)) && mono_class_vtable
                           ? mono_class_vtable(mono_domain_get(), klass)
                           : nullptr;
  float value = 0.0f;
  if (vtable && mono_field_static_get_value)
    mono_field_static_get_value(vtable, field, &value);
  return value > 0.0f && value < 100.0f ? value : 0.0f;
}

bool colour_animated(bool outline) {
  if (!outline)
    return false;
  if (GlobalTheme::OwnsLook())
    return GlobalTheme::LookAnimated();
  return outline_config().animation != AnimationMode::Static;
}

/* What the colour tables are made of now. */
struct TableLook {
  bool line = false, area = false; // that element draws a table of ours
  bool line_tint = false, area_tint = false;
  float line_rgba[4]{}, area_rgba[4]{};
  bool solid = false;
  float gain = 1.0f;
  uint64_t signature = 0; // 0 = no table
};

/* focusAnimated true with a theme colour keeps Sony's moving shimmer in
   that colour; focusIntensity other than 1 brightens the table (HDR above
   1). An animated colour of ours (rainbow) keeps the plain-colour path. */
TableLook table_look(bool outline) {
  TableLook look;
  if (!s_ui3_frame || !ThemeLook::Active() || colour_animated(outline))
    return look;
  const ThemeLook::Extras &theme = ThemeLook::Current();
  look.gain = Shape::ClampIntensity(theme.focus_intensity);
  look.solid = !theme.focus_animated;
  if (outline) {
    const RGB c = current_outline_color();
    const float rgba[4] = {c.r, c.g, c.b,
                           static_cast<float>(theme.focus_line_alpha)};
    std::memcpy(look.line_rgba, rgba, sizeof(rgba));
    look.line_tint = true;
  }
  if (theme.glow_on) {
    const float rgba[4] = {theme.glow_r / 255.0f, theme.glow_g / 255.0f,
                           theme.glow_b / 255.0f,
                           static_cast<float>(theme.glow_alpha)};
    std::memcpy(look.area_rgba, rgba, sizeof(rgba));
    look.area_tint = true;
  } else if (outline) {
    std::memcpy(look.area_rgba, look.line_rgba, sizeof(look.area_rgba));
    look.area_tint = true;
  }
  const bool bright = look.gain != 1.0f;
  look.line = bright || (theme.focus_animated && look.line_tint);
  look.area = bright || (theme.focus_animated && look.area_tint);
  if (!look.line && !look.area)
    return look;
  uint64_t signature = 1469598103934665603ULL;
  const auto mix = [&signature](int value) {
    signature ^= static_cast<uint32_t>(value);
    signature *= 1099511628211ULL;
  };
  mix(look.line);
  mix(look.area);
  mix(look.line_tint);
  mix(look.area_tint);
  mix(look.solid);
  mix(static_cast<int>(std::lround(look.gain * 100)));
  for (int k = 0; k < 4; ++k) {
    mix(static_cast<int>(std::lround(look.line_rgba[k] * 255)));
    mix(static_cast<int>(std::lround(look.area_rgba[k] * 255)));
  }
  look.signature = signature | 1; // never 0
  return look;
}

enum class Paint { Stock, Solid, Table };
struct ElementWish {
  bool visible = true;
  Paint paint = Paint::Stock;
  UIColor color{};
  MonoObject *texture = nullptr;
};
struct FrameWish {
  ElementWish line, area;
  float thickness = 0, gap = 0, corners = 0;
  bool any() const {
    return !line.visible || !area.visible || line.paint != Paint::Stock ||
           area.paint != Paint::Stock || thickness > 0 || gap != 0 ||
           corners > 0;
  }
};

/* The theme's shape values (0 = stock), only on the 11.40 path. */
void theme_shape(float *thickness, float *gap, float *corners) {
  *thickness = *gap = *corners = 0;
  if (!s_ui3_frame || !ThemeLook::Active())
    return;
  const ThemeLook::Extras &theme = ThemeLook::Current();
  *corners = static_cast<float>(std::clamp(theme.focus_corners, 0.0, 200.0));
  if (s_shape_members == ShapeMembers::Missing)
    return;
  *thickness =
      static_cast<float>(std::clamp(theme.focus_thickness, 0.0, 30.0));
  *gap = static_cast<float>(std::clamp(theme.focus_gap, -20.0, 40.0));
}

float frame_growth() {
  float thickness = 0, gap = 0, corners = 0;
  theme_shape(&thickness, &gap, &corners);
  return Shape::Growth(s_line_pixel_stock, thickness, gap);
}

/* What the line and the glow of every frame should show now. Without a
   theme: the outline colour, opaque, whenever the outline is on (as
   before). hideFocus/hideGlow hide the elements (Visible), since alpha 0
   only means "Sony's colour table" to the shader. */
FrameWish frame_wish() {
  const bool outline = outline_enabled();
  const ThemeLook::Extras &theme = ThemeLook::Current();
  FrameWish wish;
  wish.line.visible = !theme.hide_focus;
  wish.area.visible = !(theme.hide_focus || theme.hide_glow);
  const RGB color = outline ? current_outline_color() : RGB{1, 1, 1};
  const float line_alpha = static_cast<float>(theme.focus_line_alpha);
  if (outline) {
    wish.line.paint = Paint::Solid;
    wish.line.color = opaque(color, line_alpha);
  }
  if (outline || theme.glow_on) {
    wish.area.paint = Paint::Solid;
    wish.area.color =
        theme.glow_on
            ? opaque(RGB{theme.glow_r / 255.0f, theme.glow_g / 255.0f,
                         theme.glow_b / 255.0f},
                     static_cast<float>(theme.glow_alpha))
            : opaque(color, line_alpha);
  }
  const TableLook look = table_look(outline);
  if (look.signature && look.signature == s_tables.signature &&
      !s_tables.failed) {
    if (look.line)
      if (MonoObject *texture = Reflect::Target(s_tables.line)) {
        wish.line.paint = Paint::Table;
        wish.line.texture = texture;
      }
    if (look.area)
      if (MonoObject *texture = Reflect::Target(s_tables.area)) {
        wish.area.paint = Paint::Table;
        wish.area.texture = texture;
      }
  }
  theme_shape(&wish.thickness, &wish.gap, &wish.corners);
  return wish;
}

void paint_element(MonoObject *render_widget, MonoObject *element,
                   const ElementWish &wish, ElementTouch &touch,
                   ThemeColorSetter widget_setter, StockColour &widget_stock,
                   const char *widget_getter) {
  bool visible = true;
  if (!wish.visible) {
    if (Reflect::Read(element, "get_Visible", &visible) && visible)
      Reflect::Write(element, "set_Visible", false);
    touch.hidden = true;
  } else if (touch.hidden) {
    Reflect::Write(element, "set_Visible", true);
    touch.hidden = false;
  }

  if (wish.paint == Paint::Solid && s_set_theme_color) {
    learn(s_stock_element, element, s_element_colour_getter);
    if (widget_setter) {
      learn(widget_stock, render_widget, widget_getter);
      widget_setter(render_widget, wish.color);
    }
    s_set_theme_color(element, wish.color);
    touch.coloured = true;
  } else if (touch.coloured) {
    if (widget_setter)
      widget_setter(render_widget, widget_stock.value);
    if (s_set_theme_color)
      s_set_theme_color(element, s_stock_element.value);
    touch.coloured = false;
  }

  MonoObject *texture = wish.paint == Paint::Table ? wish.texture : nullptr;
  if (!texture && touch.table)
    texture = Reflect::Target(s_tables.stock);
  if (!texture)
    return;
  MonoObject *now = nullptr;
  if (!Reflect::Read(element, "get_ColorTableTexture", &now))
    return;
  /* an element we never gave a table holds Sony's, if the shared one was
     not readable */
  if (!touch.table && now && !Reflect::Target(s_tables.stock))
    Reflect::Hold(s_tables.stock, now, true);
  if (now != texture)
    Reflect::Write(element, "set_ColorTableTexture", texture);
  touch.table = wish.paint == Paint::Table;
}

/* Logged once: which member a firmware lacks. */
bool shape_members(MonoObject *widget, MonoObject *line, MonoObject *area) {
  if (s_shape_members != ShapeMembers::Unknown)
    return s_shape_members == ShapeMembers::Ok;
  struct Need {
    MonoObject *object;
    const char *owner, *name;
    int parameters;
  };
  const Need needs[] = {
      {widget, "FocusRenderWidget", "get_X", 0},
      {widget, "FocusRenderWidget", "get_Y", 0},
      {widget, "FocusRenderWidget", "get_Width", 0},
      {widget, "FocusRenderWidget", "get_Height", 0},
      {widget, "FocusRenderWidget", "SetPosition", 2},
      {widget, "FocusRenderWidget", "SetSize", 2},
      {widget, "FocusRenderWidget", "get_RenderTarget", 0},
      {widget, "FocusRenderWidget", "get_ClipChildren", 0},
      {widget, "FocusRenderWidget", "set_ClipChildren", 1},
      {line, "lineFocusElement", "get_Thickness", 0},
      {line, "lineFocusElement", "set_Thickness", 1},
      {line, "lineFocusElement", "get_InOutScale", 0},
      {line, "lineFocusElement", "get_Width", 0},
      {line, "lineFocusElement", "get_Height", 0},
      {line, "lineFocusElement", "SetSize", 2},
      {area, "areaFocusElement", "get_X", 0},
      {area, "areaFocusElement", "get_Y", 0},
      {area, "areaFocusElement", "SetPosition", 2},
  };
  for (const Need &need : needs) {
    if (need.object && Reflect::Thunk(need.object, need.name, need.parameters))
      continue;
    s_shape_members = ShapeMembers::Missing;
    LOG_INFO("[HOME-TILES:FOCUS] shape: %s.%s missing, gap/thickness off",
             need.owner, need.name);
    X5Guard::Diag::FeatureOff(
        "HomeTiles", std::string("theme focus gap/thickness off: ") +
                         need.owner + "." + need.name + " missing");
    return false;
  }
  s_shape_members = ShapeMembers::Ok;
  /* no LineThickness constant: the line's own pixel thickness */
  if (s_line_pixel_stock <= 0 &&
      !Reflect::Read(line, "get_ThicknessPixel", &s_line_pixel_stock))
    s_line_pixel_stock = 0;
  return true;
}

using PairSetter = void (*)(MonoObject *, float, float);
void call_pair(MonoObject *object, const char *name, float a, float b) {
  if (auto method =
          reinterpret_cast<PairSetter>(Reflect::Thunk(object, name, 2)))
    method(object, a, b);
}

Box read_box(MonoObject *widget) {
  Box box;
  Reflect::Read(widget, "get_X", &box.x);
  Reflect::Read(widget, "get_Y", &box.y);
  Reflect::Read(widget, "get_Width", &box.w);
  Reflect::Read(widget, "get_Height", &box.h);
  return box;
}

void element_fields(MonoObject *render_widget, MonoObject **line,
                    MonoObject **area) {
  *line = *area = nullptr;
  mono_field_get_value(render_widget, s_render_line_element_field, line);
  mono_field_get_value(render_widget, s_render_area_element_field, area);
}

/* Back to what SyncTransform last wrote itself, if nothing rewrote the frame
   since we grew it. */
void ungrow(MonoObject *widget, MonoObject *line, MonoObject *area,
            WidgetTouch &touch) {
  if (!touch.grown)
    return;
  touch.grown = false;
  if (!(read_box(widget) == touch.written))
    return;
  call_pair(widget, "SetPosition", touch.base.x, touch.base.y);
  call_pair(widget, "SetSize", touch.base.w, touch.base.h);
  if (line)
    call_pair(line, "SetSize", touch.line_w, touch.line_h);
  if (area)
    call_pair(area, "SetPosition", touch.area_x, touch.area_y);
}

/* Port of Zhi's SyncTransform_Hook, by name: the frame rectangle (widget and
   line) grows by the extra thickness + focusGap on every side, times the
   in/out scale, and the glow area moves back by as much so it stays on the
   target. Zhi recomputed the rectangle from FW 9.60 offsets and margins; this
   reads what the original just wrote through the UINode getters instead,
   and a box still equal to our last write means the original did not size
   the frame this time (no render target, nothing moved): never grown twice. */
void sync_transform_hook(MonoObject *self) {
  if (s_sync_transform_original)
    s_sync_transform_original(self);
  if (!self || !shellui_hooks_are_ready() || !mono_field_get_value)
    return;
  const float growth = frame_growth();
  WidgetTouch *touch = touch_of(self, false);
  if (growth == 0 && !(touch && touch->grown))
    return;
  MonoObject *line = nullptr, *area = nullptr;
  element_fields(self, &line, &area);
  if (!line || !shape_members(self, line, area))
    return;
  Box now = read_box(self);
  if (touch && touch->grown && now == touch->written) {
    if (growth == touch->growth)
      return;
    ungrow(self, line, area, *touch);
    now = touch->base;
  }
  if (touch)
    touch->grown = false;
  if (growth == 0)
    return;
  MonoObject *target = nullptr;
  float scale = 0;
  if (!Reflect::Read(self, "get_RenderTarget", &target) || !target ||
      !Reflect::Read(line, "get_InOutScale", &scale) || !(scale > 0) ||
      !(now.w > 0) || !(now.h > 0))
    return;
  if (!touch && !(touch = touch_of(self, true)))
    return;
  touch->base = now;
  Reflect::Read(line, "get_Width", &touch->line_w);
  Reflect::Read(line, "get_Height", &touch->line_h);
  if (area) {
    Reflect::Read(area, "get_X", &touch->area_x);
    Reflect::Read(area, "get_Y", &touch->area_y);
  }
  const Box grown = Shape::Grow(now, growth * scale);
  const float by = now.x - grown.x;
  call_pair(self, "SetPosition", grown.x, grown.y);
  call_pair(self, "SetSize", grown.w, grown.h);
  call_pair(line, "SetSize", grown.w, grown.h);
  if (area)
    call_pair(area, "SetPosition", touch->area_x + by, touch->area_y + by);
  touch->written = read_box(self);
  touch->grown = true;
  touch->growth = growth;
  static unsigned logged = 0;
  if (logged < 2) {
    ++logged;
    LOG_INFO("[HOME-TILES:FOCUS] shape frame %.1f,%.1f %.1fx%.1f "
             "(in/out %.2f) grows %.1f -> %.1f,%.1f %.1fx%.1f",
             now.x, now.y, now.w, now.h, scale, growth * scale, grown.x,
             grown.y, grown.w, grown.h);
  }
}

/* Thickness (port of Zhi's set_line_thickness / SyncRenderParam_Hook),
   corners (RadiusPixel, which the widget writes from the target every
   frame) and the widget's clipping while the frame is bigger than its box. */
void shape_line(MonoObject *widget, MonoObject *line, MonoObject *area,
                const FrameWish &wish, WidgetTouch &touch) {
  if (wish.corners > 0)
    Reflect::Write(line, "set_RadiusPixel", wish.corners);

  const bool shaped = (wish.thickness > 0 || wish.gap != 0) &&
                      shape_members(widget, line, area);
  if (wish.thickness > 0 && shaped) {
    if (s_line_thickness_stock < 0 &&
        !Reflect::Read(line, "get_Thickness", &s_line_thickness_stock))
      s_line_thickness_stock = -1;
    if (s_line_thickness_stock > 0) {
      Reflect::Write(line, "set_Thickness",
                     Shape::ScaledThickness(s_line_thickness_stock,
                                            wish.thickness));
      if (s_line_pixel_stock > 0)
        Reflect::Write(line, "set_ThicknessPixel",
                       Shape::ScaledThickness(s_line_pixel_stock,
                                              wish.thickness));
      touch.thickness = true;
    }
  } else if (touch.thickness) {
    Reflect::Write(line, "set_Thickness", s_line_thickness_stock);
    if (s_line_pixel_stock > 0)
      Reflect::Write(line, "set_ThicknessPixel", s_line_pixel_stock);
    touch.thickness = false;
  }

  bool clip = false;
  if (shaped) {
    if (Reflect::Read(widget, "get_ClipChildren", &clip)) {
      if (!touch.clip)
        touch.clip_stock = clip;
      touch.clip = true;
      if (clip)
        Reflect::Write(widget, "set_ClipChildren", false);
    }
  } else if (touch.clip) {
    Reflect::Write(widget, "set_ClipChildren", touch.clip_stock);
    touch.clip = false;
  }

  if (frame_growth() == 0)
    ungrow(widget, line, area, touch);
}

void paint_frame(MonoObject *render_widget) {
  if (!render_widget || !shellui_hooks_are_ready() || !mono_field_get_value)
    return;
  const FrameWish wish = frame_wish();
  WidgetTouch *touch = touch_of(render_widget, false);
  if (!wish.any() && !touch)
    return;
  MonoObject *line = nullptr, *area = nullptr;
  element_fields(render_widget, &line, &area);
  if (!line && !area)
    return;
  if (!touch && !(touch = touch_of(render_widget, true)))
    return;
  const bool was_dirty = touch->dirty();
  if (line)
    paint_element(render_widget, line, wish.line, touch->line,
                  s_set_render_line_color, s_stock_widget_line,
                  "get_LineFilterColor");
  if (area)
    paint_element(render_widget, area, wish.area, touch->area,
                  s_set_render_area_color, s_stock_widget_area,
                  "get_AreaFilterColor");
  if (s_ui3_frame && line)
    shape_line(render_widget, line, area, wish, *touch);
  if (wish.any() || touch->dirty())
    return;
  if (was_dirty && s_restore_logs < 8) {
    ++s_restore_logs;
    LOG_INFO("[HOME-TILES:FOCUS] override ended: stock frame written back "
             "(widget %p)",
             static_cast<void *>(render_widget));
  }
  erase_touch(render_widget);
}

void sync_render_param_hook(MonoObject *instance) {
  if (s_sync_render_param_original)
    s_sync_render_param_original(instance);
  paint_frame(instance);
}

/* 5.50: the manager syncs each render widget */
void manager_sync_render_param_hook(MonoObject *manager,
                                    MonoObject *render_widget) {
  if (s_manager_sync_render_param_original)
    s_manager_sync_render_param_original(manager, render_widget);
  paint_frame(render_widget);
}

/* The shimmer speed (port of Zhi's Shimmer_Hook / Noise_Hook): the widget
   asks these private statics where the colour table and the noise are, with
   compiled-in speeds, so the time is scaled instead. */
Vec2 shimmer_hook(double time, float speed, float frequency) {
  return s_shimmer_original(time * s_shimmer_speed, speed, frequency);
}

Vec2 noise_hook(double time, float frequency) {
  return s_noise_original(time * s_shimmer_speed, frequency);
}

/* --- colour tables (UI thread, from Tick) --- */

MonoObject *default_color_table() {
  MonoClassField *field =
      s_focus_manager_class && mono_class_get_field_from_name
          ? mono_class_get_field_from_name(s_focus_manager_class,
                                           "DefaultColorTable")
          : nullptr;
  MonoVTable *vtable =
      field && mono_class_vtable
          ? mono_class_vtable(mono_domain_get(), s_focus_manager_class)
          : nullptr;
  MonoObject *list = nullptr;
  if (vtable && mono_field_static_get_value)
    mono_field_static_get_value(vtable, field, &list);
  return list;
}

bool list_items(MonoObject *list, MonoArray **items, int *size,
                int *entry_size) {
  static int (*element_size)(MonoClass *) = nullptr;
  if (!element_size)
    element_size = reinterpret_cast<decltype(element_size)>(
        libmono_symbol("mono_array_element_size"));
  *items = reinterpret_cast<MonoArray *>(Reflect::FieldValue(list, "_items"));
  MonoClassField *size_field = Reflect::FindField(list, "_size");
  *size = 0;
  if (size_field)
    mono_field_get_value(list, size_field, size);
  *entry_size = *items && element_size
                    ? element_size(mono_object_get_class(
                          reinterpret_cast<MonoObject *>(*items)))
                    : 0;
  return *items && *size > 0 && *size <= 64 && *entry_size >= 16 &&
         *entry_size <= 64;
}

/* Sony's shared table texture: FocusRenderManager.ColorTableTexture is a
   Lazy<Texture2D>; its stored value is read by field name (as Zhi wrote it),
   not through the generic Value getter. Null until a frame made it. */
MonoObject *stock_table_texture() {
  MonoMethod *getter =
      Reflect::MethodOf(s_focus_manager_class, "get_ColorTableTexture", 0);
  MonoObject *exception = nullptr;
  MonoObject *lazy =
      getter ? mono_runtime_invoke(getter, nullptr, nullptr, &exception)
             : nullptr;
  if (!lazy || exception)
    return nullptr;
  for (const char *name : {"_value", "m_value"})
    if (Reflect::FindField(lazy, name))
      return Reflect::FieldValue(lazy, name);
  return nullptr;
}

MonoObject *make_table(MonoObject *list, MonoArray *items, const float *tint,
                       bool solid, float gain) {
  const int size = s_tables.entry_size;
  for (int i = 0; i < s_tables.entries; ++i) {
    uint8_t *entry = reinterpret_cast<uint8_t *>(
        mono_array_addr_with_size(items, size, static_cast<uintptr_t>(i)));
    float rgba[4];
    std::memcpy(rgba, &s_tables.stock_entries[i * size], sizeof(rgba));
    Shape::TintTableEntry(rgba, tint, solid, gain);
    std::memcpy(entry, rgba, sizeof(rgba));
    /* UIColor's HDR flag follows R, G, B, A: brighter than white needs it */
    if (gain > 1 && size > 16)
      entry[16] = 1;
  }
  MonoMethod *generate = Reflect::MethodOf(
      s_focus_manager_class, "GenerateColorTableTexture", 1);
  MonoObject *exception = nullptr;
  void *arguments[1] = {list};
  MonoObject *texture =
      generate ? mono_runtime_invoke(generate, nullptr, arguments, &exception)
               : nullptr;
  /* the static list goes back to stock for anything else that reads it */
  for (int i = 0; i < s_tables.entries; ++i)
    std::memcpy(
        mono_array_addr_with_size(items, size, static_cast<uintptr_t>(i)),
        &s_tables.stock_entries[i * size], size);
  return exception ? nullptr : texture;
}

void build_tables(const TableLook &look) {
  Reflect::Release(s_tables.line);
  Reflect::Release(s_tables.area);
  s_tables.signature = look.signature;
  s_tables.failed = false;
  if (!look.signature)
    return;
  const char *why = nullptr;
  MonoObject *list = default_color_table();
  MonoArray *items = nullptr;
  int entries = 0, entry_size = 0;
  if (!list)
    why = "FocusRenderManager.DefaultColorTable missing";
  else if (!list_items(list, &items, &entries, &entry_size))
    why = "DefaultColorTable has no usable _items/_size";
  else if (!Reflect::MethodOf(s_focus_manager_class,
                              "GenerateColorTableTexture", 1))
    why = "GenerateColorTableTexture missing";
  if (!why && s_tables.stock_entries.empty()) {
    s_tables.entries = entries;
    s_tables.entry_size = entry_size;
    const auto *first = reinterpret_cast<const uint8_t *>(
        mono_array_addr_with_size(items, entry_size, 0));
    s_tables.stock_entries.assign(first, first + entries * entry_size);
  } else if (!why && (entries != s_tables.entries ||
                      entry_size != s_tables.entry_size)) {
    why = "DefaultColorTable changed size";
  }
  if (!why && !Reflect::Target(s_tables.stock))
    Reflect::Hold(s_tables.stock, stock_table_texture(), true);
  if (!why && look.line) {
    Reflect::Hold(s_tables.line,
                  make_table(list, items, look.line_tint ? look.line_rgba
                                                         : nullptr,
                             look.solid, look.gain),
                  true);
    if (!s_tables.line)
      why = "GenerateColorTableTexture failed";
  }
  if (!why && look.area) {
    Reflect::Hold(s_tables.area,
                  make_table(list, items, look.area_tint ? look.area_rgba
                                                         : nullptr,
                             look.solid, look.gain),
                  true);
    if (!s_tables.area)
      why = "GenerateColorTableTexture failed";
  }
  if (why) {
    s_tables.failed = true;
    Reflect::Release(s_tables.line);
    Reflect::Release(s_tables.area);
    LOG_INFO("[HOME-TILES:FOCUS] colour table off: %s, plain colour stays",
             why);
    X5Guard::Diag::FeatureOff("HomeTiles",
                              std::string("theme focus shimmer off: ") + why);
    return;
  }
  LOG_INFO("[HOME-TILES:FOCUS] colour table entries=%d line=%d area=%d "
           "solid=%d intensity=%.2f",
           s_tables.entries, s_tables.line ? 1 : 0, s_tables.area ? 1 : 0,
           look.solid ? 1 : 0, look.gain);
}

void install_transform_hook() {
  s_transform_tried = true;
  const uint64_t address =
      s_render_widget_class ? Get_Address_of_Method(s_pui_image,
                                                    s_render_widget_class,
                                                    "SyncTransform", 0)
                            : 0;
  const bool ok =
      address &&
      InstallDetour(address, reinterpret_cast<void *>(&sync_transform_hook),
                    reinterpret_cast<void **>(&s_sync_transform_original));
  LOG_INFO("[HOME-TILES:FOCUS] shape SyncTransform hook=%d addr=0x%llx",
           ok ? 1 : 0, static_cast<unsigned long long>(address));
  if (!ok)
    X5Guard::Diag::FeatureOff(
        "HomeTiles", "theme focus gap off: FocusRenderWidget.SyncTransform");
}

void install_speed_hooks() {
  s_speed_tried = true;
  const uint64_t shimmer =
      s_render_widget_class ? Get_Address_of_Method(s_pui_image,
                                                    s_render_widget_class,
                                                    "CalcShimmerParam", 3)
                            : 0;
  const uint64_t noise =
      s_render_widget_class ? Get_Address_of_Method(s_pui_image,
                                                    s_render_widget_class,
                                                    "CalcNoiseChangeParam", 2)
                            : 0;
  const bool a =
      shimmer && InstallDetour(shimmer, reinterpret_cast<void *>(&shimmer_hook),
                               reinterpret_cast<void **>(&s_shimmer_original));
  const bool b =
      noise && InstallDetour(noise, reinterpret_cast<void *>(&noise_hook),
                             reinterpret_cast<void **>(&s_noise_original));
  LOG_INFO("[HOME-TILES:FOCUS] shimmer speed hooks shimmer=%d noise=%d",
           a ? 1 : 0, b ? 1 : 0);
}

/* Once a frame (Tick): logs the shape, installs the hooks the theme needs
   (only then), keeps the colour tables up to date. */
void theme_tick() {
  const bool active = ThemeLook::Active();
  const ThemeLook::Extras &theme = ThemeLook::Current();
  const bool shape_set = active && (theme.focus_thickness > 0 ||
                                    theme.focus_gap != 0 ||
                                    theme.focus_corners > 0);
  if (!s_ui3_frame) {
    if (shape_set && !s_shape_550_logged) {
      s_shape_550_logged = true;
      LOG_INFO("[HOME-TILES:FOCUS] shape: older focus frame "
               "(FocusRenderManager.SyncRenderParam), "
               "thickness/gap/corners/shimmer colour off");
    }
    return;
  }
  uint64_t signature = active ? 1469598103934665603ULL : 0;
  if (active)
    for (const double value :
         {theme.focus_thickness, theme.focus_gap, theme.focus_corners,
          theme.focus_intensity, theme.focus_animated ? 1.0 : 0.0}) {
      signature ^= static_cast<uint64_t>(std::llround(value * 100));
      signature *= 1099511628211ULL;
    }
  if (signature != s_shape_signature) {
    s_shape_signature = signature;
    if (active)
      LOG_INFO("[HOME-TILES:FOCUS] shape thickness=%.1f gap=%.1f "
               "corners=%.1f animated=%d intensity=%.2f",
               theme.focus_thickness, theme.focus_gap, theme.focus_corners,
               theme.focus_animated ? 1 : 0, theme.focus_intensity);
  }
  if (!s_transform_tried && frame_growth() != 0)
    install_transform_hook();

  s_shimmer_speed =
      active ? std::max(0, g_settings.shell_tiles_outline_animation_speed) /
                   100.0
             : 1.0;
  if (!s_speed_tried && s_shimmer_speed != 1.0)
    install_speed_hooks();

  const TableLook look = table_look(outline_enabled());
  if (look.signature != s_tables.signature)
    build_tables(look);
}

/* The tile focus outline's corner: the focus frame the HomeUI patch left
   the tiles with (homeui_tile_patch.inc), so the outline also stays Sony's
   when a HomeUI could not be rounded. Before a Home bundle was seen, the
   setting's: the 106px icon's whole-pixel radius scaled to the 168px focus
   frame. */
float focus_radius() {
  /* Themes r2: focusCorners is the frame's corner in pixels */
  if (ThemeLook::Active() && ThemeLook::Current().focus_corners > 0)
    return static_cast<float>(
        std::min(ThemeLook::Current().focus_corners, 200.0));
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

void apply_color(MonoObject *settings, UIColor line, bool line_on,
                 UIColor glow, bool glow_on) {
  if (!settings || !s_set_focus_image_color || !s_set_line_color)
    return;
  NullableUIColor area{};
  if (glow_on) {
    area.has_value = 1;
    area.value = glow;
  }
  NullableUIColor value{};
  if (line_on) {
    value.has_value = 1;
    value.value = line;
  }
  // FocusImageFilterColor tints the visible animated focus asset.  The
  // separate line filter only affects its thin line component, so both must
  // be updated to recolor the complete Home tile outline.
  s_set_focus_image_color(settings, area);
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
  /* Themes r2: what the shape and the colour table work with */
  if (original != reinterpret_cast<void **>(&s_sync_render_param_original))
    s_element_colour_getter = "get_FilterColor";
  s_ui3_frame = installed && s_sync_render_param_original;
  if (s_ui3_frame) {
    s_stock_element.known = true; /* Sony's (1,1,1,0), see StockColour */
    s_pui_image = pui;
    s_render_widget_class = render_widget;
    s_focus_manager_class =
        mono_class_from_name(pui, kUi3, "FocusRenderManager");
    s_line_pixel_stock = const_float(render_widget, "LineThickness");
    LOG_INFO("[HOME-TILES:FOCUS] shape ready line_pixel=%.1f manager=%d",
             s_line_pixel_stock, s_focus_manager_class ? 1 : 0);
  }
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
  if (!s_installed)
    return;
  theme_tick();
  if (s_layers.empty())
    return;
  const uint64_t now = MonotonicMs();
  if (s_last_frame_ms && now - s_last_frame_ms < kFrameIntervalMs)
    return;
  s_last_frame_ms = now;
  const bool outline = outline_enabled();
  /* the settings tint the whole frame: the line and the area (the glow) that
     a theme can colour or hide on its own */
  const FocusLook focus = focus_look(outline);
  const bool enabled = focus.line;
  /* a theme's focusCorners reaches the tile layers with or without colour */
  const float radius = focus_radius();
  const bool colours = enabled || focus.glow || s_last_enabled;
  if (!colours && radius == s_applied_radius)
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
  const UIColor color = focus.line_color;
  const UIColor glow = focus.glow_color;
  /* The layers are written when the setting, the colour (to the byte), the
     glow or the corner changed or a layer was added, and once a second
     besides in case anything else wrote them. */
  uint64_t look = signature;
  for (const uint32_t value :
       {RGBBytes(RGB{color.r, color.g, color.b}),
        static_cast<uint32_t>(std::lround(color.a * 255.0f)),
        RGBBytes(RGB{glow.r, glow.g, glow.b}),
        static_cast<uint32_t>(std::lround(glow.a * 255.0f)),
        focus.glow ? 1u : 0u,
        static_cast<uint32_t>(std::lround(radius * 1000.0f))}) {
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
    if (colours)
      apply_color(settings, color, enabled, glow, focus.glow);
    return false;
  });
  s_last_enabled = enabled;
  s_applied_radius = radius;
}

/* round 5: written on the UI thread, read by the editor's report (an
   aligned float set once at Install and on the first frame: a stale read is
   a harmless 0) */
float FrameLinePixels() { return s_line_pixel_stock; }

} // namespace AniketosTheme::HomeTiles
