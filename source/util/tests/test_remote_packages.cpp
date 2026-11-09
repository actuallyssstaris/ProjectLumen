/* Host tests for the web's packages and images: PKG header parsing
   (include/pkg_meta.hpp) and the API rules (connect/package_rules.hpp). */
#include "test_harness.h"

#include "connect/package_rules.hpp"
#include "pkg_meta.hpp"
#include "remote_apps.hpp"

#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace {

namespace rules = web::package_rules;

void put_be32(std::vector<uint8_t> &b, size_t at, uint32_t v) {
  b[at] = static_cast<uint8_t>(v >> 24);
  b[at + 1] = static_cast<uint8_t>(v >> 16);
  b[at + 2] = static_cast<uint8_t>(v >> 8);
  b[at + 3] = static_cast<uint8_t>(v);
}
void put_le(std::vector<uint8_t> &b, size_t at, uint64_t v, int bytes) {
  for (int i = 0; i < bytes; ++i)
    b[at + static_cast<size_t>(i)] = static_cast<uint8_t>(v >> (8 * i));
}

/* A param.sfo with text entries. */
std::vector<uint8_t> make_sfo(const std::vector<std::pair<std::string, std::string>> &kv) {
  std::string keys, data;
  std::vector<uint8_t> rows(kv.size() * 16);
  for (size_t i = 0; i < kv.size(); ++i) {
    put_le(rows, i * 16, keys.size(), 2);
    put_le(rows, i * 16 + 2, 0x0204, 2);
    put_le(rows, i * 16 + 4, kv[i].second.size() + 1, 4);
    put_le(rows, i * 16 + 8, kv[i].second.size() + 1, 4);
    put_le(rows, i * 16 + 12, data.size(), 4);
    keys += kv[i].first + '\0';
    data += kv[i].second + '\0';
  }
  std::vector<uint8_t> sfo(20);
  std::memcpy(sfo.data(), "\0PSF", 4);
  put_le(sfo, 4, 0x101, 4);
  put_le(sfo, 8, 20 + rows.size(), 4);
  put_le(sfo, 12, 20 + rows.size() + keys.size(), 4);
  put_le(sfo, 16, kv.size(), 4);
  sfo.insert(sfo.end(), rows.begin(), rows.end());
  sfo.insert(sfo.end(), keys.begin(), keys.end());
  sfo.insert(sfo.end(), data.begin(), data.end());
  return sfo;
}

const char kContentId[] = "UP9000-CUSA00001_00-ABCDEFGHIJKLMNOP";
const uint8_t kPng[] = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n', 1, 2};

/* A package: CNT header at @base (FIH before it when ps5), a table with
   @meta_id (sfo or param.json) and the icon. */
std::vector<uint8_t> make_pkg(bool ps5, uint32_t meta_id, const std::vector<uint8_t> &meta) {
  const size_t base = ps5 ? 0x1000 : 0;
  std::vector<uint8_t> b(base + 0x4000, 0);
  if (ps5) {
    std::memcpy(b.data(), pkg_meta::kFihMagic, 4);
    put_le(b, 0x58, base, 8);
  }
  std::memcpy(&b[base], pkg_meta::kCntMagic, 4);
  put_be32(b, base + 0x10, 2);
  put_be32(b, base + 0x18, 0x100);
  std::memcpy(&b[base + 0x40], kContentId, 36);
  const size_t table = base + 0x100;
  put_be32(b, table, meta_id);
  put_be32(b, table + 0x10, 0x400);
  put_be32(b, table + 0x14, static_cast<uint32_t>(meta.size()));
  put_be32(b, table + 0x20, pkg_meta::kIcon);
  put_be32(b, table + 0x30, 0x2000);
  put_be32(b, table + 0x34, sizeof(kPng));
  std::memcpy(&b[base + 0x400], meta.data(), meta.size());
  std::memcpy(&b[base + 0x2000], kPng, sizeof(kPng));
  return b;
}

pkg_meta::ReadAt buffer_reader(const std::vector<uint8_t> &b) {
  return [&b](uint64_t offset, void *out, size_t size) {
    if (offset > b.size() || size > b.size() - offset)
      return false;
    std::memcpy(out, b.data() + offset, size);
    return true;
  };
}

