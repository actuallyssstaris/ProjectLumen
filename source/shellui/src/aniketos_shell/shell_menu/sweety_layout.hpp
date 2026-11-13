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

#include "aniketos_theme/toggle_style_table.hpp"
#include "aniketos_ui/kit/kit.hpp"

#include <algorithm>
#include <array>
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

/* (media) What the focused row picks, previewed beside the card: a picture
   file, or a video's name and length. No name: no preview. */
struct Media {
  std::string name;    /* the file's name */
  std::string picture; /* the file to show; empty: only the icon */
  std::string icon;    /* the placeholder under the picture (a console icon) */
  std::string detail;  /* a second line: a video's length */
  bool video = false;
};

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
  Media media;            /* (media) the focused row's preview */
};

/* What the widgets are made with; a change means making them again. */
struct Look {
  bool light = false;
  float scale = 1, width = 450;
  float text = 1;           /* the menu's Text Size, as a share of Sweety's own */
  int weight = K::kNormal;  /* the row titles' weight (the menu's Font Weight) */
  int font = 0;             /* the custom font's generation: new labels lay out in it */
  int toggle = 0;           /* the switch style (Toggle style); 0: Kabuki's own */
};
inline bool SameLook(const Look &a, const Look &b) {
  return a.light == b.light && std::fabs(a.scale - b.scale) < 0.001f &&
         std::fabs(a.width - b.width) < 0.5f &&
         std::fabs(a.text - b.text) < 0.001f && a.weight == b.weight &&
         a.font == b.font && a.toggle == b.toggle;
}

/* A path too long for `width`: "/user/data/…/avatars/face.png", the file name
   kept whole while it fits. Anything else (or a path that fits) as it is. */
inline std::string MiddleEllipsis(const std::string &text, float width,
                                  float size, int weight) {
  const size_t n = text.size(), cut = text.rfind('/');
  if (cut == std::string::npos || K::TextWidth(text, size, weight) <= width)
    return text;
  const std::string dots = "\xE2\x80\xA6";
  auto next = [&](size_t i) { /* the next UTF-8 character */
    do
      ++i;
    while (i < n && (static_cast<unsigned char>(text[i]) & 0xC0) == 0x80);
    return i;
  };
  auto fits = [&](size_t head, size_t tail) {
    return K::TextWidth(text.substr(0, head) + dots + text.substr(tail), size,
                        weight) <= width;
  };
  size_t tail = cut;
  while (tail < n && !fits(0, tail))
    tail = next(tail);
  size_t head = 0;
  for (size_t more = next(head); more < tail && fits(more, tail); more = next(more))
    head = more;
  return text.substr(0, head) + dots + text.substr(tail);
}

/* `text` in at most `most` lines for `width`: each line takes as many whole
   words (or path parts: a line may end before a '/') as fit, the last the
   rest (still too long: the label's own "..."). A word longer than a line
   stays whole. */
