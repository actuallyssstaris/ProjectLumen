/* Modern Aniketos: the Shell Menu as a tall rounded card. "ANIKETOS" and the
 * console's PS5 tag on top, a strip of round icon tabs (the menu's areas),
 * big rows with icons, square tiles with two lines and a progress line, and
 * a row of square quick tiles at the bottom over the site's address. Grey at
 * the top melting into the menu's colour at the bottom; a glowing outline of
 * its own marks the focus (not the console's glass).
 *
 * Pure C++ over the kit's Backend (like sweety_layout.hpp, whose Row it
 * reuses so Sweety's page adapter feeds both), so the console and the PC
 * preview (.docker/kabuki-preview, scene "modern") run this same code. Every
 * number is a 1080p unit before the menu's own scale.
 */
#pragma once

#include "aniketos_ui/kit/kit.hpp"
#include "sweety_layout.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

namespace AniketosShell::ShellMenu::Modern {
namespace K = AniketosUI::Kit;
using Sweety::Row;
using Sweety::RowKind;

/* A header tab: an area's icon and its red count ("" none, "3", "9+"). */
struct Tab {
  std::string icon, badge;
};
/* A square tile row: a picture (or an icon on a colour), two lines and, when
   `progress` >= 0, a line under them with `percent` at its right. */
struct Tile {
  std::string picture, icon, title, detail, percent, badge;
  K::Rgb colour{0.12f, 0.12f, 0.13f};
  float progress = -1;
};
struct Quick {
  std::string icon, badge;
};

enum Zone { kHeader, kBody, kBottom };

struct View {
  std::vector<Tab> tabs;
  int tab = 0;              /* the open area: the brighter icon */
  std::string title;        /* "Console", or "Console › Fan" on a sub-page */
  std::vector<Row> rows;    /* a section change draws a line between rows */
  std::vector<Tile> tiles;  /* after a line, below the rows */
  std::vector<Quick> quick; /* the bottom row, the same on every tab */
  int zone = kBody, at = 0; /* the focus: a tab, a row then the tiles, a quick tile */
  K::Rgb accent{230 / 255.f, 0, 18 / 255.f};
  float x = 960, y = 540;   /* the card's middle */
};

/* What the widgets are made with; a change means making them again. */
struct Look {
  bool light = false;
  float scale = 1, veil = 1; /* veil: how dark the screen behind gets */
  int font = 0;              /* the custom font's generation */
};
inline bool SameLook(const Look &a, const Look &b) {
  return a.light == b.light && std::fabs(a.scale - b.scale) < 0.001f &&
         std::fabs(a.veil - b.veil) < 0.001f && a.font == b.font;
}

class Layout {
  static constexpr int kTabMax = 12, kSlots = 12, kQuickMax = 5, kLines = 4;
  /* 1032 tall: the whole screen less 24 above and below. The list holds 7
     big rows (680). */
  static constexpr float kW = 640, kH = 1032, kR = 20, kP = 22,
                         kBrandBase = 50, kBrand = 27, kTag = 24, kHeadLine = 70,
                         kStripTop = 62, /* the tab strip; tabs sit kTabMid into it */
                         kTabSlots = 6, kTabStep = (kW - 2 * kP) / kTabSlots,
                         kTabIcon = 40, kTabMid = 58, kTabDisc = 64,
                         kTitleBase = 186, kListTop = 200, kListBottom = 880,
                         kRowH = 88, kRowGap = 8, kTileH = 96, kTileSide = 88,
                         kSepH = 26, kQuickW = 110, kQuickH = 84,
                         kQuickTop = 896, kFootLine = 994, kFooterBase = 1020, kBadge = 26,
                         kInset = 18, kGlide = 0.05f;

  struct Badge {
    K::Widget disc = K::kNone, pill = K::kNone, count = K::kNone;
  };
  struct TabSlot {
    K::Widget disc = K::kNone, icon = K::kNone;
    Badge badge;
  };
  struct QuickSlot {
    K::Widget face = K::kNone, lit = K::kNone, icon = K::kNone;
    Badge badge;
  };
  struct Slot {
    K::Widget icon, title, value, lt, gt, track, check, knob, base, bar,
        thumb, swatch, tile, picture, detail, percent;
    Badge badge;
  };
  struct Item {
    int kind; /* 0 row, 1 tile, 2 line */
    int index;
    float top, h;
  };
  struct Ink {
    K::Rgb ink, secondary, face;
    float focus_fill, line;
  };

