// SPDX-License-Identifier: GPL-3.0-or-later
// The in-game Cheats menu in Kabuki's look: a rounded translucent card over a
// soft veil, a header with the game, rows with switches, glass focus.
// Layout and motion follow Kabuki's native_layout.hpp
// (https://github.com/stupiditytries/kabuki-ps5, Copyright (C) stupiditytries,
// GPL-3.0). Pure: only kit.hpp, so the PC preview runs this same code.
#pragma once

#include "aniketos_ui/kit/kit.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

namespace AniketosShell::CheatsLook {

namespace Kit = AniketosUI::Kit;

/* One row: a cheat (a switch) or a cheat file (a count and an arrow). */
struct Row {
  std::string name;
  std::string value; /* the file's count; empty for a cheat */
  bool is_switch = false;
  bool on = false;
  bool busy = false; /* its toggle is on its way */
};

/* What the menu shows; cheats_menu.cpp builds it when something changed. */
struct View {
  std::string page;  /* another page when this changes: the list starts over */
  std::string title, icon, line2, file_line, section, count, hints, empty;
  std::vector<Row> rows;
  int selected = 0;
  int presses = 0;   /* Cross presses so far: the focus's press effect */
  bool hidden = false;
};

// Every number is a 1080p unit.
constexpr float kCardX = 1224, kCardY = 120, kCardW = 600, kCardH = 840;
constexpr float kRadius = 16, kPad = 28, kContentW = kCardW - 2 * kPad;
constexpr float kIcon = 72, kIconRadius = 12, kTextX = kPad + kIcon + 18;
constexpr float kTitleBase = 64, kTitleSize = 28, kLine2Base = 96, kLine2Size = 19;
constexpr float kFileBase = 140, kFileSize = 18, kTopRule = 160;
constexpr float kSectionBase = 192, kSectionSize = 19;
constexpr float kListTop = 208, kRowH = 62;
constexpr int kVisible = 9, kSlots = kVisible + 1; /* one more while scrolling */
constexpr float kListH = kVisible * kRowH;
constexpr float kRowInset = 14, kNameX = 34, kNameSize = 24, kNameBase = 39;
constexpr float kSwW = 60, kSwH = 32, kKnob = 26, kSwX = kCardW - kPad - 6 - kSwW;
constexpr float kArrow = 28, kArrowX = kCardW - kPad - kArrow;
constexpr float kBarX = kCardW - 10, kBarW = 3;
constexpr float kFootRule = kListTop + kListH + 16, kHintBase = 818, kHintSize = 21;
constexpr float kOpenMs = 220, kOpenFrom = 0.96f;
constexpr Kit::Rgb kOnTrack{1, 1, 1}, kOffKnob{0.85f, 0.85f, 0.87f};

class Layout {
public:
  bool Create(Kit::Backend &b) {
    using namespace Kit;
    veil_ = b.SkinBox(kScreen, {0, 0, 1920, 1080}, Skin::Veil, 0);
    shadow_ = b.SkinBox(kScreen,
                        {kCardX - kShadowPad, kCardY - kShadowPad,
                         kCardW + 2 * kShadowPad, kCardH + 2 * kShadowPad},
                        Skin::Shadow, kRadius);
    card_ = b.Panel(kScreen, {kCardX, kCardY, kCardW, kCardH}, false);
    face_ = b.SkinBox(card_, {0, 0, kCardW, kCardH}, Skin::Card, kRadius);
    icon_tile_ = b.SkinBox(card_, {kPad, kPad, kIcon, kIcon}, Skin::Rounded, kIconRadius);
    icon_ = b.Image(card_, {kPad, kPad, kIcon, kIcon}, "");
    title_ = b.Label(card_, TextBox(kTextX, kTitleBase, kCardW - kTextX - kPad, kTitleSize),
                     {kTitleSize, kLight, kWhite}, "");
    line2_ = b.Label(card_, TextBox(kTextX, kLine2Base, kCardW - kTextX - kPad, kLine2Size),
                     {kLine2Size, kNormal, kSecondary}, "");
    file_ = b.Label(card_, TextBox(kPad, kFileBase, kContentW, kFileSize),
                    {kFileSize, kNormal, kHeaderInk}, "");
    top_rule_ = b.SkinBox(card_, {kPad, kTopRule, kContentW, 1}, Skin::Separator, 0);
    section_ = b.Label(card_, TextBox(kPad, kSectionBase, kContentW * 0.62f, kSectionSize),
                       {kSectionSize, kBold, kHeaderInk}, "");
    count_ = b.Label(card_, TextBox(kPad + kContentW * 0.62f, kSectionBase, kContentW * 0.38f, kSectionSize),
                     {kSectionSize, kNormal, kSecondary, kRight}, "");
    list_ = b.Panel(card_, {0, kListTop, kCardW, kListH}, true);
    fill_ = b.SkinBox(list_, {kRowInset, 3, kCardW - 2 * kRowInset, kRowH - 6}, Skin::Rounded, 12);
    for (int i = 0; i < kSlots; ++i) {
      Slot &s = slots_[i];
      s.name = b.Label(list_, TextBox(kNameX, kNameBase, 10, kNameSize), {kNameSize, kLight, kWhite}, "");
      s.value = b.Label(list_, TextBox(0, kNameBase, 10, kLine2Size + 1),
                        {kLine2Size + 1, kNormal, kSecondary, kRight}, "");
      s.track = b.SkinBox(list_, {kSwX, 0, kSwW, kSwH}, Skin::Pill, kSwH / 2);
      s.knob = b.SkinBox(list_, {kSwX, 0, kKnob, kKnob}, Skin::Disc, 0);
      s.arrow = b.Image(list_, {kArrowX, 0, kArrow, kArrow}, Icon("iconid_arrow_right"));
    }
    bar_ = b.SkinBox(card_, {kBarX, kListTop + 4, kBarW, kListH - 8}, Skin::Pill, kBarW / 2);
    thumb_ = b.SkinBox(card_, {kBarX, kListTop + 4, kBarW, 40}, Skin::Pill, kBarW / 2);
    empty_icon_ = b.Image(card_, {(kCardW - 64) / 2, 380, 64, 64}, Icon("iconid_list"));
    empty_ = b.Label(card_, TextBox(kPad, 480, kContentW, 24), {24, kLight, kSecondary, kCentre}, "");
    foot_rule_ = b.SkinBox(card_, {kPad, kFootRule, kContentW, 1}, Skin::Separator, 0);
    hints_ = b.Label(card_, TextBox(kPad, kHintBase, kContentW, kHintSize),
                     {kHintSize, kUi3Bold, kWhite, kRight}, "");
    if (!b.Ok())
      return false;
    b.Tint(icon_tile_, kWhite, 0.10f);
    b.Tint(face_, kWhite, 0.95f);
    b.Tint(top_rule_, kWhite, 0.10f);
    b.Tint(foot_rule_, kWhite, 0.10f);
    b.Tint(fill_, kWhite, kFocusFill);
    b.Tint(bar_, kWhite, 0.10f);
    b.Tint(thumb_, kWhite, 0.45f);
    b.Tint(empty_icon_, kSecondary, 0.6f);
    for (Slot &s : slots_)
      b.Tint(s.arrow, kSecondary, 1);
    return b.Ok();
  }

