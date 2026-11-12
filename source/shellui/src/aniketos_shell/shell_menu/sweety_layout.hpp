/* Sweety: the Shell Menu as a Kabuki-style panel.
 *
 * A rounded translucent card over a veil, a header with the page's icon and
 * title, rows with their values and the console's own switches, thin progress
 * lines for numbers, section headings, an icon rail for the top page's areas
 * and the console's glass focus. Pure C++ over the kit's Backend, so the
 * console (PuiBackend) and the PC preview run this same code. Every number is
 * a 1080p unit before the menu's own scale.
 *
 * Layout and motion follow Kabuki (https://github.com/stupiditytries/kabuki-ps5,
 * src/ui/native_layout.hpp), Copyright (C) stupiditytries, GPL-3.0-or-later.
 */
#pragma once

#include "aniketos_ui/kit/kit.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <string>
#include <vector>

namespace AniketosShell::ShellMenu::Sweety {
namespace K = AniketosUI::Kit;

enum class RowKind { Page, Toggle, Slider, Choice, Action, Reading, Colour };
struct Row {
  RowKind kind = RowKind::Action;
  std::string title, value;
  std::string icon;      /* Page: the target page's icon */
  bool on = false;       /* Toggle */
  float fraction = -1;   /* Slider, Colour, a Reading that is a share; -1 none */
  bool wide = false;     /* the value takes most of the row */
  K::Rgb swatch{1, 1, 1}; /* Colour */
};
enum Group { kPages, kSettings, kActions, kReadings, kGroups };

struct View {
  std::string title, icon;
  uint32_t page = 0; /* the page's identity: a change cross-fades the rows */
  int depth = 0;     /* deeper than before = entered, else back */
  std::vector<Row> rows;
  int focus = -1;    /* the focused row; -1 while the rail has the focus */
  std::vector<std::string> rail; /* the top page's areas (icons); empty: none */
  int rail_at = -1;              /* the area shown */
  bool rail_focused = false;
  std::string sections[kGroups]; /* heading words, by Group */
  K::Rgb accent{0.25f, 0.55f, 1.0f};
  float x = 960, y = 540; /* where the panel's middle goes */
  int presses = 0;        /* counts Cross and value changes: the press effect */
};

/* What the widgets are made with; a change means making them again. */
struct Look {
  bool light = false;
  float scale = 1, width = 450;
};
inline bool SameLook(const Look &a, const Look &b) {
  return a.light == b.light && std::fabs(a.scale - b.scale) < 0.001f &&
         std::fabs(a.width - b.width) < 0.5f;
}

inline Group GroupOf(RowKind kind) {
  switch (kind) {
  case RowKind::Page: return kPages;
  case RowKind::Action: return kActions;
  case RowKind::Reading: return kReadings;
  default: return kSettings;
  }
}

/* Per row, the group whose heading goes above it, or -1. Rows are never
   moved: a section starts where the kind of row changes, a single odd row
   stays in the section before it, and a page of one section has none. */
inline std::vector<int> Headings(const std::vector<Row> &rows) {
  const size_t n = rows.size();
  std::vector<int> group(n), heading(n, -1);
  int sections = 0;
  for (size_t i = 0; i < n; ++i) {
    int g = GroupOf(rows[i].kind);
    if (i > 0 && g != group[i - 1]) {
      size_t end = i;
      while (end < n && GroupOf(rows[end].kind) == g)
        ++end;
      if (end - i == 1)
        g = group[i - 1];
    }
    group[i] = g;
    if (i == 0 || g != group[i - 1]) {
      heading[i] = g;
      ++sections;
    }
  }
  if (sections < 2)
    std::fill(heading.begin(), heading.end(), -1);
  return heading;
}

/* How full a reading is, when it says: "45.0%" or "1200 / 8000 MB". */
inline float ReadingShare(const std::string &text) {
  const char *start = text.c_str();
  char *end = nullptr;
  const float a = std::strtof(start, &end);
  if (end == start)
    return -1;
  std::string rest(end);
  rest.erase(0, rest.find_first_not_of(' '));
  if (rest == "%")
    return std::clamp(a / 100.0f, 0.0f, 1.0f);
  if (rest.compare(0, 1, "/") != 0)
    return -1;
  const char *second = rest.c_str() + 1;
  const float b = std::strtof(second, &end);
  return end != second && b > 0 ? std::clamp(a / b, 0.0f, 1.0f) : -1;
}

class Layout {
  static constexpr int kSlots = 12;   /* row widgets: the most in view, and one */
  static constexpr int kRailMax = 11;
  static constexpr float kPad = 24, kTop = 96, kBottom = 12, kRowH = 70,
                         kHeadH = 46, kTitle = 23, kRailStep = 84,
                         kRailDisc = 64, kRailIcon = 36, kRailGap = 28;

