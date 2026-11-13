#pragma once

/* The switch styles' shapes (toggle_styles.cpp), without Mono: the system's
 * switches are coloured with them by toggle_styles.cpp, and the Shell Menu's
 * Sweety panel (and its PC preview) draws them with its own widgets. */

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <vector>

namespace AniketosTheme::ToggleStyles {

/* One drawn piece of a switch: a native panel with fully rounded ends,
   described at rest in both positions. Lengths are in the CSS pixels of
   the design the style follows; build() scales them into the system's
   64x32. Going from one position to the other every property moves along
   the piece's own timing curve (a CSS cubic-bezier) over its own duration. */
struct Look {
  float x, y, w, h;
  uint32_t fill; /* 0xAARRGGBB */
  uint32_t border;
};

struct Key {
  float at; /* 0..1 of the path's duration */
  float dx; /* added to x, in the design's pixels */
};

struct Piece {
  Look off, on;
  float border_width = 0.0f;
  float seconds = 0.2f;
  float delay = 0.0f;
  float curve[4] = {0.25f, 0.1f, 0.25f, 1.0f}; /* CSS "ease" */
  /* Colours on a clock of their own when color_seconds is not negative
     (a CSS step is a very short one after a delay). */
  float color_seconds = -1.0f;
  float color_delay = 0.0f;
  /* A CSS @keyframes excursion played on every change of position, on top
     of the move from one look to the other: an arm that reaches in and
     withdraws. Eased in and out between keys. */
  std::vector<Key> path;
  float path_seconds = 0.0f;
  /* Indicator's ring: fades out and back while it travels, and going off
     is not animated at all (the CSS animation only exists on the way on). */
  bool dip = false;
  bool snap_off = false;
};

struct Style {
  const char *name;
  float width, height; /* the design's own size, in its CSS pixels */
  std::vector<Piece> pieces; /* back to front */
  bool clip = false; /* nothing is drawn outside the switch's box */
};

inline constexpr float kEase[4] = {0.25f, 0.1f, 0.25f, 1.0f};
inline constexpr float kEaseIn[4] = {0.42f, 0.0f, 1.0f, 1.0f};
inline constexpr float kEaseOut[4] = {0.0f, 0.0f, 0.58f, 1.0f};
inline constexpr float kEaseInOut[4] = {0.42f, 0.0f, 0.58f, 1.0f};

inline Piece piece(Look off, Look on, float seconds, const float curve[4],
            float border_width = 0.0f) {
  Piece out;
  out.off = off;
  out.on = on;
  out.seconds = seconds;
  std::memcpy(out.curve, curve, sizeof(out.curve));
  out.border_width = border_width;
  return out;
}

/* The styles, after switches published on Uiverse.io. What the system's
   panels cannot draw is left out: soft and inner shadows, gradients (one
   flat tone between the two ends stands in), SVG artwork, text and
   animations that run on their own without the switch being touched. */
inline const std::vector<Style> &styles() {
  static const std::vector<Style> all = [] {
    std::vector<Style> out;

    { /* uiverse.io/Admin12121/massive-dodo-67 */
      Style style{"Indicator", 115.0f, 55.0f, {}};
      style.pieces.push_back(piece({0, 0, 115, 55, 0xff252532, 0xff32303e},
                                   {0, 0, 115, 55, 0xff252532, 0xff32303e},
                                   0.0f, kEase, 1.0f));
      Piece ring = piece({73.0f, 15, 25, 25, 0x00000000, 0xffef565f},
                         {14.3f, 15, 25, 25, 0x00000000, 0xff60d480}, 1.0f,
                         kEase, 3.0f);
      ring.dip = true;
      ring.snap_off = true;
      style.pieces.push_back(ring);
      /* thumb: linear-gradient(#3b3a4e, #272733), lit from above */
      style.pieces.push_back(piece({7.0f, 6.5f, 42, 42, 0xff313040, 0xff424151},
                                   {65.6f, 6.5f, 42, 42, 0xff313040, 0xff424151},
                                   0.3f, kEaseIn, 1.0f));
      out.push_back(style);
    }

    { /* the switch by zanina-yassine: grey to green, white thumb */
      Style style{"Classic", 51.0f, 31.0f, {}};
      style.pieces.push_back(piece({0, 0, 51, 31, 0xffe9e9eb, 0},
                                   {0, 0, 51, 31, 0xff34c759, 0}, 0.2f,
                                   kEaseOut));
      style.pieces.push_back(piece({2, 2, 27, 27, 0xffffffff, 0},
                                   {22, 2, 27, 27, 0xffffffff, 0}, 0.2f,
                                   kEaseOut));
      out.push_back(style);
    }

    { /* the brushed-metal switch by ashif_6672: a light rail with a blue
         and a grey stud joined by a bar, and a metal thumb that takes a blue
         rim when on. Its unit is 1vmin; the switch is 20 by 10. */
      Style style{"Metal", 20.0f, 10.0f, {}};
      /* rail: linear-gradient(0deg, #ededed, #bdbdbd) */
      style.pieces.push_back(piece({0, 0, 20, 10, 0xffd5d5d5, 0xffb0b0b0},
                                   {0, 0, 20, 10, 0xffd5d5d5, 0xffb0b0b0},
                                   0.0f, kEase, 0.1f));
      style.pieces.push_back(piece({2.5f, 2.5f, 5, 5, 0xff1b7fcf, 0},
                                   {2.5f, 2.5f, 5, 5, 0xff1b7fcf, 0}, 0.0f,
                                   kEase));
      style.pieces.push_back(piece({12.5f, 2.5f, 5, 5, 0xffa8a8a8, 0},
                                   {12.5f, 2.5f, 5, 5, 0xffa8a8a8, 0}, 0.0f,
                                   kEase));
      /* the bar between them: grey, with a blue part that grows from 45%
         to 65% of it (background-position 55% to 35%) */
      style.pieces.push_back(piece({7.5f, 4.75f, 5, 0.5f, 0xffaaaaaa, 0},
                                   {7.5f, 4.75f, 5, 0.5f, 0xffaaaaaa, 0},
                                   0.0f, kEase));
      style.pieces.push_back(piece({7.5f, 4.75f, 2.25f, 0.5f, 0xff2196f3, 0},
                                   {7.5f, 4.75f, 3.25f, 0.5f, 0xff2196f3, 0},
                                   0.5f, kEase));
      /* thumb: linear-gradient(#ededed, #bdbdbd); blue comes in at the rim */
      style.pieces.push_back(
          piece({0.333f, 0.25f, 9.375f, 9.375f, 0xffd9d9d9, 0xff8a8a8a},
                {10.292f, 0.25f, 9.375f, 9.375f, 0xffd9d9d9, 0xff2196f3},
                0.5f, kEase, 0.45f));
      out.push_back(style);
    }

    { /* the skull switch: a dark rail, a skull for a thumb and a bony arm
         that reaches in from the right when the switch is flipped. The
         skull waits half a second, then crosses in another half; it turns
         from grey to white (or back) at the three-quarter-second mark.
         20 by 10, in vmin. */
      Style style{"Skull", 20.0f, 10.0f, {}};
      style.clip = true; /* overflow: hidden, for the arm at rest */
      style.pieces.push_back(piece({0, 0, 20, 10, 0xff141414, 0xff000000},
                                   {0, 0, 20, 10, 0xff141414, 0xff000000},
                                   0.0f, kEase, 0.1f));
      /* the arm: two forearm bones and four fingers, parked 65% of the
         rail's width out to the right (@keyframes check-on) */
      const std::vector<Key> reach = {{0.0f, 13.0f},  {0.25f, 0.0f},
                                      {0.33f, 0.0f},  {0.66f, 10.0f},
                                      {0.80f, 10.0f}, {1.0f, 13.0f}};
      const auto bone = [&](float x, float y, float w, float h) {
        Piece part = piece({x + 13.0f, y, w, h, 0xffffffff, 0},
                           {x + 13.0f, y, w, h, 0xffffffff, 0}, 0.0f, kEase);
        part.path = reach;
        for (Key &key : part.path)
          key.dx -= 13.0f; /* the look already stands at the parked place */
        part.path_seconds = 1.5f;
        style.pieces.push_back(part);
      };
      bone(12.0f, 4.5f, 5.25f, 0.425f);
      bone(12.0f, 5.075f, 5.25f, 0.425f);
      bone(8.9f, 3.95f, 2.9f, 0.4f);
      bone(8.7f, 4.5f, 3.1f, 0.4f);
      bone(8.7f, 5.1f, 3.1f, 0.4f);
      bone(8.9f, 5.65f, 2.9f, 0.4f);
      /* the skull: cranium, two eye sockets, jaw */
      const auto skull = [&](float x, float y, float w, float h, uint32_t dim,
                             uint32_t lit) {
        Piece part = piece({0.6f + x, 0.6f + y, w, h, dim, 0},
                           {10.667f + x, 0.6f + y, w, h, lit, 0}, 0.5f,
                           kEaseInOut);
        part.delay = 0.5f;
        part.color_delay = 0.75f;
        part.color_seconds = 0.01f;
        style.pieces.push_back(part);
      };
      skull(0.0f, 0.0f, 8.75f, 7.0f, 0xff888888, 0xffffffff);
      skull(1.3f, 3.95f, 1.75f, 1.75f, 0xff141414, 0xff141414);
      skull(5.7f, 3.95f, 1.75f, 1.75f, 0xff141414, 0xff141414);
      skull(2.6f, 6.6f, 3.55f, 1.7f, 0xff888888, 0xffffffff);
      out.push_back(style);
    }

    { /* Indicator in its light form: white rail and thumb, the same ring */
      Style style{"Indicator Light", 115.0f, 55.0f, {}};
      style.pieces.push_back(piece({0, 0, 115, 55, 0xfff9fafb, 0x1a000000},
                                   {0, 0, 115, 55, 0xfff9fafb, 0x1a000000},
                                   0.0f, kEase, 1.0f));
      Piece ring = piece({74.0f, 15.5f, 24, 24, 0xe6ffffff, 0xffff5b61},
                         {15.3f, 15.5f, 24, 24, 0xe6ffffff, 0xff35c759}, 0.9f,
                         kEase, 3.0f);
      ring.dip = true;
      ring.snap_off = true;
      style.pieces.push_back(ring);
      style.pieces.push_back(piece({7.0f, 6.5f, 42, 42, 0xfff2f3f5, 0x14000000},
                                   {65.6f, 6.5f, 42, 42, 0xfff2f3f5, 0x14000000},
                                   0.28f, kEaseInOut, 1.0f));
      out.push_back(style);
    }

    return out;
  }();
  return all;
}

/* A CSS cubic-bezier(x1, y1, x2, y2) timing function: the curve parameter
   for the given time is found by bisection (x is monotonic), and the curve's
   y there is the progress, which may pass 1 and come back. */
inline float timing(const float curve[4], float x) {
  if (x <= 0.0f)
    return 0.0f;
  if (x >= 1.0f)
    return 1.0f;
  const auto bezier = [](float t, float p1, float p2) {
    const float u = 1.0f - t;
    return 3.0f * u * u * t * p1 + 3.0f * u * t * t * p2 + t * t * t;
  };
  float low = 0.0f, high = 1.0f, t = x;
  for (int i = 0; i < 18; ++i) {
    t = (low + high) * 0.5f;
    (bezier(t, curve[0], curve[2]) < x ? low : high) = t;
  }
  return bezier(t, curve[1], curve[3]);
}

/* Where a @keyframes excursion stands at `elapsed` seconds. */
inline float excursion(const Piece &part, float elapsed) {
  if (part.path.size() < 2 || part.path_seconds <= 0.0f)
    return 0.0f;
  const float at = std::clamp(elapsed / part.path_seconds, 0.0f, 1.0f);
  for (size_t i = 1; i < part.path.size(); ++i) {
    const Key &from = part.path[i - 1], &to = part.path[i];
    if (at > to.at && i + 1 < part.path.size())
      continue;
    const float span = to.at - from.at;
    const float local =
        span > 0.0f ? std::clamp((at - from.at) / span, 0.0f, 1.0f) : 1.0f;
    return from.dx + (to.dx - from.dx) * timing(kEaseInOut, local);
  }
  return part.path.back().dx;
}

inline float longest(const Style &style) {
  float seconds = 0.0f;
  for (const Piece &part : style.pieces)
    seconds = std::max({seconds, part.delay + part.seconds,
                        part.color_seconds >= 0.0f
                            ? part.color_delay + part.color_seconds
                            : 0.0f,
                        part.path_seconds});
  return seconds;
}

/* The system's switch, the box a style is fitted into. */
inline constexpr float kSwitchWidth = 64.0f, kSwitchHeight = 32.0f;

/* Style `style` (1-based, as the setting; 0 is the system's own: null). */
inline const Style *StyleAt(int style) {
  const std::vector<Style> &all = styles();
  return style >= 1 && style <= static_cast<int>(all.size())
             ? &all[static_cast<size_t>(style - 1)]
             : nullptr;
}

/* One piece as drawn: in the system switch's 64 x 32, fully rounded. */
struct Shape {
  float x = 0, y = 0, w = 0, h = 0, radius = 0;
  float fill[4] = {0, 0, 0, 0};   /* r, g, b, a */
  float border[4] = {0, 0, 0, 0};
  float border_width = 0;         /* 0: none */
  float opacity = 1;
};

/* `from` to `to` (0xAARRGGBB); a colour fading in or out keeps the hue of
   the one that is visible. */
inline void MixArgb(uint32_t from, uint32_t to, float t, float out[4]) {
  const auto unpack = [](uint32_t c, float v[4]) {
    v[0] = static_cast<float>((c >> 16) & 0xff) / 255.0f;
    v[1] = static_cast<float>((c >> 8) & 0xff) / 255.0f;
    v[2] = static_cast<float>(c & 0xff) / 255.0f;
    v[3] = static_cast<float>((c >> 24) & 0xff) / 255.0f;
  };
  float a[4], b[4];
  unpack(from, a);
  unpack(to, b);
  const float c = std::clamp(t, 0.0f, 1.0f);
  const float *hue_a = a[3] > 0.0f ? a : b, *hue_b = b[3] > 0.0f ? b : a;
  for (int i = 0; i < 3; ++i)
    out[i] = hue_a[i] + (hue_b[i] - hue_a[i]) * c;
  out[3] = a[3] + (b[3] - a[3]) * c;
}

/* Where and how a piece is drawn `elapsed` seconds after the switch changed
   position (or at rest in it, when settled). */
inline Shape ShapeOf(const Style &style, const Piece &part, bool on,
                     float elapsed, bool settled) {
  float t = 1.0f, tint = 1.0f, opacity = 1.0f, shift = 0.0f;
  if (!settled && !(part.snap_off && !on)) {
    const float linear =
        part.seconds > 0.0f
            ? std::clamp((elapsed - part.delay) / part.seconds, 0.0f, 1.0f)
            : 1.0f;
    t = timing(part.curve, linear);
    tint = part.color_seconds >= 0.0f
               ? timing(kEase,
                        std::clamp((elapsed - part.color_delay) /
                                       std::max(part.color_seconds, 0.001f),
                                   0.0f, 1.0f))
               : std::clamp(t, 0.0f, 1.0f);
    if (part.dip && on)
      opacity = linear < 0.3f ? 1.0f - timing(kEase, linear / 0.3f)
                              : timing(kEase, (linear - 0.3f) / 0.7f);
    shift = excursion(part, elapsed);
  }
  const Look &from = on ? part.off : part.on;
  const Look &to = on ? part.on : part.off;
  const auto lerp = [t](float a, float b) { return a + (b - a) * t; };
  /* the design, scaled to fit the system's switch and set against its right
     edge, where the system's own sits in a row */
  const float scale = std::min(kSwitchWidth / style.width,
                               kSwitchHeight / style.height);
  const float left = kSwitchWidth - style.width * scale;
  const float top = (kSwitchHeight - style.height * scale) * 0.5f;
  Shape s;
  s.w = std::max(0.0f, lerp(from.w, to.w)) * scale;
  s.h = std::max(0.0f, lerp(from.h, to.h)) * scale;
  s.x = left + (lerp(from.x, to.x) + shift) * scale;
  s.y = top + lerp(from.y, to.y) * scale;
  s.radius = std::min(s.w, s.h) * 0.5f;
  MixArgb(from.fill, to.fill, tint, s.fill);
  if (part.border_width > 0.0f) {
    s.border_width = std::max(1.0f, part.border_width * scale);
    MixArgb(from.border, to.border, tint, s.border);
  }
  s.opacity = opacity;
  return s;
}

} // namespace AniketosTheme::ToggleStyles
