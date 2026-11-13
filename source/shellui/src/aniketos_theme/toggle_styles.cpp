#include "aniketos_theme/toggle_styles.hpp"
#include "aniketos_theme/toggle_style_table.hpp"
#include "aniketos_theme/customization.hpp"
#include "aniketos_theme/mono_text.hpp"
#include "aniketos_ui/mono_reflect.hpp"
#include "aniketos_ui/monotonic_clock.hpp"
#include "aniketos_ui/ui_color.hpp"

#include "external_symbols.hpp"
#include "hooked_funcs.hpp"
#include "x5guard/diag.hpp"

#include <onion/log.h>

#include "onion_cjson.hpp"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace AniketosTheme::ToggleStyles {
namespace {

using AniketosUI::UIColor;
namespace Reflect = AniketosUI::Reflect;

int wanted_style() {
  return CustomizationOn() ? g_settings.shell_toggle_style : 0;
}

const Style *chosen() {
  const int index = wanted_style() - 1;
  const std::vector<Style> &all = styles();
  return index >= 0 && index < static_cast<int>(all.size())
             ? &all[static_cast<size_t>(index)]
             : nullptr;
}

constexpr const char *kPieceName = "id_aniketos_toggle_piece";

struct Tracked {
  uint32_t owner = 0; /* weak: the switch */
  uint32_t frame = 0; /* weak: its own frame panel, once the system coloured it */
  uint32_t fill = 0;  /* weak: its thumb, the same */
  std::vector<uint32_t> pieces; /* weak: the panels the style added */
  int style = 0;
  bool on = false;
  uint64_t changed_ms = 0; /* when it changed position; 0: at rest */
  /* What the style took off the system's two panels, for when it goes. */
  UIColor frame_color{}, fill_color{};
  float frame_border = 0.0f, fill_border = 0.0f;
  bool frame_clip = false;
};

MonoClass *s_panel_class = nullptr;
std::vector<Tracked> s_tracked;
bool s_logged = false;
/* Above zero while this file is setting properties itself: its own panels
   pass through the same background hook and are to be left as they are. */
int s_own_calls = 0;
/* The colour space the system gives its own switch colours in; ours are
   handed over in the same one. */
int32_t s_color_space = 0;

MonoObject *call(MonoObject *object, const char *name, void **args = nullptr,
                 int argc = 0) {
  MonoMethod *found = Reflect::MethodOf(object, name, argc);
  if (!found)
    return nullptr;
  MonoObject *exception = nullptr;
  MonoObject *result = mono_runtime_invoke(found, object, args, &exception);
  return exception ? nullptr : result;
}

template <typename Value>
void set_property(MonoObject *object, const char *setter, Value value) {
  void *args[1] = {&value};
  call(object, setter, args, 1);
}

bool boolean(MonoObject *object, const char *getter, bool fallback) {
  MonoObject *boxed = call(object, getter);
  return boxed ? *static_cast<bool *>(mono_object_unbox(boxed)) : fallback;
}

int integer(MonoObject *object, const char *getter, int fallback) {
  MonoObject *boxed = call(object, getter);
  return boxed ? *static_cast<int *>(mono_object_unbox(boxed)) : fallback;
}

/* Takes the style's panels off the switch again. */
void remove_pieces(Tracked &entry) {
  MonoObject *frame = Reflect::Target(entry.frame);
  for (uint32_t &handle : entry.pieces) {
    MonoObject *panel = Reflect::Target(handle);
    if (frame && panel) {
      void *args[1] = {panel};
      call(frame, "RemoveChild", args, 1);
    }
    Reflect::Release(handle);
  }
  entry.pieces.clear();
}

/* The system's own look back on a switch the style has left. */
void restore(Tracked &entry) {
  remove_pieces(entry);
  if (MonoObject *frame = Reflect::Target(entry.frame)) {
    set_property(frame, "set_ClipChildren", entry.frame_clip);
    set_property(frame, "set_BorderWidth", entry.frame_border);
    set_property(frame, "set_BackgroundColor", entry.frame_color);
  }
  if (MonoObject *fill = Reflect::Target(entry.fill)) {
    set_property(fill, "set_BorderWidth", entry.fill_border);
    set_property(fill, "set_BackgroundColor", entry.fill_color);
  }
}

void forget(Tracked &entry) {
  for (uint32_t &handle : entry.pieces)
    Reflect::Release(handle);
  Reflect::Release(entry.frame);
  Reflect::Release(entry.fill);
  Reflect::Release(entry.owner);
}

/* The entry of a switch, made the first time either of its panels is seen.
   Null when no more can be tracked: that one keeps the system's look. */
Tracked *tracked_switch(MonoObject *owner) {
  for (Tracked &entry : s_tracked)
    if (Reflect::Target(entry.owner) == owner)
      return &entry;
  /* drop the switches that are gone before taking a new one */
  for (size_t i = 0; i < s_tracked.size();) {
    if (Reflect::Target(s_tracked[i].owner)) {
      ++i;
      continue;
    }
    forget(s_tracked[i]);
    s_tracked.erase(s_tracked.begin() + static_cast<long>(i));
  }
  if (s_tracked.size() >= 96)
    return nullptr;
  Tracked fresh;
  Reflect::Hold(fresh.owner, owner);
  s_tracked.push_back(std::move(fresh));
  return &s_tracked.back();
}

/* The switch a frame or thumb panel belongs to, or null when the panel's
   parent is a check box of another kind (a tick box, a radio button). */
MonoObject *switch_of(MonoObject *panel) {
  MonoObject *parent = call(panel, "get_Parent");
  if (!parent)
    return nullptr;
  return integer(parent, "get_Style", -1) == 4 /* CheckBoxStyle.Switch */
             ? parent
             : nullptr;
}

/* Puts one piece where it is `elapsed` seconds after the switch changed
   position (or at rest in it, when settled). */
void place(MonoObject *panel, const Style &style, const Piece &part, bool on,
           float elapsed, bool settled) {
  const Shape shape = ShapeOf(style, part, on, elapsed, settled);
  const auto color = [](const float c[4]) {
    return UIColor{c[0], c[1], c[2], c[3], s_color_space};
  };
  set_property(panel, "set_X", shape.x);
  set_property(panel, "set_Y", shape.y);
  set_property(panel, "set_Width", shape.w);
  set_property(panel, "set_Height", shape.h);
  set_property(panel, "set_BorderRadius", shape.radius);
  set_property(panel, "set_BackgroundColor", color(shape.fill));
  if (shape.border_width > 0.0f) {
    set_property(panel, "set_BorderWidth", shape.border_width);
    set_property(panel, "set_BorderColor", color(shape.border));
  }
  set_property(panel, "set_Opacity", shape.opacity);
}

void place_all(Tracked &entry, const Style &style, float elapsed,
               bool settled) {
  for (size_t i = 0; i < entry.pieces.size() && i < style.pieces.size(); ++i)
    if (MonoObject *panel = Reflect::Target(entry.pieces[i]))
      place(panel, style, style.pieces[i], entry.on, elapsed, settled);
}

bool build(Tracked &entry, MonoObject *frame, const Style &style) {
  if (!s_panel_class || !mono_gchandle_new_weakref)
    return false;
  for (size_t i = 0; i < style.pieces.size(); ++i) {
    MonoObject *panel = mono_object_new(mono_domain_get(), s_panel_class);
    if (!panel)
      return false;
    mono_runtime_object_init(panel);
    void *name[1] = {mono_string_new(mono_domain_get(), kPieceName)};
    call(panel, "set_Name", name, 1);
    void *child[1] = {panel};
    call(frame, "AppendChild", child, 1);
    entry.pieces.push_back(mono_gchandle_new_weakref(panel, false));
  }
  return true;
}

/* The system is colouring a switch's frame: make it ours. False when it could
   not be: the frame stays the system's. */
bool style_frame(Tracked &entry, MonoObject *frame, MonoObject *owner,
                 const Style &style) {
  const int wanted = wanted_style();
  const bool same_frame = Reflect::Target(entry.frame) == frame;
  const bool whole = same_frame && entry.style == wanted &&
                     entry.pieces.size() == style.pieces.size() &&
                     !entry.pieces.empty() &&
                     Reflect::Target(entry.pieces.front());
  if (!whole) {
    remove_pieces(entry);
    entry.style = wanted;
    if (!same_frame) {
      Reflect::Hold(entry.frame, frame);
      Reflect::FloatProperty(frame, "get_BorderWidth", &entry.frame_border);
      entry.frame_clip = boolean(frame, "get_ClipChildren", false);
    }
    if (!build(entry, frame, style)) {
      remove_pieces(entry);
      return false;
    }
    entry.on = boolean(owner, "get_Checked", false);
    entry.changed_ms = 0;
    place_all(entry, style, 0.0f, true);
  }
  set_property(frame, "set_BorderWidth", 0.0f);
  set_property(frame, "set_ClipChildren", style.clip);
  if (!s_logged) {
    s_logged = true;
    LOG_INFO("[TOGGLES] first switch styled style='%s' pieces=%zu",
             style.name, entry.pieces.size());
  }
  return true;
}

void strip_fill(Tracked &entry, MonoObject *fill) {
  if (Reflect::Target(entry.fill) != fill) {
    Reflect::Hold(entry.fill, fill);
    Reflect::FloatProperty(fill, "get_BorderWidth", &entry.fill_border);
  }
  set_property(fill, "set_BorderWidth", 0.0f);
}

} // namespace