int test_ps4_package() {
  const std::vector<uint8_t> pkg =
      make_pkg(false, pkg_meta::kSfo, make_sfo({{"APP_VER", "01.05"}, {"TITLE", "Game"}}));
  TEST_ASSERT_TRUE(pkg_meta::has_magic(pkg.data(), pkg.size()));
  const pkg_meta::ReadAt read = buffer_reader(pkg);
  const pkg_meta::Table t = pkg_meta::read_table(read);
  TEST_ASSERT_TRUE(!t.ps5);
  TEST_ASSERT_EQ_INT(0x40, static_cast<int>(t.rows.size()));
  TEST_ASSERT_TRUE(pkg_meta::content_id(t) == kContentId);
  TEST_ASSERT_TRUE(pkg_meta::has_entry(t, pkg_meta::kIcon));
  TEST_ASSERT_TRUE(!pkg_meta::has_entry(t, pkg_meta::kParamJson));
  TEST_ASSERT_TRUE(pkg_meta::is_png(pkg_meta::entry(read, t, pkg_meta::kIcon, pkg_meta::kMaxIcon)));
  /* over the limit: nothing */
  TEST_ASSERT_TRUE(pkg_meta::entry(read, t, pkg_meta::kIcon, 4).empty());
  const std::vector<uint8_t> sfo = pkg_meta::entry(read, t, pkg_meta::kSfo, pkg_meta::kMaxMeta);
  cJSON *j = remote_apps::sfo_json(std::string(sfo.begin(), sfo.end()));
  TEST_ASSERT_TRUE(j != nullptr);
  const remote_apps::Meta m = remote_apps::meta_from_sfo("CUSA00001", j);
  cJSON_Delete(j);
  TEST_ASSERT_TRUE(m.title == "Game");
  TEST_ASSERT_TRUE(m.version == "01.05");
  TEST_ASSERT_TRUE(m.platform == "ps4");
  return 0;
}

int test_ps5_package() {
  const std::string json =
      "{\"contentVersion\":\"01.000.002\",\"localizedParameters\":{\"defaultLanguage\":"
      "\"en-US\",\"en-US\":{\"titleName\":\"Astro\"}}}";
  const std::vector<uint8_t> pkg = make_pkg(
      true, pkg_meta::kParamJson, std::vector<uint8_t>(json.begin(), json.end()));
  const pkg_meta::ReadAt read = buffer_reader(pkg);
  const pkg_meta::Table t = pkg_meta::read_table(read);
  TEST_ASSERT_TRUE(t.ps5);
  TEST_ASSERT_TRUE(t.base == 0x1000);
  TEST_ASSERT_TRUE(pkg_meta::content_id(t) == kContentId);
  TEST_ASSERT_TRUE(pkg_meta::entry(read, t, pkg_meta::kSfo, pkg_meta::kMaxMeta).empty());
  const std::vector<uint8_t> text =
      pkg_meta::entry(read, t, pkg_meta::kParamJson, pkg_meta::kMaxMeta);
  cJSON *p = remote_apps::param_json(std::string(text.begin(), text.end()));
  TEST_ASSERT_TRUE(p != nullptr);
  const remote_apps::Meta m = remote_apps::meta_from_param("PPSA01234", p);
  cJSON_Delete(p);
  TEST_ASSERT_TRUE(m.title == "Astro");
  TEST_ASSERT_TRUE(m.version == "01.000.002");
  return 0;
}

int test_bad_packages() {
  /* not a package, cut off, wild counts and offsets: empty, never a crash */
  std::vector<uint8_t> junk(0x200, 0x41);
  TEST_ASSERT_TRUE(!pkg_meta::has_magic(junk.data(), junk.size()));
  TEST_ASSERT_TRUE(pkg_meta::read_table(buffer_reader(junk)).rows.empty());
  std::vector<uint8_t> pkg = make_pkg(false, pkg_meta::kSfo, make_sfo({{"TITLE", "x"}}));
  std::vector<uint8_t> big = pkg;
  put_be32(big, 0x10, 5000); /* over kMaxEntries */
  TEST_ASSERT_TRUE(pkg_meta::read_table(buffer_reader(big)).rows.empty());
  std::vector<uint8_t> far = pkg;
  put_be32(far, 0x18, 0xFFFFFF00u); /* table past the end */
  TEST_ASSERT_TRUE(pkg_meta::read_table(buffer_reader(far)).rows.empty());
  std::vector<uint8_t> cut(pkg.begin(), pkg.begin() + 0x1000); /* icon cut off */
  const pkg_meta::ReadAt read = buffer_reader(cut);
  const pkg_meta::Table t = pkg_meta::read_table(read);
  TEST_ASSERT_TRUE(!t.rows.empty());
  TEST_ASSERT_TRUE(pkg_meta::entry(read, t, pkg_meta::kIcon, pkg_meta::kMaxIcon).empty());
  std::vector<uint8_t> fih = make_pkg(true, pkg_meta::kParamJson, {'{', '}'});
  put_le(fih, 0x58, 0x7FFFFFFFFFull, 8); /* CNT nowhere */
  TEST_ASSERT_TRUE(pkg_meta::read_table(buffer_reader(fih)).rows.empty());
  std::vector<uint8_t> id = pkg;
  id[0x40 + 6] = 'X'; /* no dash: not a content id */
  TEST_ASSERT_TRUE(pkg_meta::content_id(pkg_meta::read_table(buffer_reader(id))).empty());
  /* sfo_json on garbage */
  TEST_ASSERT_TRUE(remote_apps::sfo_json("nope") == nullptr);
  return 0;
}

