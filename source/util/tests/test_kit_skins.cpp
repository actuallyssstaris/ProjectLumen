/* Host tests for the Kabuki kit's painted skins (no PS5/Mono). */
#include "test_harness.h"

#include "aniketos_ui/kit/skins.hpp"
#include "../../shellui/src/aniketos_shell/shell_menu/sweety_layout.hpp"

#include <vector>

namespace {

using namespace AniketosUI::Kit;

int alpha_at(const std::vector<unsigned char> &p, int pw, int x, int y) {
  return p[(size_t(y) * pw + x) * 4 + 3];
}

int test_sizes() {
  int pw = 0, ph = 0;
  SkinSize(Skin::Disc, 72, 72, 2, pw, ph);
  TEST_ASSERT_EQ_INT(144, pw);
  TEST_ASSERT_EQ_INT(144, ph);
  SkinSize(Skin::Card, 520, 810, 2, pw, ph); /* large and smooth: 1 px/unit */
  TEST_ASSERT_EQ_INT(520, pw);
  TEST_ASSERT_EQ_INT(810, ph);
  SkinSize(Skin::Veil, 1920, 1080, 2, pw, ph); /* stretched */
  TEST_ASSERT_EQ_INT(64, pw);
  TEST_ASSERT_EQ_INT(270, ph);
  SkinSize(Skin::Rounded, 0.01f, 0.01f, 2, pw, ph); /* never empty */
  TEST_ASSERT_EQ_INT(1, pw);
  TEST_ASSERT_EQ_INT(1, ph);
  return 0;
}

int test_disc_is_round() {
  const int n = 40;
  const std::vector<unsigned char> p = SkinPixels(Skin::Disc, 20, 20, 0, n, n);
  TEST_ASSERT_EQ_INT(n * n * 4, (int)p.size());
  TEST_ASSERT_EQ_INT(255, alpha_at(p, n, n / 2, n / 2)); /* centre */
  TEST_ASSERT_EQ_INT(0, alpha_at(p, n, 0, 0));           /* corner */
  TEST_ASSERT_EQ_INT(255, p[(size_t(n / 2) * n + n / 2) * 4]); /* white */
  return 0;
}

int test_ring_is_hollow() {
  const int n = 84;
  const std::vector<unsigned char> p = SkinPixels(Skin::Ring, 84, 84, 42, n, n);
  TEST_ASSERT_EQ_INT(0, alpha_at(p, n, n / 2, n / 2)); /* hollow */
  TEST_ASSERT_TRUE(alpha_at(p, n, 1, n / 2) > 200);    /* the stroke, 1.75 in */
  TEST_ASSERT_EQ_INT(0, alpha_at(p, n, 0, 0));         /* outside the circle */
  return 0;
}

int test_card_and_corners() {
  const int w = 100, h = 60;
  const std::vector<unsigned char> card = SkinPixels(Skin::Card, w, h, 13, w, h);
  TEST_ASSERT_EQ_INT(255, alpha_at(card, w, w / 2, h / 2));
  TEST_ASSERT_EQ_INT(0, alpha_at(card, w, 0, 0)); /* a rounded corner */
  TEST_ASSERT_TRUE(card[0 + (size_t(h - 1) * w + 6) * 4] > 35); /* lit bottom left */
  const std::vector<unsigned char> mask = SkinPixels(Skin::Corners, w, h, 13, w, h);
  TEST_ASSERT_EQ_INT(0, alpha_at(mask, w, w / 2, h / 2));
  TEST_ASSERT_EQ_INT(255, alpha_at(mask, w, 0, 0));
  return 0;
}

int test_shadow_fades_out() {
  const float w = 100 + 2 * kShadowPad, h = 60 + 2 * kShadowPad;
  const int pw = int(w), ph = int(h);
  const std::vector<unsigned char> p = SkinPixels(Skin::Shadow, w, h, 13, pw, ph);
  const int inside = alpha_at(p, pw, pw / 2, ph / 2);
  TEST_ASSERT_TRUE(inside > 100);
  TEST_ASSERT_TRUE(alpha_at(p, pw, 0, 0) < 5); /* gone at the pad's edge */
  TEST_ASSERT_EQ_INT(0, p[(size_t(ph / 2) * pw + pw / 2) * 4]); /* black */
  return 0;
}

int test_separator_and_pill() {
  const std::vector<unsigned char> sep = SkinPixels(Skin::Separator, 400, 1, 0, 64, 1);
  TEST_ASSERT_TRUE(alpha_at(sep, 64, 0, 0) < 30);
  TEST_ASSERT_EQ_INT(255, alpha_at(sep, 64, 32, 0));
  const std::vector<unsigned char> pill = SkinPixels(Skin::Pill, 40, 8, 0, 80, 16);
  TEST_ASSERT_EQ_INT(0, alpha_at(pill, 80, 0, 0));
  TEST_ASSERT_EQ_INT(255, alpha_at(pill, 80, 40, 8));
  return 0;
}

int test_keys_differ() {
  TEST_ASSERT_TRUE(SkinKey(Skin::Rounded, 10, 10, 4) != SkinKey(Skin::Rounded, 10, 10, 5));
  TEST_ASSERT_TRUE(SkinKey(Skin::Rounded, 10, 10, 4) != SkinKey(Skin::Disc, 10, 10, 4));
  TEST_ASSERT_TRUE(SkinKey(Skin::Rounded, 10, 11, 4) != SkinKey(Skin::Rounded, 11, 10, 4));
  TEST_ASSERT_EQ_U64(SkinKey(Skin::Pill, 3, 4, 2), SkinKey(Skin::Pill, 3, 4, 2));
  return 0;
}

int test_text_box_and_motion() {
  const Box b = TextBox(10, 100, 200, 20);
  TEST_ASSERT_TRUE(b.y < 100 && b.y + b.h > 100);
  TEST_ASSERT_TRUE(Approach(-9999, 5, 0.016f, 0.1f) == 5);
  TEST_ASSERT_TRUE(Approach(0, 1, 10, 0.1f) == 1);
  TEST_ASSERT_TRUE(EaseOut(1) == 1 && EaseOut(0) == 0);
  TEST_ASSERT_TRUE(TextWidth("Memory", 24, kNormal) > TextWidth("CPU", 24, kNormal));
  TEST_ASSERT_TRUE(Icon("iconid_music") == "cxml://ui3/iconid_music");
  return 0;
}

/* Sweety: a long path keeps its file name; anything that fits stays. */
int test_sweety_middle_ellipsis() {
  using AniketosShell::ShellMenu::Sweety::MiddleEllipsis;
  const std::string path = "/user/data/AniketosHEN/ShellUI/avatars/IMG_3615.webp";
  TEST_ASSERT_TRUE(MiddleEllipsis(path, 2000, 23, kLight) == path);
  TEST_ASSERT_TRUE(MiddleEllipsis("no slashes at all, just long words", 40, 23, kLight) ==
                   "no slashes at all, just long words");
  const std::string cut = MiddleEllipsis(path, 260, 23, kLight);
  TEST_ASSERT_TRUE(cut.size() < path.size());
  TEST_ASSERT_TRUE(cut.find("\xE2\x80\xA6/IMG_3615.webp") != std::string::npos);
  TEST_ASSERT_TRUE(cut.compare(0, 5, "/user") == 0);
  TEST_ASSERT_TRUE(TextWidth(cut, 23, kLight) <= 260);
  /* too narrow even for the file name: its end stays */
  const std::string tiny = MiddleEllipsis(path, 60, 23, kLight);
  TEST_ASSERT_TRUE(tiny.size() > 4 && tiny.size() < 12 &&
                   path.compare(path.size() - (tiny.size() - 3), std::string::npos, tiny, 3) == 0);
  return 0;
}

/* Sweety: long titles and values wrap at spaces, paths before a '/'. */
int test_sweety_wrap_lines() {
  using AniketosShell::ShellMenu::Sweety::WrapLines;
  TEST_ASSERT_TRUE(WrapLines("Short", 300, 23, kNormal, 3).size() == 1);
  const std::string note = "Bezprzewodowy DualShock 4 dziala w grach na PS5. Bez wibracji i adaptacyjnych spustow.";
  const auto lines = WrapLines(note, 300, 23, kNormal, 3);
  TEST_ASSERT_TRUE(lines.size() == 3);
  TEST_ASSERT_TRUE(TextWidth(lines[0], 23, kNormal) <= 300 && TextWidth(lines[1], 23, kNormal) <= 300);
  TEST_ASSERT_TRUE(lines[0] + " " + lines[1] + " " + lines[2] == note);
  const std::string path = "/user/data/AniketosHEN/ShellUI/videos/backgrounds";
  const auto parts = WrapLines(path, 250, 23, kLight, 2);
  TEST_ASSERT_TRUE(parts.size() == 2 && parts[1][0] == '/' && parts[0] + parts[1] == path);
  return 0;
}

/* Modern Aniketos (kit v1.3): the colour rises from the bottom; the halo is
   a ring on the target's edge with a glow that is gone at the pad's edge. */
int test_modern_fade_and_halo() {
  const std::vector<unsigned char> fade = SkinPixels(Skin::Fade, 64, 100, 8, 64, 100);
  TEST_ASSERT_EQ_INT(0, alpha_at(fade, 64, 32, 10));
  TEST_ASSERT_TRUE(alpha_at(fade, 64, 32, 70) > alpha_at(fade, 64, 32, 55));
  TEST_ASSERT_TRUE(alpha_at(fade, 64, 32, 99) > 230);
  TEST_ASSERT_EQ_INT(0, alpha_at(fade, 64, 0, 99)); /* a rounded corner */
  const int w = int(100 + 2 * kHaloPad), h = int(60 + 2 * kHaloPad);
  const std::vector<unsigned char> halo = SkinPixels(Skin::Halo, w, h, 12, w, h);
  TEST_ASSERT_TRUE(alpha_at(halo, w, w / 2, int(kHaloPad) - 2) > 240); /* the ring */
  TEST_ASSERT_TRUE(alpha_at(halo, w, w / 2, h / 2) < 30);              /* hollow */
  TEST_ASSERT_TRUE(alpha_at(halo, w, w / 2, 0) < 30);                  /* glow gone */
  return 0;
}

} // namespace

extern "C" int test_kit_skins_suite(void) {
  int failures = 0;
  failures += onion_test_run("kit_skins.sizes", test_sizes);
  failures += onion_test_run("kit_skins.disc_is_round", test_disc_is_round);
  failures += onion_test_run("kit_skins.ring_is_hollow", test_ring_is_hollow);
  failures += onion_test_run("kit_skins.card_and_corners", test_card_and_corners);
  failures += onion_test_run("kit_skins.shadow_fades_out", test_shadow_fades_out);
  failures += onion_test_run("kit_skins.separator_and_pill", test_separator_and_pill);
  failures += onion_test_run("kit_skins.keys_differ", test_keys_differ);
  failures += onion_test_run("kit_skins.text_box_and_motion", test_text_box_and_motion);
  failures += onion_test_run("kit_skins.sweety_middle_ellipsis", test_sweety_middle_ellipsis);
  failures += onion_test_run("kit_skins.sweety_wrap_lines", test_sweety_wrap_lines);
  failures += onion_test_run("kit_skins.modern_fade_and_halo", test_modern_fade_and_halo);
  return failures;
}