void Install(MonoImage *pui) {
  X5Guard::Diag::Scope scope("ToggleStyles");
  s_panel_class = pui ? mono_class_from_name(pui, "Sce.PlayStation.PUI.UI3",
                                             "Panel")
                      : nullptr;
  if (!X5Guard::Diag::Note(X5Guard::Diag::Kind::Class,
                           "Sce.PlayStation.PUI.UI3.Panel",
                           s_panel_class != nullptr,
                           pui ? "not in PUI" : "PUI image not loaded"))
    X5Guard::Diag::FeatureOff("ToggleStyles", "UI3.Panel class not found");
  LOG_INFO("[TOGGLES] panel class=%d styles=%zu", s_panel_class ? 1 : 0,
           styles().size());
}

int Current() { return wanted_style(); }

int Count() { return static_cast<int>(styles().size()) + 1; }

const char *Name(int style) {
  const std::vector<Style> &all = styles();
  return style >= 1 && style <= static_cast<int>(all.size())
             ? all[static_cast<size_t>(style - 1)].name
             : nullptr;
}

cJSON *PreviewJson() {
  const auto argb = [](uint32_t value) {
    char text[10];
    std::snprintf(text, sizeof(text), "#%08x", value);
    return cJSON_CreateString(text);
  };
  const auto look = [&argb](const Look &l) {
    cJSON *out = cJSON_CreateArray();
    for (const float n : {l.x, l.y, l.w, l.h})
      cJSON_AddItemToArray(out, cJSON_CreateNumber(n));
    cJSON_AddItemToArray(out, argb(l.fill));
    cJSON_AddItemToArray(out, argb(l.border));
    return out;
  };
  cJSON *all = cJSON_CreateArray();
  cJSON_AddItemToArray(all, cJSON_CreateNull());
  for (const Style &style : styles()) {
    cJSON *out = cJSON_CreateObject();
    cJSON_AddStringToObject(out, "name", style.name);
    cJSON_AddNumberToObject(out, "w", style.width);
    cJSON_AddNumberToObject(out, "h", style.height);
    cJSON_AddBoolToObject(out, "clip", style.clip);
    cJSON *pieces = cJSON_AddArrayToObject(out, "pieces");
    for (const Piece &p : style.pieces) {
      cJSON *piece = cJSON_CreateObject();
      cJSON_AddItemToObject(piece, "off", look(p.off));
      cJSON_AddItemToObject(piece, "on", look(p.on));
      cJSON_AddNumberToObject(piece, "bw", p.border_width);
      cJSON_AddNumberToObject(piece, "s", p.seconds);
      cJSON_AddNumberToObject(piece, "d", p.delay);
      cJSON_AddItemToObject(piece, "curve", cJSON_CreateFloatArray(p.curve, 4));
      cJSON_AddNumberToObject(piece, "cs", p.color_seconds);
      cJSON_AddNumberToObject(piece, "cd", p.color_delay);
      cJSON *path = cJSON_AddArrayToObject(piece, "path");
      for (const Key &key : p.path) {
        cJSON *k = cJSON_CreateArray();
        cJSON_AddItemToArray(k, cJSON_CreateNumber(key.at));
        cJSON_AddItemToArray(k, cJSON_CreateNumber(key.dx));
        cJSON_AddItemToArray(path, k);
      }
      cJSON_AddNumberToObject(piece, "ps", p.path_seconds);
      cJSON_AddBoolToObject(piece, "dip", p.dip);
      cJSON_AddBoolToObject(piece, "snap", p.snap_off);
      cJSON_AddItemToArray(pieces, piece);
    }
    cJSON_AddItemToArray(all, out);
  }
  return all;
}