int test_install_paths() {
  TEST_ASSERT_TRUE(pkg_meta::install_path_allowed("/user/data/pkg/Game.pkg"));
  TEST_ASSERT_TRUE(pkg_meta::install_path_allowed("/user/data/a.PKG"));
  TEST_ASSERT_TRUE(pkg_meta::install_path_allowed("/usb0/Game.pkg"));
  TEST_ASSERT_TRUE(pkg_meta::install_path_allowed("/mnt/ext1/Game.pkg"));
  TEST_ASSERT_TRUE(!pkg_meta::install_path_allowed("/usb8/Game.pkg"));
  TEST_ASSERT_TRUE(!pkg_meta::install_path_allowed("/data/pkg/Game.pkg")); /* util's view */
  TEST_ASSERT_TRUE(!pkg_meta::install_path_allowed("/system/x.pkg"));
  TEST_ASSERT_TRUE(!pkg_meta::install_path_allowed("/user/data/../system/x.pkg"));
  TEST_ASSERT_TRUE(!pkg_meta::install_path_allowed("/user/data/.hidden.pkg"));
  TEST_ASSERT_TRUE(!pkg_meta::install_path_allowed("/user/data//x.pkg"));
  TEST_ASSERT_TRUE(!pkg_meta::install_path_allowed("/user/data/x.elf"));
  TEST_ASSERT_TRUE(!pkg_meta::install_path_allowed(std::string("/user/data/a\nb.pkg")));
  return 0;
}

int test_ids_and_names() {
  TEST_ASSERT_TRUE(rules::file_id("/data/pkg/Game.pkg") == "16a03901db6049ec");
  TEST_ASSERT_TRUE(rules::valid_file_id("16a03901db6049ec"));
  TEST_ASSERT_TRUE(!rules::valid_file_id("16A03901DB6049EC"));
  TEST_ASSERT_TRUE(!rules::valid_file_id("16a03901db6049e"));
  TEST_ASSERT_TRUE(!rules::valid_file_id("../../../etc/pwd"));

  TEST_ASSERT_TRUE(rules::package_name("Game%20One.pkg") == "Game One.pkg");
  TEST_ASSERT_TRUE(rules::package_name("dir%2FGame.PKG") == "Game.PKG");
  TEST_ASSERT_TRUE(rules::package_name("..%2F..%2Fx.pkg") == "x.pkg");
  TEST_ASSERT_TRUE(rules::package_name(".pkg").empty());
  TEST_ASSERT_TRUE(rules::package_name(".hidden.pkg").empty());
  TEST_ASSERT_TRUE(rules::package_name("a.elf").empty());
  TEST_ASSERT_TRUE(rules::package_name("a%0A.pkg").empty());
  TEST_ASSERT_TRUE(rules::package_name("a:b.pkg").empty());
  TEST_ASSERT_TRUE(rules::package_name(std::string(220, 'a') + ".pkg").empty());

  TEST_ASSERT_TRUE(rules::image_name("PPSA01234.ffpkg") == "PPSA01234.ffpkg");
  TEST_ASSERT_TRUE(rules::image_name("Game.EXFAT") == "Game.EXFAT");
  TEST_ASSERT_TRUE(rules::image_name("x.ffpfs") == "x.ffpfs");
  TEST_ASSERT_TRUE(rules::image_name(".exfat").empty());
  TEST_ASSERT_TRUE(rules::image_name("x.img").empty());
  TEST_ASSERT_TRUE(std::strcmp(rules::image_type("a.ffpkg"), "ufs") == 0);
  TEST_ASSERT_TRUE(std::strcmp(rules::image_type("a.exfat"), "exfat") == 0);
  TEST_ASSERT_TRUE(*rules::image_type("a.pkg") == '\0');
  return 0;
}