  struct Slot {
    K::Widget title, value, lt, gt, icon, chevron, track, check, knob, base,
        fill, thumb, ring, swatch;
  };
  struct Ink {
    K::Rgb ink, secondary, head, line_fill;
    float line_base, highlight;
  };

  Look look_{};
  float s_ = 1, w_ = 520, h_ = 810;
  Ink c_{};
  K::Widget root_ = K::kNone, veil_ = K::kNone, shadow_ = K::kNone,
            card_ = K::kNone, face_ = K::kNone, tile_ = K::kNone,
            head_icon_ = K::kNone, head_[2]{K::kNone, K::kNone},
            list_ = K::kNone, highlight_ = K::kNone, disc_ = K::kNone;
  K::Widget heads_[kGroups]{};
  K::Widget rail_[kRailMax]{};
  Slot slot_[kSlots]{};

  /* motion */
  bool open_ = false, known_ = false, out_ = false;
  float pop_ = 0, pop_from_ = 0;
  uint64_t pop_at_ = 0, last_ = 0, fade_at_ = 0, press_at_ = 0;
  int dir_ = 1, presses_ = 0;
  View shown_{}; /* the page on screen (the new one waits for the old to fade) */
  std::string head_words_[2];
  int head_now_ = 0;
  uint64_t head_at_ = 0;
  float scroll_ = -9999, scroll_to_ = 0, focus_y_ = -9999, rail_y_ = -9999,
        disc_a_ = 0;
  std::vector<float> knob_, fill_; /* per row of the page shown */
  float rail_a_[kRailMax]{}, rail_ink_[kRailMax]{};
  K::Rgb accent_{0.25f, 0.55f, 1.0f}; /* this frame's, animated by its owner */