bool OnPanelBackground(MonoObject *panel, UIColor &color) {
  if (s_own_calls > 0)
    return true; /* a panel of ours: as set, untouched by any theme */
  const Style *style = chosen();
  if (!style || !panel || !s_panel_class || !mono_gchandle_new_weakref ||
      !shellui_hooks_are_ready())
    return false;
  ++s_own_calls;
  bool styled = false;
  /* every Panel colour set in ShellUI passes here: the name is read direct
     and compared in place */
  MonoString *name = nullptr;
  if (!Reflect::Read(panel, "get_Name", &name))
    name = reinterpret_cast<MonoString *>(call(panel, "get_Name"));
  const bool frame = MonoText::EqualsAscii(name, "CheckBoxFrame");
  if (frame || MonoText::EqualsAscii(name, "CheckBoxFill")) {
    MonoObject *owner = switch_of(panel);
    if (Tracked *entry = owner ? tracked_switch(owner) : nullptr) {
      /* the system's two panels turn invisible; the style's own, on the
         frame, are what is seen */
      s_color_space = color.color_space;
      (frame ? entry->frame_color : entry->fill_color) = color;
      if (frame) {
        styled = style_frame(*entry, panel, owner, *style);
      } else {
        strip_fill(*entry, panel);
        styled = true;
      }
      if (styled)
        color.a = 0.0f;
    }
  }
  --s_own_calls;
  return styled;
}

