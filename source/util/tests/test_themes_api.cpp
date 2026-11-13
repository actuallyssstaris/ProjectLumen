/* Host tests for Themes in Connect (connect/api/themes_internal.hpp and
   themes_pack.cpp): names, kinds and caps, the outbound address rules (with
   look-alike hosts), motionbgs page reading, pack entry rules (zip slip,
   links, bombs, unknown entries) on real zips, and favourites ids. */
#include "test_harness.h"

#include "../source/connect/api/themes_internal.hpp"

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wsign-compare"
#pragma GCC diagnostic ignored "-Wunused-parameter"
#include <miniz.h>
#pragma GCC diagnostic pop

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <string>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

namespace {

namespace th = web::themes;

int test_names() {
  TEST_ASSERT_TRUE(th::reserved_name("fields") && th::reserved_name("log") && th::reserved_name("fetch"));
  TEST_ASSERT_TRUE(!th::reserved_name("Log") && !th::reserved_name("KindaSelene"));
  /* round 2: the new route names, shared with the ZhiThemes import (F11c) */
  for (const char *name : {"layout", "covers", "games", "preview", "avatars"})
    TEST_ASSERT_TRUE(th::reserved_name(name) && !th::usable_theme_name(name));
  TEST_ASSERT_TRUE(th::safe_theme_name("layout") == "layout-theme");
  TEST_ASSERT_TRUE(th::safe_theme_name("Kinda Selene!") == "Kinda_Selene_");
  TEST_ASSERT_TRUE(th::safe_theme_name("..hidden") == "hidden");
  TEST_ASSERT_TRUE(th::safe_theme_name("-x") == "x");
  TEST_ASSERT_TRUE(th::safe_theme_name("") == "");
  TEST_ASSERT_TRUE(th::safe_theme_name("///") == "");
  TEST_ASSERT_TRUE(th::safe_theme_name("log") == "log-theme");
  TEST_ASSERT_TRUE(th::safe_theme_name(std::string(60, 'a')).size() == 40);
  TEST_ASSERT_TRUE(th::safe_asset_name("../../etc/passwd.png") == "passwd.png");
  TEST_ASSERT_TRUE(th::safe_asset_name("my wall (1).mp4") == "my_wall__1_.mp4");
  TEST_ASSERT_TRUE(th::safe_asset_name(".hidden.png") == "hidden.png");
  TEST_ASSERT_TRUE(th::safe_asset_name("a\\b.png") == "b.png");
  const std::string longer = th::safe_asset_name(std::string(120, 'x') + ".mp4");
  TEST_ASSERT_TRUE(longer.size() == 80 && th::ends_with(longer, ".mp4"));
  TEST_ASSERT_TRUE(th::import_name("", "Pack Name", "Other", "file") == "Pack_Name");
  TEST_ASSERT_TRUE(th::import_name("Mine", "Pack", "Other", "file") == "Mine");
  TEST_ASSERT_TRUE(th::import_name("", "", "Other", "file") == "Other");
  TEST_ASSERT_TRUE(th::import_name("", "", "", "file") == "file");
  TEST_ASSERT_TRUE(th::import_name("", "!!", "", "") == "Imported");
  return 0;
}

int test_kinds() {
  const th::Kind *wall = th::find_kind("wallpapers"), *icons = th::find_kind("icons"),
                 *fonts = th::find_kind("fonts"), *avatars = th::find_kind("avatars");
  TEST_ASSERT_TRUE(wall && icons && fonts && avatars && !th::find_kind("videos") && !th::find_kind(""));
  TEST_ASSERT_TRUE(!avatars->writable && wall->writable);
  TEST_ASSERT_TRUE(th::asset_cap(*wall, ".mp4") == 4 * th::kGiB);
  TEST_ASSERT_TRUE(th::asset_cap(*wall, ".jpeg") == 32 * th::kMiB);
  TEST_ASSERT_TRUE(th::asset_cap(*wall, ".gif") == 0);
  TEST_ASSERT_TRUE(th::asset_cap(*icons, ".png") == 8 * th::kMiB && th::asset_cap(*icons, ".jpg") == 0);
  TEST_ASSERT_TRUE(th::asset_cap(*fonts, ".otf") == 32 * th::kMiB && th::asset_cap(*fonts, ".woff") == 0);
  TEST_ASSERT_TRUE(th::asset_cap(*avatars, ".png") == 0);
  TEST_ASSERT_TRUE(th::extension("A.MP4") == ".mp4" && th::extension("noext").empty());
  TEST_ASSERT_STREQ("font/otf", th::asset_type("x.OTF"));
  TEST_ASSERT_STREQ("", th::asset_type("x.elf"));
  return 0;
}

int test_keys_and_ids() {
  TEST_ASSERT_TRUE(th::sgdb_key_ok("0123456789abcdef0123456789ABCDEF"));
  TEST_ASSERT_TRUE(!th::sgdb_key_ok("0123456789abcdef0123456789abcde"));
  TEST_ASSERT_TRUE(!th::sgdb_key_ok("0123456789abcdef0123456789abcdeg"));
  TEST_ASSERT_TRUE(!th::sgdb_key_ok(""));
  TEST_ASSERT_TRUE(th::digits_only("123", 3) && !th::digits_only("1234", 3) && !th::digits_only("", 3) &&
                   !th::digits_only("1a", 3));
  TEST_ASSERT_TRUE(th::query_ok("zelda") && !th::query_ok("") && !th::query_ok(std::string(121, 'a')) &&
                   !th::query_ok("a\nb"));
  TEST_ASSERT_TRUE(th::url_encode("a b/c&d") == "a%20b%2Fc%26d");
  TEST_ASSERT_TRUE(th::num_raw(150) == "150" && th::num_raw(0.5) == "0.5" && th::num_raw(-12) == "-12");
  TEST_ASSERT_TRUE(th::num_raw(0.65) == "0.65" && th::num_raw(1e-9) == "0" && th::num_raw(-0.0) == "0");
  std::string text;
  TEST_ASSERT_TRUE(th::unquote("'#ffffff'", &text) && text == "#ffffff");
  TEST_ASSERT_TRUE(!th::unquote("150", &text) && text == "150");
  TEST_ASSERT_TRUE(th::unquote("''", &text) && text.empty());
  return 0;
}

int test_hosts() {
  using th::Site;
  TEST_ASSERT_TRUE(th::site_of("https://www.steamgriddb.com/api/v2/x") == Site::SgdbApi);
  TEST_ASSERT_TRUE(th::site_of("https://cdn2.steamgriddb.com/hero/a.png") == Site::SgdbCdn);
  TEST_ASSERT_TRUE(th::site_of("https://CDN12.SteamGridDB.com/hero/a.png") == Site::SgdbCdn);
  TEST_ASSERT_TRUE(th::site_of("https://motionbgs.com/search?q=x") == Site::Motionbgs);
  /* look-alikes and tricks */
  TEST_ASSERT_TRUE(th::site_of("https://cdn1.steamgriddb.com.evil.com/a.png") == Site::None);
  TEST_ASSERT_TRUE(th::site_of("https://cdn.steamgriddb.com/a.png") == Site::None);
  TEST_ASSERT_TRUE(th::site_of("https://cdnx1.steamgriddb.com/a.png") == Site::None);
  TEST_ASSERT_TRUE(th::site_of("https://evilsteamgriddb.com/") == Site::None);
  TEST_ASSERT_TRUE(th::site_of("https://steamgriddb.com/") == Site::None);
  TEST_ASSERT_TRUE(th::site_of("http://motionbgs.com/") == Site::None);
  TEST_ASSERT_TRUE(th::site_of("https://user@motionbgs.com/") == Site::None);
  TEST_ASSERT_TRUE(th::site_of("https://motionbgs.com@evil.com/") == Site::None);
  TEST_ASSERT_TRUE(th::site_of("https://motionbgs.com:8443/") == Site::None);
  TEST_ASSERT_TRUE(th::site_of("https://motionbgs.com.evil.com/") == Site::None);
  TEST_ASSERT_TRUE(th::site_of("https://www.motionbgs.com/") == Site::None);
  TEST_ASSERT_TRUE(th::site_of("ftp://motionbgs.com/") == Site::None);
  TEST_ASSERT_TRUE(th::site_of("https://motionbgs.com\\@evil.com/") == Site::None);
  TEST_ASSERT_TRUE(th::site_of("https://motionbgs.com /x") == Site::None);
  TEST_ASSERT_TRUE(th::site_of("https://motionbgs.com%2eevil.com/") == Site::None);
  TEST_ASSERT_TRUE(th::site_of("HTTPS://motionbgs.com/") == Site::None);
  TEST_ASSERT_TRUE(th::site_of("") == Site::None);
  /* the proxy: pictures and previews only */
  TEST_ASSERT_STREQ("image/png", th::proxy_type("https://cdn2.steamgriddb.com/hero/a.png"));
  TEST_ASSERT_STREQ("image/jpeg", th::proxy_type("https://motionbgs.com/i/c/364x205/media/187/zelda.jpg"));
  TEST_ASSERT_STREQ("video/mp4", th::proxy_type("https://motionbgs.com/media/187/zelda.960x540.mp4"));
  TEST_ASSERT_STREQ("", th::proxy_type("https://motionbgs.com/dl/hd/187/"));
  TEST_ASSERT_STREQ("", th::proxy_type("https://motionbgs.com/search?q=x"));
  TEST_ASSERT_STREQ("", th::proxy_type("https://www.steamgriddb.com/api/v2/a.png"));
  TEST_ASSERT_STREQ("", th::proxy_type("https://motionbgs.com/i/c/../../x.jpg"));
  TEST_ASSERT_STREQ("", th::proxy_type("https://cdn1.steamgriddb.com.evil.com/a.png"));
  /* fetch jobs */
  TEST_ASSERT_TRUE(th::fetch_source_ok("https://motionbgs.com/dl/hd/187/"));
  TEST_ASSERT_TRUE(th::fetch_source_ok("https://motionbgs.com/dl/hd/187"));
  TEST_ASSERT_TRUE(!th::fetch_source_ok("https://motionbgs.com/dl/hd/18x7/"));
  TEST_ASSERT_TRUE(th::fetch_source_ok("https://cdn2.steamgriddb.com/hero/a.jpg"));
  TEST_ASSERT_TRUE(!th::fetch_source_ok("https://cdn2.steamgriddb.com/hero/a.webp"));
  TEST_ASSERT_TRUE(!th::fetch_source_ok("https://evil.com/dl/hd/1/"));
  TEST_ASSERT_TRUE(!th::fetch_source_ok("http://motionbgs.com/dl/hd/1/"));
  TEST_ASSERT_TRUE(th::mbg_page_ok("tag:games/2/") && !th::mbg_page_ok("tag:../x") && !th::mbg_page_ok("search?q=x") &&
                   !th::mbg_page_ok("tag:a b/"));
  return 0;
}

/* The shape of a motionbgs search page (unquoted attributes, <picture>), and noise. */
const char kMbgPage[] =
    "<html><a class=\"flex items-center\" href=https://motionbgs.com><img src=/logo.png></a>"
    "<a href=/tag:anime/>anime</a>"
    "<div class=tmb><a title=\"Zelda Waterfall live wallpaper\" href=/zelda> <figure><picture>"
    "<source srcset=/i/c/546x308/media/187/zelda.jpg.webp type=image/webp>"
    "<img alt=\"zelda\" fetchpriority=high height=205 src=/i/c/364x205/media/187/zelda.jpg width=364></picture></figure>"
    " <span class=ttl>Zelda &amp; Link\n  Waterfall</span> <span class=frm> 4K </span> </a>"
    "<a title='Dup' href=/zelda-2><img src=/i/c/364x205/media/187/zelda.jpg><span class=\"x ttl\">Dup</span></a>"
    "<a href=/bad><img src=https://evil.com/i/c/1/media/9/x.jpg><span class=ttl>Bad</span></a>"
    "<a href=/notitle><img src=/i/c/364x205/media/5/x.jpg></a>"
    "<a href=\"/link-two?x=1\"><img src='/i/c/364x205/media/502/link.jpg'><span class='ttl'>Link</span></a>"
    "<a href=/tag:games/2/> Next <i>&rsaquo;</i></a>"
    "<a href=/tag:../evil/> next</a>"
    "<a href=/broken";

int test_mbg() {
  const th::MbgPage page = th::parse_mbg(kMbgPage);
  TEST_ASSERT_EQ_INT(2, static_cast<int>(page.items.size()));
  TEST_ASSERT_TRUE(page.items[0].id == "187");
  TEST_ASSERT_TRUE(page.items[0].title == "Zelda & Link Waterfall");
  TEST_ASSERT_TRUE(page.items[0].quality == "4K");
  TEST_ASSERT_TRUE(page.items[0].thumb == "https://motionbgs.com/i/c/364x205/media/187/zelda.jpg");
  TEST_ASSERT_TRUE(page.items[0].preview == "https://motionbgs.com/media/187/zelda.960x540.mp4");
  TEST_ASSERT_TRUE(page.items[0].page == "https://motionbgs.com/zelda");
  TEST_ASSERT_TRUE(page.items[1].id == "502" && page.items[1].preview == "https://motionbgs.com/media/502/link-two.960x540.mp4");
  TEST_ASSERT_TRUE(page.next == "tag:games/2/");
  for (const th::MbgItem &it : page.items)
    TEST_ASSERT_TRUE(*th::proxy_type(it.thumb) && *th::proxy_type(it.preview));
  TEST_ASSERT_EQ_INT(0, static_cast<int>(th::parse_mbg("").items.size()));
  TEST_ASSERT_EQ_INT(0, static_cast<int>(th::parse_mbg("<a href=").items.size()));
  TEST_ASSERT_EQ_INT(1, static_cast<int>(th::parse_mbg(kMbgPage, 1).items.size()));
  return 0;
}

int test_entries() {
  using th::EntryUse;
  const auto use = [](const char *name, unsigned mode = 0, unsigned method = 0, uint64_t c = 10, uint64_t u = 10) {
    return th::classify_entry(name, false, mode, method, c, u).use;
  };
  TEST_ASSERT_TRUE(use("theme.ztheme") == EntryUse::Theme);
  TEST_ASSERT_TRUE(use("zhitheme.json") == EntryUse::Info);
  TEST_ASSERT_TRUE(use("assets/wallpapers/a.mp4") == EntryUse::Asset);
  TEST_ASSERT_TRUE(use("assets/icons/a.png") == EntryUse::Asset);
  TEST_ASSERT_TRUE(use("assets/fonts/a.ttf") == EntryUse::Asset);
  /* skipped, not refused */
  TEST_ASSERT_TRUE(use("readme.txt") == EntryUse::Skip);
  TEST_ASSERT_TRUE(use("assets/avatars/a.png") == EntryUse::Skip);
  TEST_ASSERT_TRUE(use("assets/icons/a.jpg") == EntryUse::Skip);
  TEST_ASSERT_TRUE(use("assets/wallpapers/sub/a.mp4") == EntryUse::Skip);
  TEST_ASSERT_TRUE(use("assets/icons/a.png", 0, 0, 9 * th::kMiB, 9 * th::kMiB) == EntryUse::Skip);
  TEST_ASSERT_TRUE(th::classify_entry("assets/", true, 0040000, 0, 0, 0).use == EntryUse::Skip);
  /* refused */
  TEST_ASSERT_TRUE(use("../theme.ztheme") == EntryUse::Refuse);
  TEST_ASSERT_TRUE(use("assets/wallpapers/../../x.mp4") == EntryUse::Refuse);
  TEST_ASSERT_TRUE(use("/etc/passwd") == EntryUse::Refuse);
  TEST_ASSERT_TRUE(use("C:/x") == EntryUse::Refuse);
  TEST_ASSERT_TRUE(use("assets\\wallpapers\\a.mp4") == EntryUse::Refuse);
  TEST_ASSERT_TRUE(use("assets/icons/a.png", 0120000) == EntryUse::Refuse); /* symlink */
  TEST_ASSERT_TRUE(use("x", 0020000) == EntryUse::Refuse);                  /* device */
  TEST_ASSERT_TRUE(use("assets/icons/a.png", 0, 12) == EntryUse::Refuse);   /* bzip2 */
  TEST_ASSERT_TRUE(use("theme.ztheme", 0, 0, 10, AkThemes::kMaxThemeFile + 1) == EntryUse::Refuse);
  TEST_ASSERT_TRUE(use("assets/wallpapers/a.mp4", 0, 8, 1000, 300 * th::kMiB) == EntryUse::Refuse);
  /* unsafe asset names made safe */
  const th::PackEntry e = th::classify_entry("assets/wallpapers/my wall.mp4", false, 0, 0, 1, 1);
  TEST_ASSERT_TRUE(e.use == EntryUse::Asset && e.file == "my_wall.mp4" && e.original == "my wall.mp4");
  /* ratio */
  TEST_ASSERT_TRUE(th::ratio_ok(1, th::kMiB));
  TEST_ASSERT_TRUE(th::ratio_ok(th::kMiB, 200 * th::kMiB));
  TEST_ASSERT_TRUE(!th::ratio_ok(th::kMiB, 200 * th::kMiB + 1));
  TEST_ASSERT_TRUE(!th::ratio_ok(0, 2 * th::kMiB));
  return 0;
}

/* ---- real zips ------------------------------------------------------------------- */

std::string temp_root() {
  char tmpl[] = "/tmp/ak-themes-api-XXXXXX";
  const char *dir = mkdtemp(tmpl);
  return dir ? dir : "";
}

struct ZipFile {
  std::string name, data;
  unsigned level = MZ_NO_COMPRESSION;
};

/* A zip in memory; @patch(central, local) may change header bytes. */
std::string make_zip(const std::vector<ZipFile> &files) {
  mz_zip_archive zip{};
  if (!mz_zip_writer_init_heap(&zip, 0, 0))
    return {};
  for (const ZipFile &f : files)
    mz_zip_writer_add_mem(&zip, f.name.c_str(), f.data.data(), f.data.size(), f.level);
  void *buf = nullptr;
  size_t size = 0;
  mz_zip_writer_finalize_heap_archive(&zip, &buf, &size);
  std::string out(static_cast<const char *>(buf), size);
  mz_zip_writer_end(&zip);
  mz_free(buf);
  return out;
}

/* Sets the external attributes (file type) of the central record of @name. */
void set_mode(std::string &zip, const std::string &name, uint32_t mode) {
  for (size_t at = 0; (at = zip.find("PK\x01\x02", at)) != std::string::npos; ++at) {
    const size_t len = static_cast<uint8_t>(zip[at + 28]) | (static_cast<uint8_t>(zip[at + 29]) << 8);
    if (zip.compare(at + 46, len, name) != 0)
      continue;
    const uint32_t attr = mode << 16;
    for (int i = 0; i < 4; ++i)
      zip[at + 38 + i] = static_cast<char>((attr >> (8 * i)) & 0xff);
  }
}

bool write_file(const std::string &path, const std::string &data) {
  FILE *f = std::fopen(path.c_str(), "wb");
  if (!f)
    return false;
  const bool good = std::fwrite(data.data(), 1, data.size(), f) == data.size();
  std::fclose(f);
  return good;
}

bool exists(const std::string &path) {
  struct stat st {};
  return lstat(path.c_str(), &st) == 0;
}

const char kTheme[] = "var THEME = {\n  themeName: 'Packed',\n  wallpaperOn: true,\n  wallpaper: 'my wall.mp4',\n};\n";

int test_unpack() {
  const std::string root = temp_root();
  TEST_ASSERT_TRUE(!root.empty());
  const std::string zip = root + "/pack.zip";
  const std::string mp4 = std::string("\0\0\0\x18" "ftypmp42", 12) + std::string(4000, 'v');

  /* a good pack: theme, info, assets (one with an unsafe name, one double, one unknown) */
  TEST_ASSERT_TRUE(write_file(zip, make_zip({{"theme.ztheme", kTheme},
                                             {"zhitheme.json", "{\"format\":1,\"name\":\"From Info\"}"},
                                             {"assets/wallpapers/my wall.mp4", mp4},
                                             {"assets/wallpapers/my_wall.mp4", mp4},
                                             {"assets/icons/i.png", "\x89PNG\r\n\x1a\nicon"},
                                             {"notes/readme.txt", "hello"},
                                             {"assets/avatars/me.png", "x"}})));
  th::Unpacked out;
  TEST_ASSERT_TRUE(th::unpack(zip, root + "/stage", &out));
  TEST_ASSERT_TRUE(out.theme_text == kTheme);
  TEST_ASSERT_TRUE(out.info_name == "From Info");
  TEST_ASSERT_EQ_INT(2, static_cast<int>(out.assets.size()));
  TEST_ASSERT_EQ_INT(3, out.skipped);
  TEST_ASSERT_TRUE(out.assets[0].file == "my_wall.mp4" && out.assets[0].original == "my wall.mp4");
  TEST_ASSERT_TRUE(exists(root + "/stage/wallpapers/my_wall.mp4") && exists(root + "/stage/icons/i.png"));
  th::remove_tree(root + "/stage");
  TEST_ASSERT_TRUE(!exists(root + "/stage"));

  /* zip slip: nothing is written anywhere */
  th::Unpacked slip;
  TEST_ASSERT_TRUE(write_file(zip, make_zip({{"theme.ztheme", kTheme}, {"assets/icons/../../../evil.png", "x"}})));
  TEST_ASSERT_TRUE(!th::unpack(zip, root + "/stage", &slip));
  TEST_ASSERT_TRUE(!slip.error.empty() && !exists(root + "/stage") && !exists(root + "/evil.png"));

  /* a symlink entry */
  std::string linked = make_zip({{"theme.ztheme", kTheme}, {"assets/icons/l.png", "/etc/passwd"}});
  set_mode(linked, "assets/icons/l.png", 0120777);
  TEST_ASSERT_TRUE(write_file(zip, linked));
  th::Unpacked link;
  TEST_ASSERT_TRUE(!th::unpack(zip, root + "/stage", &link) && !exists(root + "/stage"));

  /* a bomb: 4 MiB of zeros deflated */
  th::Unpacked bomb;
  TEST_ASSERT_TRUE(write_file(zip, make_zip({{"theme.ztheme", kTheme},
                                             {"assets/wallpapers/z.mp4", std::string(4 * th::kMiB, '\0'), MZ_BEST_COMPRESSION}})));
  TEST_ASSERT_TRUE(!th::unpack(zip, root + "/stage", &bomb) && !exists(root + "/stage"));

  /* no theme.ztheme; not a zip */
  th::Unpacked none, junk;
  TEST_ASSERT_TRUE(write_file(zip, make_zip({{"assets/icons/i.png", "x"}})));
  TEST_ASSERT_TRUE(!th::unpack(zip, root + "/stage", &none));
  TEST_ASSERT_TRUE(write_file(zip, "PK\x03\x04 not really a zip"));
  TEST_ASSERT_TRUE(!th::unpack(zip, root + "/stage", &junk));

  /* too many entries */
  std::vector<ZipFile> many{{"theme.ztheme", kTheme}};
  for (int i = 0; i < 520; ++i)
    many.push_back({"x" + std::to_string(i), "x"});
  th::Unpacked crowd;
  TEST_ASSERT_TRUE(write_file(zip, make_zip(many)));
  TEST_ASSERT_TRUE(!th::unpack(zip, root + "/stage", &crowd));
  th::remove_tree(root);
  TEST_ASSERT_TRUE(!exists(root));
  return 0;
}

/* Export and import again through the store (skipped while the store is a stub). */
int test_pack_round_trip() {
  if (!AkThemes::ValidThemeName("Packed"))
    return 0;
  const std::string base = temp_root();
  const std::string root = base + "/themes";
  TEST_ASSERT_TRUE(mkdir(root.c_str(), 0777) == 0);
  AkThemes::Theme theme;
  AkThemes::ParseReport report;
  std::string error;
  TEST_ASSERT_TRUE(AkThemes::Parse(kTheme, &theme, &report, &error));
  theme.name = "Packed";
  TEST_ASSERT_TRUE(theme.Set("wallpaper", "'w.mp4'", &error));
  TEST_ASSERT_TRUE(AkThemes::Store::Write(root, theme, &error));
  const std::string walls = AkThemes::Store::AssetDir(root, "Packed", AkThemes::Asset::Wallpapers);
  TEST_ASSERT_TRUE(write_file(walls + "/w.mp4", std::string("\0\0\0\x18" "ftypmp42", 12)));
  th::Packed packed;
  TEST_ASSERT_TRUE(th::write_pack(theme, root, base, base + "/out.zip", &packed));
  TEST_ASSERT_EQ_INT(1, packed.files);
  TEST_ASSERT_EQ_INT(0, packed.missing);
  th::Unpacked back;
  TEST_ASSERT_TRUE(th::unpack(base + "/out.zip", base + "/stage", &back));
  TEST_ASSERT_TRUE(back.info_name == "Packed");
  TEST_ASSERT_EQ_INT(1, static_cast<int>(back.assets.size()));
  AkThemes::Theme again;
  TEST_ASSERT_TRUE(AkThemes::Parse(back.theme_text, &again, &report, &error));
  TEST_ASSERT_TRUE(again.Str("wallpaper") == "w.mp4" && again.Bool("wallpaperOn"));
  /* a wallpaper whose switch is off stays out of the pack and its text */
  TEST_ASSERT_TRUE(theme.Set("wallpaperOn", "false", &error));
  th::Packed off;
  TEST_ASSERT_TRUE(th::write_pack(theme, root, base, base + "/off.zip", &off));
  TEST_ASSERT_EQ_INT(0, off.files);
  th::Unpacked back_off;
  TEST_ASSERT_TRUE(th::unpack(base + "/off.zip", base + "/stage2", &back_off));
  TEST_ASSERT_TRUE(AkThemes::Parse(back_off.theme_text, &again, &report, &error));
  TEST_ASSERT_TRUE(again.Str("wallpaper").empty());
  th::remove_tree(base);
  return 0;
}

/* Round 2 (F1): a theme naming a personal file never takes it into a pack,
   even when the value got past the parser. */
int test_pack_security() {
  const std::string base = temp_root();
  const std::string root = base + "/themes";
  TEST_ASSERT_TRUE(mkdir(root.c_str(), 0777) == 0);
  TEST_ASSERT_TRUE(write_file(base + "/config.ini", "connect_server_pin=1234\n"));
  TEST_ASSERT_TRUE(write_file(root + "/steamgrid.key", "0123456789abcdef0123456789abcdef"));
  TEST_ASSERT_TRUE(mkdir((base + "/ShellUI").c_str(), 0777) == 0);
  TEST_ASSERT_TRUE(mkdir((base + "/ShellUI/avatars").c_str(), 0777) == 0);
  TEST_ASSERT_TRUE(write_file(base + "/ShellUI/avatars/me.png", "\x89PNG\r\n\x1a\nAVATAR"));
  AkThemes::Theme theme;
  theme.name = "Crafted";
  std::string error;
  TEST_ASSERT_TRUE(AkThemes::Store::Write(root, theme, &error));
  /* pushed in directly: what the parser would refuse */
  theme.values.push_back({"wallpaperOn", "true"});
  theme.values.push_back({"wallpaper", "'/data/AniketosHEN/config.ini'"});
  theme.values.push_back({"systemFont", "'/data/AniketosHEN/themes/steamgrid.key'"});
  theme.values.push_back({"particlesOn", "true"});
  theme.values.push_back({"particlesImage", "'/data/AniketosHEN/ShellUI/avatars/me.png'"});
  theme.values.push_back({"tabsIconsOn", "true"});
  theme.values.push_back({"tabsGameIcon", "'game'"}); /* a system icon: no file, not missing */
  th::Packed packed;
  TEST_ASSERT_TRUE(th::write_pack(theme, root, base, base + "/out.zip", &packed));
  TEST_ASSERT_EQ_INT(0, packed.files);
  TEST_ASSERT_EQ_INT(3, packed.missing);
  mz_zip_archive zip{};
  TEST_ASSERT_TRUE(mz_zip_reader_init_file(&zip, (base + "/out.zip").c_str(), 0));
  const unsigned entries = mz_zip_reader_get_num_files(&zip);
  std::vector<std::string> names;
  for (unsigned i = 0; i < entries; ++i) {
    char name[256];
    mz_zip_reader_get_filename(&zip, i, name, sizeof(name));
    names.emplace_back(name);
  }
  /* Themes r2 (integrate): a system icon name of an unused feature stays in the text */
  size_t text_size = 0;
  char *text = static_cast<char *>(mz_zip_reader_extract_file_to_heap(&zip, "theme.ztheme", &text_size, 0));
  TEST_ASSERT_TRUE(text && std::string(text, text_size).find("deco1Icon: 'l1'") != std::string::npos);
  mz_free(text);
  mz_zip_reader_end(&zip);
  TEST_ASSERT_EQ_INT(2, static_cast<int>(names.size()));
  TEST_ASSERT_TRUE(names[0] == "theme.ztheme" && names[1] == "zhitheme.json");
  /* a valid file of a type the kind does not pack (.m4v) stays out too */
  const std::string walls = AkThemes::Store::AssetDir(root, "Crafted", AkThemes::Asset::Wallpapers);
  TEST_ASSERT_TRUE(write_file(walls + "/w.m4v", std::string("\0\0\0\x18" "ftypmp42", 12)));
  AkThemes::Theme clip;
  clip.name = "Crafted";
  TEST_ASSERT_TRUE(clip.Set("wallpaperOn", "true", &error) && clip.Set("wallpaper", "'w.m4v'", &error));
  th::Packed m4v;
  TEST_ASSERT_TRUE(th::write_pack(clip, root, base, base + "/m4v.zip", &m4v));
  TEST_ASSERT_EQ_INT(0, m4v.files);
  TEST_ASSERT_EQ_INT(1, m4v.missing);
  th::remove_tree(base);
  return 0;
}

/* Round 2 (D32, F8): PUT refuses numbers out of range instead of clamping. */
int test_put_range() {
  const AkThemes::Field *corners = AkThemes::FindField("tileCorners");
  const AkThemes::Field *gap = AkThemes::FindField("focusGap");
  TEST_ASSERT_TRUE(corners && gap);
  TEST_ASSERT_TRUE(th::in_range(*corners, 16) && th::in_range(*corners, corners->max));
  TEST_ASSERT_TRUE(!th::in_range(*corners, 99999) && !th::in_range(*corners, -1));
  TEST_ASSERT_TRUE(th::in_range(*gap, -20) && !th::in_range(*gap, -20.5) && !th::in_range(*gap, 41));
  TEST_ASSERT_TRUE(!th::in_range(*corners, 1e300) && !th::in_range(*corners, std::nan("")));
  return 0;
}

int test_pack_used() {
  AkThemes::Theme theme;
  std::string error;
  TEST_ASSERT_TRUE(th::pack_used(theme, "systemFont")); /* fonts: whenever named */
  if (!AkThemes::ValidThemeName("Packed"))
    return 0; /* the store is a stub: Set below needs the real one */
  TEST_ASSERT_TRUE(theme.Set("wallpaperOn", "true", &error));
  TEST_ASSERT_TRUE(th::pack_used(theme, "wallpaper") && th::pack_used(theme, "aniketos_wallpaperPicture"));
  TEST_ASSERT_TRUE(theme.Set("wallpaperOn", "false", &error));
  TEST_ASSERT_TRUE(!th::pack_used(theme, "wallpaper"));
  TEST_ASSERT_TRUE(theme.Set("particlesOn", "true", &error));
  TEST_ASSERT_TRUE(th::pack_used(theme, "particlesImage"));
  return 0;
}

int test_titles() {
  if (!AkThemes::ValidThemeName("Packed"))
    return 0;
  TEST_ASSERT_TRUE(th::title_id("ppsa01234") == "PPSA01234");
  TEST_ASSERT_TRUE(th::title_id("CUSA00001") == "CUSA00001");
  TEST_ASSERT_TRUE(th::title_id("PPSA0123").empty() && th::title_id("PPSA012345").empty());
  TEST_ASSERT_TRUE(th::title_id("PPSA0123/").empty() && th::title_id("../../x").empty() && th::title_id("").empty());
  return 0;
}

} // namespace

extern "C" int test_themes_api_suite(void) {
  int failures = 0;
  failures += onion_test_run("themes_api.names", test_names);
  failures += onion_test_run("themes_api.kinds", test_kinds);
  failures += onion_test_run("themes_api.keys_and_ids", test_keys_and_ids);
  failures += onion_test_run("themes_api.hosts", test_hosts);
  failures += onion_test_run("themes_api.motionbgs", test_mbg);
  failures += onion_test_run("themes_api.pack_entries", test_entries);
  failures += onion_test_run("themes_api.unpack", test_unpack);
  failures += onion_test_run("themes_api.pack_round_trip", test_pack_round_trip);
  failures += onion_test_run("themes_api.pack_used", test_pack_used);
  failures += onion_test_run("themes_api.pack_security", test_pack_security);
  failures += onion_test_run("themes_api.put_range", test_put_range);
  failures += onion_test_run("themes_api.titles", test_titles);
  return failures;
}
