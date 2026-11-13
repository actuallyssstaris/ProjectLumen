/* Kabuki kit: what a layout needs to draw Kabuki-style UI, independent of PUI
 * so the same layout runs on the console (PuiBackend) and on a PC (the preview's
 * recording backend). Pure C++: include nothing from Mono here.
 *
 * Ported and adapted from Kabuki (https://github.com/stupiditytries/kabuki-ps5,
 * src/ui/native_layout.hpp), Copyright (C) stupiditytries, GPL-3.0-or-later.
 */
#pragma once

#include <algorithm>
#include <cmath>
#include <string>

namespace AniketosUI::Kit {

/* Every number is a 1080p unit; the backend scales to the screen. */
struct Rgb {
  float r, g, b;
};
struct Box {
  float x, y, w, h;
};
using Widget = int; /* an index the backend hands out */
constexpr Widget kScreen = 0, kNone = -1;

/* PUI's numbering (Sce.PlayStation.Core.Imaging.FontWeight, UI2 alignment,
   PUI TextTrimming). */
enum Weight {
  kNormal = 0,
  kBold = 1,
  kLight = 2,
  kMedium = 3,
  kUi3Light = 4,
  kUi3Bold = 5,
  kUi3Medium = 6
};
enum Align { kLeft = 0, kCentre = 1, kRight = 2 };
enum Trim { kEllipsis = 3, kMarquee = 6 };
/* Corners (added in v1.1): white outside a rounded rect, clear inside; laid
   over a square picture and tinted with what is behind it, it rounds the
   picture's corners (Kabuki's cover mask). */
enum class Skin {
  Card,
  Shadow,
  Rounded,
  Disc,
  Ring,
  Pill,
  Separator,
  Veil,
  Glow,
  Corners,
  /* v1.2: a white outline of a fully rounded box (corners min(w, h) / 2),
     its stroke `radius` units wide inside the box; colour it with Tint */
  Outline,
  /* v1.3 (Modern Aniketos): Fade, a white rounded rect (corner `radius`)
     whose alpha follows FadeProfile down its height; Halo, a 5-unit rounded
     outline kHaloPad inside the box with a soft glow round it (`radius`: the
     target's corner) */
  Fade,
  Halo
};
enum class Sound {
  FocusMove,
  Decide,
  Cancel,
  OpenPanel,
  ClosePanel,
  OpenOption,
  CloseOption,
  SwitchOn,
  SwitchOff,
  Slider
};

struct TextStyle {
  float size = 24;
  int weight = kNormal;
  Rgb colour{1, 1, 1};
  int align = kLeft;
  int trim = kEllipsis;
};
/* The focused thing: id 0..63 names it, -1 = nothing focused. */
struct FocusSpot {
  int id = -1;
  Box box{};
  float radius = 0;
};

/* Kabuki's look, measured by its author on the console's own cards. */
constexpr Rgb kWhite{1, 1, 1};
constexpr Rgb kHeaderInk{200 / 255.f, 201 / 255.f, 205 / 255.f};
constexpr Rgb kSecondary{206 / 255.f, 207 / 255.f, 211 / 255.f};
constexpr Rgb kDarkInk{21 / 255.f, 22 / 255.f, 26 / 255.f};
constexpr Rgb kBarFill{183 / 255.f, 184 / 255.f, 188 / 255.f};
constexpr Rgb kPopupFace{44 / 255.f, 48 / 255.f, 53 / 255.f};
constexpr float kFocusFill = 34 / 255.f; /* a row's highlight: white at this alpha */
constexpr float kShadowPad = 24;         /* Skin::Shadow reaches this far past its card */
constexpr float kHaloPad = 18;           /* Skin::Halo reaches this far past its target */

/* Skin::Fade's alpha at `v` (0 top .. 1 bottom): none down to 0.46, then
   0.32 at 0.60, 0.70 at 0.78 and 0.95 at the bottom, straight between. */
inline float FadeProfile(float v) {
  constexpr float at[] = {0.46f, 0.60f, 0.78f, 1.0f}, a[] = {0, 0.32f, 0.70f, 0.95f};
  if (v <= at[0])
    return 0;
  for (int i = 1; i < 4; ++i)
    if (v <= at[i])
      return a[i - 1] + (a[i] - a[i - 1]) * (v - at[i - 1]) / (at[i] - at[i - 1]);
  return a[3];
}

/* PUI centres a label's text in its box; SST capitals then sit 0.12 * size
   above the middle and the baseline 0.35 * size below that. */
inline Box TextBox(float x, float baseline, float w, float size) {
  return {x, baseline - 1.03f * size, w, 1.6f * size};
}

inline float EaseOut(float t) {
  t = std::clamp(t, 0.0f, 1.0f);
  return 1 - (1 - t) * (1 - t) * (1 - t);
}
inline float Smooth(float t) {
  t = std::clamp(t, 0.0f, 1.0f);
  return t * t * (3 - 2 * t);
}
/* Moves `value` towards `target` with time constant tau (seconds); snaps when
   close. A value below -9000 jumps straight to the target. */
inline float Approach(float value, float target, float dt, float tau,
                      float snap = 0.002f) {
  if (value < -9000)
    return target;
  const float next = value + (target - value) * (1 - std::exp(-dt / tau));
  return std::fabs(next - target) < snap ? target : next;
}

/* A console icon, from the UI3 resources ShellUI registers itself. */
inline std::string Icon(const char *name) {
  return std::string("cxml://ui3/") + name;
}

/* SST's width of `text` in units, estimated from per-class advances (em
   fractions). shortcut: no real glyph metrics (UIFont.GetTextWidth through
   mono_runtime_invoke crashed ShellUI once); measure on the console before
   relying on it for tight fits. */
inline float TextWidth(const std::string &text, float size, int weight) {
  const bool heavy = weight == kBold || weight == kUi3Bold;
  const bool thin = weight == kLight || weight == kUi3Light;
  float em = 0;
  for (size_t i = 0; i < text.size(); ++i) {
    const unsigned char c = static_cast<unsigned char>(text[i]);
    if (c >= 0x80) { /* a UTF-8 sequence: count its lead byte only */
      if (c >= 0xC0)
        em += c >= 0xE0 ? 1.0f : 0.6f; /* CJK full width; Latin/Cyrillic */
      continue;
    }
    if (c == ' ')
      em += 0.25f;
    else if (c == 'i' || c == 'l' || c == 'j' || c == '.' || c == ',' ||
             c == ':' || c == ';' || c == '|' || c == '!' || c == '\'')
      em += 0.24f;
    else if (c == 'm' || c == 'w' || c == 'M' || c == 'W' || c == '%')
      em += 0.86f;
    else if (c >= 'A' && c <= 'Z')
      em += 0.66f;
    else if (c >= '0' && c <= '9')
      em += 0.56f;
    else if (c == 'f' || c == 't' || c == 'r')
      em += 0.34f;
    else
      em += 0.52f;
  }
  return em * size * (heavy ? 1.06f : thin ? 0.97f : 1.0f);
}

/* What a layout calls. Two implementations: PuiBackend (pui_backend.hpp) on
   the console, the preview's recorder on a PC. */
class Backend {
public:
  virtual ~Backend() = default;
  /* Making widgets: kNone on failure (then fall back to the old look). */
  virtual Widget Panel(Widget parent, Box box, bool clip) = 0;
  /* A painted skin, pictured once per kind and size and shared. */
  virtual Widget SkinBox(Widget parent, Box box, Skin kind, float radius) = 0;
  /* A picture (console icon via Icon(), or a file path), fitted and centred. */
  virtual Widget Image(Widget parent, Box box, const std::string &uri) = 0;
  virtual Widget Label(Widget parent, Box box, const TextStyle &style,
                       const std::string &text) = 0;
  /* Changing them: a value is written only when it differs from the last. */
  virtual void Geometry(Widget w, Box box) = 0;
  virtual void Show(Widget w, bool on) = 0;
  virtual void Alpha(Widget w, float a) = 0;
  virtual void Text(Widget w, const std::string &text) = 0;
  /* Skins and images: a multiply tint (PUI FilterColor). Labels: the text
     colour (`a` ignored). */
  virtual void Tint(Widget w, Rgb colour, float a) = 0;
  virtual void Picture(Widget w, const std::string &uri) = 0;
  /* The console's glass focus on `spot` (screen units); id < 0 hides it. A
     change of `presses` plays the press effect. Without UI3 a painted ring
     stands in. True while the console's glass draws it. */
  virtual bool Focus(const FocusSpot &spot, int presses) = 0;
  /* Silent when the user turned menu sounds off. */
  virtual void Play(Sound sound) = 0;
  /* False once anything failed: tear down and show the old look. */
  virtual bool Ok() const = 0;

  /* v1.1 additions (a backend without them keeps these defaults). */
  /* Scales a widget and its children about its centre (the open pop, 0.94 ->
     1). Without a Transform on this firmware nothing happens: fade instead. */
  virtual void Scale(Widget, float) {}
  /* A label's trimming: kEllipsis or kMarquee. */
  virtual void SetTrim(Widget, int) {}
};

} // namespace AniketosUI::Kit
