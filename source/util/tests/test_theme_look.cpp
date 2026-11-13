/* Host tests for ThemeLook's pure part (shellui aniketos_theme/themes/
   look_map.cpp): theme fields onto our settings and back, the owned-field
   guard behind "theme values are never saved", and the small converters. */
#include "test_harness.h"

#include "aniketos_theme/themes/look_map.hpp"
#include "aniketos_shell/home/particle_sim.hpp"

#include <onion/fs.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string>
#include <vector>

using namespace ThemeLook::Map;

namespace {

int test_colours() {
  Rgb rgb;
  TEST_ASSERT_TRUE(ParseColor("#2fd0e6", &rgb));
  TEST_ASSERT_EQ_INT(0x2f, rgb.r);
  TEST_ASSERT_EQ_INT(0xd0, rgb.g);
  TEST_ASSERT_EQ_INT(0xe6, rgb.b);
  TEST_ASSERT_TRUE(rgb.a == 1.0);
  TEST_ASSERT_TRUE(ParseColor("'#FFFFFFB7'", &rgb));
  TEST_ASSERT_EQ_INT(255, rgb.r);
  TEST_ASSERT_TRUE(rgb.a > 0.71 && rgb.a < 0.72);
  TEST_ASSERT_TRUE(!ParseColor("", &rgb));
  TEST_ASSERT_TRUE(!ParseColor("#fff", &rgb));
  TEST_ASSERT_TRUE(!ParseColor("#gg0000", &rgb));
  TEST_ASSERT_TRUE(!ParseColor("2fd0e6", &rgb));
  TEST_ASSERT_STREQ("#2fd0e6", HexColor(0x2f, 0xd0, 0xe6).c_str());
  TEST_ASSERT_STREQ("#ff0000", HexColor(300, -4, 0).c_str());
  return 0;
}

int test_particle_names() {
  /* every style ZhiThemes names (theme.js particlesStyle) is one of ours */
  static const char *const kZhi[] = {
      "snowfall",  "sakura",      "autumn_leaves", "fireflies",
      "rain",      "bokeh",       "golden_dust",   "embers",
      "aurora",    "magic_sparkles", "starfield",  "meteor_shower",
      "warp",      "nebula",      "digital_rain",  "ps_symbols",
      "confetti",  "bubbles",     "hearts",        "neon_wave",
      "xmas_lights", "xmas_eve",  "xmas_ornaments"};
  for (const char *name : kZhi) {
    const int setting = ParticleSetting(name);
    TEST_ASSERT_TRUE(setting >= 1);
    TEST_ASSERT_STREQ(name, ParticleName(setting).c_str());
  }
  TEST_ASSERT_EQ_INT(0, ParticleSetting(""));
  TEST_ASSERT_EQ_INT(-1, ParticleSetting("tropical"));
  TEST_ASSERT_STREQ("", ParticleName(0).c_str());
  TEST_ASSERT_STREQ("", ParticleName(ParticleSim::PresetCount() + 1).c_str());
  return 0;
}

int test_date_patterns() {
  /* Zhi's stock: weekday short, day, month short, no year */
  ClockDate date = ParseDatePattern("ddd d MMM");
  TEST_ASSERT_EQ_INT(1, date.weekday_style);
  TEST_ASSERT_EQ_INT(1, date.order);
  TEST_ASSERT_EQ_INT(4, date.separator);
  TEST_ASSERT_EQ_INT(1, date.month_style);
  TEST_ASSERT_TRUE(!date.year);

  date = ParseDatePattern("dddd, MMMM dd yyyy");
  TEST_ASSERT_EQ_INT(2, date.weekday_style);
  TEST_ASSERT_EQ_INT(2, date.order);
  TEST_ASSERT_EQ_INT(2, date.month_style);
  TEST_ASSERT_TRUE(date.year);

  date = ParseDatePattern("yyyy-MM-dd");
  TEST_ASSERT_EQ_INT(0, date.weekday_style);
  TEST_ASSERT_EQ_INT(3, date.order);
  TEST_ASSERT_EQ_INT(3, date.separator);
  TEST_ASSERT_EQ_INT(0, date.month_style);

  date = ParseDatePattern("dd/MM/yy");
  TEST_ASSERT_EQ_INT(1, date.separator);
  TEST_ASSERT_TRUE(date.year);
  TEST_ASSERT_EQ_INT(5, ParseDatePattern("dd \xC2\xB7 MM").separator);
  TEST_ASSERT_EQ_INT(4, ParseDatePattern("dd_MM").separator);

  /* every date our clock can show comes back the same */
  for (int order = 1; order <= 3; ++order)
    for (int separator = 1; separator <= 5; ++separator)
      for (int month = 0; month <= 2; ++month)
        for (int weekday = 0; weekday <= 2; ++weekday)
          for (int year = 0; year <= 1; ++year) {
            ClockDate in;
            in.order = order;
            in.separator = separator;
            in.month_style = month;
            in.weekday_style = weekday;
            in.year = year != 0;
            const ClockDate out = ParseDatePattern(DatePattern(in));
            TEST_ASSERT_EQ_INT(in.weekday_style, out.weekday_style);
            TEST_ASSERT_EQ_INT(in.month_style, out.month_style);
            TEST_ASSERT_EQ_INT(in.year ? 1 : 0, out.year ? 1 : 0);
            TEST_ASSERT_EQ_INT(in.separator, out.separator);
            /* without a year, Y-M-D shows as M-D */
            TEST_ASSERT_EQ_INT(in.year || in.order == 1 ? in.order : 2,
                               out.order);
          }
  return 0;
}

int test_crop_and_numbers() {
  int x = -1, y = -1, side = -1;
  TEST_ASSERT_TRUE(ParseCrop("12,40,256", &x, &y, &side));
  TEST_ASSERT_EQ_INT(12, x);
  TEST_ASSERT_EQ_INT(40, y);
  TEST_ASSERT_EQ_INT(256, side);
  TEST_ASSERT_TRUE(!ParseCrop("", &x, &y, &side));
  TEST_ASSERT_TRUE(!ParseCrop("1,2", &x, &y, &side));
  TEST_ASSERT_TRUE(!ParseCrop("-1,2,3", &x, &y, &side));
  TEST_ASSERT_TRUE(!ParseCrop("1,2,0", &x, &y, &side));
  TEST_ASSERT_TRUE(!ParseCrop("1,2,3x", &x, &y, &side));
  TEST_ASSERT_STREQ("1", Num(1).c_str());
  TEST_ASSERT_STREQ("0.5", Num(0.5).c_str());
  TEST_ASSERT_STREQ("-12", Num(-12).c_str());
  TEST_ASSERT_STREQ("0.65", Num(0.65).c_str());
  TEST_ASSERT_STREQ("0", Num(-0.0000001).c_str());
  return 0;
}

/* The guard behind "theme values never reach config.ini": what Apply wrote
   is swapped back for the user's values, and a change the user made
   meanwhile (the global theme writes these fields) is kept as theirs. */
int test_owned_fields_never_saved() {
  onion::Settings user;
  user.home_bg_dim = 10;
  user.custom_font_path = "/user/data/AniketosHEN/fonts/a.ttf";
  user.home_presence_dot = 2;
  onion::Settings applied = user;
  applied.home_bg_dim = 70;     /* the theme's */
  applied.custom_font_path = "/user/data/AniketosHEN/themes/T/fonts/b.ttf";
  applied.shell_clock_time_r = 1;
  onion::Settings current = applied;
  current.shell_ui_panels_r = 9;  /* the user, while the theme is on */
  current.home_presence_dot = 3;  /* not owned: always the user's */

  onion::Settings kept = user;
  MergeUserChanges(current, applied, &kept);
  onion::Settings saved = current;
  CopyOwned(kept, &saved);
  TEST_ASSERT_EQ_INT(10, saved.home_bg_dim);
  TEST_ASSERT_STREQ("/user/data/AniketosHEN/fonts/a.ttf",
                    saved.custom_font_path.c_str());
  TEST_ASSERT_EQ_INT(user.shell_clock_time_r, saved.shell_clock_time_r);
  TEST_ASSERT_EQ_INT(9, saved.shell_ui_panels_r);
  TEST_ASSERT_EQ_INT(3, saved.home_presence_dot);
  TEST_ASSERT_TRUE(!OwnedEqual(saved, current));
  onion::Settings back = current;
  CopyOwned(kept, &back);
  TEST_ASSERT_TRUE(OwnedEqual(back, saved));
  return 0;
}

/* Our settings -> the Aniketos theme -> our settings: the look is the same. */
int test_build_then_apply_keeps_the_look() {
  onion::Settings u;
  u.home_bg_dim = 30;
  u.home_bg_haze = 15;
  u.home_bg_vignette = 40;
  u.home_bg_edges = 5;
  u.home_particles_enabled = true;
  u.home_particles_style = ParticleSetting("sakura");
  u.home_particles_count = 90;
  u.home_particles_hue = 120;
  u.home_particles_speed = 150;
  u.shell_background_enabled = true;
  u.shell_background_base_r = 1;
  u.shell_background_base_g = 2;
  u.shell_background_base_b = 3;
  u.shell_background_glow_r = 200;
  u.shell_background_glow_intensity = 150;
  u.shell_background_animation = 1;
  u.shell_background_animation_speed = 200;
  u.shell_background_particles = 1;
  u.shell_ui_panels_enabled = true;
  u.shell_ui_panels_r = 10;
  u.shell_ui_panels_strength = 60;
  u.shell_ui_panels_opacity = 150;
  u.system_icon_color_enabled = true;
  u.system_icon_color_g = 77;
  u.shell_tiles_outline_enabled = true;
  u.shell_tiles_outline_sync_background = false;
  u.shell_tiles_outline_r = 5;
  u.shell_tiles_outline_g = 6;
  u.shell_tiles_outline_b = 7;
  u.shell_clock_enabled = true;
  u.shell_clock_hour_format = 2;
  u.shell_clock_show_seconds = false;
  u.shell_clock_date_order = 3;
  u.shell_clock_date_separator = 3;
  u.shell_clock_month_style = 2;
  u.shell_clock_weekday_style = 0;
  u.shell_clock_time_g = 44;
  u.shell_clock_date_spacing = 4;

  BuildHints hints;
  hints.user_root = "/user/data/AniketosHEN";
  hints.data_root = "/data/AniketosHEN";
  AkThemes::Theme theme;
  std::vector<std::string> notes;
  BuildTheme(u, hints, &theme, &notes);
  /* aniketos_particlesFolder is ws-native's addition to ws-core's catalog;
     until the catalog has it, that one note is expected */
  const bool folder_known =
      AkThemes::FindField("aniketos_particlesFolder") != nullptr;
  for (const std::string &note : notes) {
    std::printf("    note: %s\n", note.c_str());
    TEST_ASSERT_TRUE(!folder_known &&
                     note.rfind("aniketos_particlesFolder", 0) == 0);
  }
  TEST_ASSERT_STREQ("Aniketos", theme.name.c_str());

  onion::Settings back; /* defaults: everything must come from the theme */
  ThemeLook::Extras extras;
  Roots roots{"/user/data/AniketosHEN/themes", "/user/data/AniketosHEN",
              "Aniketos"};
  notes.clear();
  ApplyTheme(theme, roots, &back, &extras, &notes);
  TEST_ASSERT_TRUE(notes.empty());
  TEST_ASSERT_TRUE(!extras.focus_animated); /* Themes r2: plain outline as Themes off */
#define SAME(field) TEST_ASSERT_TRUE(back.field == u.field)
  SAME(home_bg_dim); SAME(home_bg_haze); SAME(home_bg_vignette);
  SAME(home_bg_edges); SAME(home_particles_enabled); SAME(home_particles_style);
  SAME(home_particles_count); SAME(home_particles_hue);
  SAME(home_particles_speed); SAME(home_video_enabled); SAME(home_image_enabled);
  SAME(shell_background_enabled); SAME(shell_background_base_r);
  SAME(shell_background_base_g); SAME(shell_background_base_b);
  SAME(shell_background_glow_r); SAME(shell_background_glow_intensity);
  SAME(shell_background_animation); SAME(shell_background_animation_speed);
  SAME(shell_background_particles); SAME(shell_background_wave_enabled);
  SAME(shell_ui_panels_enabled); SAME(shell_ui_panels_r);
  SAME(shell_ui_panels_strength); SAME(shell_ui_panels_opacity);
  SAME(system_icon_color_enabled); SAME(system_icon_color_g);
  SAME(shell_tiles_outline_enabled); SAME(shell_tiles_outline_sync_background);
  SAME(shell_tiles_outline_r); SAME(shell_tiles_outline_g);
  SAME(shell_tiles_outline_b); SAME(shell_clock_enabled);
  SAME(shell_clock_hour_format); SAME(shell_clock_show_seconds);
  SAME(shell_clock_date_order); SAME(shell_clock_date_separator);
  SAME(shell_clock_month_style); SAME(shell_clock_weekday_style);
  SAME(shell_clock_time_g); SAME(shell_clock_date_spacing);
  SAME(account_avatar_enabled); SAME(custom_font_enabled);
#undef SAME
  TEST_ASSERT_TRUE(!extras.particles_folder); /* a built-in style */
  TEST_ASSERT_TRUE(!extras.hide_focus);
  return 0;
}

/* A ZhiThemes theme with only its own fields: stock look on everything it
   does not set, its values where it does. */
int test_zhi_theme_values() {
  AkThemes::Theme theme;
  theme.name = "Zhi";
  std::string error;
  TEST_ASSERT_TRUE(theme.Set("bgDim", "0.25", &error));
  TEST_ASSERT_TRUE(theme.Set("particlesOn", "true", &error));
  TEST_ASSERT_TRUE(theme.Set("particlesStyle", "'embers'", &error));
  TEST_ASSERT_TRUE(theme.Set("particlesScale", "2", &error));
  TEST_ASSERT_TRUE(theme.Set("focusLineColorOn", "true", &error));
  TEST_ASSERT_TRUE(theme.Set("focusLineR", "47", &error));
  TEST_ASSERT_TRUE(theme.Set("hideGlow", "true", &error));
  TEST_ASSERT_TRUE(theme.Set("ownClock", "true", &error));
  TEST_ASSERT_TRUE(theme.Set("ownClock24h", "false", &error));
  TEST_ASSERT_TRUE(theme.Set("ownClockColor", "'#102030'", &error));
  TEST_ASSERT_TRUE(theme.Set("panelTintOn", "true", &error));
  TEST_ASSERT_TRUE(theme.Set("panelTintColor", "'#2fd0e6'", &error));
  TEST_ASSERT_TRUE(theme.Set("panelTintStrength", "0.5", &error));

  onion::Settings s;
  ThemeLook::Extras extras;
  std::vector<std::string> notes;
  ApplyTheme(theme, {"/tmp/none/themes", "/tmp/none", "Zhi"}, &s, &extras,
             &notes);
  TEST_ASSERT_EQ_INT(25, s.home_bg_dim);
  TEST_ASSERT_TRUE(s.home_particles_enabled);
  TEST_ASSERT_EQ_INT(ParticleSetting("embers"), s.home_particles_style);
  TEST_ASSERT_TRUE(extras.particles_scale == 2.0);
  TEST_ASSERT_TRUE(s.shell_tiles_outline_enabled);
  TEST_ASSERT_EQ_INT(47, s.shell_tiles_outline_r);
  TEST_ASSERT_EQ_INT(10, s.shell_tiles_outline_preset);
  TEST_ASSERT_TRUE(extras.hide_glow);
  TEST_ASSERT_TRUE(s.shell_clock_enabled);
  TEST_ASSERT_EQ_INT(2, s.shell_clock_hour_format);
  TEST_ASSERT_EQ_INT(0x10, s.shell_clock_time_r);
  TEST_ASSERT_EQ_INT(0x30, s.shell_clock_time_b);
  TEST_ASSERT_TRUE(s.shell_ui_panels_enabled);
  TEST_ASSERT_EQ_INT(0x2f, s.shell_ui_panels_r);
  TEST_ASSERT_EQ_INT(50, s.shell_ui_panels_strength);
  /* stock where the theme says nothing: no wallpaper, avatar or font, and
     the PS5's own background */
  TEST_ASSERT_TRUE(!s.home_video_enabled && !s.home_image_enabled);
  TEST_ASSERT_TRUE(!s.account_avatar_enabled && !s.custom_font_enabled);
  TEST_ASSERT_TRUE(!s.shell_background_enabled);
  TEST_ASSERT_TRUE(!s.shell_background_wave_enabled);
  TEST_ASSERT_TRUE(!extras.particles_folder);
  TEST_ASSERT_TRUE(notes.empty());
  return 0;
}

void write_bytes(const std::string &path, const std::string &bytes) {
  if (FILE *f = std::fopen(path.c_str(), "wb")) {
    std::fwrite(bytes.data(), 1, bytes.size(), f);
    std::fclose(f);
  }
}

/* Round 2 (F2): only real fonts reach the font hook. */
int test_font_files() {
  char pattern[] = "/tmp/onion-look-XXXXXX";
  const char *made = mkdtemp(pattern);
  TEST_ASSERT_TRUE(made != nullptr);
  const std::string base = made, fonts = base + "/themes/T/fonts";
  TEST_ASSERT_TRUE(mkdir_tree(fonts.c_str()));
  write_bytes(fonts + "/Fam-Regular.ttf", std::string("\0\1\0\0rest", 8));
  write_bytes(fonts + "/Fam-Bold.ttf", "PNG not a font");
  write_bytes(fonts + "/Cff.otf", "OTTOrest");
  write_bytes(fonts + "/Apple.ttf", "truerest");
  write_bytes(fonts + "/fake.ttf", "connect_server_pin=1");
  write_bytes(fonts + "/short.ttf", "OT");
  TEST_ASSERT_TRUE(IsFontFile(fonts + "/Fam-Regular.ttf"));
  TEST_ASSERT_TRUE(IsFontFile(fonts + "/Cff.otf"));
  TEST_ASSERT_TRUE(IsFontFile(fonts + "/Apple.ttf"));
  write_bytes(fonts + "/Upper.TTF", std::string("\0\1\0\0rest", 8));
  TEST_ASSERT_TRUE(IsFontFile(fonts + "/Upper.TTF")); /* the extension in any case */
  TEST_ASSERT_TRUE(!IsFontFile(fonts + "/fake.ttf"));
  TEST_ASSERT_TRUE(!IsFontFile(fonts + "/short.ttf"));
  TEST_ASSERT_TRUE(!IsFontFile(fonts + "/missing.ttf"));
  TEST_ASSERT_TRUE(!IsFontFile(fonts));
  write_bytes(base + "/config.ini", std::string("\0\1\0\0", 4));
  TEST_ASSERT_TRUE(!IsFontFile(base + "/config.ini")); /* the extension counts too */

  const Roots roots{base + "/themes", base, "T"};
  AkThemes::Theme theme;
  theme.name = "T";
  std::string error;
  TEST_ASSERT_TRUE(theme.Set("systemFont", "'fake.ttf'", &error));
  onion::Settings s;
  ThemeLook::Extras extras;
  std::vector<std::string> notes;
  ApplyTheme(theme, roots, &s, &extras, &notes);
  TEST_ASSERT_TRUE(!s.custom_font_enabled && s.custom_font_path.empty());
  TEST_ASSERT_EQ_INT(1, static_cast<int>(notes.size()));
  TEST_ASSERT_TRUE(notes[0].find("not a font file") != std::string::npos);

  /* the style sibling that is no font is left out, the good one kept */
  TEST_ASSERT_TRUE(theme.Set("systemFont", "'Fam-Regular.ttf'", &error));
  TEST_ASSERT_TRUE(theme.Set("systemFontItalic", "'Cff.otf'", &error));
  s = onion::Settings{};
  extras = ThemeLook::Extras{};
  notes.clear();
  ApplyTheme(theme, roots, &s, &extras, &notes);
  TEST_ASSERT_TRUE(s.custom_font_enabled);
  TEST_ASSERT_TRUE(s.custom_font_path == fonts + "/Fam-Regular.ttf");
  TEST_ASSERT_TRUE(extras.font_bold.empty());
  TEST_ASSERT_TRUE(extras.font_italic == fonts + "/Cff.otf");
  rmtree(base.c_str());
  return 0;
}

/* Round 2 (contract r2 8.1): the focus frame's shape fields reach Extras. */
int test_focus_shape() {
  AkThemes::Theme theme;
  theme.name = "F";
  onion::Settings s;
  ThemeLook::Extras extras;
  std::vector<std::string> notes;
  ApplyTheme(theme, {"/tmp/none/themes", "/tmp/none", "F"}, &s, &extras, &notes);
  TEST_ASSERT_TRUE(extras.focus_thickness == 0 && extras.focus_gap == 0 &&
                   extras.focus_corners == 0 && extras.focus_animated &&
                   extras.focus_intensity == 1);
  std::string error;
  TEST_ASSERT_TRUE(theme.Set("focusThickness", "10", &error));
  TEST_ASSERT_TRUE(theme.Set("focusGap", "-30", &error)); /* clamped to -20 */
  TEST_ASSERT_TRUE(theme.Set("focusCorners", "30", &error));
  TEST_ASSERT_TRUE(theme.Set("focusAnimated", "false", &error));
  ApplyTheme(theme, {"/tmp/none/themes", "/tmp/none", "F"}, &s, &extras, &notes);
  TEST_ASSERT_TRUE(extras.focus_thickness == 10 && extras.focus_gap == -20 &&
                   extras.focus_corners == 30 && !extras.focus_animated);
  /* F11a: the presets by their names */
  TEST_ASSERT_EQ_INT(9, s.shell_background_preset);
  return 0;
}

/* Round 2 (contract r2 4.3): the Home script's measure lines. */
int test_measure_lines() {
  std::map<std::string, Box> boxes;
  ParseBoxes("app=home tabs=12,40.5,300,60 tiles=-20,600,1900,180 evil=1,2,3,4 "
             "clock=1,2,3 search=1,2,3,4x profile=1e9,0,1,1 settings=nan,0,1,1 "
             "ownClock=1,2,3,4,5 tileName=,1,2,3",
             &boxes);
  TEST_ASSERT_EQ_INT(2, static_cast<int>(boxes.size()));
  TEST_ASSERT_TRUE(boxes["tabs"][1] == 40.5 && boxes["tabs"][2] == 300);
  TEST_ASSERT_TRUE(boxes["tiles"][0] == -20 && boxes["tiles"][3] == 180);
  ParseBoxes("app=home clock=1,2,3,4", &boxes); /* a second line adds */
  TEST_ASSERT_EQ_INT(3, static_cast<int>(boxes.size()));
  ParseBoxes("", &boxes);
  TEST_ASSERT_EQ_INT(3, static_cast<int>(boxes.size()));
  /* round 5: the focused tile, its neighbours (0,0,0,0 = none), the frame */
  ParseBoxes("app=home tileFocus=172,570,168,168 tilePrev=0,0,0,0 tileNext=360,600,106,106 "
             "tileNext2=474,600,106,106 focusFrame=170,568,172,172 groupL1=90,40,40,40 slot3=1,2,3,4",
             &boxes);
  TEST_ASSERT_EQ_INT(9, static_cast<int>(boxes.size()));
  TEST_ASSERT_TRUE(boxes["tileFocus"][2] == 168 && boxes["tilePrev"][2] == 0);
  TEST_ASSERT_TRUE(boxes.count("slot3") == 0);

  std::vector<std::string> game{"OLD"}, media{"KEEP"};
  ParseRow("game=PPSA01234,F:Shoot ers,,CUSA00001;nope=X", &game, &media);
  TEST_ASSERT_EQ_INT(3, static_cast<int>(game.size()));
  TEST_ASSERT_TRUE(game[1] == "F:Shoot ers" && game[2] == "CUSA00001");
  TEST_ASSERT_TRUE(media.size() == 1 && media[0] == "KEEP"); /* not in the line */
  ParseRow("media=", &game, &media);
  TEST_ASSERT_TRUE(media.empty() && game.size() == 3);
  std::string many = "game=";
  for (int i = 0; i < 600; ++i)
    many += "PPSA00001,";
  many += std::string(65, 'A');
  ParseRow(many, &game, &media);
  TEST_ASSERT_EQ_INT(512, static_cast<int>(game.size()));
  ParseRow("game=" + std::string(65, 'A') + ",ok\x01,fine", &game, &media);
  TEST_ASSERT_TRUE(game.size() == 1 && game[0] == "fine");
  /* round 4 ids */
  ParseBoxes("app=home bar=84,0,1752,126 system=1300,30,536,66 henIcon=1,2,3,4", &boxes);
  TEST_ASSERT_TRUE(boxes.count("bar") && boxes.count("system") && boxes.count("henIcon"));
  return 0;
}

/* Themes r4: the row as Home draws it (|tile, |focus, |home lines) */
int test_row_events() {
  HomeRow row;
  const auto tile = [&row](int i, int n, const std::string &t, const char *space = "game") {
    return NoteRowEvent("tile", "{\"s\":\"" + std::string(space) + "\",\"i\":" + std::to_string(i) +
                                    ",\"n\":" + std::to_string(n) + ",\"t\":" + t + "}",
                        100, &row);
  };
  TEST_ASSERT_TRUE(tile(0, 3, "{\"id\":\"NPXS40047\",\"name\":\"Store\",\"kind\":\"store\","
                              "\"icon\":\"/system_ex/a.png\",\"bg\":\"\"}"));
  TEST_ASSERT_TRUE(tile(1, 3, "{\"id\":\"PPSA01547\",\"name\":\"Gra \\u0141\",\"kind\":\"game\","
                              "\"icon\":\"/user/appmeta/PPSA01547/icon0.png\","
                              "\"bg\":\"/user/appmeta/../x.png\"}"));
  TEST_ASSERT_TRUE(tile(2, 3, "{\"id\":\"AKFLD0001\",\"name\":\"Shooters\",\"kind\":\"folder\","
                              "\"icon\":\"relative.png\",\"bg\":\"\"}"));
  const RowSpace &game = row.spaces["game"];
  TEST_ASSERT_EQ_INT(3, static_cast<int>(game.items.size()));
  TEST_ASSERT_TRUE(game.items[1].name == "Gra \xc5\x81"); /* UTF-8 from the JSON escape */
  TEST_ASSERT_TRUE(game.items[1].bg.empty());               /* ".." refused */
  TEST_ASSERT_TRUE(game.items[2].icon.empty());             /* not absolute */
  TEST_ASSERT_TRUE(game.items[0].kind == "store" && game.at == 100);
  /* refused: bad kind, index past n, too many, not JSON, an id with spaces */
  TEST_ASSERT_TRUE(!tile(0, 3, "{\"id\":\"X\",\"kind\":\"evil\"}"));
  TEST_ASSERT_TRUE(!tile(3, 3, "{\"id\":\"X\",\"kind\":\"game\"}"));
  TEST_ASSERT_TRUE(!tile(0, 65, "{\"id\":\"X\",\"kind\":\"game\"}"));
  TEST_ASSERT_TRUE(!tile(0, 1, "{\"id\":\"a b\",\"kind\":\"game\"}"));
  TEST_ASSERT_TRUE(!NoteRowEvent("tile", "not json", 1, &row));
  TEST_ASSERT_EQ_INT(3, static_cast<int>(row.spaces["game"].items.size()));
  /* a new list (i == 0) replaces the old one */
  TEST_ASSERT_TRUE(tile(0, 1, "{\"id\":\"NPXS40071\",\"kind\":\"system\"}"));
  TEST_ASSERT_EQ_INT(1, static_cast<int>(row.spaces["game"].items.size()));
  /* focus: the row drawn last, the focused tile, the default background */
  TEST_ASSERT_TRUE(NoteRowEvent("focus", "{\"s\":\"media\",\"focus\":\"PPSA00002\",\"open\":\"\","
                                         "\"stock\":\"/system_ex/vsh_asset/bg_hub_default.dds\"}", 5, &row));
  TEST_ASSERT_TRUE(row.space == "media" && row.spaces["media"].focus == "PPSA00002");
  TEST_ASSERT_TRUE(row.stock_bg == "/system_ex/vsh_asset/bg_hub_default.dds");
  /* at most 8 rows */
  for (int i = 0; i < 12; ++i)
    NoteRowEvent("focus", "{\"s\":\"sp" + std::to_string(i) + "\",\"focus\":\"\"}", 5, &row);
  TEST_ASSERT_EQ_INT(8, static_cast<int>(row.spaces.size()));
  /* home: the custom tabs Home's own script went in with */
  TEST_ASSERT_TRUE(!row.home_known);
  TEST_ASSERT_TRUE(NoteRowEvent("home", "{\"script\":true,\"tabs\":[\"aniketos-1\",\"bad tab\",3]}",
                                5, &row));
  TEST_ASSERT_TRUE(row.home_known && row.home_script && row.home_tabs.size() == 1 &&
                   row.home_tabs[0] == "aniketos-1");
  TEST_ASSERT_EQ_INT(0, row.tab_font);
  TEST_ASSERT_TRUE(NoteRowEvent("home", "{\"script\":true,\"tabs\":[],\"font\":38}", 5, &row));
  TEST_ASSERT_EQ_INT(38, row.tab_font);
  TEST_ASSERT_TRUE(NoteRowEvent("home", "{\"script\":true,\"tabs\":[],\"font\":9999}", 5, &row));
  TEST_ASSERT_EQ_INT(0, row.tab_font);
  TEST_ASSERT_TRUE(!NoteRowEvent("power", "{}", 5, &row));

  /* round 5: the |home line's editor fields, each checked */
  TEST_ASSERT_TRUE(NoteRowEvent(
      "home",
      "{\"script\":true,\"tabs\":[],\"font\":36,\"theme\":\"ProjectClean\",\"themed\":true,"
      "\"font_stock\":36,\"font_sizes\":[24,36,-1,999,\"x\"],\"time_font\":32,\"date_font\":20,"
      "\"glyphs\":{\"game\":\"efce\",\"media\":\"0041\",\"bad space\":\"efaa\",\"x\":\"efcezz\"},"
      "\"pad\":{\"pct\":60,\"charging\":true},"
      "\"row\":{\"tileSize\":106,\"rowGapAfter\":-20,\"evil\":5,\"focusX\":1e9,\"stock_tile\":106}}",
      5, &row));
  const std::string &x = row.home_extra;
  TEST_ASSERT_TRUE(x.find("\"theme\":\"ProjectClean\"") != std::string::npos);
  TEST_ASSERT_TRUE(x.find("\"themed\":true") != std::string::npos);
  TEST_ASSERT_TRUE(x.find("\"tab_font_stock\":36") != std::string::npos);
  TEST_ASSERT_TRUE(x.find("\"font_sizes\":[24,36]") != std::string::npos);
  TEST_ASSERT_TRUE(x.find("\"glyphs\":{\"game\":\"efce\"}") != std::string::npos);
  TEST_ASSERT_TRUE(x.find("\"pad\":{\"pct\":60,\"charging\":true}") != std::string::npos);
  TEST_ASSERT_TRUE(x.find("\"rowGapAfter\":-20") != std::string::npos);
  TEST_ASSERT_TRUE(x.find("evil") == std::string::npos);
  TEST_ASSERT_TRUE(x.find("\"focusX\":0") != std::string::npos); /* out of range */
  /* stock Home (measure-only): no theme, no battery */
  TEST_ASSERT_TRUE(NoteRowEvent("home", "{\"script\":true,\"tabs\":[],\"theme\":\"bad name\",\"pad\":null}",
                                5, &row));
  TEST_ASSERT_TRUE(row.home_extra.find("\"theme\":\"\"") != std::string::npos);
  TEST_ASSERT_TRUE(row.home_extra.find("\"themed\":false") != std::string::npos);
  TEST_ASSERT_TRUE(row.home_extra.find("\"pad\":null") != std::string::npos);
  return 0;
}

} // namespace

extern "C" int test_theme_look_suite(void) {
  int failures = 0;
  failures += onion_test_run("theme_look.colours", test_colours);
  failures += onion_test_run("theme_look.particle_names", test_particle_names);
  failures += onion_test_run("theme_look.date_patterns", test_date_patterns);
  failures += onion_test_run("theme_look.crop_and_numbers",
                             test_crop_and_numbers);
  failures += onion_test_run("theme_look.owned_fields_never_saved",
                             test_owned_fields_never_saved);
  failures += onion_test_run("theme_look.build_then_apply_keeps_the_look",
                             test_build_then_apply_keeps_the_look);
  failures += onion_test_run("theme_look.font_files", test_font_files);
  failures += onion_test_run("theme_look.focus_shape", test_focus_shape);
  failures += onion_test_run("theme_look.measure_lines", test_measure_lines);
  failures += onion_test_run("theme_look.row_events", test_row_events);
  failures += onion_test_run("theme_look.zhi_theme_values",
                             test_zhi_theme_values);
  return failures;
}
