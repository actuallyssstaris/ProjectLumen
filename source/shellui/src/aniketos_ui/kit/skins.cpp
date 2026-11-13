/* Kabuki kit skins. Ported and adapted from Kabuki
 * (https://github.com/stupiditytries/kabuki-ps5, src/ui/native_layout.hpp),
 * Copyright (C) stupiditytries, GPL-3.0-or-later. */
#include "aniketos_ui/kit/skins.hpp"

#include <algorithm>
#include <cmath>

namespace AniketosUI::Kit {
namespace {

/* The console's dim over the screen, down its height (Kabuki's measured
   profile, without its rail-side darkening). */
float veil_profile(float y) {
  struct Stop {
    float y, a;
  };
  static constexpr Stop s[] = {
      {0, 0.94f},   {90, 0.94f},  {135, 0.87f}, {180, 0.81f},
      {225, 0.72f}, {270, 0.61f}, {315, 0.54f}, {360, 0.53f},
      {630, 0.53f}, {675, 0.57f}, {720, 0.64f}, {765, 0.71f},
      {810, 0.77f}, {855, 0.82f}, {900, 0.84f}, {1080, 0.80f}};
  constexpr int n = sizeof s / sizeof s[0];
  if (y <= s[0].y)
    return s[0].a;
  for (int i = 1; i < n; ++i)
    if (y <= s[i].y)
      return s[i - 1].a +
             (s[i].a - s[i - 1].a) * (y - s[i - 1].y) / (s[i].y - s[i - 1].y);
  return s[n - 1].a;
}

/* Signed distance (units) from (x, y) to a w x h rounded rectangle at the
   origin: negative inside. */
float rounded_distance(float x, float y, float w, float h, float radius) {
  const float r = std::clamp(radius, 0.0f, std::min(w, h) / 2);
  const float qx = std::fabs(x - w / 2) - (w / 2 - r);
  const float qy = std::fabs(y - h / 2) - (h / 2 - r);
  const float ox = std::max(qx, 0.0f), oy = std::max(qy, 0.0f);
  return std::sqrt(ox * ox + oy * oy) + std::min(std::max(qx, qy), 0.0f) - r;
}

} // namespace

Rgb RingColour(float degrees) {
  struct Stop {
    float d;
    unsigned char r, g, b;
  };
  static constexpr Stop s[] = {
      {0, 132, 134, 149},   {22, 110, 114, 123},  {44, 81, 89, 92},
      {66, 71, 75, 78},     {88, 73, 81, 84},     {110, 96, 101, 107},
      {132, 116, 120, 129}, {154, 133, 135, 148}, {176, 131, 134, 153},
      {198, 146, 142, 159}, {220, 158, 148, 159}, {242, 161, 147, 162},
      {264, 131, 134, 153}, {286, 131, 134, 149}, {330, 126, 129, 148},
      {352, 128, 134, 150}};
  constexpr int n = sizeof s / sizeof s[0];
  for (int i = 0; i < n; ++i) {
    const Stop &a = s[i];
    const Stop &b = s[(i + 1) % n];
    const float end = i + 1 < n ? b.d : b.d + 360;
    const float at = degrees < a.d ? degrees + 360 : degrees;
    if (at >= a.d && at <= end) {
      const float t = (at - a.d) / (end - a.d);
      return {(a.r + (b.r - a.r) * t) / 255, (a.g + (b.g - a.g) * t) / 255,
              (a.b + (b.b - a.b) * t) / 255};
    }
  }
  return {s[0].r / 255.f, s[0].g / 255.f, s[0].b / 255.f};
}

void SkinSize(Skin kind, float w, float h, float px_per_unit, int &pw,
              int &ph) {
  float scale = px_per_unit;
  switch (kind) {
  case Skin::Veil:
    pw = 64;
    ph = 270;
    return;
  case Skin::Glow:
    pw = 64;
    ph = 32;
    return;
  case Skin::Separator:
    pw = 64;
    ph = std::max(1, int(std::lround(h * scale)));
    return;
  case Skin::Card:
  case Skin::Shadow:
  case Skin::Fade:
    scale = std::min(scale, 1.0f);
    break;
  default:
    break;
  }
  pw = std::max(1, int(std::lround(w * scale)));
  ph = std::max(1, int(std::lround(h * scale)));
}

std::vector<unsigned char> SkinPixels(Skin kind, float w, float h, float radius,
                                      int pw, int ph) {
  std::vector<unsigned char> pixels(size_t(std::max(pw, 0)) * std::max(ph, 0) *
                                    4);
  if (pw <= 0 || ph <= 0 || w <= 0 || h <= 0)
    return pixels;
  const float sx = pw / w, sy = ph / h; /* pixels per unit */
  constexpr float kPi = 3.14159265f;
  for (int py = 0; py < ph; ++py)
    for (int px = 0; px < pw; ++px) {
      float a = 1, r = 1, g = 1, b = 1;
      const float ux = (px + 0.5f) / sx, uy = (py + 0.5f) / sy;
      switch (kind) {
      case Skin::Veil:
        a = veil_profile((py + 0.5f) * 1080 / ph);
        r = 2 / 255.f;
        g = 3 / 255.f;
        b = 10 / 255.f;
        break;
      case Skin::Glow: {
        const float gx = std::sin((px + 0.5f) / pw * kPi);
        const float gy = std::sin((py + 0.5f) / ph * kPi);
        a = 0.55f * gx * gx * gy * gy;
        break;
      }
      case Skin::Separator: { /* fades out over the last tenth at each end */
        const float t = (px + 0.5f) / pw;
        a = Smooth(std::min(t, 1 - t) * 10);
        break;
      }
      case Skin::Ring: { /* 2.5 wide, its middle 1.75 inside the box */
        const float d = rounded_distance(ux, uy, w, h, radius);
        a = std::clamp((1.25f + 0.5f / sx - std::fabs(d + 1.75f)) * sx, 0.0f,
                       1.0f);
        float deg = std::atan2(uy - h / 2, ux - w / 2) * 57.2957795f;
        if (deg < 0)
          deg += 360;
        const Rgb c = RingColour(deg);
        r = c.r;
        g = c.g;
        b = c.b;
        break;
      }
      case Skin::Outline: { /* `radius` is the stroke here */
        const float d = rounded_distance(ux, uy, w, h, std::min(w, h) / 2);
        a = std::clamp(std::min(-d, d + radius) * sx + 0.5f, 0.0f, 1.0f);
        break;
      }
      case Skin::Fade: /* Modern Aniketos: the menu's colour rising from the bottom */
        a = std::clamp(-rounded_distance(ux, uy, w, h, radius) * sx + 0.5f, 0.0f, 1.0f) *
            FadeProfile(uy / h);
        break;
      case Skin::Halo: { /* Modern Aniketos: the focus outline and its glow */
        const float d = rounded_distance(ux - kHaloPad, uy - kHaloPad, w - 2 * kHaloPad,
                                         h - 2 * kHaloPad, radius) - 1.5f;
        const float core = std::clamp((2.5f + 0.5f / sx - std::fabs(d)) * sx, 0.0f, 1.0f);
        const float glow = std::exp(-(d / 10) * (d / 10));
        a = std::max(core, glow * (d > 0 ? 1.0f : 0.5f));
        break;
      }
      case Skin::Shadow: { /* a soft drop shadow of the card inside the pad */
        const float dc = rounded_distance(ux - kShadowPad, uy - kShadowPad - 6,
                                          w - 2 * kShadowPad,
                                          h - 2 * kShadowPad, radius);
        const float out = std::max(dc, 0.0f) / (kShadowPad * 0.42f);
        a = 0.55f * std::exp(-out * out);
        r = g = b = 0;
        break;
      }
      default: { /* Card, Rounded, Disc, Pill, Corners */
        const float rad = kind == Skin::Disc   ? std::min(w, h) / 2
                          : kind == Skin::Pill ? h / 2
                                               : radius;
        a = std::clamp(-rounded_distance(ux, uy, w, h, rad) * sx + 0.5f, 0.0f,
                       1.0f);
        if (kind == Skin::Corners)
          a = 1 - a;
        if (kind == Skin::Card) {
          /* Kabuki's face: (42,46,49) from the bottom-left corner fading to
             (22,25,30) at 700 units. */
          const float t = std::clamp(
              std::sqrt(ux * ux + (h - uy) * (h - uy)) / 700, 0.0f, 1.0f);
          r = (42 + (22 - 42) * t) / 255;
          g = (46 + (25 - 46) * t) / 255;
          b = (49 + (30 - 49) * t) / 255;
        }
        break;
      }
      }
      unsigned char *p = &pixels[(size_t(py) * pw + px) * 4];
      p[0] = (unsigned char)std::lround(r * 255);
      p[1] = (unsigned char)std::lround(g * 255);
      p[2] = (unsigned char)std::lround(b * 255);
      p[3] = (unsigned char)std::lround(std::clamp(a, 0.0f, 1.0f) * 255);
    }
  return pixels;
}

uint64_t SkinKey(Skin kind, int pw, int ph, float radius) {
  const uint64_t r = uint64_t(std::lround(std::max(radius, 0.0f) * 16)) & 0xFFFF;
  return uint64_t(kind) << 56 | (uint64_t(pw) & 0xFFFFF) << 36 |
         (uint64_t(ph) & 0xFFFFF) << 16 | r;
}

} // namespace AniketosUI::Kit
