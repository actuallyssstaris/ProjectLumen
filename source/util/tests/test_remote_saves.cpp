/* Host tests for save game rules (remote_saves.hpp) and zips (connect/saves_archive.cpp). */
#include "test_harness.h"

#include "connect/saves_archive.hpp"
#include "remote_saves.hpp"

#include <miniz.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <sstream>
#include <string>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

namespace {

namespace rs = remote_saves;

int test_names() {
  TEST_ASSERT_TRUE(rs::valid_user("1ea2f4da"));
  TEST_ASSERT_TRUE(!rs::valid_user("1EA2F4DA"));
  TEST_ASSERT_TRUE(!rs::valid_user("1ea2f4d"));
  TEST_ASSERT_TRUE(!rs::valid_user("../home1"));
  TEST_ASSERT_TRUE(rs::valid_stamp("2026-11-09_131500"));
  TEST_ASSERT_TRUE(rs::valid_stamp("2026-11-09_131500-auto"));
  TEST_ASSERT_TRUE(rs::valid_stamp("2026-11-09_131500-upload"));
  TEST_ASSERT_TRUE(!rs::valid_stamp("2026-11-09_131500-x"));
  TEST_ASSERT_TRUE(!rs::valid_stamp("2026-11-09_13150"));
  TEST_ASSERT_TRUE(!rs::valid_stamp("../11-09_131500"));
  TEST_ASSERT_TRUE(rs::make_stamp(0) == "1970-01-01_000000");
  TEST_ASSERT_TRUE(rs::valid_stamp(rs::make_stamp(1762694100, "-auto")));
  std::string slot;
  TEST_ASSERT_TRUE(rs::file_kind("sdimg_SAVEDATAPROFILE", false, &slot) == rs::Kind::Image && slot == "SAVEDATAPROFILE");
  TEST_ASSERT_TRUE(rs::file_kind("sdimg_sce_bu_sce_sdmemory", false, &slot) == rs::Kind::Image && rs::backup_copy(slot));
  TEST_ASSERT_TRUE(rs::file_kind("olsave0001.bin", true, &slot) == rs::Kind::Key && slot == "olsave0001");
  TEST_ASSERT_TRUE(rs::file_kind("olsave0001.bin", false) == rs::Kind::None);
  for (const char *bad : {"sdimg_", "sdimg_..", "sdimg_a/b", "sdimg_a.b", ".bin", "../x.bin", "param.sfo",
                          "sdimg_0123456789012345678901234567890123"})
    TEST_ASSERT_TRUE(rs::file_kind(bad, true) == rs::Kind::None);
  return 0;
}

rs::Entry file(const char *name, uint64_t size = 10) {
  rs::Entry e;
  e.name = name;
  e.size = size;
  return e;
}

std::string plan_error(std::vector<rs::Entry> es, bool ps4) { return rs::plan_zip(es, "PPSA01234", ps4).error; }

int test_plan() {
  rs::Plan p = rs::plan_zip({file("aniketos-save.json"), file("PPSA01234/sdimg_A"), file("PPSA01234/sdimg_sce_bu_A"),
                             file("__MACOSX/PPSA01234/._sdimg_A"), file("PPSA01234/.DS_Store")},
                            "PPSA01234", false);
  TEST_ASSERT_TRUE(p.error.empty() && p.files.size() == 2 && p.manifest == 0 && p.total == 20 && !p.ps4);
  rs::Entry dir = file("PPSA01234/");
  dir.dir = true;
  TEST_ASSERT_TRUE(plan_error({dir, file("PPSA01234/sdimg_A")}, false).empty());
  /* traversal, nesting, foreign files and folders */
  for (const char *bad : {"PPSA01234/../sdimg_A", "../PPSA01234/sdimg_A", "/PPSA01234/sdimg_A", "PPSA01234/sub/sdimg_A",
                          "PPSA01234/param.sfo", "PPSA99999/sdimg_A", "sdimg_A", "PPSA01234\\sdimg_B", "other.txt"})
    TEST_ASSERT_TRUE(!plan_error({file("PPSA01234/sdimg_A"), file(bad)}, false).empty());
  rs::Entry sub = file("PPSA01234/sub/");
  sub.dir = true;
  TEST_ASSERT_TRUE(!plan_error({file("PPSA01234/sdimg_A"), sub}, false).empty());
  rs::Entry link = file("PPSA01234/sdimg_B");
  link.link = true;
  TEST_ASSERT_TRUE(!plan_error({file("PPSA01234/sdimg_A"), link}, false).empty());
  rs::Entry locked = file("PPSA01234/sdimg_B");
  locked.encrypted = true;
  TEST_ASSERT_TRUE(!plan_error({file("PPSA01234/sdimg_A"), locked}, false).empty());
  TEST_ASSERT_TRUE(!plan_error({file("PPSA01234/sdimg_A"), file("PPSA01234/sdimg_A")}, false).empty());
  TEST_ASSERT_TRUE(!plan_error({file("aniketos-save.json")}, false).empty());
  TEST_ASSERT_TRUE(!plan_error({}, false).empty());
  TEST_ASSERT_TRUE(!plan_error({file("PPSA01234/sdimg_A", rs::kMaxFile + 1)}, false).empty());
  TEST_ASSERT_TRUE(!plan_error({file("PPSA01234/sdimg_A", rs::kMaxFile), file("PPSA01234/sdimg_B", rs::kMaxFile),
                                file("PPSA01234/sdimg_C", 1)}, false).empty());
  TEST_ASSERT_TRUE(!plan_error({file("aniketos-save.json", rs::kMaxManifest + 1), file("PPSA01234/sdimg_A")}, false).empty());
  /* PS4: images and keys in pairs; never into a PS5 save */
  TEST_ASSERT_TRUE(plan_error({file("PPSA01234/sdimg_s1"), file("PPSA01234/s1.bin")}, true).empty());
  TEST_ASSERT_TRUE(!plan_error({file("PPSA01234/sdimg_s1"), file("PPSA01234/s1.bin"), file("PPSA01234/sdimg_s2")}, true).empty());
  TEST_ASSERT_TRUE(!plan_error({file("PPSA01234/sdimg_s1")}, true).empty());
  TEST_ASSERT_TRUE(!plan_error({file("PPSA01234/sdimg_s1"), file("PPSA01234/s1.bin")}, false).empty());
  std::vector<rs::Entry> many;
  for (size_t i = 0; i <= rs::kMaxEntries; ++i)
    many.push_back(file(("PPSA01234/sdimg_" + std::to_string(i)).c_str()));
  TEST_ASSERT_TRUE(!plan_error(many, false).empty());
  return 0;
}

int test_refusal() {
  TEST_ASSERT_TRUE(rs::restore_refusal("1ea2f4da", "abc", "1ea2f4da", "abc", false).empty());
  TEST_ASSERT_TRUE(rs::restore_refusal("1ea2f4da", "abc", "1ea2f4da", "def", true) == "other_console");
  TEST_ASSERT_TRUE(rs::restore_refusal("1ea2f4d9", "abc", "1ea2f4da", "abc", true) == "other_user");
  TEST_ASSERT_TRUE(rs::restore_refusal("", "", "1ea2f4da", "abc", false) == "unverified");
  TEST_ASSERT_TRUE(rs::restore_refusal("", "", "1ea2f4da", "abc", true).empty());
  TEST_ASSERT_TRUE(rs::restore_refusal("1ea2f4da", "", "1ea2f4da", "abc", false) == "unverified");
  return 0;
}

/* ---- zips ------------------------------------------------------------------- */

std::string temp_dir() {
  char tmpl[] = "/tmp/onion-saves-XXXXXX";
  const char *d = mkdtemp(tmpl);
  return d ? d : "";
}

void put(const std::string &path, const std::string &data) {
  std::ofstream(path, std::ios::binary) << data;
}

std::string get(const std::string &path) {
  std::ifstream in(path, std::ios::binary);
  std::stringstream s;
  s << in.rdbuf();
  return s.str();
}

/* A zip made like a PC tool would: @names with deflated @data each. */
bool pc_zip(const std::string &path, const std::vector<std::string> &names, const std::string &data) {
  mz_zip_archive z {};
  if (!mz_zip_writer_init_file(&z, path.c_str(), 0))
    return false;
  bool good = true;
  for (const std::string &n : names)
    good = good && mz_zip_writer_add_mem(&z, n.c_str(), data.data(), data.size(), 6);
  good = good && mz_zip_writer_finalize_archive(&z);
  mz_zip_writer_end(&z);
  return good;
}

void noop(uint64_t, void *) {}

int test_zip_round_trip() {
  const std::string root = temp_dir();
  TEST_ASSERT_TRUE(!root.empty());
  const std::string save = root + "/save", out = root + "/out", zip = root + "/PPSA01234.zip";
  mkdir(save.c_str(), 0700);
  mkdir(out.c_str(), 0700);
  std::string image(300000, '\0');
  for (size_t i = 0; i < image.size(); ++i)
    image[i] = static_cast<char>(i * 131 + 7);
  put(save + "/sdimg_A", image);
  put(save + "/sdimg_sce_bu_A", image.substr(0, 1000));
  std::string error;
  TEST_ASSERT_TRUE(web::saves::write_zip(zip, save, "PPSA01234", {"sdimg_A", "sdimg_sce_bu_A"},
                                         "{\"user\":\"1ea2f4da\"}", noop, nullptr, &error));
  TEST_ASSERT_TRUE(access((zip + ".part").c_str(), F_OK) != 0);
  rs::Plan plan;
  std::string manifest;
  TEST_ASSERT_TRUE(web::saves::check_zip(zip, "PPSA01234", false, &plan, &manifest, &error));
  TEST_ASSERT_TRUE(manifest == "{\"user\":\"1ea2f4da\"}" && plan.files.size() == 2 && plan.total == 301000);
  TEST_ASSERT_TRUE(!web::saves::check_zip(zip, "PPSA99999", false, &plan, &manifest, &error));
  std::vector<std::string> names;
  TEST_ASSERT_TRUE(web::saves::extract_zip(zip, "PPSA01234", false, out, noop, nullptr, &names, &error));
  TEST_ASSERT_TRUE(names.size() == 2 && get(out + "/sdimg_A") == image && get(out + "/sdimg_sce_bu_A") == image.substr(0, 1000));
  /* a missing source file fails and leaves nothing */
  TEST_ASSERT_TRUE(!web::saves::write_zip(root + "/x.zip", save, "PPSA01234", {"sdimg_gone"}, "{}", noop, nullptr, &error));
  TEST_ASSERT_TRUE(access((root + "/x.zip").c_str(), F_OK) != 0 && access((root + "/x.zip.part").c_str(), F_OK) != 0);

  /* a re-zipped (deflated) save from a computer works; traversal and strays do not */
  const std::string pc = root + "/pc.zip";
  TEST_ASSERT_TRUE(pc_zip(pc, {"PPSA01234/sdimg_B"}, image));
  TEST_ASSERT_TRUE(web::saves::extract_zip(pc, "PPSA01234", false, out, noop, nullptr, &names, &error));
  TEST_ASSERT_TRUE(get(out + "/sdimg_B") == image);
  TEST_ASSERT_TRUE(pc_zip(pc, {"PPSA01234/sdimg_B", "PPSA01234/../../evil"}, "x"));
  TEST_ASSERT_TRUE(!web::saves::extract_zip(pc, "PPSA01234", false, out, noop, nullptr, &names, &error) && names.empty());
  TEST_ASSERT_TRUE(access((root + "/evil").c_str(), F_OK) != 0);
  put(root + "/junk.zip", "PK\x03\x04 not really a zip");
  TEST_ASSERT_TRUE(!web::saves::check_zip(root + "/junk.zip", "PPSA01234", false, &plan, &manifest, &error));

  /* a flipped byte in a stored image fails its CRC: the file is not left behind */
  std::string bytes = get(zip);
  const size_t at = bytes.find(image.substr(5000, 64));
  TEST_ASSERT_TRUE(at != std::string::npos);
  bytes[at] = static_cast<char>(bytes[at] ^ 0x55);
  put(zip, bytes);
  const std::string out2 = root + "/out2";
  mkdir(out2.c_str(), 0700);
  TEST_ASSERT_TRUE(!web::saves::extract_zip(zip, "PPSA01234", false, out2, noop, nullptr, &names, &error));
  TEST_ASSERT_TRUE(access((out2 + "/sdimg_A").c_str(), F_OK) != 0);
  std::string cmd = "rm -rf '" + root + "'";
  TEST_ASSERT_TRUE(std::system(cmd.c_str()) == 0);
  return 0;
}

} // namespace

extern "C" int test_remote_saves_suite(void) {
  int failures = 0;
  failures += onion_test_run("remote_saves.names", test_names);
  failures += onion_test_run("remote_saves.plan_zip", test_plan);
  failures += onion_test_run("remote_saves.restore_refusal", test_refusal);
  failures += onion_test_run("remote_saves.zip_round_trip", test_zip_round_trip);
  return failures;
}