  K::Box sc(float x, float y, float w, float h) const {
    return {x * s_, y * s_, w * s_, h * s_};
  }
  K::Box text(float x, float baseline, float w, float size) const {
    return K::TextBox(x * s_, baseline * s_, w * s_, size * s_);
  }
  K::TextStyle style(float size, int weight, K::Rgb colour,
                     int align = K::kLeft) const {
    return {size * s_, weight, colour, align, K::kEllipsis};
  }
  static float since(uint64_t now, uint64_t at, float ms) {
    return at ? static_cast<float>(now - at) / (ms * 1000.0f) : 1.0f;
  }
  static K::Rgb mix(K::Rgb a, K::Rgb b, float t) {
    return {a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t};
  }

public:
  /* Makes every widget; false when the backend could not (old look back).
     `open_now`: made again while open (a look change), so no fade in. */
  bool Create(K::Backend &b, const Look &look, bool open_now = false) {
    look_ = look;
    s_ = std::clamp(look.scale, 0.6f, 1.5f);
    w_ = std::clamp(look.width * 520.0f / 450.0f, 420.0f, 760.0f);
    h_ = std::min(810.0f, 1032.0f / s_);
    c_ = look.light
             ? Ink{{21 / 255.f, 22 / 255.f, 26 / 255.f},
                   {94 / 255.f, 98 / 255.f, 108 / 255.f},
                   {60 / 255.f, 63 / 255.f, 70 / 255.f},
                   {110 / 255.f, 114 / 255.f, 124 / 255.f}, 0.12f, 0.06f}
             : Ink{K::kWhite, K::kSecondary, K::kHeaderInk, K::kBarFill, 0.15f,
                   K::kFocusFill};
    const K::Rgb under = look.light ? K::kDarkInk : K::kWhite;
    root_ = b.Panel(K::kScreen, {0, 0, 1920, 1080}, false);
    veil_ = b.SkinBox(root_, {0, 0, 1920, 1080}, K::Skin::Veil, 0);
    shadow_ = b.SkinBox(root_, sc(0, 0, w_ + 2 * K::kShadowPad,
                                  h_ + 2 * K::kShadowPad),
                        K::Skin::Shadow, 13 * s_);
    disc_ = b.SkinBox(root_, sc(0, 0, kRailDisc, kRailDisc), K::Skin::Disc, 0);
    for (K::Widget &icon : rail_)
      icon = b.Image(root_, sc(0, 0, kRailIcon, kRailIcon), "");
    card_ = b.Panel(root_, sc(0, 0, w_, h_), false);
    face_ = b.SkinBox(card_, sc(0, 0, w_, h_),
                      look.light ? K::Skin::Rounded : K::Skin::Card, 13 * s_);
    tile_ = b.SkinBox(card_, sc(kPad, kPad, 48, 48), K::Skin::Rounded, 6 * s_);
    head_icon_ = b.Image(card_, sc(kPad, kPad, 48, 48), "");
    for (K::Widget &head : head_)
      head = b.Label(card_, text(90.5f, 56.5f, w_ - 90.5f - kPad, 26),
                     style(26, K::kLight, c_.head), "");
    list_ = b.Panel(card_, sc(0, kTop, w_, h_ - kTop - kBottom), true);
    highlight_ = b.SkinBox(list_, sc(12, 0, w_ - 24, kRowH - 6),
                           K::Skin::Rounded, 10 * s_);
    for (K::Widget &head : heads_)
      head = b.Label(list_, text(kPad, 32, w_ - 2 * kPad, 17),
                     style(17, K::kBold, c_.secondary), "");
    for (Slot &s : slot_) {
      s.title = b.Label(list_, text(kPad, 43, 200, kTitle),
                        style(kTitle, K::kNormal, c_.ink), "");
      s.value = b.Label(list_, text(kPad, 43, 200, kTitle),
                        style(kTitle, K::kLight, c_.secondary, K::kRight), "");
      s.lt = b.Label(list_, text(0, 43, 20, kTitle),
                     style(kTitle, K::kLight, c_.secondary, K::kCentre),
                     "\xE2\x80\xB9");
      s.gt = b.Label(list_, text(0, 43, 20, kTitle),
                     style(kTitle, K::kLight, c_.secondary, K::kCentre),
                     "\xE2\x80\xBA");
      s.icon = b.Image(list_, sc(kPad, 19, 32, 32), "");
      s.chevron = b.Image(list_, sc(0, 21, 28, 28), K::Icon("iconid_arrow_right"));
      s.track = b.SkinBox(list_, sc(0, 19, 64, 32), K::Skin::Pill, 16 * s_);
      s.check = b.Image(list_, sc(0, 21, 28, 28), K::Icon("image_switch_on_label"));
      s.knob = b.Image(list_, sc(0, 11, 48, 48),
                       K::Icon("image_switch_knob_highlight"));
      s.base = b.SkinBox(list_, sc(kPad, 54, w_ - 2 * kPad, 4), K::Skin::Rounded, 0);
      s.fill = b.SkinBox(list_, sc(kPad, 54, 1, 4), K::Skin::Rounded, 0);
      s.thumb = b.SkinBox(list_, sc(0, 0, 18, 18), K::Skin::Disc, 0);
      s.ring = b.SkinBox(list_, sc(0, 0, 30, 30), K::Skin::Ring, 15 * s_);
      s.swatch = b.SkinBox(list_, sc(0, 0, 26, 26), K::Skin::Disc, 0);
      b.Tint(s.chevron, c_.secondary, 1);
      b.Tint(s.check, K::kDarkInk, 1);
      b.Tint(s.thumb, K::kWhite, 1);
      b.Tint(s.icon, c_.ink, 1);
    }
    b.Tint(veil_, K::kWhite, look.light ? 0.6f : 1.0f);
    b.Tint(face_, look.light ? K::Rgb{246 / 255.f, 247 / 255.f, 249 / 255.f}
                             : K::kWhite,
           look.light ? 0.97f : 1.0f);
    b.Tint(tile_, under, 1);
    b.Tint(head_icon_, look.light ? K::kWhite : K::kDarkInk, 1);
    b.Tint(highlight_, under, c_.highlight);
    b.Tint(disc_, {242 / 255.f, 243 / 255.f, 245 / 255.f}, 1);
    open_ = open_now;
    pop_ = pop_from_ = open_now ? 1.0f : 0.0f;
    known_ = false;
    b.Show(root_, open_now);
    return b.Ok();
  }