int test_urls_and_paths() {
  TEST_ASSERT_TRUE(rules::url_allowed("https://example.com/a.pkg"));
  TEST_ASSERT_TRUE(rules::url_allowed("http://192.168.1.5:8000/x/Game.pkg?x=1"));
  TEST_ASSERT_TRUE(!rules::url_allowed("ftp://example.com/a.pkg"));
  TEST_ASSERT_TRUE(!rules::url_allowed("file:///data/a.pkg"));
  TEST_ASSERT_TRUE(!rules::url_allowed("https://"));
  TEST_ASSERT_TRUE(!rules::url_allowed("https:///x"));
  TEST_ASSERT_TRUE(!rules::url_allowed("https://a b/x"));
  TEST_ASSERT_TRUE(!rules::url_allowed("https://a/\r\nX: y"));
  TEST_ASSERT_TRUE(!rules::url_allowed("https://" + std::string(3000, 'a')));

  TEST_ASSERT_TRUE(rules::url_package_name("https://h/d/Game%20X.pkg?sig=1") == "Game X.pkg");
  TEST_ASSERT_TRUE(rules::url_package_name("https://h/get?id=5") ==
                   "download-" + rules::file_id("https://h/get?id=5").substr(0, 8) + ".pkg");
  TEST_ASSERT_TRUE(rules::url_package_name("https://h/..%2F.pkg").rfind("download-", 0) == 0);

  TEST_ASSERT_TRUE(rules::shellui_path("/data/pkg/a.pkg") == "/user/data/pkg/a.pkg");
  TEST_ASSERT_TRUE(rules::shellui_path("/mnt/usb3/a.pkg") == "/usb3/a.pkg");
  TEST_ASSERT_TRUE(rules::shellui_path("/mnt/ext0/a.pkg") == "/mnt/ext0/a.pkg");
  TEST_ASSERT_TRUE(pkg_meta::install_path_allowed(rules::shellui_path("/data/a.pkg")));
  TEST_ASSERT_TRUE(pkg_meta::install_path_allowed(rules::shellui_path("/mnt/usb7/a.pkg")));
  TEST_ASSERT_TRUE(rules::location("/mnt/usb2/x") == "usb2");
  TEST_ASSERT_TRUE(rules::location("/mnt/ext1/x") == "ext1");
  TEST_ASSERT_TRUE(rules::location("/data/pkg/x") == "internal");
  return 0;
}

int test_shadowmount() {
  rules::SmpConfig cfg = rules::smp_config("");
  TEST_ASSERT_EQ_INT(32, static_cast<int>(cfg.roots.size()));
  TEST_ASSERT_TRUE(cfg.roots.front() == "/data/homebrew");
  TEST_ASSERT_EQ_INT(1, static_cast<int>(cfg.depth));
  TEST_ASSERT_TRUE(rules::smp_upload_root(cfg) == "/data/homebrew");

  cfg = rules::smp_config("# c\n debug=1\nscanpath=/mnt/usb0/games/\r\nscanpath = /data/imgs\n"
                          "scanpath=relative\nscanpath=/data/../x\nscan_depth=2\n");
  TEST_ASSERT_EQ_INT(2, static_cast<int>(cfg.roots.size()));
  TEST_ASSERT_TRUE(cfg.roots[0] == "/mnt/usb0/games");
  TEST_ASSERT_TRUE(cfg.roots[1] == "/data/imgs");
  TEST_ASSERT_EQ_INT(2, static_cast<int>(cfg.depth));
  TEST_ASSERT_TRUE(rules::smp_upload_root(cfg) == "/data/imgs");

  cfg = rules::smp_config("scan_depth=9\nrecursive_scan=0\n");
  TEST_ASSERT_EQ_INT(1, static_cast<int>(cfg.depth));
  cfg = rules::smp_config("recursive_scan=1\nscanpath=/mnt/usb1\n");
  TEST_ASSERT_EQ_INT(2, static_cast<int>(cfg.depth));
  TEST_ASSERT_TRUE(rules::smp_upload_root(cfg) == "/data/homebrew"); /* not scanned */

  TEST_ASSERT_TRUE(rules::fnv1a32("/data/homebrew/PPSA01234.ffpkg") == 0x04accad3u);
  TEST_ASSERT_TRUE(rules::smp_mount_point("/data/homebrew/PPSA01234.ffpkg") ==
                   "/mnt/shadowmnt/PPSA01234_04accad3");
  return 0;
}

} // namespace

extern "C" int test_remote_packages_suite(void) {
  int failures = 0;
  failures += onion_test_run("remote_packages.ps4_package", test_ps4_package);
  failures += onion_test_run("remote_packages.ps5_package", test_ps5_package);
  failures += onion_test_run("remote_packages.bad_packages", test_bad_packages);
  failures += onion_test_run("remote_packages.install_paths", test_install_paths);
  failures += onion_test_run("remote_packages.ids_and_names", test_ids_and_names);
  failures += onion_test_run("remote_packages.urls_and_paths", test_urls_and_paths);
  failures += onion_test_run("remote_packages.shadowmount", test_shadowmount);
  return failures;
}
