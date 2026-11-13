/* Host tests for the .ztheme model and the theme store (source/themes), and
   the ASCII rule of every page script (rn_scripts/ **_js.inc). */
#include "test_harness.h"

#include "aniketos_themes/theme_store.hpp"
#include "aniketos_themes/ztheme.hpp"

#include <onion/fs.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <dirent.h>
#include <fstream>
#include <map>
#include <sstream>
#include <string>
#include <sys/stat.h>
#include <unistd.h>

namespace {

using namespace AkThemes;

/* TEST_ASSERT_STREQ keeps a pointer past the full expression; this copies. */
#define EXPECT_STR(expected, actual)                                          \
  do {                                                                        \
    const std::string expected__ = (expected), actual__ = (actual);           \
    if (expected__ != actual__)                                               \
      return onion_test_fail(__FILE__, __LINE__, "expected \"%s\", got \"%s\"", \
                             expected__.c_str(), actual__.c_str());           \
  } while (0)

std::string tests_dir() {
  const char *root = std::getenv("ONION_TEST_ROOT");
  return root ? root : ONION_TEST_DIR;
}

std::string slurp(const std::string &path) {
  std::ifstream in(path, std::ios::binary);
  std::stringstream text;
  text << in.rdbuf();
  return text.str();
}

void spit(const std::string &path, const std::string &text) {
  std::ofstream out(path, std::ios::binary);
  out << text;
}

std::string temp_dir() {
  char pattern[] = "/tmp/onion-themes-XXXXXX";
  const char *made = mkdtemp(pattern);
  return made ? made : "";
}

bool ascii(const std::string &text) {
  for (unsigned char c : text)
    if (c > 0x7e)
      return false;
  return true;
}

/* name -> size of every file below `dir` (the import must leave it alone) */
void listing(const std::string &dir, std::map<std::string, long long> *out) {
  DIR *d = opendir(dir.c_str());
  if (!d)
    return;
  while (dirent *e = readdir(d)) {
    if (!std::strcmp(e->d_name, ".") || !std::strcmp(e->d_name, ".."))
      continue;
    const std::string path = dir + "/" + e->d_name;
    struct stat st;
    if (lstat(path.c_str(), &st) != 0)
      continue;
    if (S_ISDIR(st.st_mode))
      listing(path, out);
    else
      (*out)[path] = st.st_size;
  }
  closedir(d);
}

int test_catalog() {
  TEST_ASSERT_EQ_INT(586, int(Fields().size())); /* r3-tabs: + 2 custom tab icons */
  int supported = 0, ours = 0, js = 0, native = 0, personal = 0;
  for (const Field &f : Fields()) {
    supported += (f.flags & kSupported) ? 1 : 0;
    ours += (f.flags & kOurs) ? 1 : 0;
    js += (f.flags & kJs) ? 1 : 0;
    native += (f.flags & kNative) ? 1 : 0;
    personal += (f.flags & kPersonal) ? 1 : 0;
    /* every stock value passes its own field's check */
    Theme t;
    std::string error;
    if (!t.Set(f.key, f.stock, &error))
      return onion_test_fail(__FILE__, __LINE__, "stock of %s rejected: %s", f.key,
                             error.c_str());
    TEST_ASSERT_TRUE(FindField(f.key) == &f);
  }
  /* round 2 (contract r2 2.2): 215 + 86 Home fields + 4 focus shape fields;
     the lines r2-focus and r2-home flip when their feature works are left out */
  int marked = 0;
  for (const char *key : {"focusIntensity", "tileAnimOn", "tileAnimAll", "tileAnimAllMax"})
    marked += (FindField(key)->flags & kSupported) ? 1 : 0;
  /* r3-tabs: 12 extra-tab fields off, 2 custom tab icons on */
  TEST_ASSERT_EQ_INT(295, supported - marked);
  TEST_ASSERT_EQ_INT(18, ours);
  TEST_ASSERT_EQ_INT(5, personal);
  TEST_ASSERT_TRUE(native >= 82);
  TEST_ASSERT_TRUE(js >= 230); /* r3-tabs: 12 extra-tab fields no longer sent */
  /* the flipped numbers have bounded ranges */
  for (const char *key : {"focusThickness", "focusGap", "focusCorners", "tabsIconSize",
                          "foldersStripMax", "powerBtnX", "padInfoOpacity", "foldersPosition"}) {
    const Field *f = FindField(key);
    TEST_ASSERT_TRUE(f && (f->flags & kSupported) && f->min > -1e9 && f->max < 1e9);
  }
  TEST_ASSERT_TRUE(FindField("focusThickness")->max == 30);
  TEST_ASSERT_TRUE(FindField("focusGap")->min == -20 && FindField("focusGap")->max == 40);
  TEST_ASSERT_TRUE(FindField("focusCorners")->max == 200);
  TEST_ASSERT_TRUE(FindField("focusAnimated")->flags & kNative);
  TEST_ASSERT_TRUE(FindField("folderMenu")->flags & kJs);
  TEST_ASSERT_TRUE(FindField("customTilesOn")->flags & kJs);
  for (const char *key : {"folders", "foldersIcon", "customTileChoice", "customBgChoice", "favorites"})
    TEST_ASSERT_TRUE((FindField(key)->flags & kPersonal) && !(FindField(key)->flags & kJs));
  TEST_ASSERT_TRUE(FindField("nope") == nullptr);
  EXPECT_STR("106", FindField("tileSize")->stock);
  TEST_ASSERT_TRUE(FindField("wallpaper")->asset == Asset::Wallpapers);
  TEST_ASSERT_TRUE(FindField("avatar")->asset == Asset::Avatars);
  TEST_ASSERT_TRUE(FindField("particlesImage")->asset == Asset::Icons);
  TEST_ASSERT_TRUE(FindField("systemFontBold")->asset == Asset::Fonts);
  EXPECT_STR("themeName", Fields().front().key);
  EXPECT_STR("aniketos_focusSyncBackground", Fields().back().key);
  return 0;
}

int test_parse_grammar() {
  const std::string text = slurp(tests_dir() + "/data/themes/zhi_sample.ztheme");
  TEST_ASSERT_TRUE(!text.empty());
  Theme t;
  ParseReport report;
  std::string error;
  TEST_ASSERT_TRUE(Parse(text, &t, &report, &error));
  TEST_ASSERT_EQ_INT(12, report.taken);
  TEST_ASSERT_EQ_INT(1, report.clamped);
  TEST_ASSERT_EQ_INT(6, report.unsafe);
  TEST_ASSERT_EQ_INT(2, report.unknown);
  TEST_ASSERT_EQ_INT(2, report.bad_tokens);
  /* the first one wins */
  TEST_ASSERT_TRUE(t.Num("tileSize") == 150);
  EXPECT_STR("800", t.Raw("focusSize")->c_str()); /* clamped */
  EXPECT_STR("0.5", t.Raw("rowSpeed")->c_str());  /* written short */
  TEST_ASSERT_TRUE(t.Num("rowX") == -12);                 /* a tab before the key */
  /* bad values: stock */
  TEST_ASSERT_TRUE(t.Raw("tileCorners") == nullptr);
  TEST_ASSERT_TRUE(t.Num("tileCorners") == 16);
  TEST_ASSERT_TRUE(t.Bool("fixDetails"));
  TEST_ASSERT_TRUE(t.Str("tabsAlign").empty());
  EXPECT_STR("#ffffff", t.Str("tabsPillColor").c_str());
  EXPECT_STR("Favourites", t.Str("tabFavName").c_str());
  TEST_ASSERT_TRUE(t.Str("systemFont").empty());
  /* kept as written */
  EXPECT_STR("#2FD0E6", t.Str("tabsColor").c_str());
  EXPECT_STR("Zuletzt gespielt \xc3\xa4", t.Str("tabRecentName").c_str());
  EXPECT_STR("#112233", t.Str("fakeTrophiesColor").c_str()); /* renamed */
  EXPECT_STR("/data/AniketosHEN/ShellUI/avatars/me.png", t.Str("avatar").c_str());
  EXPECT_STR("12", t.Raw("someFutureKey")->c_str());
  EXPECT_STR("'x'", t.Raw("anotherOne")->c_str());
  TEST_ASSERT_TRUE(t.Raw("1bad") == nullptr);
  /* TOKENS */
  TEST_ASSERT_EQ_INT(2, int(t.tokens.size()));
  EXPECT_STR("focus.stroke.enabled", t.tokens[0].key.c_str());
  EXPECT_STR("'#2fd0e6'", t.tokens[0].raw.c_str());
  EXPECT_STR("12", t.tokens[1].raw.c_str());
  /* a stock-missing field reads its stock */
  TEST_ASSERT_TRUE(t.Num("rowTileGap") == 8);
  TEST_ASSERT_TRUE(!t.Bool("wallpaperOn"));

  /* not a theme / too big / not UTF-8 */
  TEST_ASSERT_TRUE(!Parse("var x = { tileSize: 1 };", &t, nullptr, &error));
  TEST_ASSERT_TRUE(!Parse("var THEME = { tileSize: 1 ", &t, nullptr, &error));
  std::string big = "var THEME = {\n  tileSize: 150,\n};\n";
  big.resize(kMaxThemeFile + 1, ' ');
  TEST_ASSERT_TRUE(!Parse(big, &t, nullptr, &error));
  big.resize(kMaxThemeFile);
  TEST_ASSERT_TRUE(Parse(big, &t, nullptr, &error));
  TEST_ASSERT_TRUE(!Parse("var THEME = {\n tabFavName: '\xff\xfe',\n};", &t, nullptr, &error));
  /* CRLF files */
  TEST_ASSERT_TRUE(Parse("var THEME = {\r\n  wallpaperOn: true\r\n};\r\n", &t, nullptr, &error));
  TEST_ASSERT_TRUE(t.Bool("wallpaperOn"));
  /* TOKENS inside the THEME block is not the TOKENS block */
  TEST_ASSERT_TRUE(Parse("var THEME = {\n  themeName: 'var TOKENS',\n};\n", &t, nullptr, &error));
  TEST_ASSERT_EQ_INT(0, int(t.tokens.size()));
  return 0;
}

int test_typed_set() {
  Theme t;
  std::string error;
  TEST_ASSERT_TRUE(t.Set("wallpaperOn", "true", &error));
  TEST_ASSERT_TRUE(!t.Set("wallpaperOn", "1", &error));
  TEST_ASSERT_TRUE(t.Set("tileSize", "10", &error)); /* clamped to 40 */
  EXPECT_STR("40", t.Raw("tileSize")->c_str());
  TEST_ASSERT_TRUE(!t.Set("tileSize", "1e3", &error));
  TEST_ASSERT_TRUE(!t.Set("tileSize", "'150'", &error));
  TEST_ASSERT_TRUE(t.Set("particlesCount", "500", &error));
  TEST_ASSERT_TRUE(t.Num("particlesCount") == 150);
  TEST_ASSERT_TRUE(t.Set("tabsColor", "''", &error));
  TEST_ASSERT_TRUE(t.Set("tabsColor", "'#aabbccdd'", &error));
  TEST_ASSERT_TRUE(!t.Set("tabsColor", "'#abc'", &error));
  TEST_ASSERT_TRUE(!t.Set("tabsColor", "'#gggggg'", &error));
  TEST_ASSERT_TRUE(t.Set("tabsAlign", "'center'", &error));
  TEST_ASSERT_TRUE(t.Set("tabsAlign", "''", &error));
  TEST_ASSERT_TRUE(!t.Set("ownClockAlign", "''", &error)); /* '' is not one of its choices */
  TEST_ASSERT_TRUE(t.Set("particlesStyle", "'xmas_ornaments'", &error));
  TEST_ASSERT_TRUE(!t.Set("particlesStyle", "'tropical'", &error));
  TEST_ASSERT_TRUE(t.Set("tabsFontStyle", "'bold italic'", &error));
  TEST_ASSERT_TRUE(t.Set("tabRecentName", "'Played'", &error));
  TEST_ASSERT_TRUE(!t.Set("tabRecentName", "'" + std::string(81, 'a') + "'", &error));
  TEST_ASSERT_TRUE(t.Set("hideTiles", "'" + std::string(500, 'a') + "'", &error));
  TEST_ASSERT_TRUE(!t.Set("tabRecentName", "'a};b'", &error));
  TEST_ASSERT_TRUE(!t.Set("tabRecentName", "'a\tb'", &error));
  TEST_ASSERT_TRUE(t.Set("wallpaper", "'my-video.mp4'", &error));
  /* round 2 (F1, contract r2 3.4): media files of the kind, in its folders only */
  TEST_ASSERT_TRUE(!t.Set("wallpaper", "'/data/AniketosHEN/ShellUI/video/a.mp4'", &error));
  TEST_ASSERT_TRUE(!t.Set("wallpaper", "'/data/AniketosHEN/config.ini'", &error));
  TEST_ASSERT_TRUE(!t.Set("wallpaper", "'/data/AniketosHEN/themes/active.txt'", &error));
  TEST_ASSERT_TRUE(!t.Set("systemFont", "'/data/AniketosHEN/themes/steamgrid.key'", &error));
  TEST_ASSERT_TRUE(!t.Set("wallpaper", "'/data/AniketosHEN/ShellUI/avatars/x.png'", &error));
  TEST_ASSERT_TRUE(!t.Set("systemFont", "'/data/AniketosHEN/fonts/x.png'", &error));
  TEST_ASSERT_TRUE(!t.Set("avatar", "'/data/AniketosHEN/ShellUI/avatars/cache/x.png'", &error));
  TEST_ASSERT_TRUE(!t.Set("particlesImage", "'/data/AniketosHEN/ShellUI/particles/builtin/x.png'", &error));
  TEST_ASSERT_TRUE(!t.Set("wallpaper", "'/data/AniketosHEN/themes/.x/wallpapers/a.png'", &error));
  TEST_ASSERT_TRUE(!t.Set("wallpaper", "'/data/AniketosHEN/themes/Uno/icons/a.png'", &error));
  TEST_ASSERT_TRUE(!t.Set("wallpaper", "'/data/AniketosHEN/ShellUI/videos/.a.mp4'", &error));
  TEST_ASSERT_TRUE(!t.Set("wallpaper", "'config.ini'", &error));
  TEST_ASSERT_TRUE(!t.Set("systemFont", "'steamgrid.key'", &error));
  TEST_ASSERT_TRUE(!t.Set("tabsGameIcon", "'my.jpg'", &error));
  TEST_ASSERT_TRUE(t.Set("tabsGameIcon", "'game'", &error));        /* a system icon */
  TEST_ASSERT_TRUE(t.Set("tabsGameIcon", "'my.png'", &error));
  TEST_ASSERT_TRUE(t.Set("avatar", "'me.gif'", &error));
  TEST_ASSERT_TRUE(!t.Set("avatar", "'me'", &error));
  TEST_ASSERT_TRUE(t.Set("systemFont", "'/data/AniketosHEN/fonts/Inter.TTF'", &error));
  TEST_ASSERT_TRUE(t.Set("systemFont", "'/data/AniketosHEN/themes/Uno/fonts/a.otf'", &error));
  TEST_ASSERT_TRUE(t.Set("particlesImage", "'/data/AniketosHEN/covers/folders/m.png'", &error));
  TEST_ASSERT_TRUE(t.Set("particlesImage", "'/data/AniketosHEN/ShellUI/particles/dot.png'", &error));
  TEST_ASSERT_TRUE(t.Set("avatar", "'/data/AniketosHEN/ShellUI/avatars/me.jpeg'", &error));
  TEST_ASSERT_TRUE(t.Set("aniketos_shellBgImage", "'/data/AniketosHEN/ShellUI/background/My pic.png'", &error));
  TEST_ASSERT_TRUE(t.Set("wallpaper", "'/data/AniketosHEN/ShellUI/videos/a.m4v'", &error));
  /* a theme file naming a personal file: the value stays stock, the log says why */
  ParseReport refused;
  Theme crafted;
  TEST_ASSERT_TRUE(Parse("var THEME = {\n  wallpaperOn: true,\n"
                         "  wallpaper: '/data/AniketosHEN/config.ini',\n"
                         "  systemFont: '/data/AniketosHEN/themes/steamgrid.key',\n};\n",
                         &crafted, &refused, &error));
  TEST_ASSERT_EQ_INT(2, refused.unsafe);
  TEST_ASSERT_EQ_INT(2, int(refused.notes.size()));
  TEST_ASSERT_TRUE(refused.notes[0].starts_with("wallpaper: "));
  TEST_ASSERT_TRUE(crafted.Raw("wallpaper") == nullptr && crafted.Str("systemFont").empty());
  TEST_ASSERT_TRUE(!t.Set("wallpaper", "'/data/AniketosHEN/../x'", &error));
  TEST_ASSERT_TRUE(!t.Set("wallpaper", "'/data/ZhiThemes/x.mp4'", &error));
  TEST_ASSERT_TRUE(!t.Set("wallpaper", "'.hidden'", &error));
  TEST_ASSERT_TRUE(!t.Set("wallpaper", "'a/b.png'", &error));
  TEST_ASSERT_TRUE(!t.Set("noSuchField", "1", &error));
  EXPECT_STR("unknown field", error.c_str());
  TEST_ASSERT_TRUE(t.Set("aniketos_bgHaze", "0.25", &error));
  TEST_ASSERT_TRUE(t.Num("aniketos_bgHaze") == 0.25);
  /* a failed Set leaves the value */
  EXPECT_STR("'/data/AniketosHEN/ShellUI/videos/a.m4v'", t.Raw("wallpaper")->c_str());
  t.Reset("wallpaper");
  TEST_ASSERT_TRUE(t.Raw("wallpaper") == nullptr);
  return 0;
}

int test_round_trip() {
  Theme t;
  std::string error;
  TEST_ASSERT_TRUE(Parse(slurp(tests_dir() + "/data/themes/zhi_sample.ztheme"), &t, nullptr, &error));
  t.name = "Sample";
  const std::string written = Serialize(t, false);
  TEST_ASSERT_TRUE(written.starts_with("/* ZhiThemes theme (format: https://github.com/itsRealZhi/ZhiThemes).\n"));
  TEST_ASSERT_TRUE(written.find("ZhiThemes by Zhi - modified for AniketosHEN") != std::string::npos);
  TEST_ASSERT_TRUE(written.find("var THEME = {\n  themeName: 'Sample',\n  /* --- row --- */\n  tileSize: 150,\n") != std::string::npos);
  TEST_ASSERT_TRUE(written.find("  /* --- aniketos --- */\n  aniketos_bgHaze: 0,\n") != std::string::npos);
  TEST_ASSERT_TRUE(written.find("  /* --- kept --- */\n  someFutureKey: 12,\n  anotherOne: 'x',\n};\n") != std::string::npos);
  TEST_ASSERT_TRUE(written.find("var TOKENS = {\n  'focus.stroke.enabled': '#2fd0e6',\n  'list.item.radius': 12,\n};\n") != std::string::npos);
  TEST_ASSERT_TRUE(written.find("  rowTileGap: 8,\n") != std::string::npos); /* stock written */
  TEST_ASSERT_TRUE(written.find('\r') == std::string::npos);
  Theme back;
  ParseReport report;
  back.name = "Sample";
  TEST_ASSERT_TRUE(Parse(written, &back, &report, &error));
  TEST_ASSERT_EQ_INT(0, report.unsafe);
  TEST_ASSERT_EQ_INT(0, report.clamped);
  TEST_ASSERT_EQ_INT(0, report.bad_tokens);
  TEST_ASSERT_EQ_INT(586, report.taken);
  TEST_ASSERT_EQ_INT(2, report.unknown);
  TEST_ASSERT_TRUE(Serialize(back, false) == written); /* stable */
  for (const Entry &e : t.values)
    if (FindField(e.key) && e.key != "themeName")
      TEST_ASSERT_TRUE(*back.Raw(e.key) == e.raw);

  /* pack: personal fields stock, absolute files bare */
  const std::string pack = Serialize(t, true);
  TEST_ASSERT_TRUE(pack.find("  favorites: '',\n") != std::string::npos);
  TEST_ASSERT_TRUE(pack.find("  avatar: 'me.png',\n") != std::string::npos);
  TEST_ASSERT_TRUE(written.find("  favorites: 'PPSA01234,CUSA00001',\n") != std::string::npos);
  Theme packed;
  TEST_ASSERT_TRUE(Parse(pack, &packed, &report, &error));
  TEST_ASSERT_EQ_INT(0, report.unsafe);
  return 0;
}

int test_js_values_and_quote() {
  Theme t;
  std::string error;
  TEST_ASSERT_TRUE(t.Set("menuHideIds", "'Zuletzt \xc3\xa4 \xf0\x9f\x8e\xae <b>'", &error));
  TEST_ASSERT_TRUE(t.Set("favorites", "'PPSA01234'", &error));
  TEST_ASSERT_TRUE(t.Set("tileSize", "150", &error));
  const std::string js = JsValues(t);
  TEST_ASSERT_TRUE(ascii(js));
  TEST_ASSERT_TRUE(js.front() == '{' && js.back() == '}');
  TEST_ASSERT_TRUE(js.find("tileSize:150,") != std::string::npos);
  TEST_ASSERT_TRUE(js.find("menuHideIds:'Zuletzt \\u00e4 \\ud83c\\udfae \\u003cb\\u003e'") != std::string::npos);
  TEST_ASSERT_TRUE(js.find("favorites") == std::string::npos); /* personal */
  TEST_ASSERT_TRUE(js.find("wallpaper") == std::string::npos); /* native only */
  TEST_ASSERT_TRUE(js.find("fixDetails:true") != std::string::npos);
  TEST_ASSERT_TRUE(js.find("tabsAlign:''") != std::string::npos);
  TEST_ASSERT_TRUE(js.find("ownClock:false") != std::string::npos); /* native and JS */
  TEST_ASSERT_TRUE(JsValues(Theme{}).find("tileSize:106") != std::string::npos);

  EXPECT_STR("'its fine'", Quote("it's fine").c_str());
  EXPECT_STR("'ab'", Quote("a\\\nb").c_str());
  EXPECT_STR("'a}b'", Quote("a};b").c_str());
  EXPECT_STR("'\xc3\xa4'", Quote("\xc3\xa4\xff").c_str());
  const std::string long_text = Quote(std::string(5000, 'x'));
  TEST_ASSERT_EQ_INT(4098, int(long_text.size()));
  TEST_ASSERT_TRUE(t.Set("tabRecentName", Quote("Played \xc3\xa4"), &error));
  return 0;
}

/* r3-tabs: a theme with Zhi's extra tabs on keeps them in its file but never
   sends them to Home (no tab is added); the custom tab icons go. */
int test_extra_tabs_never_applied() {
  std::string error;
  Theme t;
  TEST_ASSERT_TRUE(Parse("var THEME = {\n tabRecentOn: true,\n tabFavOn: true,\n"
                         " tabNeverOn: true,\n favMenu: true,\n tabFavName: 'Mine',\n"
                         " aniketos_tabsCustom1Icon: 'star',\n};", &t, nullptr, &error));
  TEST_ASSERT_TRUE(t.Bool("tabRecentOn") && t.Bool("tabFavOn") && t.Bool("tabNeverOn"));
  const std::string js = JsValues(t);
  for (const char *key : {"tabRecent", "tabFav", "tabNever", "favMenu", "tabsRecentIcon",
                          "tabsFavIcon", "tabsNeverIcon"})
    if (js.find(key) != std::string::npos)
      return onion_test_fail(__FILE__, __LINE__, "%s reaches the page scripts", key);
  TEST_ASSERT_TRUE(js.find("aniketos_tabsCustom1Icon:'star'") != std::string::npos);
  TEST_ASSERT_TRUE(js.find("aniketos_tabsCustom2Icon:''") != std::string::npos);
  /* kept as written, so ZhiThemes still reads the file the same */
  TEST_ASSERT_TRUE(Serialize(t, false).find("  tabFavOn: true,\n") != std::string::npos);
  return 0;
}

int test_names() {
  TEST_ASSERT_TRUE(ValidThemeName("KindaSelene"));
  TEST_ASSERT_TRUE(ValidThemeName("_a.b-c"));
  TEST_ASSERT_TRUE(ValidThemeName(std::string(40, 'a')));
  TEST_ASSERT_TRUE(!ValidThemeName(std::string(41, 'a')));
  TEST_ASSERT_TRUE(!ValidThemeName(""));
  TEST_ASSERT_TRUE(!ValidThemeName(".hidden"));
  TEST_ASSERT_TRUE(!ValidThemeName("-x"));
  TEST_ASSERT_TRUE(!ValidThemeName("a/b"));
  TEST_ASSERT_TRUE(!ValidThemeName("a b"));
  TEST_ASSERT_TRUE(!ValidThemeName(".."));
  TEST_ASSERT_TRUE(ValidAssetName("-bg.mp4"));
  TEST_ASSERT_TRUE(ValidAssetName(std::string(80, 'a')));
  TEST_ASSERT_TRUE(!ValidAssetName(std::string(81, 'a')));
  TEST_ASSERT_TRUE(!ValidAssetName(".."));
  TEST_ASSERT_TRUE(!ValidAssetName("a/b"));
  TEST_ASSERT_TRUE(!ValidAssetName("a\\b"));
  /* round 2 (F11c): the names Connect's routes use */
  for (const char *name : {"fields", "log", "favourites", "enabled", "import", "import-zhithemes",
                           "rebuild-aniketos", "web", "fetch", "layout", "covers", "games",
                           "preview", "avatars"})
    TEST_ASSERT_TRUE(ReservedThemeName(name));
  TEST_ASSERT_TRUE(!ReservedThemeName("Layout"));
  TEST_ASSERT_TRUE(!ReservedThemeName("Aniketos"));
  TEST_ASSERT_TRUE(ValidTitleId("PPSA01234"));
  TEST_ASSERT_TRUE(ValidTitleId("CUSA00001"));
  TEST_ASSERT_TRUE(!ValidTitleId("ppsa01234"));
  TEST_ASSERT_TRUE(!ValidTitleId("PPSA0123"));
  TEST_ASSERT_TRUE(!ValidTitleId("PPSA012345"));
  TEST_ASSERT_TRUE(!ValidTitleId("PPS101234"));
  return 0;
}

int test_store() {
  const std::string base = temp_dir();
  TEST_ASSERT_TRUE(!base.empty());
  const std::string data = base + "/AniketosHEN";
  const std::string root = data + "/themes";
  std::string error;
  TEST_ASSERT_TRUE(Store::List(root).empty());
  TEST_ASSERT_TRUE(Store::ActiveName(root).empty());

  TEST_ASSERT_TRUE(Store::Create(root, "One", "", &error));
  TEST_ASSERT_TRUE(!Store::Create(root, "One", "", &error));
  EXPECT_STR("exists", error.c_str());
  TEST_ASSERT_TRUE(!Store::Create(root, "../evil", "", &error));
  struct stat st;
  TEST_ASSERT_TRUE(stat((root + "/One/wallpapers").c_str(), &st) == 0);
  TEST_ASSERT_TRUE(stat((root + "/One/icons").c_str(), &st) == 0);
  TEST_ASSERT_TRUE(stat((root + "/One/fonts").c_str(), &st) == 0);

  Theme t;
  TEST_ASSERT_TRUE(Store::Read(root, "One", &t, nullptr, &error));
  EXPECT_STR("One", t.name.c_str());
  TEST_ASSERT_TRUE(t.Set("tileSize", "150", &error));
  spit(root + "/One/wallpapers/bg.jpg", "JPG");
  TEST_ASSERT_TRUE(t.Set("wallpaper", "'bg.jpg'", &error));
  TEST_ASSERT_TRUE(Store::Write(root, t, &error));
  /* one backup generation: the version before this write */
  Theme old;
  TEST_ASSERT_TRUE(Parse(slurp(root + "/.backup/One.ztheme"), &old, nullptr, &error));
  TEST_ASSERT_TRUE(old.Num("tileSize") == 106);
  TEST_ASSERT_TRUE(Store::Read(root, "One", &t, nullptr, &error));
  TEST_ASSERT_TRUE(t.Num("tileSize") == 150);

  /* duplicate takes the files along */
  TEST_ASSERT_TRUE(Store::Create(root, "Two", "One", &error));
  EXPECT_STR("JPG", slurp(root + "/Two/wallpapers/bg.jpg").c_str());
  TEST_ASSERT_TRUE(Store::Read(root, "Two", &t, nullptr, &error));
  TEST_ASSERT_TRUE(t.Num("tileSize") == 150);
  TEST_ASSERT_TRUE(slurp(root + "/Two.ztheme").find("themeName: 'Two',") != std::string::npos);

  std::vector<Store::Summary> list = Store::List(root);
  TEST_ASSERT_EQ_INT(2, int(list.size()));
  EXPECT_STR("One", list[0].name.c_str());
  TEST_ASSERT_TRUE(list[0].readable && list[0].wallpapers == 1 && list[0].bytes > 0);

  /* active */
  TEST_ASSERT_TRUE(!Store::SetActiveName(root, "Nope", &error));
  TEST_ASSERT_TRUE(Store::SetActiveName(root, "One", &error));
  EXPECT_STR("One", Store::ActiveName(root).c_str());
  spit(root + "/active.txt", "  ../x \n");
  TEST_ASSERT_TRUE(Store::ActiveName(root).empty());
  TEST_ASSERT_TRUE(Store::SetActiveName(root, "One", &error));

  /* rename fixes active.txt, the folder and themeName */
  TEST_ASSERT_TRUE(!Store::Rename(root, "One", "Two", &error));
  EXPECT_STR("exists", error.c_str());
  TEST_ASSERT_TRUE(Store::Rename(root, "One", "Uno", &error));
  EXPECT_STR("Uno", Store::ActiveName(root).c_str());
  TEST_ASSERT_TRUE(access((root + "/One.ztheme").c_str(), F_OK) != 0);
  EXPECT_STR("JPG", slurp(root + "/Uno/wallpapers/bg.jpg").c_str());
  TEST_ASSERT_TRUE(slurp(root + "/Uno.ztheme").find("themeName: 'Uno',") != std::string::npos);

  /* remove refuses the active one */
  TEST_ASSERT_TRUE(!Store::Remove(root, "Uno", &error));
  EXPECT_STR("active_theme", error.c_str());
  TEST_ASSERT_TRUE(Store::Remove(root, "Two", &error));
  TEST_ASSERT_TRUE(access((root + "/Two").c_str(), F_OK) != 0);
  TEST_ASSERT_TRUE(!Store::Remove(root, "Two", &error));

  /* ResolveFile: confined to the theme's kind folder, avatars or the data root */
  EXPECT_STR((root + "/Uno/wallpapers/bg.jpg").c_str(),
                    Store::ResolveFile(root, data, "Uno", Asset::Wallpapers, "'bg.jpg'").c_str());
  EXPECT_STR((root + "/Uno/wallpapers/bg.jpg").c_str(),
                    Store::ResolveFile(root, data, "Uno", Asset::Wallpapers, "bg.jpg").c_str());
  TEST_ASSERT_TRUE(Store::ResolveFile(root, data, "Uno", Asset::Wallpapers, "''").empty());
  TEST_ASSERT_TRUE(Store::ResolveFile(root, data, "Uno", Asset::Icons, "'bg.jpg'").empty());
  TEST_ASSERT_TRUE(Store::ResolveFile(root, data, "Uno", Asset::Wallpapers, "'../Uno.ztheme'").empty());
  TEST_ASSERT_TRUE(Store::ResolveFile(root, data, "Uno", Asset::Wallpapers, "'/etc/passwd'").empty());
  TEST_ASSERT_TRUE(Store::ResolveFile(root, data, "Uno", Asset::Wallpapers,
                                      "'/data/AniketosHEN/../../etc/passwd'").empty());
  TEST_ASSERT_TRUE(Store::ResolveFile(root, data, "../x", Asset::Wallpapers, "'bg.jpg'").empty());
  mkdir_tree((data + "/ShellUI/avatars").c_str());
  spit(data + "/ShellUI/avatars/me.png", "PNG");
  EXPECT_STR((data + "/ShellUI/avatars/me.png").c_str(),
                    Store::ResolveFile(root, data, "Uno", Asset::Avatars, "'me.png'").c_str());
  /* round 2 (F1, contract r2 3.4): only the kind's media folders and types */
  TEST_ASSERT_TRUE(Store::ResolveFile(root, data, "Uno", Asset::Wallpapers,
                                      "'/data/AniketosHEN/ShellUI/avatars/me.png'").empty());
  spit(data + "/config.ini", "connect_server_pin=1234");
  spit(root + "/steamgrid.key", "0123456789abcdef0123456789abcdef");
  TEST_ASSERT_TRUE(Store::ResolveFile(root, data, "Uno", Asset::Wallpapers,
                                      "'/data/AniketosHEN/config.ini'").empty());
  TEST_ASSERT_TRUE(Store::ResolveFile(root, data, "Uno", Asset::Fonts,
                                      "'/data/AniketosHEN/themes/steamgrid.key'").empty());
  TEST_ASSERT_TRUE(Store::ResolveFile(root, data, "Uno", Asset::Wallpapers,
                                      "'/data/AniketosHEN/themes/active.txt'").empty());
  mkdir_tree((data + "/fonts").c_str());
  spit(data + "/fonts/x.png", "PNG");
  spit(data + "/fonts/Inter.ttf", "FONT");
  TEST_ASSERT_TRUE(Store::ResolveFile(root, data, "Uno", Asset::Fonts,
                                      "'/data/AniketosHEN/fonts/x.png'").empty());
  EXPECT_STR(data + "/fonts/Inter.ttf",
             Store::ResolveFile(root, data, "Uno", Asset::Fonts, "'/data/AniketosHEN/fonts/Inter.ttf'"));
  spit(root + "/Uno/icons/game", "X");
  TEST_ASSERT_TRUE(Store::ResolveFile(root, data, "Uno", Asset::Icons, "'game'").empty()); /* a system icon */
  spit(root + "/Uno/wallpapers/notes.txt", "X");
  TEST_ASSERT_TRUE(Store::ResolveFile(root, data, "Uno", Asset::Wallpapers, "'notes.txt'").empty());
  mkdir_tree((data + "/ShellUI/videos").c_str());
  spit(data + "/ShellUI/videos/My clip.mp4", "MP4");
  EXPECT_STR(data + "/ShellUI/videos/My clip.mp4",
             Store::ResolveFile(root, data, "Uno", Asset::Wallpapers,
                                "'/data/AniketosHEN/ShellUI/videos/My clip.mp4'"));
  /* a link in an allowed folder that leads out of it */
  TEST_ASSERT_TRUE(symlink((data + "/config.ini").c_str(), (data + "/ShellUI/videos/pin.mp4").c_str()) == 0);
  TEST_ASSERT_TRUE(Store::ResolveFile(root, data, "Uno", Asset::Wallpapers,
                                      "'/data/AniketosHEN/ShellUI/videos/pin.mp4'").empty());
  TEST_ASSERT_TRUE(symlink((data + "/config.ini").c_str(), (root + "/Uno/fonts/pin.ttf").c_str()) == 0);
  TEST_ASSERT_TRUE(Store::ResolveFile(root, data, "Uno", Asset::Fonts, "'pin.ttf'").empty());
  /* round 2 (F6): util's writes go through .tmp/util, never .tmp itself */
  TEST_ASSERT_TRUE(stat((root + "/.tmp/util").c_str(), &st) == 0 && S_ISDIR(st.st_mode));
  TEST_ASSERT_TRUE(stat((root + "/.tmp/shellui").c_str(), &st) != 0);
  EXPECT_STR((data + "/ShellUI/avatars").c_str(),
                    Store::AssetDir(root, "Uno", Asset::Avatars).c_str());
  /* a link that leads out of the folder is refused */
  spit(base + "/secret.txt", "secret");
  TEST_ASSERT_TRUE(symlink((base + "/secret.txt").c_str(), (root + "/Uno/wallpapers/link.jpg").c_str()) == 0);
  TEST_ASSERT_TRUE(Store::ResolveFile(root, data, "Uno", Asset::Wallpapers, "'link.jpg'").empty());
  TEST_ASSERT_TRUE(symlink(base.c_str(), (data + "/out").c_str()) == 0);
  TEST_ASSERT_TRUE(Store::ResolveFile(root, data, "Uno", Asset::Wallpapers,
                                      "'/data/AniketosHEN/out/secret.txt'").empty());
  rmtree(base.c_str());
  return 0;
}

int test_import_zhithemes() {
  const std::string base = temp_dir();
  TEST_ASSERT_TRUE(!base.empty());
  const std::string data = base + "/AniketosHEN";
  const std::string root = data + "/themes";
  const std::string zhi = tests_dir() + "/data/themes/zhi_tree";
  std::map<std::string, long long> before, after;
  listing(zhi, &before);
  TEST_ASSERT_TRUE(before.size() >= 7);

  Store::ImportReport report = Store::ImportZhiThemes(root, data, zhi);
  TEST_ASSERT_EQ_INT(2, report.themes); /* Kinda, and layout as layout_zt */
  TEST_ASSERT_EQ_INT(1, report.failed); /* Broken: no THEME block */
  TEST_ASSERT_TRUE(report.files >= 4);
  Theme t;
  std::string error;
  TEST_ASSERT_TRUE(Store::Read(root, "Kinda", &t, nullptr, &error));
  TEST_ASSERT_TRUE(t.Num("tileSize") == 140);
  EXPECT_STR("star.png", t.Str("particlesImage").c_str()); /* made bare */
  EXPECT_STR("PNGSTAR", slurp(root + "/Kinda/icons/star.png").c_str());
  EXPECT_STR("JPEGDATA", slurp(root + "/Kinda/wallpapers/bg.jpg").c_str());
  EXPECT_STR("FONTDATA", slurp(root + "/Kinda/fonts/Titillium.ttf").c_str());
  EXPECT_STR("PNGAVATAR", slurp(data + "/ShellUI/avatars/me.png").c_str());
  /* round 4: ZhiThemes' favourites list is no longer copied (no tab uses it) */
  TEST_ASSERT_TRUE(access((root + "/favorites.txt").c_str(), F_OK) != 0);
  TEST_ASSERT_TRUE(!Store::ResolveFile(root, data, "Kinda", Asset::Wallpapers,
                                       t.Str("wallpaper")).empty());
  TEST_ASSERT_TRUE(Store::ActiveName(root).empty()); /* the active theme is not touched */
  /* round 2 (F11c): a theme named like a Connect route gets a suffix */
  TEST_ASSERT_TRUE(Store::Read(root, "layout_zt", &t, nullptr, &error));
  TEST_ASSERT_TRUE(t.Num("tileSize") == 120);
  TEST_ASSERT_TRUE(access((root + "/layout.ztheme").c_str(), F_OK) != 0);
  EXPECT_STR("PNGICON", slurp(root + "/layout_zt/icons/i.png"));

  /* again: nothing overwritten */
  spit(root + "/Kinda/wallpapers/bg.jpg", "MINE");
  report = Store::ImportZhiThemes(root, data, zhi);
  TEST_ASSERT_EQ_INT(0, report.themes);
  TEST_ASSERT_EQ_INT(2, report.skipped);
  EXPECT_STR("MINE", slurp(root + "/Kinda/wallpapers/bg.jpg").c_str());

  listing(zhi, &after);
  TEST_ASSERT_TRUE(before == after); /* the source is untouched */
  EXPECT_STR("JPEGDATA", slurp(zhi + "/Themes/Kinda/wallpapers/bg.jpg").c_str());
  report = Store::ImportZhiThemes(root, data, base + "/none");
  TEST_ASSERT_EQ_INT(0, report.themes);
  /* round 3 (r2 review 7): a theme over the limit says so */
  const std::string big = base + "/zhi_big";
  TEST_ASSERT_TRUE(mkdir_tree((big + "/Themes").c_str()));
  spit(big + "/Themes/Huge.ztheme", std::string(AkThemes::kMaxThemeFile + 1, ' '));
  report = Store::ImportZhiThemes(root, data, big);
  TEST_ASSERT_EQ_INT(1, report.failed);
  bool said = false;
  for (const std::string &note : report.notes)
    said = said || note == "Huge: not imported (the file is larger than 2 MiB)";
  TEST_ASSERT_TRUE(said);
  rmtree(base.c_str());
  return 0;
}

/* Every page script is evaluated as UTF-16 from a char string: one byte over
   0x7E cuts or garbles it on the console. */
int check_js_dir(const std::string &dir, int *files) {
  DIR *d = opendir(dir.c_str());
  if (!d)
    return 0;
  int failures = 0;
  while (dirent *e = readdir(d)) {
    const std::string name = e->d_name;
    if (name == "." || name == "..")
      continue;
    const std::string path = dir + "/" + name;
    struct stat st;
    if (stat(path.c_str(), &st) != 0)
      continue;
    if (S_ISDIR(st.st_mode)) {
      failures += check_js_dir(path, files);
      continue;
    }
    if (name.size() < 7 || name.compare(name.size() - 7, 7, "_js.inc") != 0)
      continue;
    ++*files;
    const std::string text = slurp(path);
    for (size_t i = 0; i < text.size(); ++i)
      if (static_cast<unsigned char>(text[i]) > 0x7e) {
        std::fprintf(stderr, "  %s: byte 0x%02x at offset %zu is not ASCII\n", path.c_str(),
                     static_cast<unsigned char>(text[i]), i);
        ++failures;
        break;
      }
    size_t ends = 0;
    for (size_t at = text.find(")JS\""); at != std::string::npos; at = text.find(")JS\"", at + 1))
      ++ends;
    if (ends != 1 || text.find("R\"JS(") == std::string::npos) {
      std::fprintf(stderr, "  %s: )JS\" %zu times (must be once, after R\"JS()\n",
                   path.c_str(), ends);
      ++failures;
    }
  }
  closedir(d);
  return failures;
}

int test_page_scripts_ascii() {
  int files = 0;
  const int failures = check_js_dir(
      tests_dir() + "/../../shellui/src/aniketos_shell/rn_scripts", &files);
  TEST_ASSERT_TRUE(files >= 5);
  TEST_ASSERT_EQ_INT(0, failures);
  return 0;
}

} // namespace

extern "C" int test_themes_format_suite(void) {
  int failures = 0;
  failures += onion_test_run("themes catalog", test_catalog);
  failures += onion_test_run("themes parse grammar", test_parse_grammar);
  failures += onion_test_run("themes typed set", test_typed_set);
  failures += onion_test_run("themes serialize round trip", test_round_trip);
  failures += onion_test_run("themes js values and quote", test_js_values_and_quote);
  failures += onion_test_run("themes extra tabs never applied", test_extra_tabs_never_applied);
  failures += onion_test_run("themes names", test_names);
  failures += onion_test_run("themes store", test_store);
  failures += onion_test_run("themes import zhithemes", test_import_zhithemes);
  failures += onion_test_run("themes page scripts ascii", test_page_scripts_ascii);
  return failures;
}