  Look look_{};
  float s_ = 1, alpha_ = 0;
  Ink c_{};
  K::Widget root_ = K::kNone, veil_ = K::kNone, shadow_ = K::kNone,
            card_ = K::kNone, face_ = K::kNone, fade_ = K::kNone,
            strip_ = K::kNone, title_ = K::kNone, list_ = K::kNone,
            brand_ = K::kNone, tag_ = K::kNone, footer_ = K::kNone,
            lit_ = K::kNone;
  /* one outline per target shape: a skin stretched to another size would
     bend its glow */
  K::Widget halo_tab_ = K::kNone, halo_row_ = K::kNone, halo_tile_ = K::kNone,
            halo_quick_ = K::kNone;
  K::Widget lines_[kLines]{}, head_line_ = K::kNone, foot_line_ = K::kNone;
  TabSlot tabs_[kTabMax]{};
  Slot slot_[kSlots]{};
  QuickSlot quick_[kQuickMax]{};
  float first_ = -9999, scroll_ = -9999, scroll_to_ = 0;
  /* the focus glides: a tab's x, a body item's top and height (in the
     list's content), a quick tile's x; -9999 jumps */
  float glide_tab_ = -9999, glide_top_ = -9999, glide_h_ = -9999,
        glide_quick_ = -9999;
  int glide_zone_ = -1;
  uint64_t last_ = 0;
  /* Each widget's visibility is written once a frame, after the frame has
     decided it: hidden and shown again in one frame, a label whose text had
     just changed (a live reading) flickered. */
  std::vector<K::Widget> tracked_;
  std::vector<signed char> want_;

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
  static K::Rgb mix(K::Rgb a, K::Rgb b, float t) {
    return {a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t};
  }
  K::Widget track(K::Widget w) {
    if (w != K::kNone)
      tracked_.push_back(w);
    return w;
  }
  void show(K::Widget w, bool on) {
    if (w >= 0 && size_t(w) < want_.size() && on)
      want_[size_t(w)] = 1;
  }
  /* shortcut: the halo's pad is painted unscaled, so a menu scale other than
     1 moves the outline by (1 - scale) * kHaloPad units; scale the skin's pad
     if that shows. */
  K::Widget halo(K::Backend &b, K::Widget parent, float w, float h, float r) {
    return track(b.SkinBox(parent, sc(0, 0, w + 2 * K::kHaloPad, h + 2 * K::kHaloPad),
                           K::Skin::Halo, r * s_));
  }
  void place_halo(K::Backend &b, K::Widget halo, K::Box target, K::Rgb colour) {
    b.Geometry(halo, sc(target.x - K::kHaloPad, target.y - K::kHaloPad,
                        target.w + 2 * K::kHaloPad, target.h + 2 * K::kHaloPad));
    b.Tint(halo, colour, 1);
    show(halo, true);
  }
  /* The outline's colour over the card at height `y`: the menu's colour on
     the grey, white where the colour under it is strong (red on red would
     vanish). */
  K::Rgb ring(const View &v, float y) const {
    if (look_.light)
      return mix(v.accent, {0, 0, 0}, 0.15f);
    return mix(mix(v.accent, K::kWhite, 0.10f), K::kWhite,
               std::clamp(K::FadeProfile(y / kH) * 1.2f, 0.0f, 1.0f));
  }