  /* Draws `v`; true while something still moves (call again next frame). */
  bool Frame(Kit::Backend &b, const View &v, uint64_t now_us) {
    using namespace Kit;
    if (!opened_at_)
      opened_at_ = now_us;
    const float dt = last_ ? std::clamp((now_us - last_) / 1e6f, 0.0f, 0.1f) : 0.0f;
    last_ = now_us;
    if (v.hidden) {
      b.Focus({}, v.presses);
      return false;
    }

    /* Opening: the veil and card fade in, the card pops to its size. */
    const float open = EaseOut((now_us - opened_at_) / (kOpenMs * 1000));
    b.Alpha(veil_, open);
    b.Alpha(shadow_, open);
    b.Alpha(card_, open);
    b.Scale(card_, kOpenFrom + (1 - kOpenFrom) * open);
    b.Scale(shadow_, kOpenFrom + (1 - kOpenFrom) * open);

    b.Picture(icon_, v.icon);
    b.Text(title_, v.title);
    b.Text(line2_, v.line2);
    b.Text(file_, v.file_line);
    b.Text(section_, v.section);
    b.Text(count_, v.count);
    b.Text(hints_, v.hints);

    const int count = static_cast<int>(v.rows.size());
    const int selected = std::clamp(v.selected, 0, std::max(0, count - 1));
    const bool empty = count == 0;
    b.Show(empty_icon_, empty);
    b.Show(empty_, empty);
    b.Text(empty_, empty ? v.empty : std::string());
    b.Show(list_, !empty);

    /* The selection keeps a row of margin to the list's edges. */
    const int span = std::max(0, count - kVisible);
    if (v.page != page_) {
      page_ = v.page;
      top_ = std::clamp(selected - kVisible / 2, 0, span);
      scroll_ = static_cast<float>(top_);
      sel_ = static_cast<float>(selected);
      for (Slot &s : slots_)
        s.index = -1;
    }
    if (selected < top_ + 1)
      top_ = selected - 1;
    if (selected > top_ + kVisible - 2)
      top_ = selected - kVisible + 2;
    top_ = std::clamp(top_, 0, span);
    /* Wrapping round: jump, no long glide over the whole list. */
    if (std::fabs(sel_ - selected) > kVisible) {
      scroll_ = static_cast<float>(top_);
      sel_ = static_cast<float>(selected);
    }
    scroll_ = Approach(scroll_, static_cast<float>(top_), dt, 0.07f);
    sel_ = Approach(sel_, static_cast<float>(selected), dt, 0.055f);
    bool moving = open < 1 || scroll_ != top_ || sel_ != selected;

    const float row_w = kCardW - 2 * kRowInset;
    b.Show(fill_, !empty);
    b.Geometry(fill_, {kRowInset, (sel_ - scroll_) * kRowH + 3, row_w, kRowH - 6});
    if (empty)
      b.Focus({}, v.presses);
    else
      b.Focus({selected % kSlots,
               {kCardX + kRowInset, kCardY + kListTop + (selected - top_) * kRowH + 3, row_w, kRowH - 6},
               12},
              v.presses);

    const int base = std::max(0, static_cast<int>(std::floor(scroll_)));
    bool used[kSlots] = {};
    for (int index = base; index < std::min(count, base + kSlots); ++index) {
      const int i = index % kSlots;
      Slot &s = slots_[i];
      const Row &row = v.rows[index];
      used[i] = true;
      if (s.index != index)
        s.knob_t = row.on ? 1.0f : 0.0f; /* a row coming into view starts in place */
      s.index = index;
      const float y = (index - scroll_) * kRowH;
      const float name_w = (row.is_switch ? kSwX - 18 : kArrowX - 110) - kNameX;
      b.Show(s.name, true);
      b.Geometry(s.name, TextBox(kNameX, y + kNameBase, name_w, kNameSize));
      b.Text(s.name, row.name);
      /* The focused name scrolls when it is too long, once the focus is on it. */
      const int trim = index == selected && sel_ == selected &&
                               TextWidth(row.name, kNameSize, kLight) > name_w
                           ? kMarquee
                           : kEllipsis;
      if (s.trim != trim) {
        s.trim = trim;
        b.SetTrim(s.name, trim);
      }

      b.Show(s.value, !row.is_switch);
      b.Show(s.arrow, !row.is_switch);
      b.Show(s.track, row.is_switch);
      b.Show(s.knob, row.is_switch);
      if (!row.is_switch) {
        b.Geometry(s.value, TextBox(kArrowX - 110, y + kNameBase - 2, 104, kLine2Size + 1));
        b.Text(s.value, row.value);
        b.Geometry(s.arrow, {kArrowX, y + (kRowH - kArrow) / 2, kArrow, kArrow});
        continue;
      }
      s.knob_t = Approach(s.knob_t, row.on ? 1.0f : 0.0f, dt, 0.045f);
      moving = moving || s.knob_t != (row.on ? 1.0f : 0.0f);
      const float t = s.knob_t, ty = y + (kRowH - kSwH) / 2;
      b.Geometry(s.track, {kSwX, ty, kSwW, kSwH});
      b.Tint(s.track, kOnTrack, 0.16f + 0.76f * t);
      const float inset = (kSwH - kKnob) / 2;
      b.Geometry(s.knob, {kSwX + inset + t * (kSwW - 2 * inset - kKnob), ty + inset, kKnob, kKnob});
      b.Tint(s.knob, {kOffKnob.r + (kDarkInk.r - kOffKnob.r) * t, kOffKnob.g + (kDarkInk.g - kOffKnob.g) * t,
                      kOffKnob.b + (kDarkInk.b - kOffKnob.b) * t},
             row.busy ? 0.45f : 1.0f);
    }
    for (int i = 0; i < kSlots; ++i)
      if (!used[i]) {
        Slot &s = slots_[i];
        s.index = -1;
        b.Show(s.name, false);
        b.Show(s.value, false);
        b.Show(s.track, false);
        b.Show(s.knob, false);
        b.Show(s.arrow, false);
      }

    /* Scroll bar, only for lists longer than the card. */
    const bool bar = count > kVisible;
    b.Show(bar_, bar);
    b.Show(thumb_, bar);
    if (bar) {
      const float track = kListH - 8;
      const float h = std::max(40.0f, track * kVisible / count);
      b.Geometry(thumb_, {kBarX, kListTop + 4 + (track - h) * scroll_ / span, kBarW, h});
    }
    return moving;
  }

private:
  struct Slot {
    Kit::Widget name = Kit::kNone, value = Kit::kNone, track = Kit::kNone,
                knob = Kit::kNone, arrow = Kit::kNone;
    int index = -1;
    int trim = Kit::kEllipsis;
    float knob_t = 0;
  };
  Kit::Widget veil_ = Kit::kNone, shadow_ = Kit::kNone, card_ = Kit::kNone,
              face_ = Kit::kNone, icon_tile_ = Kit::kNone, icon_ = Kit::kNone,
              title_ = Kit::kNone, line2_ = Kit::kNone, file_ = Kit::kNone,
              top_rule_ = Kit::kNone, section_ = Kit::kNone, count_ = Kit::kNone,
              list_ = Kit::kNone, fill_ = Kit::kNone,
              bar_ = Kit::kNone, thumb_ = Kit::kNone, empty_icon_ = Kit::kNone,
              empty_ = Kit::kNone, foot_rule_ = Kit::kNone, hints_ = Kit::kNone;
  Slot slots_[kSlots];
  std::string page_ = "\x01";
  int top_ = 0;
  float scroll_ = 0, sel_ = 0;
  uint64_t opened_at_ = 0, last_ = 0;
};

} // namespace AniketosShell::CheatsLook