inline std::vector<std::string> WrapLines(const std::string &text, float width,
                                          float size, int weight, int most) {
  std::vector<std::string> lines;
  std::string rest = text;
  while (static_cast<int>(lines.size()) + 1 < most &&
         K::TextWidth(rest, size, weight) > width) {
    size_t cut = std::string::npos;
    for (size_t at = rest.find_first_of(" /", 1); at != std::string::npos;
         at = rest.find_first_of(" /", at + 1)) {
      if (cut != std::string::npos &&
          K::TextWidth(rest.substr(0, at), size, weight) > width)
        break;
      cut = at;
    }
    if (cut == std::string::npos)
      break;
    lines.push_back(rest.substr(0, cut));
    const size_t next = rest[cut] == '/' ? cut : rest.find_first_not_of(' ', cut);
    rest = next == std::string::npos ? std::string() : rest.substr(next);
  }
  if (!rest.empty() || lines.empty())
    lines.push_back(rest);
  return lines;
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

/* (media) The preview beside the card: a small card of its own on the side
   away from the rail, level with the focused row. A new picture loads only
   once the focus has rested on it for 150 ms, so stepping through the files
   does not decode each one on the way. */
class MediaPane {
  static constexpr float kW = 360, kPad = 16, kPicW = kW - 2 * kPad,
                         kPicH = kPicW * 9 / 16, kH = kPad + kPicH + 80,
                         kGap = 20, kIcon = 72;
  float s_ = 1, a_ = 0, y_ = -9999;
  K::Widget shadow_ = K::kNone, card_ = K::kNone, icon_ = K::kNone,
            picture_ = K::kNone, name_ = K::kNone, detail_ = K::kNone;
  Media shown_{};
  std::string want_;
  uint64_t want_at_ = 0;

  K::Box sc(float x, float y, float w, float h) const {
    return {x * s_, y * s_, w * s_, h * s_};
  }

public:
  void Create(K::Backend &b, K::Widget root, float s, bool light, K::Rgb ink,
              K::Rgb secondary) {
    *this = MediaPane{};
    s_ = s;
    /* the card's face where the picture sits (far from its lit corner) */
    const K::Rgb face = light ? K::Rgb{246 / 255.f, 247 / 255.f, 249 / 255.f}
                              : K::Rgb{22 / 255.f, 25 / 255.f, 30 / 255.f};
    shadow_ = b.SkinBox(root, sc(0, 0, kW + 2 * K::kShadowPad, kH + 2 * K::kShadowPad),
                        K::Skin::Shadow, 13 * s);
    card_ = b.Panel(root, sc(0, 0, kW, kH), false);
    const K::Widget face_box = b.SkinBox(card_, sc(0, 0, kW, kH),
                                         light ? K::Skin::Rounded : K::Skin::Card, 13 * s);
    const K::Widget well = b.SkinBox(card_, sc(kPad, kPad, kPicW, kPicH), K::Skin::Rounded, 0);
    icon_ = b.Image(card_, sc(kPad + (kPicW - kIcon) / 2, kPad + (kPicH - kIcon) / 2, kIcon, kIcon), "");
    picture_ = b.Image(card_, sc(kPad, kPad, kPicW, kPicH), "");
    const K::Widget corners = b.SkinBox(card_, sc(kPad, kPad, kPicW, kPicH), K::Skin::Corners, 8 * s);
    name_ = b.Label(card_, K::TextBox(kPad * s, (kPad + kPicH + 38) * s, kPicW * s, 21 * s),
                    {21 * s, K::kNormal, ink}, "");
    detail_ = b.Label(card_, K::TextBox(kPad * s, (kPad + kPicH + 66) * s, kPicW * s, 18 * s),
                      {18 * s, K::kLight, secondary}, "");
    b.Tint(face_box, light ? face : K::kWhite, light ? 0.97f : 1.0f);
    b.Tint(well, light ? K::kDarkInk : K::Rgb{0, 0, 0}, light ? 0.07f : 0.3f);
    b.Tint(icon_, light ? K::kDarkInk : K::kWhite, 0.55f);
    b.Tint(corners, face, 1);
    b.Show(shadow_, false);
    b.Show(card_, false);
  }

  /* `card`: the menu card on screen; `right`: its right side is free;
     `row_y`: the focused row's top on screen, < 0 for none. */
  void Frame(K::Backend &b, const Media &m, K::Box card, bool right, float row_y,
             float dt, uint64_t now) {
    const bool on = !m.name.empty() && row_y >= 0;
    if (on)
      shown_ = m; /* kept while it fades out */
    a_ = K::Approach(a_, on ? 1.0f : 0.0f, dt, 0.07f);
    b.Show(shadow_, a_ > 0);
    b.Show(card_, a_ > 0);
    if (a_ <= 0) {
      y_ = -9999;
      return;
    }
    const float w = kW * s_, h = kH * s_, gap = kGap * s_;
    const float x = std::clamp(right ? card.x + card.w + gap : card.x - gap - w,
                               24.0f, std::max(24.0f, 1896 - w));
    if (on)
      y_ = K::Approach(y_, std::clamp(row_y, card.y, std::max(card.y, card.y + card.h - h)),
                       dt, 0.06f, 0.05f);
    b.Geometry(card_, {x, y_, w, h});
    b.Geometry(shadow_, {x - K::kShadowPad * s_, y_ - K::kShadowPad * s_,
                         w + 2 * K::kShadowPad * s_, h + 2 * K::kShadowPad * s_});
    b.Alpha(card_, a_);
    b.Alpha(shadow_, a_);
    b.Text(name_, shown_.name);
    b.Text(detail_, shown_.detail);
    b.Picture(icon_, shown_.icon);
    if (shown_.picture != want_) {
      want_ = shown_.picture;
      want_at_ = now;
      b.Picture(picture_, "");
    }
    if (now - want_at_ >= 150000)
      b.Picture(picture_, want_);
  }
};

class Layout {
  static constexpr int kSlots = 12;   /* row widgets: the most in view, and one */
  static constexpr int kRailMax = 11;
  static constexpr float kPad = 24, kTop = 96, kBottom = 12, kRowH = 70,
                         kHeadH = 46, kTitle = 23, kRailStep = 84,
                         kRailDisc = 64, kRailIcon = 36, kRailGap = 28;

  struct Slot {
    K::Widget title, value, lt, gt, icon, chevron, track, check, knob, base,
        fill, thumb, ring, swatch, title2, title3, under1, under2, styled;
    /* the switch style's pieces, in `styled` (a 64 x 32 panel) */
    std::vector<K::Widget> piece_fill, piece_border;
    int trim = K::kEllipsis;
    std::string long_value, short_value; /* MiddleEllipsis, worked out once */
    float short_width = -1;
  };
  /* How a row is laid out: its title in one or two lines, its value beside
     it or on a line of its own under it, and so its height. */
  struct Plan {
    std::vector<std::string> title; /* its lines, at most three */
    std::vector<std::string> value; /* below: the value's lines, at most two */
    bool below = false;
    float x0 = 0, right = 0, h = kRowH;
    int lines = 1;
  };
  struct Ink {
    K::Rgb ink, secondary, head, line_fill;
    float line_base, highlight;
  };

  Look look_{};
  float s_ = 1, w_ = 520, h_ = 810;
  float ts_ = kTitle; /* the rows' text size */
  int tw_ = K::kNormal; /* the rows' title weight */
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
  std::vector<int> switch_on_;      /* per row: the switch's side (-1: unknown) */
  std::vector<uint64_t> switch_at_; /* per row: when it changed (0: at rest) */
  std::vector<Plan> plan_;
  float focus_h_ = kRowH;
  const AniketosTheme::ToggleStyles::Style *switch_style_ = nullptr;
  float rail_a_[kRailMax]{}, rail_ink_[kRailMax]{};
  K::Rgb accent_{0.25f, 0.55f, 1.0f}; /* this frame's, animated by its owner */
  K::FocusSpot spot_{}; /* where the glass is: it stays there while pages swap */
  MediaPane media_;     /* (media) */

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
    ts_ = kTitle * std::clamp(look.text, 0.8f, 1.3f);
    tw_ = look.weight;
    switch_style_ = AniketosTheme::ToggleStyles::StyleAt(look.toggle);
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
      s.title = b.Label(list_, text(kPad, 43, 200, ts_),
                        style(ts_, tw_, c_.ink), "");
      s.value = b.Label(list_, text(kPad, 43, 200, ts_),
                        style(ts_, K::kLight, c_.secondary, K::kRight), "");
      s.lt = b.Label(list_, text(0, 43, 20, ts_),
                     style(ts_, K::kLight, c_.secondary, K::kCentre),
                     "\xE2\x80\xB9");
      s.gt = b.Label(list_, text(0, 43, 20, ts_),
                     style(ts_, K::kLight, c_.secondary, K::kCentre),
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
      s.title2 = b.Label(list_, text(kPad, 43, 200, ts_), style(ts_, tw_, c_.ink), "");
      s.title3 = b.Label(list_, text(kPad, 43, 200, ts_), style(ts_, tw_, c_.ink), "");
      s.under1 = b.Label(list_, text(kPad, 43, 200, ts_),
                         style(ts_, K::kLight, c_.secondary), "");
      s.under2 = b.Label(list_, text(kPad, 43, 200, ts_),
                         style(ts_, K::kLight, c_.secondary), "");
      /* the switch style chosen for the system's switches, in the same
         64 x 32 box: each piece a fill, and an outline when it has one */
      s.styled = b.Panel(list_, sc(0, 0, 64, 32), switch_style_ && switch_style_->clip);
      s.piece_fill.clear();
      s.piece_border.clear();
      if (switch_style_)
        for (const auto &part : switch_style_->pieces) {
          const auto at = AniketosTheme::ToggleStyles::ShapeOf(
              *switch_style_, part, false, 0, true);
          s.piece_fill.push_back(b.SkinBox(
              s.styled, sc(at.x, at.y, std::max(at.w, 0.5f), std::max(at.h, 0.5f)),
              K::Skin::Disc, 0));
          s.piece_border.push_back(
              at.border_width > 0
                  ? b.SkinBox(s.styled,
                              sc(at.x, at.y, std::max(at.w, 0.5f), std::max(at.h, 0.5f)),
                              K::Skin::Outline, at.border_width * s_)
                  : K::kNone);
        }
      b.Tint(s.chevron, c_.secondary, 1);
      b.Tint(s.check, K::kDarkInk, 1);
      b.Tint(s.thumb, K::kWhite, 1);
      b.Tint(s.icon, c_.ink, 1);
    }
    media_.Create(b, root_, s_, look.light, c_.ink, c_.secondary); /* (media) */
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
    /* (media) */
    media_.Frame(b, out_ ? Media{} : shown_.media, {cx, cy, w_ * s_, gh},
                 rail_left, row.id >= 0 ? row.box.y : -1, dt, now);
    if (!shown_.rail_focused && !out_)
      spot = row;
    /* While pages swap neither has a spot: the glass waits where it was.
       Hidden and shown again, the console's focus went back to the anchor
       it had last (the rail), not to the new page's first row. */
    if (spot.id < 0 && out_)
      spot = spot_;
    spot_ = spot;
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
    switch_on_.assign(shown_.rows.size(), -1);
    switch_at_.assign(shown_.rows.size(), 0);
  }

  static std::array<K::Widget, 19> widgets(const Slot &s) {
    return {s.title, s.value, s.lt, s.gt, s.icon, s.chevron, s.track,
            s.check, s.knob, s.base, s.fill, s.thumb, s.ring, s.swatch,
            s.title2, s.title3, s.under1, s.under2, s.styled};
  }

  /* The row's title area, beside its icon, chevron, switch or swatch. */
  void sides(const Row &r, float &x0, float &right) const {
    x0 = kPad;
    right = w_ - kPad;
    switch (r.kind) {
    case RowKind::Page:
      if (!r.icon.empty())
        x0 = kPad + 48;
      right -= 28 + 12;
      break;
    case RowKind::Toggle:
      right -= 64 + 16;
      break;
    case RowKind::Colour:
      right -= 26 + 12;
      break;
    default:
      break;
    }
  }

  float line_h() const { return ts_ * 1.35f; }

  /* A value goes beside its title only when both fit whole; else under it,
     with the whole row's width. A title too long wraps onto a second line.
     The room for a choice's arrows is kept whether or not it is focused,
     so moving the focus never changes the layout. */
  Plan plan_of(const Row &r) const {
    Plan p;
    sides(r, p.x0, p.right);
    const bool value = !r.value.empty() && r.kind != RowKind::Page &&
                       r.kind != RowKind::Toggle;
    /* TextWidth is an estimate, a few per cent short of SST on long text */
    constexpr float kSure = 1.08f;
    const float avail = p.right - p.x0;
    const float title_w = K::TextWidth(r.title, ts_, tw_) * kSure;
    if (value) {
      const float arrows = r.kind == RowKind::Choice ? 44 : 0;
      const float words = K::TextWidth(r.value, ts_, K::kLight) * kSure;
      p.below = title_w + 24 + words + 8 + arrows > avail;
    }
    p.title = WrapLines(r.title, (avail - 8) / kSure, ts_, tw_, 3);
    if (p.below) /* from the title's edge to the row's, the arrows' room kept */
      p.value = WrapLines(r.value,
                          (w_ - kPad - p.x0 - (r.kind == RowKind::Choice ? 52 : 8)) / kSure,
                          ts_, K::kLight, 2);
    p.lines = static_cast<int>(p.title.size() + p.value.size());
    p.h = kRowH + (p.lines - 1) * line_h();
    return p;
  }
  void hide_slot(K::Backend &b, const Slot &s) {
    for (K::Widget w : widgets(s))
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
    plan_.resize(n);
    float y = 8;
    for (size_t i = 0; i < n; ++i) {
      plan_[i] = plan_of(rows[i]);
      if (heads[i] >= 0) {
        if (i > 0)
          y += 10; /* air between one section and the next */
        head_y[i] = y;
        y += kHeadH;
      }
      top[i] = y;
      y += plan_[i].h;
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
      const float hi = top[at] + plan_[at].h + (at + 1 < n ? kRowH / 2 : 8);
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
      if (top[i] + plan_[i].h < scroll_ || top[i] > scroll_ + view)
        continue;
      const int s = static_cast<int>(i % kSlots);
      used[s] = true;
      row(b, slot_[s], i, top[i] - scroll_, static_cast<int>(i) == f, dt, now);
    }
    for (int s = 0; s < kSlots; ++s)
      if (!used[s])
        hide_slot(b, slot_[s]);

    if (f < 0) {
      b.Show(highlight_, false);
      return {};
    }
    focus_y_ = K::Approach(focus_y_, top[static_cast<size_t>(f)], dt, 0.045f, 0.05f);
    focus_h_ = K::Approach(focus_h_, plan_[static_cast<size_t>(f)].h, dt, 0.045f, 0.05f);
    /* the press: a quick dip to 97 % and back */
    const float p = std::min(1.0f, since(now, press_at_, 160));
    const float dip = press_at_ ? 0.03f * std::sin(3.14159265f * p) : 0;
    const float hw = w_ - 24, hh = focus_h_ - 6;
    const K::Box local{12 + hw * dip / 2, focus_y_ - scroll_ + 3 + hh * dip / 2,
                       hw * (1 - dip), hh * (1 - dip)};
    b.Geometry(highlight_, sc(local.x, local.y, local.w, local.h));
    b.Show(highlight_, true);
    return {1 + f % 60,
            {cx + (slide + local.x) * s_, cy + (kTop + local.y) * s_,
             local.w * s_, local.h * s_},
            10 * s_};
  }

  /* One row. Each widget's visibility is written once a frame: hidden and
     shown again in the same frame, a label whose text had just changed
     (a live reading) flickered. */
  void row(K::Backend &b, Slot &s, size_t i, float y, bool focused, float dt,
           uint64_t now) {
    const Row &r = shown_.rows[i];
    const Plan &p = plan_[i];
    K::Widget on[19];
    int shown = 0;
    auto show = [&](K::Widget w) { on[shown++] = w; };
    const bool line = r.kind == RowKind::Slider || r.kind == RowKind::Colour ||
                      (r.kind == RowKind::Reading && r.fraction >= 0);
    const bool live = focused && (r.kind == RowKind::Slider ||
                                  r.kind == RowKind::Colour);
    const float lh = line_h();
    const float base = y + (line ? 36 : 43);
    const float dy = (p.h - kRowH) / 2; /* icons and switches: in the middle */
    const float x0 = p.x0, right = p.right;
    switch (r.kind) {
    case RowKind::Page:
      if (!r.icon.empty()) {
        b.Picture(s.icon, r.icon);
        b.Geometry(s.icon, sc(kPad, y + dy + 19, 32, 32));
        show(s.icon);
      }
      b.Geometry(s.chevron, sc(w_ - kPad - 28, y + dy + 21, 28, 28));
      show(s.chevron);
      break;
    case RowKind::Toggle:
      toggle(b, s, i, r.on, w_ - kPad - 64, y + dy, dt, now, show);
      break;
    case RowKind::Colour:
      b.Tint(s.swatch, r.swatch, 1);
      b.Geometry(s.swatch, sc(w_ - kPad - 26, y + dy + (line ? 15 : 22), 26, 26));
      show(s.swatch);
      break;
    default:
      break;
    }
    const float content = w_ - 2 * kPad;
    const bool value = !r.value.empty() && r.kind != RowKind::Page &&
                       r.kind != RowKind::Toggle;
    const float arrows = focused && r.kind == RowKind::Choice ? 44 : 0;
    const float words = value ? K::TextWidth(r.value, ts_, K::kLight) : 0;
    float vw = 0;
    if (value && p.below) {
      /* Under the title, from its edge, in as many lines as it takes (two at
         most); a choice's arrows either side of its first line */
      const float vx = p.x0 + (arrows > 0 ? 22 : 0);
      const float vbase = base + p.title.size() * lh;
      const K::Widget under[2] = {s.under1, s.under2};
      for (size_t k = 0; k < p.value.size() && k < 2; ++k) {
        b.Text(under[k], p.value[k]);
        b.Geometry(under[k], text(vx, vbase + k * lh, w_ - kPad - vx - (arrows > 0 ? 22 : 0), ts_));
        show(under[k]);
      }
      if (arrows > 0) {
        const float first = std::min(w_ - kPad - vx - 22,
                                     K::TextWidth(p.value[0], ts_, K::kLight) * 1.08f);
        b.Geometry(s.lt, text(p.x0, vbase, 18, ts_));
        b.Geometry(s.gt, text(vx + first + 4, vbase, 18, ts_));
        show(s.lt);
        show(s.gt);
      }
    } else if (value) {
      /* Beside the title: all the room the title leaves, so a reading that
         changes rewrites only its text, never the boxes */
      const float vright = right;
      vw = std::max(right - x0 - 40 - K::TextWidth(r.title, ts_, tw_),
                    words + 8 + arrows);
      const float vbase = base;
      float vr = vright;
      if (arrows > 0) {
        /* Left and Right step through it: the console's arrows either side */
        vr = vright - 22;
        const float tw = std::min(vw - 44, words * 1.08f); /* an estimate: room */
        b.Geometry(s.gt, text(vright - 18, vbase, 18, ts_));
        b.Geometry(s.lt, text(vr - tw - 22, vbase, 18, ts_));
        show(s.gt);
        show(s.lt);
      }
      /* A reading that grew past its room since the plan: scrolled while
         focused, else a path keeps its file name ("/user/…/avatars/x.png") */
      const float fit = vw - arrows - 4;
      const bool scroll = focused && words > fit;
      const int trim = scroll ? K::kMarquee : K::kEllipsis;
      if (s.trim != trim) {
        s.trim = trim;
        b.SetTrim(s.value, trim);
      }
      if (s.long_value != r.value || std::fabs(s.short_width - fit) > 0.5f) {
        s.long_value = r.value;
        s.short_width = fit;
        /* 0.85: TextWidth is an estimate, and a cut path that still did
           not fit lost its file name to the label's own "..." */
        s.short_value = MiddleEllipsis(r.value, fit * 0.85f, ts_, K::kLight);
      }
      b.Text(s.value, scroll ? r.value : s.short_value);
      /* with arrows, the words sit between them (a long one scrolls there) */
      const float vl = vright - vw + arrows / 2;
      b.Geometry(s.value, text(vl, vbase, vr - vl, ts_));
      show(s.value);
    }
    const float title_w = std::max(40.0f, right - (vw > 0 ? vw + 16 : 0) - x0);
    const K::Widget lines[3] = {s.title, s.title2, s.title3};
    for (size_t k = 0; k < p.title.size() && k < 3; ++k) {
      b.Text(lines[k], p.title[k]);
      b.Geometry(lines[k], text(x0, base + k * lh, title_w, ts_));
      show(lines[k]);
    }

    if (line) {
      float &f = fill_[i];
      f = K::Approach(f, std::clamp(r.fraction, 0.0f, 1.0f), dt, 0.05f, 0.001f);
      const float h = live ? 6 : 4,
                  ly = y + 54 + (p.lines - 1) * lh - (h - 4) / 2, lw = content;
      b.Geometry(s.base, sc(kPad, ly, lw, h));
      b.Tint(s.base, look_.light ? c_.ink : K::kWhite, c_.line_base);
      b.Geometry(s.fill, sc(kPad, ly, std::max(0.1f, lw * f), h));
      b.Tint(s.fill, live ? accent_ : c_.line_fill, 1);
      show(s.base);
      show(s.fill);
      if (live) {
        const float tx = kPad + lw * f, ty = ly + h / 2;
        b.Geometry(s.thumb, sc(tx - 9, ty - 9, 18, 18));
        b.Geometry(s.ring, sc(tx - 15, ty - 15, 30, 30));
        show(s.thumb);
        show(s.ring);
      }
    }
    for (K::Widget w : widgets(s))
      b.Show(w, std::find(on, on + shown, w) != on + shown);
  }

  /* A switch at (tx, y): the style chosen for the system's switches when
     there is one (Toggle style), else Kabuki's track, tick and knob. */
  template <typename Add>
  void toggle(K::Backend &b, Slot &s, size_t i, bool on, float tx, float y,
              float dt, uint64_t now, Add &show) {
    namespace TS = AniketosTheme::ToggleStyles;
    if (switch_style_ && s.piece_fill.size() == switch_style_->pieces.size()) {
      /* a row coming into view starts at rest; a flip plays the style */
      if (switch_on_[i] != static_cast<int>(on)) {
        switch_at_[i] = switch_on_[i] < 0 ? 0 : now;
        switch_on_[i] = on;
      }
      const float elapsed =
          switch_at_[i] ? static_cast<float>(now - switch_at_[i]) / 1e6f : 0;
      const bool settled = !switch_at_[i] || elapsed >= TS::longest(*switch_style_);
      b.Geometry(s.styled, sc(tx, y + 19, 64, 32));
      show(s.styled);
      for (size_t k = 0; k < s.piece_fill.size(); ++k) {
        const TS::Shape at =
            TS::ShapeOf(*switch_style_, switch_style_->pieces[k], on, elapsed, settled);
        const K::Box box = sc(at.x, at.y, std::max(at.w, 0.01f), std::max(at.h, 0.01f));
        b.Geometry(s.piece_fill[k], box);
        b.Tint(s.piece_fill[k], {at.fill[0], at.fill[1], at.fill[2]}, at.fill[3]);
        b.Alpha(s.piece_fill[k], at.opacity);
        b.Show(s.piece_fill[k], at.w > 0 && at.h > 0 && at.fill[3] > 0);
        if (s.piece_border[k] != K::kNone) {
          b.Geometry(s.piece_border[k], box);
          b.Tint(s.piece_border[k], {at.border[0], at.border[1], at.border[2]},
                 at.border[3]);
          b.Alpha(s.piece_border[k], at.opacity);
          b.Show(s.piece_border[k], at.w > 0 && at.h > 0);
        }
      }
      return;
    }
    float &k = knob_[i];
    k = K::Approach(k, on ? 1.0f : 0.0f, dt, 0.05f);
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
      show(w);
  }

};

} // namespace AniketosShell::ShellMenu::Sweety