  /* A red count: a disc for one character, a pill for more ("9+"). */
  Badge badge(K::Backend &b, K::Widget parent) {
    Badge g;
    g.disc = track(b.SkinBox(parent, sc(0, 0, kBadge, kBadge), K::Skin::Disc, 0));
    g.pill = track(b.SkinBox(parent, sc(0, 0, kBadge * 1.5f, kBadge), K::Skin::Pill, 0));
    g.count = track(b.Label(parent, text(0, 19, kBadge, 16),
                            style(16, K::kBold, K::kWhite, K::kCentre), ""));
    for (K::Widget w : {g.disc, g.pill})
      b.Tint(w, {232 / 255.f, 17 / 255.f, 35 / 255.f}, 1); /* never the accent */
    return g;
  }
  /* Centred on (x, y) in its parent; "" shows nothing. */
  void place_badge(K::Backend &b, const Badge &g, const std::string &words,
                   float x, float y) {
    if (words.empty())
      return;
    const bool wide = words.size() > 1;
    /* each keeps its painted size (a stretched pill bends its ends) */
    const float w = wide ? kBadge * 1.5f : kBadge;
    b.Geometry(wide ? g.pill : g.disc, sc(x - w / 2, y - kBadge / 2, w, kBadge));
    b.Geometry(g.count, text(x - w / 2, y + 6, w, 16));
    b.Text(g.count, words);
    show(wide ? g.pill : g.disc, true);
    show(g.count, true);
  }

public:
  bool Create(K::Backend &b, const Look &look) {
    look_ = look;
    s_ = std::clamp(look.scale, 0.6f, 1.3f);
    c_ = look.light
             ? Ink{K::kDarkInk, mix(K::kDarkInk, {246 / 255.f, 247 / 255.f, 249 / 255.f}, 0.4f),
                   {246 / 255.f, 247 / 255.f, 249 / 255.f}, 0.06f, 0.10f}
             : Ink{K::kWhite, K::kSecondary, {43 / 255.f, 44 / 255.f, 48 / 255.f}, 0.16f, 0.14f};
    const K::Rgb over = look.light ? K::Rgb{0, 0, 0} : K::kWhite;
    root_ = b.Panel(K::kScreen, {0, 0, 1920, 1080}, false);
    veil_ = b.SkinBox(root_, {0, 0, 1920, 1080}, K::Skin::Veil, 0);
    shadow_ = b.SkinBox(root_, sc(0, 0, kW + 2 * K::kShadowPad, kH + 2 * K::kShadowPad),
                        K::Skin::Shadow, kR * s_);
    card_ = b.Panel(root_, sc(0, 0, kW, kH), false);
    face_ = b.SkinBox(card_, sc(0, 0, kW, kH), K::Skin::Rounded, kR * s_);
    fade_ = b.SkinBox(card_, sc(0, 0, kW, kH), K::Skin::Fade, kR * s_);
    /* the brand line: the name and the console's own PS5 tag after it,
       centred together (Apparition's header pairing); Brand() puts them
       where the console measured the name */
    brand_ = b.Label(card_, text(0, kBrandBase, 200, kBrand), style(kBrand, K::kMedium, c_.ink), "ANIKETOS");
    tag_ = b.Image(card_, sc(0, 0, kTag * 64 / 24, kTag * 64 / 24), K::Icon("iconid_tag_ps5"));
    Brand(b, K::TextWidth("ANIKETOS", kBrand, K::kMedium));
    /* the tag is white with black letters: a multiply tint cannot invert it,
       so light mode greys it (black letters on a dark tag would vanish) */
    b.Tint(tag_, look.light ? K::Rgb{0.42f, 0.43f, 0.46f} : K::kWhite, 1);
    b.Alpha(brand_, 0.92f);
    b.Alpha(tag_, 0.92f);
    footer_ = b.Label(card_, text(kP, kFooterBase, kW - 2 * kP, 19),
                      style(19, K::kLight, look.light ? K::kDarkInk : K::kWhite, K::kCentre),
                      "https://goodfeelings.cc");
    b.Alpha(footer_, look.light ? 0.5f : 0.55f);
    /* hairlines under the brand and over the footer: the kit's Separator
       (fades out at both ends), white over the grey and the colour alike
       (black in light mode) */
    head_line_ = b.SkinBox(card_, sc(kP + 24, kHeadLine, kW - 2 * kP - 48, 1.5f), K::Skin::Separator, 0);
    foot_line_ = b.SkinBox(card_, sc(kP + 24, kFootLine, kW - 2 * kP - 48, 1.5f), K::Skin::Separator, 0);
    b.Tint(head_line_, over, look.light ? 0.14f : 0.20f);
    b.Tint(foot_line_, over, look.light ? 0.16f : 0.30f);
    /* the tab strip, clipped to the card's width */
    strip_ = b.Panel(card_, sc(0, kStripTop, kW, 124), true);
    halo_tab_ = halo(b, strip_, kTabDisc, kTabDisc, kTabDisc / 2);
    for (TabSlot &t : tabs_) {
      t.disc = track(b.SkinBox(strip_, sc(0, 0, kTabDisc, kTabDisc), K::Skin::Disc, 0));
      t.icon = track(b.Image(strip_, sc(0, 0, kTabIcon, kTabIcon), ""));
      t.badge = badge(b, strip_);
      b.Tint(t.disc, over, c_.focus_fill);
    }
    title_ = b.Label(card_, text(kP, kTitleBase, kW - 2 * kP, 22), style(22, K::kLight, c_.secondary), "");
    /* reaches kInset above the list so the top row's glow is whole; ends at
       the list's bottom so a half row never runs into the quick tiles */
    list_ = b.Panel(card_, sc(0, kListTop - kInset, kW, kListBottom - kListTop + kInset), true);
    for (K::Widget &l : lines_) {
      l = track(b.SkinBox(list_, sc(kP + 8, 0, kW - 2 * kP - 16, 2), K::Skin::Rounded, 0));
      b.Tint(l, over, c_.line);
    }
    halo_row_ = halo(b, list_, kW - 2 * kP, kRowH, 12);
    halo_tile_ = halo(b, list_, kW - 2 * kP, kTileH, 12);
    lit_ = track(b.SkinBox(list_, sc(kP, 0, kW - 2 * kP, kRowH), K::Skin::Rounded, 12 * s_));
    b.Tint(lit_, over, c_.focus_fill);
    for (Slot &s : slot_) {
      s.tile = track(b.SkinBox(list_, sc(0, 0, kTileSide, kTileSide), K::Skin::Rounded, 6 * s_));
      s.picture = track(b.Image(list_, sc(0, 0, kTileSide, kTileSide), ""));
      s.icon = track(b.Image(list_, sc(0, 0, 40, 40), ""));
      s.swatch = track(b.SkinBox(list_, sc(0, 0, 40, 40), K::Skin::Rounded, 8 * s_));
      s.title = track(b.Label(list_, text(0, 0, 100, 28), style(28, K::kNormal, c_.ink), ""));
      s.value = track(b.Label(list_, text(0, 0, 100, 24), style(24, K::kLight, c_.secondary, K::kRight), ""));
      s.lt = track(b.Image(list_, sc(0, 0, 24, 24), K::Icon("iconid_arrow_left")));
      s.gt = track(b.Image(list_, sc(0, 0, 24, 24), K::Icon("iconid_arrow_right")));
      s.detail = track(b.Label(list_, text(0, 0, 100, 22), style(22, K::kNormal, c_.secondary), ""));
      s.percent = track(b.Label(list_, text(0, 0, 80, 22), style(22, K::kMedium, c_.ink, K::kRight), ""));
      s.track = track(b.SkinBox(list_, sc(0, 0, 52, 30), K::Skin::Pill, 0));
      s.check = track(b.Image(list_, sc(0, 0, 26, 26), K::Icon("image_switch_on_label")));
      s.knob = track(b.Image(list_, sc(0, 0, 44, 44), K::Icon("image_switch_knob_highlight")));
      s.base = track(b.SkinBox(list_, sc(0, 0, 100, 4), K::Skin::Pill, 0));
      s.bar = track(b.SkinBox(list_, sc(0, 0, 100, 4), K::Skin::Pill, 0));
      s.thumb = track(b.SkinBox(list_, sc(0, 0, 18, 18), K::Skin::Disc, 0));
      s.badge = badge(b, list_);
      b.Tint(s.check, K::kDarkInk, 1);
      b.Tint(s.thumb, K::kWhite, 1);
      for (K::Widget w : {s.lt, s.gt})
        b.Tint(w, c_.secondary, 1);
    }
    halo_quick_ = halo(b, card_, kQuickW, kQuickH, 10);
    for (QuickSlot &q : quick_) {
      q.face = track(b.SkinBox(card_, sc(0, 0, kQuickW, kQuickH), K::Skin::Rounded, 10 * s_));
      q.lit = track(b.SkinBox(card_, sc(0, 0, kQuickW, kQuickH), K::Skin::Rounded, 10 * s_));
      q.icon = track(b.Image(card_, sc(0, 0, 40, 40), ""));
      q.badge = badge(b, card_);
      b.Tint(q.face, look.light ? K::kWhite : K::Rgb{0, 0, 0}, look.light ? 0.55f : 0.32f);
      b.Tint(q.lit, look.light ? K::Rgb{0, 0, 0} : K::kWhite, look.light ? 0.06f : 0.16f);
      b.Tint(q.icon, c_.ink, 1);
    }
    b.Tint(veil_, K::kWhite, look.veil * (look.light ? 0.6f : 1.0f));
    b.Tint(face_, c_.face, 0.97f);
    K::Widget most = 0;
    for (K::Widget w : tracked_)
      most = std::max(most, w);
    want_.assign(size_t(most) + 1, 0);
    for (K::Widget w : tracked_)
      b.Show(w, false);
    b.Alpha(root_, 0);
    b.Show(root_, false);
    return b.Ok();
  }