  /* Fully faded out after a close: the widgets can go. */
  bool Closed() const { return !open_ && pop_ <= 0; }

  void Frame(K::Backend &b, const View &v, bool open, uint64_t now) {
    const float dt =
        last_ ? std::min(0.1f, static_cast<float>(now - last_) / 1e6f) : 1 / 60.0f;
    last_ = now;
    accent_ = v.accent;
    /* Kabuki's pop: the card grows from 0.94 as it all fades in (260 ms),
       and back (180 ms) */
    if (open != open_) {
      open_ = open;
      pop_at_ = now;
      pop_from_ = pop_;
    }
    const float e = K::EaseOut(since(now, pop_at_, open_ ? 260 : 180));
    pop_ = open_ ? pop_from_ + (1 - pop_from_) * e : pop_from_ * (1 - e);
    if (open_ ? pop_ > 0.998f : pop_ < 0.002f)
      pop_ = open_ ? 1.0f : 0.0f;
    b.Show(root_, open_ || pop_ > 0);
    b.Alpha(root_, pop_);
    b.Scale(card_, 0.94f + 0.06f * pop_);
    b.Scale(shadow_, 0.94f + 0.06f * pop_);
    if (!open_) {
      b.Focus({}, v.presses); /* the glass leaves first */
      if (pop_ <= 0) {
        known_ = false;
        return;
      }
    }
    if (!known_) {
      known_ = true;
      shown_ = v;
      out_ = false;
      fade_at_ = 0;
      head_words_[0] = head_words_[1] = "";
      presses_ = v.presses;
      reset_page();
    }
    /* Another page: the rows fade out (110 ms), then the new ones in (200 ms),
       sliding 16 units the way the menu went. */
    if (v.page != shown_.page && !out_) {
      out_ = true;
      fade_at_ = now;
      dir_ = v.depth >= shown_.depth ? 1 : -1;
    }
    float list_a = 1, slide = 0;
    if (out_) {
      const float t = std::min(1.0f, since(now, fade_at_, 110));
      list_a = 1 - K::Smooth(t);
      slide = -dir_ * 16 * K::Smooth(t);
      if (t >= 1) {
        out_ = false;
        fade_at_ = now;
        shown_ = v;
        reset_page();
        list_a = 0;
        slide = dir_ * 16;
      }
    } else {
      shown_ = v;
      const float t = K::Smooth(since(now, fade_at_, 200));
      list_a = t;
      slide = dir_ * 16 * (1 - t);
    }

    /* where it all goes: the rail on the card's outer side */
    const bool rail = !v.rail.empty();
    const float rail_w = rail ? kRailDisc + kRailGap : 0;
    const float gw = (rail_w + w_) * s_, gh = h_ * s_;
    const float gx = std::clamp(v.x - gw / 2, 24.0f, std::max(24.0f, 1896 - gw));
    const float gy = std::clamp(v.y - gh / 2, 24.0f, std::max(24.0f, 1056 - gh));
    const bool rail_left = v.x < 1152;
    const float cx = rail_left ? gx + rail_w * s_ : gx, cy = gy;
    const float rail_x = rail_left ? gx + kRailDisc / 2 * s_
                                   : gx + (w_ + kRailGap + kRailDisc / 2) * s_;
    b.Geometry(card_, {cx, cy, w_ * s_, gh});
    b.Geometry(shadow_, {cx - K::kShadowPad * s_, cy - K::kShadowPad * s_,
                         (w_ + 2 * K::kShadowPad) * s_,
                         (h_ + 2 * K::kShadowPad) * s_});
    header(b, now);
    K::FocusSpot spot = rail_part(b, v, rail_x, cy + gh / 2, dt);
    const K::FocusSpot row = list(b, dt, now, list_a, slide, cx, cy);
    if (!shown_.rail_focused && !out_)
      spot = row;
    if (v.presses != presses_) {
      presses_ = v.presses;
      press_at_ = now;
    }
    b.Focus(open_ ? spot : K::FocusSpot{}, v.presses);
  }

private:
  void reset_page() {
    scroll_ = focus_y_ = -9999;
    scroll_to_ = 0;
    knob_.assign(shown_.rows.size(), -9999);
    fill_.assign(shown_.rows.size(), -9999);
  }

