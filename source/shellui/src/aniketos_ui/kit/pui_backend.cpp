/* Kabuki kit console backend. Adapted from Kabuki
 * (https://github.com/stupiditytries/kabuki-ps5, src/shellui/native-worker.inc),
 * Copyright (C) stupiditytries, GPL-3.0-or-later. */
#include "aniketos_ui/kit/pui_backend.hpp"

#include "aniketos_ui/kit/mono_util.hpp"
#include "aniketos_ui/kit/skins.hpp"
#include "aniketos_ui/kit/sounds.hpp"
#include "aniketos_ui/mono_property_cache.hpp"
#include "aniketos_ui/mono_reflect.hpp"
#include "hooked_funcs.hpp"

#include <onion/log.h>

#include <cmath>
#include <cstring>
#include <unistd.h>

namespace AniketosUI::Kit {
namespace {

namespace Reflect = AniketosUI::Reflect;

/* Classes and constructors, found once by name and parameter types. */
struct Bindings {
  bool tried = false, ok = false;
  MonoClass *panel = nullptr, *label = nullptr, *image_box = nullptr;
  MonoClass *font = nullptr, *asset = nullptr, *texture = nullptr;
  MonoMethod *font_ctor = nullptr, *asset_uri = nullptr, *asset_texture = nullptr;
  MonoMethod *texture_ctor = nullptr, *set_pixels = nullptr;
  /* a file picture decoded at its box's size; optional */
  MonoClass *options = nullptr, *image_size = nullptr;
  MonoMethod *asset_uri_options = nullptr;
  int32_t keep_fit = -1;
  /* UI3 (the glass focus); optional */
  MonoClass *ui3_scene = nullptr, *ui3_widget = nullptr;
  MonoMethod *scene_load = nullptr, *scene_root = nullptr, *scene_focusable = nullptr;
  MonoMethod *scene_remove = nullptr, *scene_design_width = nullptr;
  MonoMethod *widget_append = nullptr, *widget_focus = nullptr, *widget_release = nullptr;
  MonoMethod *widget_press = nullptr;
  int32_t rounded_style = -1;
};
Bindings b;

void bind() {
  if (b.tried)
    return;
  b.tried = true;
  MonoImage *pui = getDLLimage("Sce.PlayStation.PUI.dll");
  MonoImage *core = getDLLimage("Sce.PlayStation.Core.dll");
  if (!pui || !core) {
    LOG_WARN("[KIT] PUI=%p Core=%p not loaded", (void *)pui, (void *)core);
    return;
  }
  b.panel = mono_class_from_name(pui, "Sce.PlayStation.PUI.UI2", "Panel");
  b.label = mono_class_from_name(pui, "Sce.PlayStation.PUI.UI2", "Label");
  b.image_box = mono_class_from_name(pui, "Sce.PlayStation.PUI.UI2", "ImageBox");
  b.font = mono_class_from_name(pui, "Sce.PlayStation.PUI.UI2", "UIFont");
  b.asset = mono_class_from_name(pui, "Sce.PlayStation.PUI", "ImageAsset");
  b.texture = mono_class_from_name(core, "Sce.PlayStation.Core.Graphics", "Texture2D");
  b.font_ctor = Exact(b.font, ".ctor",
                      {"System.Int32", "Sce.PlayStation.Core.Imaging.FontStyle",
                       "Sce.PlayStation.Core.Imaging.FontWeight"});
  b.asset_uri = Exact(b.asset, ".ctor", {"System.String"});
  b.asset_texture = Exact(b.asset, ".ctor", {"Sce.PlayStation.Core.Graphics.Texture"});
  b.texture_ctor = Exact(b.texture, ".ctor",
                         {"System.Int32", "System.Int32", "System.Boolean",
                          "Sce.PlayStation.Core.Graphics.PixelFormat"});
  b.set_pixels = Exact(b.texture, "SetPixels", {"System.Int32", "System.Array"});
  b.options = mono_class_from_name(pui, "Sce.PlayStation.PUI", "ImageOptions");
  b.image_size = mono_class_from_name(core, "Sce.PlayStation.Core.Imaging", "ImageSize");
  b.asset_uri_options =
      Exact(b.asset, ".ctor", {"System.String", "Sce.PlayStation.PUI.ImageOptions"});
  if (!Reflect::EnumValue(
          mono_class_from_name(pui, "Sce.PlayStation.PUI", "ImageResizeAspectOption"),
          "KeepFitSize", &b.keep_fit))
    b.keep_fit = -1;
  b.ok = b.panel && b.label && b.image_box && b.font_ctor && b.asset_uri &&
         b.asset_texture && b.texture_ctor && b.set_pixels;

  b.ui3_scene = mono_class_from_name(pui, "Sce.PlayStation.PUI.UI3", "Scene");
  b.ui3_widget = mono_class_from_name(pui, "Sce.PlayStation.PUI.UI3", "Widget");
  b.scene_load = Exact(b.ui3_scene, "LoadSync", {});
  b.scene_root = Exact(b.ui3_scene, "get_RootWidget", {});
  b.scene_focusable = Exact(b.ui3_scene, "set_Focusable", {"System.Boolean"});
  b.scene_remove = Exact(b.ui3_scene, "RemoveFromSuperScene", {});
  b.scene_design_width = Exact(b.ui3_scene, "get_DesignWidth", {});
  b.widget_append = Exact(b.ui3_widget, "AppendChild", {"Sce.PlayStation.PUI.WidgetBase"});
  b.widget_focus = Exact(b.ui3_widget, "SetFocus", {});
  b.widget_release = Exact(b.ui3_widget, "ReleaseFocus", {});
  /* internal: the press effect PUI plays on a focused widget; optional */
  b.widget_press = Exact(b.ui3_widget, "ShowFocusPressEffect", {"System.Boolean"});
  MonoClass *style = mono_class_from_name(pui, "Sce.PlayStation.PUI.UI3", "FocusStyle");
  if (!Reflect::EnumValue(style, "RoundedRectangle", &b.rounded_style))
    b.rounded_style = -1;
  LOG_INFO("[KIT] bindings ok=%d ui3 scene=%d focus=%d press=%d style=%d", b.ok,
           b.scene_root ? 1 : 0, b.widget_focus ? 1 : 0, b.widget_press ? 1 : 0,
           b.rounded_style);
}

MonoObject *construct(MonoClass *klass, MonoMethod *ctor, void **args,
                      uint32_t &pin) {
  pin = 0;
  MonoObject *obj = klass ? mono_object_new(mono_domain_get(), klass) : nullptr;
  if (!obj)
    return nullptr;
  pin = mono_gchandle_new(obj, 1);
  if (!Try(ctor, obj, args)) {
    mono_gchandle_free(pin);
    pin = 0;
    return nullptr;
  }
  return obj;
}

/* A plain .ctor() object, pinned. */
MonoObject *create(MonoClass *klass, uint32_t &pin) {
  pin = 0;
  MonoObject *obj = klass ? mono_object_new(mono_domain_get(), klass) : nullptr;
  if (!obj)
    return nullptr;
  pin = mono_gchandle_new(obj, 1);
  mono_runtime_object_init(obj);
  return obj;
}

bool call_setter(MonoObject *obj, const char *setter, void *value) {
  void *args[] = {value};
  return obj && Try(Reflect::MethodOf(obj, setter, 1), obj, args);
}

MonoObject *target(uint32_t handle) {
  return handle ? mono_gchandle_get_target(handle) : nullptr;
}

/* ImageOptions that fit the decoded picture into w x h pixels, keeping its
   shape, and decode one still frame; null when this firmware lacks any part
   (the picture then loads as it is). */
MonoObject *fitted_options(float w, float h, uint32_t &pin) {
  pin = 0;
  if (!b.options || !b.image_size || !b.asset_uri_options || b.keep_fit < 0 ||
      w < 1 || h < 1)
    return nullptr;
  MonoObject *options = create(b.options, pin);
  /* Resize is a Nullable<ImageSize>: the invoke wrapper takes a boxed value */
  MonoObject *size = options ? mono_object_new(mono_domain_get(), b.image_size) : nullptr;
  const uint32_t size_pin = size ? mono_gchandle_new(size, 1) : 0;
  bool ok = false;
  if (size_pin) {
    int32_t *wh = static_cast<int32_t *>(mono_object_unbox(size));
    wh[0] = int32_t(std::ceil(w));
    wh[1] = int32_t(std::ceil(h));
    int32_t keep = b.keep_fit, no = 0;
    ok = call_setter(options, "set_Resize", size) &&
         call_setter(options, "set_ResizeAspectOption", &keep);
    call_setter(options, "set_IsAnimatedImage", &no);
    mono_gchandle_free(size_pin);
  }
  if (!ok && pin) {
    mono_gchandle_free(pin);
    pin = 0;
  }
  return ok ? options : nullptr;
}

} // namespace

MonoObject *PuiBackend::object(Widget w) {
  Node *n = node(w);
  if (!n)
    return nullptr;
  return w == kScreen ? target(nodes_[0].handle) : target(n->handle);
}

PuiBackend::Node *PuiBackend::node(Widget w) {
  return w >= 0 && size_t(w) < nodes_.size() ? &nodes_[size_t(w)] : nullptr;
}

bool PuiBackend::OwnsScene(const void *scene) const {
  return scene && ui3_scene_ &&
         static_cast<const void *>(mono_gchandle_get_target(ui3_scene_)) == scene;
}

bool PuiBackend::Attach(MonoObject *parent, MonoObject *scene) {
  Detach();
  bind();
  if (!b.ok || !parent)
    return false;
  Node screen;
  screen.handle = mono_gchandle_new(parent, 0); /* the caller's, not pinned */
  nodes_.push_back(screen);
  if (!scene) /* the parent's own UI2 scene */
    Try(Reflect::MethodOf(parent, "get_ParentScene", 0), parent, nullptr, &scene);
  if (scene)
    scene_ = mono_gchandle_new(scene, 0);
  /* Units: the scene's root width over 1920. */
  unit_ = 1;
  if (scene) {
    MonoObject *root = nullptr;
    if (Try(Reflect::MethodOf(scene, "get_RootWidget", 0), scene, nullptr, &root) &&
        root) {
      float width = 0;
      if (Reflect::FloatProperty(root, "get_Width", &width) && width >= 640 &&
          width <= 8192)
        unit_ = width / 1920;
    }
  }
  /* shortcut: the TV's real pixel density is not read; two pixels per unit
     keeps small skins sharp on 4K, upgrade if a 1080p scene looks soft. */
  px_per_unit_ = std::max(2.0f, unit_);
  ok_ = true;
  LOG_INFO("[KIT] attached unit=%.3f", unit_);
  return true;
}

void PuiBackend::Detach() {
  if (nodes_.empty())
    return;
  glass_detach();
  /* Children of kScreen take their subtrees with them. */
  for (size_t i = 1; i < nodes_.size(); ++i) {
    Node &n = nodes_[i];
    if (MonoObject *obj = target(n.handle))
      Reflect::Call(obj, "RemoveFromParent", 0);
  }
  for (size_t i = 1; i < nodes_.size(); ++i) {
    release_asset(nodes_[i].asset);
    if (nodes_[i].transform)
      mono_gchandle_free(nodes_[i].transform);
    if (nodes_[i].handle)
      mono_gchandle_free(nodes_[i].handle);
  }
  if (nodes_[0].handle)
    mono_gchandle_free(nodes_[0].handle);
  nodes_.clear();
  for (auto &skin : skins_)
    release_asset(skin.second);
  skins_.clear();
  for (uint32_t &texture : textures_)
    release_asset(texture);
  textures_.clear();
  if (scene_)
    mono_gchandle_free(scene_);
  scene_ = 0;
  ring_ = kNone;
  ok_ = false;
  scaling_ = true;
  /* Sounds stay (process-wide, small): a closing sound played just before
     Detach is not cut off. */
}

void PuiBackend::Abandon() {
  auto drop = [](uint32_t &handle) {
    if (handle)
      mono_gchandle_free(handle);
    handle = 0;
  };
  for (Node &n : nodes_) {
    drop(n.asset);
    drop(n.transform);
    drop(n.handle);
  }
  nodes_.clear();
  for (auto &skin : skins_)
    drop(skin.second);
  skins_.clear();
  for (uint32_t &texture : textures_)
    drop(texture);
  textures_.clear();
  for (Anchor &a : anchors_) {
    drop(a.handle);
    a = Anchor{};
  }
  drop(ui3_root_);
  drop(ui3_scene_);
  drop(scene_);
  glass_tried_ = glass_ok_ = glass_shown_ = false;
  ring_ = kNone;
  ok_ = false;
  scaling_ = true;
}

void PuiBackend::release_asset(uint32_t &asset) {
  if (!asset)
    return;
  if (MonoObject *obj = target(asset))
    Try(Reflect::MethodOf(obj, "Dispose", 0), obj, nullptr);
  mono_gchandle_free(asset);
  asset = 0;
}

bool PuiBackend::set(Node &n, const char *setter, void *value, bool required) {
  MonoObject *obj = target(n.handle);
  if (call_setter(obj, setter, value))
    return true;
  if (required)
    ok_ = false;
  return false;
}

Widget PuiBackend::append(Widget parent, MonoClass *klass, Box box) {
  MonoObject *host = object(parent);
  if (!ok_ || !host)
    return kNone;
  Node n;
  n.klass = klass;
  MonoObject *obj = create(klass, n.handle);
  if (!obj) {
    ok_ = false;
    return kNone;
  }
  int32_t no = 0;
  set(n, "set_Focusable", &no, false);
  void *args[] = {obj};
  if (!Try(Reflect::MethodOf(host, "AppendChild", 1), host, args)) {
    mono_gchandle_free(n.handle);
    ok_ = false;
    return kNone;
  }
  nodes_.push_back(n);
  const Widget w = Widget(nodes_.size() - 1);
  Geometry(w, box);
  return ok_ ? w : kNone;
}

Widget PuiBackend::Panel(Widget parent, Box box, bool clip) {
  const Widget w = append(parent, b.panel, box);
  if (w == kNone)
    return kNone;
  Node &n = nodes_[size_t(w)];
  set(n, "set_BackgroundColor", MonoPropertyCache::ScratchColor(0, 0, 0, 0), false);
  int32_t yes = 1;
  if (clip)
    set(n, "set_ClipChildren", &yes, false);
  return ok_ ? w : kNone;
}

uint32_t PuiBackend::skin_asset(Skin kind, float w, float h, float radius) {
  int pw = 1, ph = 1;
  SkinSize(kind, w, h, px_per_unit_, pw, ph);
  const uint64_t key = SkinKey(kind, pw, ph, radius);
  if (auto found = skins_.find(key); found != skins_.end())
    return found->second;
  const std::vector<unsigned char> pixels = SkinPixels(kind, w, h, radius, pw, ph);
  int32_t no = 0, rgba = 1; /* PixelFormat.Rgba */
  void *texture_args[] = {&pw, &ph, &no, &rgba};
  uint32_t texture = 0, asset = 0;
  MonoObject *tex = construct(b.texture, b.texture_ctor, texture_args, texture);
  MonoArray *array = tex ? mono_array_new(mono_domain_get(), mono_get_byte_class(),
                                          uint32_t(pixels.size()))
                         : nullptr;
  const uint32_t array_pin =
      array ? mono_gchandle_new(reinterpret_cast<MonoObject *>(array), 1) : 0;
  bool uploaded = false;
  if (array_pin) {
    std::memcpy(mono_array_addr_with_size(array, 1, 0), pixels.data(), pixels.size());
    int32_t level = 0;
    void *upload[] = {&level, array};
    uploaded = Try(b.set_pixels, tex, upload);
    mono_gchandle_free(array_pin);
  }
  void *asset_args[] = {tex};
  if (uploaded)
    construct(b.asset, b.asset_texture, asset_args, asset);
  if (!asset) {
    release_asset(texture);
    ok_ = false;
    return 0;
  }
  textures_.push_back(texture);
  skins_[key] = asset;
  return asset;
}

Widget PuiBackend::SkinBox(Widget parent, Box box, Skin kind, float radius) {
  const Widget w = append(parent, b.image_box, box);
  if (w == kNone)
    return kNone;
  Node &n = nodes_[size_t(w)];
  int32_t no = 0, stretch = 1; /* ImageScaleType.Stretch */
  set(n, "set_DisposeImageOutOfScreen", &no, false);
  set(n, "set_ImageScaleType", &stretch);
  if (const uint32_t asset = skin_asset(kind, box.w, box.h, radius))
    set(n, "set_Image", target(asset));
  return ok_ ? w : kNone;
}

Widget PuiBackend::Image(Widget parent, Box box, const std::string &uri) {
  const Widget w = append(parent, b.image_box, box);
  if (w == kNone)
    return kNone;
  Node &n = nodes_[size_t(w)];
  int32_t no = 0, inside = 2; /* ImageScaleType.AspectInside */
  set(n, "set_DisposeImageOutOfScreen", &no, false);
  set(n, "set_ImageScaleType", &inside);
  Picture(w, uri);
  return ok_ ? w : kNone;
}

Widget PuiBackend::Label(Widget parent, Box box, const TextStyle &style,
                         const std::string &text) {
  const Widget w = append(parent, b.label, box);
  if (w == kNone)
    return kNone;
  Node &n = nodes_[size_t(w)];
  /* UIFont is a struct: build it in a pinned box, hand the setter its value. */
  uint32_t font_pin = 0;
  MonoObject *boxed = mono_object_new(mono_domain_get(), b.font);
  if (boxed)
    font_pin = mono_gchandle_new(boxed, 1);
  /* Only the UI3 weights carry the console's symbol fallback: with Normal,
     Bold, Light or Medium the button glyphs (U+F880..) draw as a box. */
  static constexpr int32_t kUi3Weight[] = {kUi3Medium, kUi3Bold, kUi3Light,
                                           kUi3Medium};
  int32_t size = int32_t(std::lround(style.size * unit_)), font_style = 0,
          weight = style.weight >= kNormal && style.weight <= kMedium
                       ? kUi3Weight[style.weight]
                       : style.weight;
  void *font_args[] = {&size, &font_style, &weight};
  if (!font_pin || !Try(b.font_ctor, mono_object_unbox(boxed), font_args) ||
      !set(n, "set_Font", mono_object_unbox(boxed)))
    ok_ = false;
  if (font_pin)
    mono_gchandle_free(font_pin);
  set(n, "set_TextColor",
      MonoPropertyCache::ScratchColor(style.colour.r, style.colour.g,
                                      style.colour.b, 1));
  int32_t no = 0, one = 1, align = style.align, trim = style.trim;
  set(n, "set_EnableThemedColor", &no, false);
  set(n, "set_EnableStringifiedJsonWithId", &no, false);
  set(n, "set_MaxLineCount", &one, false);
  set(n, "set_HorizontalAlignment", &align);
  set(n, "set_TextTrimming", &trim, false);
  Text(w, text);
  return ok_ ? w : kNone;
}

void PuiBackend::Geometry(Widget w, Box box) {
  Node *n = node(w);
  if (!n || w == kScreen)
    return;
  float x = box.x * unit_, y = box.y * unit_, width = box.w * unit_,
        height = box.h * unit_;
  /* Label overrides Y to keep its baseline: MethodOf finds its own setter. */
  if (x != n->x && set(*n, "set_X", &x))
    n->x = x;
  if (y != n->y && set(*n, "set_Y", &y))
    n->y = y;
  if (width != n->w && set(*n, "set_Width", &width))
    n->w = width;
  if (height != n->h && set(*n, "set_Height", &height))
    n->h = height;
}

void PuiBackend::Show(Widget w, bool on) {
  Node *n = node(w);
  int32_t visible = on;
  if (n && w != kScreen && n->visible != visible && set(*n, "set_Visible", &visible))
    n->visible = visible;
}

void PuiBackend::Alpha(Widget w, float a) {
  Node *n = node(w);
  if (n && w != kScreen && std::fabs(n->alpha - a) > 0.001f &&
      set(*n, "set_Opacity", &a))
    n->alpha = a;
}

void PuiBackend::Text(Widget w, const std::string &text) {
  Node *n = node(w);
  if (!n || w == kScreen || n->klass != b.label || n->text == text)
    return;
  ManagedText managed(text.c_str());
  if (managed.Get() && set(*n, "set_Text", managed.Get()))
    n->text = text;
}

void PuiBackend::Tint(Widget w, Rgb c, float a) {
  Node *n = node(w);
  if (!n || w == kScreen)
    return;
  if (n->klass == b.label) {
    a = 1;
  } else if (n->klass != b.image_box) {
    return;
  }
  const float want[4] = {c.r, c.g, c.b, a};
  bool same = true;
  for (int i = 0; i < 4; ++i)
    same = same && std::fabs(n->tint[i] - want[i]) < 0.002f;
  if (same)
    return;
  const char *setter = n->klass == b.label ? "set_TextColor" : "set_FilterColor";
  if (set(*n, setter, MonoPropertyCache::ScratchColor(c.r, c.g, c.b, a)))
    std::memcpy(n->tint, want, sizeof want);
}

void PuiBackend::SetTrim(Widget w, int trim) {
  Node *n = node(w);
  int32_t value = trim;
  if (n && w != kScreen && n->klass == b.label)
    set(*n, "set_TextTrimming", &value, false);
}

/* Kabuki's pop: a UI2 widget's Transform setter accepts only null (13.20), so
   the widget's own Transform is asked for (or given one through
   ResetTransform) and scaled in place. Without one, nothing: the caller fades. */
void PuiBackend::Scale(Widget w, float s) {
  Node *n = node(w);
  MonoObject *obj = n && w != kScreen ? target(n->handle) : nullptr;
  if (!obj || !scaling_ || std::fabs(s - n->scale) < 0.0005f)
    return;
  if (!n->transform) {
    MonoObject *t = nullptr;
    Try(Reflect::MethodOf(obj, "get_Transform", 0), obj, nullptr, &t);
    if (!t) {
      static MonoClass *transform_class = nullptr;
      if (!transform_class)
        if (MonoImage *pui = getDLLimage("Sce.PlayStation.PUI.dll"))
          transform_class = mono_class_from_name(pui, "Sce.PlayStation.PUI", "Transform");
      uint32_t pin = 0;
      if (MonoObject *fresh = create(transform_class, pin)) {
        void *args[] = {fresh};
        if (Try(Exact(transform_class ? mono_object_get_class(obj) : nullptr,
                      "ResetTransform", {"Sce.PlayStation.PUI.Transform"}),
                obj, args))
          Try(Reflect::MethodOf(obj, "get_Transform", 0), obj, nullptr, &t);
      }
      if (pin)
        mono_gchandle_free(pin);
    }
    if (!t) {
      scaling_ = false;
      LOG_INFO("[KIT] scale unavailable; fade only");
      return;
    }
    n->transform = mono_gchandle_new(t, 1);
    MonoObject *centre = nullptr;
    Try(Reflect::MethodOf(t, "get_PivotIsCenter", 0), t, nullptr, &centre);
    n->pivot_centre = centre && *static_cast<unsigned char *>(mono_object_unbox(centre));
    n->base = {n->x, n->y, n->w, n->h};
  }
  MonoObject *t = target(n->transform);
  float v[3] = {s, s, 1};
  void *args[] = {v};
  if (!Try(Reflect::MethodOf(t, "set_Scale", 1), t, args)) {
    scaling_ = false;
    LOG_INFO("[KIT] scale failed; fade only");
    return;
  }
  Try(Exact(mono_object_get_class(obj), "NotifyTransformChanged", {}), obj, nullptr);
  n->scale = s;
  if (!n->pivot_centre) { /* scaled about its top left: keep its centre */
    float x = n->base.x + (1 - s) * n->base.w / 2, y = n->base.y + (1 - s) * n->base.h / 2;
    if (x != n->x && set(*n, "set_X", &x, false))
      n->x = x;
    if (y != n->y && set(*n, "set_Y", &y, false))
      n->y = y;
  }
}

void PuiBackend::Picture(Widget w, const std::string &uri) {
  Node *n = node(w);
  if (!n || w == kScreen || n->klass != b.image_box || n->uri == uri)
    return;
  n->uri = uri;
  if (uri.empty() || (uri[0] == '/' && access(uri.c_str(), R_OK) != 0)) {
    /* a missing file is no error: the picture stays empty */
    set(*n, "set_Image", nullptr, false);
    release_asset(n->asset);
    return;
  }
  ManagedText address((uri[0] == '/' ? "file://" + uri : uri).c_str());
  void *args[] = {address.Get()};
  uint32_t asset = 0;
  /* a file: decoded no larger than its box on screen, and still (an
     animated one is decoded whole otherwise) */
  uint32_t options_pin = 0;
  MonoObject *options = uri[0] == '/' ? fitted_options(n->w, n->h, options_pin) : nullptr;
  void *fitted_args[] = {address.Get(), options};
  if (address.Get() && options)
    construct(b.asset, b.asset_uri_options, fitted_args, asset);
  if (options_pin)
    mono_gchandle_free(options_pin);
  if (address.Get() && (asset || construct(b.asset, b.asset_uri, args, asset)) &&
      set(*n, "set_Image", target(asset), false)) {
    release_asset(n->asset);
    n->asset = asset;
    return;
  }
  release_asset(asset);
  LOG_WARN("[KIT] picture %s not loaded", uri.c_str());
}

/* The glass focus: a UI3 scene above the caller's, with invisible UI3 anchor
   widgets PUI's FocusManager focuses ("system" mode in Kabuki). Kabuki's
   self-driven FocusRenderWidget mode froze ShellUI and is not used. */
bool PuiBackend::glass_attach() {
  glass_tried_ = true;
  MonoObject *host = target(scene_);
  if (!host || !b.ui3_scene || !b.ui3_widget || !b.scene_root ||
      !b.widget_append || !b.widget_focus || !b.scene_focusable) {
    LOG_INFO("[KIT] glass focus unavailable; painted ring");
    return false;
  }
  MonoObject *scene = create(b.ui3_scene, ui3_scene_);
  if (!scene)
    return false;
  if (b.scene_load && !Try(b.scene_load, scene, nullptr))
    LOG_WARN("[KIT] glass: LoadSync threw (continuing)");
  int32_t yes = 1, no = 0;
  call_setter(scene, "set_ScreenFixedTransform", &yes);
  call_setter(scene, "set_ScreenRenderOverlay", &yes);
  void *focusable[] = {&no};
  Try(b.scene_focusable, scene, focusable);
  MonoObject *root = nullptr;
  if (!Try(b.scene_root, scene, nullptr, &root) || !root) {
    glass_detach();
    return false;
  }
  ui3_root_ = mono_gchandle_new(root, 1);
  MonoObject *width = nullptr;
  ui3_unit_ = unit_;
  if (b.scene_design_width && Try(b.scene_design_width, scene, nullptr, &width) &&
      width) {
    const float w = *static_cast<float *>(mono_object_unbox(width));
    if (w >= 640 && w <= 8192)
      ui3_unit_ = w / 1920;
  }
  void *add[] = {scene};
  if (!Try(Reflect::MethodOf(host, "AddScene", 1), host, add)) {
    LOG_WARN("[KIT] glass: AddScene failed; painted ring");
    glass_detach();
    return false;
  }
  LOG_INFO("[KIT] glass focus attached unit=%.3f scene=%p", ui3_unit_,
           static_cast<void *>(target(ui3_scene_)));
  return true;
}

bool PuiBackend::glass_place(const FocusSpot &f, int presses) {
  Anchor &a = anchors_[f.id];
  MonoObject *root = target(ui3_root_);
  if (!a.handle) {
    MonoObject *anchor = create(b.ui3_widget, a.handle);
    if (!anchor || !root)
      return false;
    int32_t yes = 1;
    if (b.rounded_style >= 0)
      call_setter(anchor, "set_FocusStyle", &b.rounded_style);
    call_setter(anchor, "set_Focusable", &yes);
    void *child[] = {anchor};
    if (!Try(b.widget_append, root, child))
      return false;
  }
  MonoObject *anchor = target(a.handle);
  float x = f.box.x * ui3_unit_, y = f.box.y * ui3_unit_, w = f.box.w * ui3_unit_,
        h = f.box.h * ui3_unit_, r = f.radius * ui3_unit_;
  bool good = true;
  if (x != a.x && (good = good && call_setter(anchor, "set_X", &x)))
    a.x = x;
  if (y != a.y && (good = good && call_setter(anchor, "set_Y", &y)))
    a.y = y;
  if (w != a.w && (good = good && call_setter(anchor, "set_Width", &w)))
    a.w = w;
  if (h != a.h && (good = good && call_setter(anchor, "set_Height", &h)))
    a.h = h;
  if (r != a.r && call_setter(anchor, "set_BorderRadius", &r))
    a.r = r;
  if (!good)
    return false;
  if (!glass_shown_) {
    int32_t yes = 1;
    void *args[] = {&yes};
    if (!Try(b.scene_focusable, target(ui3_scene_), args))
      return false;
  }
  if (f.id != bound_ && !Try(b.widget_focus, anchor, nullptr))
    return false;
  if (glass_shown_ && f.id == bound_ && presses != presses_ && b.widget_press) {
    int32_t repeat = 0;
    void *args[] = {&repeat};
    if (!Try(b.widget_press, anchor, args))
      b.widget_press = nullptr; /* an extra: dropped alone */
  }
  glass_shown_ = true;
  bound_ = f.id;
  presses_ = presses;
  return true;
}

void PuiBackend::glass_hide() {
  if (!glass_shown_)
    return;
  if (bound_ >= 0 && b.widget_release)
    Try(b.widget_release, target(anchors_[bound_].handle), nullptr);
  int32_t no = 0;
  void *args[] = {&no};
  Try(b.scene_focusable, target(ui3_scene_), args);
  glass_shown_ = false;
  bound_ = -1;
}

void PuiBackend::glass_detach() {
  glass_hide();
  if (MonoObject *scene = target(ui3_scene_))
    Try(b.scene_remove, scene, nullptr);
  for (Anchor &a : anchors_) {
    if (a.handle)
      mono_gchandle_free(a.handle);
    a = Anchor{};
  }
  for (uint32_t *h : {&ui3_root_, &ui3_scene_})
    if (*h) {
      mono_gchandle_free(*h);
      *h = 0;
    }
  glass_tried_ = glass_ok_ = glass_shown_ = false;
  presses_ = -1;
}

/* Without UI3: a painted ring on top of everything, 4 units outside. */
bool PuiBackend::ring_place(const FocusSpot &f) {
  constexpr float kOut = 4;
  const Box box{f.box.x - kOut, f.box.y - kOut, f.box.w + 2 * kOut,
                f.box.h + 2 * kOut};
  if (f.id < 0) {
    Show(ring_, false);
    return false;
  }
  /* the ring's picture is painted for its size: a new size makes a new one */
  if (ring_ != kNone) {
    Node &n = nodes_[size_t(ring_)];
    if (std::fabs(n.w - box.w * unit_) > 0.5f || std::fabs(n.h - box.h * unit_) > 0.5f) {
      if (const uint32_t asset = skin_asset(Skin::Ring, box.w, box.h, f.radius + kOut))
        set(n, "set_Image", target(asset));
    }
  } else {
    ring_ = SkinBox(kScreen, box, Skin::Ring, f.radius + kOut);
  }
  Geometry(ring_, box);
  Show(ring_, true);
  return false;
}

bool PuiBackend::Focus(const FocusSpot &spot, int presses) {
  if (!ok_)
    return false;
  if (!glass_tried_) {
    glass_ok_ = glass_attach();
    glass_tried_ = true; /* once: a failed attach is not retried each frame */
  }
  if (spot.id >= 64) {
    ok_ = false; /* ids are 0..63 */
    return false;
  }
  if (glass_ok_) {
    if (spot.id < 0) {
      glass_hide();
      return true;
    }
    if (glass_place(spot, presses))
      return true;
    LOG_WARN("[KIT] glass focus failed; painted ring");
    glass_detach();
    glass_tried_ = true; /* no second attempt */
    glass_ok_ = false;
  }
  return ring_place(spot);
}

void PuiBackend::Play(Sound sound) { PlaySound(sound); }

} // namespace AniketosUI::Kit