  /* The name's width as the console laid it out (units, before the menu's
     scale); Create starts from the kit's estimate. */
  void Brand(K::Backend &b, float width) {
    const float tag_box = kTag * 64 / 24, tag_w = kTag * 60 / 24, gap = 6,
                bx = (kW - width - gap - tag_w) / 2;
    b.Geometry(brand_, text(bx, kBrandBase, width + 12, kBrand));
    b.Geometry(tag_, sc(bx + width + gap - (tag_box - tag_w) / 2,
                        kBrandBase - 0.36f * kBrand - tag_box / 2, tag_box, tag_box));
  }
  K::Widget BrandLabel() const { return brand_; }
  float Scale() const { return s_; }

  /* `open`: shown, else fading out; Closed() once gone. */
  void Frame(K::Backend &b, const View &v, bool open, uint64_t now) {
    const float dt = last_ ? std::min(0.1f, (now - last_) / 1e6f) : 1 / 60.0f;
    last_ = now;
    alpha_ = K::Approach(alpha_, open ? 1.0f : 0.0f, dt, 0.05f, 0.01f);
    b.Alpha(root_, alpha_);
    b.Show(root_, alpha_ > 0);
    if (alpha_ <= 0)
      return;
    std::fill(want_.begin(), want_.end(), 0);
    const float cw = kW * s_, ch = kH * s_;
    const float cx = std::clamp(v.x - cw / 2, 24.0f, 1896 - cw);
    const float cy = std::clamp(v.y - ch / 2, 24.0f, std::max(24.0f, 1056 - ch));
    b.Geometry(card_, {cx, cy, cw, ch});
    b.Geometry(shadow_, {cx - K::kShadowPad * s_, cy - K::kShadowPad * s_,
                         cw + 2 * K::kShadowPad * s_, ch + 2 * K::kShadowPad * s_});
    /* light: the same fade, softer */
    b.Tint(fade_, look_.light ? mix(v.accent, K::kWhite, 0.25f) : mix({0, 0, 0}, v.accent, 0.8f),
           look_.light ? 0.78f : 1.0f);
    if (v.zone != glide_zone_) { /* another zone: the outline jumps there */
      glide_zone_ = v.zone;
      glide_tab_ = glide_top_ = glide_h_ = glide_quick_ = -9999;
    }
    tabs(b, v, dt);
    b.Text(title_, v.title);
    list(b, v, dt);
    bottom(b, v, dt);
    for (K::Widget w : tracked_)
      b.Show(w, want_[size_t(w)] != 0);
    b.Focus({}, 0); /* the theme's own outline, not the glass */
  }
  bool Closed() const { return alpha_ <= 0; }

private:
  /* The areas' icons in a strip of six slots that scrolls so the open one
     keeps a neighbour on each side; a slot at an edge with more past it is
     faint. The open area: a full-white icon (no bar under it, which would
     read as a second focus); the title line names it too. */
  void tabs(K::Backend &b, const View &v, float dt) {
    const int n = std::min<int>(v.tabs.size(), kTabMax);
    const int open = std::clamp(v.tab, 0, std::max(0, n - 1));
    const float most = std::max(0.0f, n - kTabSlots);
    float want = first_ < -9000 ? 0 : first_;
    want = std::clamp(want, open - (kTabSlots - 2), static_cast<float>(open) - 1);
    want = std::clamp(std::round(want), 0.0f, most);
    first_ = K::Approach(first_, want, dt, 0.08f, 0.002f);
    if (v.zone == kHeader)
      glide_tab_ = K::Approach(glide_tab_, float(std::clamp(v.at, 0, std::max(0, n - 1))), dt,
                               kGlide, 0.002f);
    for (int i = 0; i < n; ++i) {
      TabSlot &t = tabs_[i];
      const float slot = i - first_;
      if (slot <= -0.9f || slot >= kTabSlots - 0.1f)
        continue;
      const float x = kP + kTabStep * (slot + 0.5f);
      const bool focused = v.zone == kHeader && v.at == i;
      const bool edge = (slot < 0.5f && i > 0) || (slot > kTabSlots - 1.5f && i < n - 1);
      b.Picture(t.icon, v.tabs[i].icon);
      b.Geometry(t.icon, sc(x - kTabIcon / 2, kTabMid - kTabIcon / 2, kTabIcon, kTabIcon));
      const bool lit = i == open || focused;
      b.Tint(t.icon, lit ? c_.ink : (look_.light ? c_.secondary : K::kHeaderInk), 1);
      b.Alpha(t.icon, edge ? 0.35f : lit ? 1.0f : 0.6f);
      show(t.icon, true);
      if (!edge)
        place_badge(b, t.badge, v.tabs[i].badge, x + 17, kTabMid - 15);
    }
    if (v.zone == kHeader && n > 0) {
      const float x = kP + kTabStep * (glide_tab_ - first_ + 0.5f);
      const K::Box disc{x - kTabDisc / 2, kTabMid - kTabDisc / 2, kTabDisc, kTabDisc};
      TabSlot &t = tabs_[std::clamp(v.at, 0, n - 1)];
      b.Geometry(t.disc, sc(disc.x, disc.y, disc.w, disc.h));
      show(t.disc, true);
      place_halo(b, halo_tab_, disc, ring(v, kStripTop + kTabMid));
    }
  }