  void hide_slot(K::Backend &b, const Slot &s) {
    for (K::Widget w : {s.title, s.value, s.lt, s.gt, s.icon, s.chevron, s.track,
                        s.check, s.knob, s.base, s.fill, s.thumb, s.ring,
                        s.swatch})
      b.Show(w, false);
  }

  /* The title cross-fades over 180 ms (Kabuki's two labels). */
  void header(K::Backend &b, uint64_t now) {
    b.Picture(head_icon_, shown_.icon);
    const std::string &words = shown_.title;
    if (words != head_words_[head_now_]) {
      const bool first = head_words_[head_now_].empty();
      head_now_ ^= 1;
      head_words_[head_now_] = words;
      head_at_ = first ? 0 : now;
      if (first)
        head_words_[head_now_ ^ 1].clear();
    }
    const float t = K::EaseOut(since(now, head_at_, 180));
    b.Text(head_[head_now_], head_words_[head_now_]);
    b.Alpha(head_[head_now_], t);
    b.Show(head_[head_now_], true);
    b.Text(head_[head_now_ ^ 1], head_words_[head_now_ ^ 1]);
    b.Alpha(head_[head_now_ ^ 1], 1 - t);
    b.Show(head_[head_now_ ^ 1], t < 1 && !head_words_[head_now_ ^ 1].empty());
  }

  /* The areas' icons beside the card; a white disc under the focused one,
     the shown one lit while a page of it is open. */
  K::FocusSpot rail_part(K::Backend &b, const View &v, float x, float mid,
                         float dt) {
    const int n = std::min(static_cast<int>(v.rail.size()), kRailMax);
    const float step = kRailStep * s_, y0 = mid - step * (n - 1) / 2;
    const bool focused = v.rail_focused && v.rail_at >= 0 && v.rail_at < n;
    K::FocusSpot spot{};
    if (focused) {
      const float target = y0 + v.rail_at * step;
      rail_y_ = K::Approach(rail_y_, target, dt, 0.05f, 0.05f);
      const float d = kRailDisc * s_;
      spot = {62, {x - d / 2, rail_y_ - d / 2, d, d}, d / 2};
      b.Geometry(disc_, spot.box);
    }
    disc_a_ = K::Approach(disc_a_, focused ? 1.0f : 0.0f, dt, 0.09f);
    b.Alpha(disc_, disc_a_);
    b.Show(disc_, disc_a_ > 0);
    for (int i = 0; i < kRailMax; ++i) {
      b.Show(rail_[i], i < n);
      if (i >= n)
        continue;
      const bool lit = i == v.rail_at;
      rail_a_[i] = K::Approach(rail_a_[i],
                               lit ? 1.0f : focused ? 0.62f : 0.38f, dt, 0.09f);
      rail_ink_[i] = K::Approach(rail_ink_[i], lit && focused ? 0.0f : 1.0f,
                                 dt, 0.08f);
      const float d = kRailIcon * s_;
      b.Picture(rail_[i], v.rail[static_cast<size_t>(i)]);
      b.Geometry(rail_[i], {x - d / 2, y0 + i * step - d / 2, d, d});
      b.Tint(rail_[i], mix(K::kDarkInk, K::kWhite, rail_ink_[i]), 1);
      b.Alpha(rail_[i], rail_a_[i]);
    }
    return spot;
  }

