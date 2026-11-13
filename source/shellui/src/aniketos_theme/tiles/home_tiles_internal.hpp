/* What the tile focus hooks and the space switcher labels share. */
/* Contains code ported from ZhiThemes (https://github.com/itsRealZhi/ZhiThemes),
   Copyright (C) 2026 Zhi (ZhiThemes author), GNU GPL v3 or later, with the
   GPL 7(b) attribution term in docs/licenses/ZhiThemes-NOTICE.txt.
   ZhiThemes by Zhi - modified for AniketosHEN. */
#pragma once

#include "aniketos_ui/mono_reflect.hpp"

#include <algorithm>
#include <cstdint>
#include <string>
#include <vector>

/* Themes r2: the focus frame's shape and colour table, as plain maths (the
   host tests check them). Units are Zhi's: focusThickness 6 = the stock line,
   12 = double, 0 = stock; focusGap and focusCorners in screen pixels. */
namespace AniketosTheme::HomeTiles::FocusShape {

/* What a line property (Thickness, ThicknessPixel) becomes for the theme. */
inline float ScaledThickness(float stock, float theme_thickness) {
  return theme_thickness > 0 ? stock * theme_thickness / 6.0f : stock;
}

/* How far the frame rectangle grows on every side, before the in/out scale:
   the extra line width (the line grows inwards from the rectangle's edge, so
   the rectangle grows by as much to make it grow outwards) plus the gap. */
inline float Growth(float stock_pixel_thickness, float theme_thickness,
                    float gap) {
  const float extra =
      theme_thickness > 0
          ? ScaledThickness(stock_pixel_thickness, theme_thickness) -
                stock_pixel_thickness
          : 0.0f;
  return extra + gap;
}

struct Box {
  float x = 0, y = 0, w = 0, h = 0;
  bool operator==(const Box &o) const {
    return x == o.x && y == o.y && w == o.w && h == o.h;
  }
};

/* The box grown by `by` on every side; a negative gap never shrinks it
   below 2 px. */
inline Box Grow(Box box, float by) {
  const float least = -(std::min(box.w, box.h) - 2.0f) * 0.5f;
  by = std::max(by, std::min(least, 0.0f));
  return {box.x - by, box.y - by, box.w + 2 * by, box.h + 2 * by};
}

/* One entry of the shimmer colour table (port of Zhi's make_table_texture):
   rgba in 0..1, tint rgba or null (stock colour), solid = every entry the
   tint, gain = focusIntensity (above 1 the entry is HDR). */
inline void TintTableEntry(float rgba[4], const float *tint, bool solid,
                           float gain) {
  const float light = std::max(rgba[0], std::max(rgba[1], rgba[2]));
  if (tint) {
    for (int k = 0; k < 3; ++k)
      rgba[k] = solid ? tint[k] : tint[k] * light;
    rgba[3] = tint[3];
  }
  for (int k = 0; k < 3; ++k)
    rgba[k] *= gain;
}

inline float ClampIntensity(double intensity) {
  return static_cast<float>(std::clamp(intensity, 0.1, 4.0));
}

} // namespace AniketosTheme::HomeTiles::FocusShape

namespace AniketosTheme::HomeTiles {

using StringGetter = MonoString *(*)(MonoObject *);

/* Resolved by Install, whatever became of its hooks: the labels work without
   them. Null on a build that lacks them. */
extern MonoClass *s_pui_widget_class;
extern MonoClass *s_focus_settings_class;
extern StringGetter s_get_test_id;

inline uint32_t &handle_of(uint32_t &entry) { return entry; }
template <typename Entry> uint32_t &handle_of(Entry &entry) {
  return entry.handle;
}

/* For a list of weak handles, or of structs holding one: visits the live
   objects until visit(entry, object) returns true, and gives back that entry.
   Handles of collected objects are freed on the way. */
template <typename Entry, typename Visit>
Entry *visit_live(std::vector<Entry> &entries, Visit visit) {
  for (auto it = entries.begin(); it != entries.end();) {
    uint32_t &handle = handle_of(*it);
    MonoObject *object = AniketosUI::Reflect::Target(handle);
    if (!object) {
      AniketosUI::Reflect::Release(handle);
      it = entries.erase(it);
      continue;
    }
    if (visit(*it, object))
      return &*it;
    ++it;
  }
  return nullptr;
}

template <typename Entry>
Entry *find_live(std::vector<Entry> &entries, MonoObject *object) {
  return visit_live(entries, [object](Entry &, MonoObject *live) {
    return live == object;
  });
}

/* 0 when there is no object, or no weak handles in this runtime. */
inline uint32_t weak_handle(MonoObject *object) {
  uint32_t handle = 0;
  AniketosUI::Reflect::Hold(handle, object);
  return handle;
}

} // namespace AniketosTheme::HomeTiles

namespace AniketosTheme::SpaceSwitcherLabels {

/* Fed by the focus layer hook, with every layer's test id. */
void RememberFocusLayer(MonoObject *widget, const std::string &test_id);
void RememberFocusPadding(MonoObject *settings, const std::string &test_id);

} // namespace AniketosTheme::SpaceSwitcherLabels