  void list(K::Backend &b, const View &v, float dt) {
    /* the rows, a line where Sweety would start a section, the tiles */
    const std::vector<int> heads = Sweety::Headings(v.rows);
    std::vector<Item> items;
    float y = kInset;
    for (size_t i = 0; i < v.rows.size(); ++i) {
      if (i > 0 && heads[i] >= 0) {
        items.push_back({2, 0, y - kRowGap / 2, kSepH - kRowGap / 2});
        y += kSepH - kRowGap / 2;
      }
      items.push_back({0, int(i), y, kRowH});
      y += kRowH + kRowGap;
    }
    if (!v.rows.empty() && !v.tiles.empty()) {
      items.push_back({2, 0, y - kRowGap / 2, kSepH - kRowGap / 2});
      y += kSepH - kRowGap / 2;
    }
    for (size_t i = 0; i < v.tiles.size(); ++i) {
      items.push_back({1, int(i), y, kTileH});
      y += kTileH + kRowGap;
    }
    const float view = kListBottom - kListTop + kInset;
    const int focus = v.zone == kBody ? v.at : -1;
    int f_item = -1;
    for (int k = 0, n = 0; k < int(items.size()); ++k)
      if (items[k].kind != 2 && n++ == focus)
        f_item = k;
    if (f_item >= 0) {
      const Item &it = items[f_item];
      scroll_to_ = std::min(scroll_to_, it.top - kInset);
      scroll_to_ = std::max(scroll_to_, it.top + it.h + 4 - view);
    }
    scroll_to_ = std::clamp(scroll_to_, 0.0f, std::max(0.0f, y - kRowGap + 4 - view));
    scroll_ = K::Approach(scroll_, scroll_to_, dt, 0.06f, 0.05f);

    int lines = 0;
    for (int k = 0; k < int(items.size()); ++k) {
      const Item &it = items[k];
      const float top = it.top - scroll_;
      if (top + it.h < 0 || top > view)
        continue;
      if (it.kind == 2) {
        if (lines < kLines) {
          b.Geometry(lines_[lines], sc(kP + 8, top + it.h / 2 - 1, kW - 2 * kP - 16, 2));
          show(lines_[lines++], true);
        }
        continue;
      }
      slot(b, slot_[k % kSlots], v, it, top, k == f_item);
    }
    if (f_item >= 0) { /* the highlight and its outline glide from row to row */
      const Item &it = items[f_item];
      glide_top_ = K::Approach(glide_top_, it.top, dt, kGlide, 0.05f);
      glide_h_ = K::Approach(glide_h_, it.h, dt, kGlide, 0.05f);
      const K::Box box{kP, glide_top_ - scroll_, kW - 2 * kP, glide_h_};
      b.Geometry(lit_, sc(box.x, box.y, box.w, box.h));
      show(lit_, true);
      /* the list sits kListTop - kInset into the card */
      place_halo(b, it.kind == 1 ? halo_tile_ : halo_row_, box,
                 ring(v, kListTop - kInset + box.y + box.h / 2));
    }
  }