  K::FocusSpot list(K::Backend &b, float dt, uint64_t now, float alpha,
                    float slide, float cx, float cy) {
    const std::vector<Row> &rows = shown_.rows;
    const size_t n = rows.size();
    const std::vector<int> heads = Headings(rows);
    std::vector<float> top(n), head_y(n, -1);
    float y = 8;
    for (size_t i = 0; i < n; ++i) {
      if (heads[i] >= 0) {
        if (i > 0)
          y += 10; /* air between one section and the next */
        head_y[i] = y;
        y += kHeadH;
      }
      top[i] = y;
      y += kRowH;
    }
    const float view = h_ - kTop - kBottom, most = std::max(0.0f, y + 8 - view);
    const int f = shown_.rail_focused || shown_.focus >= static_cast<int>(n)
                      ? -1
                      : shown_.focus;
    /* scroll only as far as it takes to keep the focus and a row of
       context (or its heading) in view */
    if (f >= 0) {
      const size_t at = static_cast<size_t>(f);
      const float lo = (head_y[at] >= 0 ? head_y[at] : top[at] - kRowH / 2) - 8;
      const float hi = top[at] + kRowH + (at + 1 < n ? kRowH / 2 : 8);
      if (lo < scroll_to_)
        scroll_to_ = lo;
      if (hi > scroll_to_ + view)
        scroll_to_ = hi - view;
    }
    scroll_to_ = std::clamp(scroll_to_, 0.0f, most);
    scroll_ = K::Approach(scroll_, scroll_to_, dt, 0.06f, 0.05f);
    b.Geometry(list_, sc(slide, kTop, w_, view));
    b.Alpha(list_, alpha);

    int used_heads = 0;
    for (size_t i = 0; i < n && used_heads < kGroups; ++i) {
      if (heads[i] < 0)
        continue;
      const K::Widget label = heads_[used_heads++];
      b.Text(label, shown_.sections[heads[i]]);
      b.Geometry(label, text(kPad, head_y[i] - scroll_ + 32, w_ - 2 * kPad, 17));
      b.Show(label, head_y[i] + kHeadH > scroll_ && head_y[i] < scroll_ + view);
    }
    for (int k = used_heads; k < kGroups; ++k)
      b.Show(heads_[k], false);

    bool used[kSlots]{};
    for (size_t i = 0; i < n; ++i) {
      if (top[i] + kRowH < scroll_ || top[i] > scroll_ + view)
        continue;
      const int s = static_cast<int>(i % kSlots);
      used[s] = true;
      row(b, slot_[s], i, top[i] - scroll_, static_cast<int>(i) == f, dt);
    }
    for (int s = 0; s < kSlots; ++s)
      if (!used[s])
        hide_slot(b, slot_[s]);

    if (f < 0) {
      b.Show(highlight_, false);
      return {};
    }
    focus_y_ = K::Approach(focus_y_, top[static_cast<size_t>(f)], dt, 0.045f, 0.05f);
    /* the press: a quick dip to 97 % and back */
    const float p = std::min(1.0f, since(now, press_at_, 160));
    const float dip = press_at_ ? 0.03f * std::sin(3.14159265f * p) : 0;
    const float hw = w_ - 24, hh = kRowH - 6;
    const K::Box local{12 + hw * dip / 2, focus_y_ - scroll_ + 3 + hh * dip / 2,
                       hw * (1 - dip), hh * (1 - dip)};
    b.Geometry(highlight_, sc(local.x, local.y, local.w, local.h));
    b.Show(highlight_, true);
    return {1 + f % 60,
            {cx + (slide + local.x) * s_, cy + (kTop + local.y) * s_,
             local.w * s_, local.h * s_},
            10 * s_};
  }