void Tick() {
  if (s_tracked.empty())
    return;
  const Style *style = chosen();
  if (!style) {
    ++s_own_calls;
    for (Tracked &entry : s_tracked) {
      restore(entry);
      forget(entry);
    }
    s_tracked.clear();
    --s_own_calls;
    return;
  }
  const uint64_t now = AniketosUI::MonotonicMs();
  ++s_own_calls;
  for (Tracked &entry : s_tracked) {
    if (entry.style != wanted_style() || entry.pieces.empty())
      continue;
    MonoObject *frame = Reflect::Target(entry.frame);
    /* a frame, every frame: both are plain reads, called direct */
    MonoObject *owner = nullptr;
    if (frame && !Reflect::Read(frame, "get_Parent", &owner))
      owner = call(frame, "get_Parent");
    if (!owner)
      continue;
    bool on = entry.on;
    if (!Reflect::Read(owner, "get_Checked", &on))
      on = boolean(owner, "get_Checked", entry.on);
    if (on != entry.on) {
      entry.on = on;
      entry.changed_ms = now;
    }
    if (!entry.changed_ms)
      continue;
    const float elapsed = static_cast<float>(now - entry.changed_ms) / 1000.0f;
    const bool done = elapsed >= longest(*style);
    place_all(entry, *style, elapsed, done);
    if (done)
      entry.changed_ms = 0;
  }
  --s_own_calls;
}

} // namespace AniketosTheme::ToggleStyles