  void slot(K::Backend &b, Slot &s, const View &v, const Item &it, float y, bool focused) {
    const float left = kP, right = kW - kP;
    if (it.kind == 1) { /* a tile row */
      const Tile &t = v.tiles[it.index];
      const float tx = left + 4, ty = y + 4, x0 = left + 108, end = right - 16;
      b.Geometry(s.tile, sc(tx, ty, kTileSide, kTileSide));
      b.Tint(s.tile, t.colour, 1);
      show(s.tile, true);
      if (!t.picture.empty()) {
        b.Geometry(s.picture, sc(tx, ty, kTileSide, kTileSide));
        b.Picture(s.picture, t.picture);
        show(s.picture, true);
      } else {
        b.Picture(s.icon, t.icon);
        b.Geometry(s.icon, sc(tx + 20, ty + 20, 48, 48));
        b.Tint(s.icon, K::kWhite, 1);
        show(s.icon, true);
      }
      place_badge(b, s.badge, t.badge, tx + kTileSide - 6, ty + 6);
      const bool two = !t.detail.empty();
      b.Text(s.title, t.title);
      b.Geometry(s.title, text(x0, two ? y + 38 : y + kTileH / 2 + 9, end - x0, 26));
      b.Tint(s.title, c_.ink, 1);
      show(s.title, true);
      if (two) {
        b.Text(s.detail, t.detail);
        b.Geometry(s.detail, text(x0, y + 66, end - x0 - (t.progress >= 0 ? 80 : 0), 22));
        show(s.detail, true);
      }
      if (t.progress >= 0) {
        const float f = std::clamp(t.progress, 0.0f, 1.0f), w = end - x0;
        b.Text(s.percent, t.percent);
        b.Geometry(s.percent, text(end - 80, y + 66, 80, 22));
        b.Geometry(s.base, sc(x0, y + 78, w, 4));
        b.Geometry(s.bar, sc(x0, y + 78, std::max(4.0f, w * f), 4));
        b.Tint(s.base, look_.light ? K::kDarkInk : K::kWhite, 0.20f);
        b.Tint(s.bar, focused ? mix(v.accent, K::kWhite, 0.2f) : c_.ink, 1);
        for (K::Widget w2 : {s.percent, s.base, s.bar})
          show(w2, true);
      }
      return;
    }
    /* a row: a page with its icon, or an option */
    const Row &r = v.rows[it.index];
    float x0 = left + 24, tr = right - 24;
    const bool line = r.kind == RowKind::Slider || r.kind == RowKind::Colour ||
                      (r.kind == RowKind::Reading && r.fraction >= 0);
    const float base = line ? y + 48 : y + 54;
    if (r.kind == RowKind::Page && !r.icon.empty()) {
      b.Picture(s.icon, r.icon);
      b.Geometry(s.icon, sc(left + 24, y + kRowH / 2 - 20, 40, 40));
      b.Tint(s.icon, c_.ink, 1);
      show(s.icon, true);
      x0 = left + 96;
    } else if (r.kind == RowKind::Colour) {
      b.Geometry(s.swatch, sc(left + 24, y + kRowH / 2 - 20, 40, 40));
      b.Tint(s.swatch, r.swatch, 1);
      show(s.swatch, true);
      x0 = left + 96;
    }
    if (r.kind == RowKind::Toggle) {
      const float k = r.on ? 1.0f : 0.0f, w = 52, tx = right - 20 - w, ty = y + (kRowH - 30) / 2;
      b.Geometry(s.track, sc(tx, ty, w, 30));
      b.Tint(s.track, r.on ? v.accent : (look_.light ? K::kDarkInk : K::kWhite),
             r.on ? 1.0f : 0.22f);
      b.Geometry(s.check, sc(tx + 5, ty + 2, 26, 26));
      b.Alpha(s.check, k);
      b.Geometry(s.knob, sc(tx + 15 + 22 * k - 22, ty + 15 - 22, 44, 44));
      for (K::Widget w2 : {s.track, s.check, s.knob})
        show(w2, true);
      tr = tx - 16;
    } else if (!r.value.empty()) {
      const bool arrows = focused && r.kind == RowKind::Choice;
      const float most = (r.wide ? 0.7f : 0.45f) * (right - left);
      const float words = std::min(K::TextWidth(r.value, 24, K::kLight) + 8, most);
      const float vr = arrows ? right - 24 - 28 : right - 24;
      b.Text(s.value, r.value);
      /* a fixed box, right-aligned: a live value changes its text only */
      b.Geometry(s.value, text(vr - most, base, most, 24));
      show(s.value, true);
      tr = vr - words - 16;
      if (arrows) {
        b.Geometry(s.gt, sc(right - 24 - 24, base - 19, 24, 24));
        b.Geometry(s.lt, sc(vr - words - 28, base - 19, 24, 24));
        show(s.lt, true);
        show(s.gt, true);
        tr -= 28;
      }
    }
    b.Text(s.title, r.title);
    b.Geometry(s.title, text(x0, base, std::max(40.0f, tr - x0), r.kind == RowKind::Page ? 28 : 26));
    b.Tint(s.title, c_.ink, 1);
    show(s.title, true);
    if (line) {
      const float lx = left + 24, lw = right - 24 - lx, f = std::clamp(r.fraction, 0.0f, 1.0f);
      const bool live = focused && r.kind != RowKind::Reading;
      b.Geometry(s.base, sc(lx, y + 72, lw, 4));
      b.Geometry(s.bar, sc(lx, y + 72, std::max(4.0f, lw * f), 4));
      b.Tint(s.base, look_.light ? K::kDarkInk : K::kWhite, 0.20f);
      b.Tint(s.bar, live ? mix(v.accent, K::kWhite, 0.2f) : (look_.light ? c_.secondary : K::kBarFill), 1);
      show(s.base, true);
      show(s.bar, true);
      if (live) {
        b.Geometry(s.thumb, sc(lx + lw * f - 9, y + 74 - 9, 18, 18));
        show(s.thumb, true);
      }
    }
  }