  void row(K::Backend &b, const Slot &s, size_t i, float y, bool focused,
           float dt) {
    const Row &r = shown_.rows[i];
    hide_slot(b, s);
    const bool line = r.kind == RowKind::Slider || r.kind == RowKind::Colour ||
                      (r.kind == RowKind::Reading && r.fraction >= 0);
    const bool live = focused && (r.kind == RowKind::Slider ||
                                  r.kind == RowKind::Colour);
    const float base = y + (line ? 36 : 43);
    float x0 = kPad, right = w_ - kPad;
    bool value = !r.value.empty();
    switch (r.kind) {
    case RowKind::Page:
      if (!r.icon.empty()) {
        b.Picture(s.icon, r.icon);
        b.Geometry(s.icon, sc(kPad, y + 19, 32, 32));
        b.Show(s.icon, true);
        x0 = kPad + 48;
      }
      b.Geometry(s.chevron, sc(right - 28, y + 21, 28, 28));
      b.Show(s.chevron, true);
      right -= 28 + 12;
      value = false;
      break;
    case RowKind::Toggle: {
      float &k = knob_[i];
      k = K::Approach(k, r.on ? 1.0f : 0.0f, dt, 0.05f);
      const float tx = right - 64;
      b.Geometry(s.track, sc(tx, y + 19, 64, 32));
      /* off: Kabuki's faint track; on: the menu's colour */
      const float off = look_.light ? 0.16f : 0.22f;
      b.Tint(s.track,
             mix(look_.light ? c_.ink : K::kWhite, mix(accent_, K::kWhite, 0.2f), k),
             off + (0.9f - off) * k);
      b.Geometry(s.check, sc(tx + 6, y + 21, 28, 28));
      b.Alpha(s.check, k);
      b.Geometry(s.knob, sc(tx + 16 + 32 * k - 24, y + 35 - 24, 48, 48));
      for (K::Widget w : {s.track, s.check, s.knob})
        b.Show(w, true);
      right = tx - 16;
      value = false;
      break;
    }
    case RowKind::Colour:
      b.Tint(s.swatch, r.swatch, 1);
      b.Geometry(s.swatch, sc(right - 26, base - 8 - 13, 26, 26));
      b.Show(s.swatch, true);
      right -= 26 + 12;
      break;
    default:
      break;
    }
    const float content = w_ - 2 * kPad;
    /* the value as wide as its words when the title leaves the room, else
       at least 45 % of the row (70 % for a wide one) */
    const float room = right - x0 - 24 - K::TextWidth(r.title, kTitle, K::kNormal);
    const float vw =
        value ? std::min(K::TextWidth(r.value, kTitle, K::kLight) + 8 +
                             (focused && r.kind == RowKind::Choice ? 44 : 0),
                         std::max((r.wide ? 0.7f : 0.45f) * content, room))
              : 0;
    if (value) {
      float vr = right;
      if (focused && r.kind == RowKind::Choice) {
        /* Left and Right step through it: the console's arrows either side */
        vr = right - 22;
        const float tw = std::min(vw - 44, K::TextWidth(r.value, kTitle, K::kLight));
        b.Geometry(s.gt, text(right - 18, base, 18, kTitle));
        b.Geometry(s.lt, text(vr - tw - 22, base, 18, kTitle));
        b.Show(s.gt, true);
        b.Show(s.lt, true);
      }
      b.Text(s.value, r.value);
      b.Geometry(s.value, text(right - vw, base, vr - right + vw, kTitle));
      b.Show(s.value, true);
    }
    b.Text(s.title, r.title);
    b.Geometry(s.title,
               text(x0, base, std::max(40.0f, right - (value ? vw + 16 : 0) - x0),
                    kTitle));
    b.Show(s.title, true);

    if (!line)
      return;
    float &f = fill_[i];
    f = K::Approach(f, std::clamp(r.fraction, 0.0f, 1.0f), dt, 0.05f, 0.001f);
    const float h = live ? 6 : 4, ly = y + 54 - (h - 4) / 2, lw = content;
    b.Geometry(s.base, sc(kPad, ly, lw, h));
    b.Tint(s.base, look_.light ? c_.ink : K::kWhite, c_.line_base);
    b.Geometry(s.fill, sc(kPad, ly, std::max(0.1f, lw * f), h));
    b.Tint(s.fill, live ? accent_ : c_.line_fill, 1);
    b.Show(s.base, true);
    b.Show(s.fill, true);
    if (live) {
      const float tx = kPad + lw * f, ty = ly + h / 2;
      b.Geometry(s.thumb, sc(tx - 9, ty - 9, 18, 18));
      b.Geometry(s.ring, sc(tx - 15, ty - 15, 30, 30));
      b.Show(s.thumb, true);
      b.Show(s.ring, true);
    }
  }

};

} // namespace AniketosShell::ShellMenu::Sweety
