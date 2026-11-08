/* Host tests for the x5Guard App Dumper's reading of a decrypted RNPS bundle
   and the file names it gives (x5guard/dumper_format.hpp). */
#include "test_harness.h"

#include "x5guard/dumper_format.hpp"

#include <cstdint>
#include <string>
#include <vector>

using namespace X5Guard::Dumper;

namespace {

/* An RNPSHEDR file as the decrypt ioctl hands it over: header, payload at
   `offset`, `plain` bytes of it, padded to `padded`. */
std::vector<unsigned char> container(size_t offset, const std::vector<unsigned char> &body,
                                     size_t padded) {
  std::vector<unsigned char> out(offset + padded, 0);
  const char magic[] = "RNPSHEDR";
  for (int i = 0; i < 8; i++) out[i] = static_cast<unsigned char>(magic[i]);
  auto put = [&](size_t at, uint32_t v) {
    for (int i = 0; i < 4; i++) out[at + i] = static_cast<unsigned char>(v >> (8 * i));
  };
  put(0x1c, static_cast<uint32_t>(offset));
  put(0x20, static_cast<uint32_t>(padded));
  put(0x24, static_cast<uint32_t>(body.size()));
  for (size_t i = 0; i < body.size(); i++) out[offset + i] = body[i];
  return out;
}

int test_formats_by_their_first_bytes() {
  const std::vector<unsigned char> ram = {0xe5, 0xd1, 0x0b, 0xfb, 1, 2, 3};
  auto file = container(0xb20, ram, 16);
  Payload p = Inspect(file.data(), file.size());
  TEST_ASSERT_EQ_U64(0xb20, p.offset);
  TEST_ASSERT_EQ_U64(ram.size(), p.size);
  TEST_ASSERT_STREQ("ram-bundle", p.format);
  TEST_ASSERT_STREQ(".rambundle", p.extension);

  const std::vector<unsigned char> hbc = {0xc6, 0x1f, 0xbc, 0x03, 0xc1, 0x03, 0x19, 0x1f, 9};
  file = container(0xb30, hbc, 16);
  TEST_ASSERT_STREQ("hermes", Inspect(file.data(), file.size()).format);

  const std::string js = "var __BUNDLE_START_TIME__=1;";
  file = container(0xb40, std::vector<unsigned char>(js.begin(), js.end()), 32);
  p = Inspect(file.data(), file.size());
  TEST_ASSERT_STREQ("js", p.format);
  TEST_ASSERT_EQ_U64(js.size(), p.size);
  return 0;
}

int test_anything_else_is_kept_whole() {
  const std::vector<unsigned char> other = {'h', 'e', 'l', 'l', 'o'};
  Payload p = Inspect(other.data(), other.size());
  TEST_ASSERT_EQ_U64(0, p.offset);
  TEST_ASSERT_EQ_U64(other.size(), p.size);
  TEST_ASSERT_STREQ("raw", p.format);
  TEST_ASSERT_STREQ("raw", Inspect(nullptr, 0).format);
  return 0;
}

int test_wild_header_fields_stay_in_bounds() {
  auto file = container(0xb20, {1, 2, 3}, 8);
  /* plain size past the end: cut to what the buffer holds */
  file[0x24] = 0xff; file[0x25] = 0xff; file[0x26] = 0xff; file[0x27] = 0x7f;
  Payload p = Inspect(file.data(), file.size());
  TEST_ASSERT_EQ_U64(file.size() - 0xb20, p.size);
  /* payload offset past the end: kept whole */
  file[0x1c] = 0xff; file[0x1d] = 0xff; file[0x1e] = 0xff; file[0x1f] = 0x7f;
  p = Inspect(file.data(), file.size());
  TEST_ASSERT_EQ_U64(0, p.offset);
  TEST_ASSERT_STREQ("raw", p.format);
  return 0;
}

int test_file_names_from_app_names() {
  /* named strings: the macro keeps the pointer past a temporary's life */
  const std::string home = FileName("rnps-home (NPXS40002) [941db455-23f6-415f-a8d2-ac8387e4c761]");
  TEST_ASSERT_STREQ("rnps-home_NPXS40002", home.c_str());
  const std::string pool = FileName("TTPoolInstance [757a34e1]");
  TEST_ASSERT_STREQ("TTPoolInstance", pool.c_str());
  const std::string empty = FileName(""), dots = FileName("../../");
  TEST_ASSERT_STREQ("unknown", empty.c_str());
  TEST_ASSERT_STREQ("unknown", dots.c_str());
  const std::string path = FileName("a/../b"); /* no '/' left */
  TEST_ASSERT_STREQ("a_.._b", path.c_str());
  TEST_ASSERT_EQ_U64(64, FileName(std::string(200, 'x')).size());
  return 0;
}

int test_title_ids_from_app_names() {
  const std::string home = TitleId("rnps-home (NPXS40002) [941db455-23f6-415f-a8d2-ac8387e4c761]");
  TEST_ASSERT_STREQ("NPXS40002", home.c_str());
  const std::string none = TitleId("TTPoolInstance [757a34e1]");
  TEST_ASSERT_STREQ("", none.c_str());
  /* only in parentheses, before the guid, exact shape */
  const std::string guid = TitleId("x [(NPXS40002)]"), shape = TitleId("x (npxs40002) (NPXS4000) (../../a)");
  TEST_ASSERT_STREQ("", guid.c_str());
  TEST_ASSERT_STREQ("", shape.c_str());
  const std::string second = TitleId("a (b) (CUSA12345)");
  TEST_ASSERT_STREQ("CUSA12345", second.c_str());
  return 0;
}

int test_manifest_names_the_file() {
  const std::string json =
      "{\"applicationName\": \"rnps-home\", \"applicationVersion\": \"5.1.1+13983\","
      " \"commitHash\": \"d57929d51c98777e82993b3837a80fe37da68bd7\","
      " \"enableAccessibility\": [\"textToSpeech\"], \"titleId\": \"NPXS40002\","
      " \"reactNativePlaystationVersion\": \"0.63.4-2.18\", \"twinTurbo\": true}";
  Manifest m;
  TEST_ASSERT_TRUE(ParseManifest(json.data(), json.size(), &m));
  TEST_ASSERT_STREQ("5.1.1+13983", m.version.c_str());
  TEST_ASSERT_STREQ("0.63.4-2.18", m.rnps.c_str());
  TEST_ASSERT_STREQ("d57929d51c98777e82993b3837a80fe37da68bd7", m.commit.c_str());
  const std::string name = VersionedName(m, "NPXS40002");
  TEST_ASSERT_STREQ("rnps-home_NPXS40002_5.1.1_13983", name.c_str());

  /* a hostile name stays one plain file name */
  const std::string evil = "{\"applicationName\":\"../../x\",\"applicationVersion\":\"1/2\"}";
  TEST_ASSERT_TRUE(ParseManifest(evil.data(), evil.size(), &m));
  TEST_ASSERT_STREQ("", m.rnps.c_str());
  const std::string flat = VersionedName(m, "NPXS40002");
  TEST_ASSERT_STREQ(".._.._x_NPXS40002_1_2", flat.c_str());

  /* without both fields, or not JSON: no manifest */
  const std::string no_version = "{\"applicationName\":\"rnps-home\"}";
  const std::string number = "{\"applicationName\":\"a\",\"applicationVersion\":5}";
  const std::string cut = json.substr(0, 40);
  TEST_ASSERT_TRUE(!ParseManifest(no_version.data(), no_version.size(), &m));
  TEST_ASSERT_TRUE(!ParseManifest(number.data(), number.size(), &m));
  TEST_ASSERT_TRUE(!ParseManifest(cut.data(), cut.size(), &m));
  TEST_ASSERT_TRUE(!ParseManifest("", 0, &m));
  TEST_ASSERT_TRUE(!ParseManifest(json.data(), json.size(), nullptr));
  return 0;
}

} // namespace

extern "C" int test_x5guard_dumper_suite(void) {
  int failures = 0;
  failures += onion_test_run("x5guard_dumper.formats_by_their_first_bytes",
                             test_formats_by_their_first_bytes);
  failures += onion_test_run("x5guard_dumper.anything_else_is_kept_whole",
                             test_anything_else_is_kept_whole);
  failures += onion_test_run("x5guard_dumper.wild_header_fields_stay_in_bounds",
                             test_wild_header_fields_stay_in_bounds);
  failures += onion_test_run("x5guard_dumper.file_names_from_app_names",
                             test_file_names_from_app_names);
  failures += onion_test_run("x5guard_dumper.title_ids_from_app_names",
                             test_title_ids_from_app_names);
  failures += onion_test_run("x5guard_dumper.manifest_names_the_file",
                             test_manifest_names_the_file);
  return failures;
}