  void bottom(K::Backend &b, const View &v, float dt) {
    const int n = std::min<int>(v.quick.size(), kQuickMax);
    const float gap = n > 1 ? (kW - 2 * kP - n * kQuickW) / (n - 1) : 0;
    for (int i = 0; i < n; ++i) {
      QuickSlot &q = quick_[i];
      const K::Box box{kP + i * (kQuickW + gap), kQuickTop, kQuickW, kQuickH};
      b.Geometry(q.face, sc(box.x, box.y, box.w, box.h));
      b.Picture(q.icon, v.quick[i].icon);
      b.Geometry(q.icon, sc(box.x + (kQuickW - 40) / 2, box.y + (kQuickH - 40) / 2, 40, 40));
      show(q.face, true);
      show(q.icon, true);
      place_badge(b, q.badge, v.quick[i].badge, box.x + kQuickW / 2 + 17, box.y + kQuickH / 2 - 15);
    }
    if (v.zone == kBottom && n > 0) {
      const int at = std::clamp(v.at, 0, n - 1);
      glide_quick_ = K::Approach(glide_quick_, kP + at * (kQuickW + gap), dt, kGlide, 0.05f);
      const K::Box box{glide_quick_, kQuickTop, kQuickW, kQuickH};
      b.Geometry(quick_[at].lit, sc(box.x, box.y, box.w, box.h));
      show(quick_[at].lit, true);
      place_halo(b, halo_quick_, box, ring(v, box.y + box.h / 2));
    }
  }
};

} // namespace AniketosShell::ShellMenu::Modern
