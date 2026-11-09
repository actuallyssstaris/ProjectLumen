/* Host tests for the remote control API's trophy rules (remote_trophies.hpp). */
#include "test_harness.h"

#include "remote_trophies.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace {

namespace rt = remote_trophies;

int test_set_ids() {
  TEST_ASSERT_TRUE(rt::valid_set_id("NPWR12345_00"));
  TEST_ASSERT_TRUE(rt::valid_set_id("NPWR00001_01"));
  TEST_ASSERT_TRUE(!rt::valid_set_id("NPWR12345_0"));
  TEST_ASSERT_TRUE(!rt::valid_set_id("NPWR12345-00"));
  TEST_ASSERT_TRUE(!rt::valid_set_id("npwr12345_00"));
  TEST_ASSERT_TRUE(!rt::valid_set_id("NPWR1234A_00"));
  TEST_ASSERT_TRUE(!rt::valid_set_id("PPSA01234_00"));
  TEST_ASSERT_TRUE(!rt::valid_set_id("../NPWR12345"));
  TEST_ASSERT_TRUE(!rt::valid_set_id(std::string("NPWR12345_0\0", 12)));
  TEST_ASSERT_TRUE(!rt::valid_set_id(""));
  return 0;
}

/* parse_unlock on @text; *ok whether it took it. */
std::vector<int> unlock(const char *text, bool *all, bool *ok) {
  cJSON *body = cJSON_Parse(text);
  std::vector<int> ids;
  std::string error;
  *ok = rt::parse_unlock(body, all, &ids, &error);
  if (!*ok && error.empty())
    *ok = true; /* a refusal must say why: fail the caller's check */
  cJSON_Delete(body);
  return ids;
}

int test_parse_unlock() {
  bool all = false, ok = false;
  unlock("{\"all\":true}", &all, &ok);
  TEST_ASSERT_TRUE(ok && all);
  std::vector<int> ids = unlock("{\"ids\":[7,0,3]}", &all, &ok);
  TEST_ASSERT_TRUE(ok && !all && ids == std::vector<int>({0, 3, 7}));
  ids = unlock("{\"all\":false,\"ids\":[4095]}", &all, &ok);
  TEST_ASSERT_TRUE(ok && !all && ids == std::vector<int>({4095}));
  for (const char *bad :
       {"{}", "{\"all\":true,\"ids\":[1]}", "{\"all\":false}", "{\"ids\":[]}",
        "{\"ids\":[1,1]}", "{\"ids\":[-1]}", "{\"ids\":[4096]}", "{\"ids\":[1.5]}",
        "{\"ids\":[\"1\"]}", "{\"ids\":5}", "{\"all\":1}"}) {
    unlock(bad, &all, &ok);
    TEST_ASSERT_TRUE(!ok);
  }
  std::string many = "{\"ids\":[";
  for (int i = 0; i <= static_cast<int>(rt::kMaxIds); ++i)
    many += (i ? "," : "") + std::to_string(i);
  many += "]}";
  unlock(many.c_str(), &all, &ok);
  TEST_ASSERT_TRUE(!ok);
  return 0;
}

int test_job_order() {
  const auto platinum = [](int id) { return id == 0 || id == 40; };
  std::vector<int> ids = {0, 3, 40, 7, 1};
  rt::job_order(false, &ids, platinum);
  TEST_ASSERT_TRUE(ids == std::vector<int>({3, 7, 1, 0, 40}));
  ids = {3, 0, 7, 40, 1};
  rt::job_order(true, &ids, platinum);
  TEST_ASSERT_TRUE(ids == std::vector<int>({0, 40, 3, 7, 1}));
  ids = {5};
  rt::job_order(true, &ids, platinum);
  TEST_ASSERT_TRUE(ids == std::vector<int>({5}));
  return 0;
}

int test_values() {
  TEST_ASSERT_TRUE(rt::unix_time(0) == 0);
  TEST_ASSERT_TRUE(rt::unix_time(62135596800ull * 1000000ull) == 0);
  /* 2025-01-01T00:00:00Z */
  TEST_ASSERT_TRUE(rt::unix_time((62135596800ull + 1735689600ull) * 1000000ull + 999999) ==
                   1735689600);
  TEST_ASSERT_STREQ("platinum", rt::grade_name(1));
  TEST_ASSERT_STREQ("bronze", rt::grade_name(4));
  TEST_ASSERT_STREQ("unknown", rt::grade_name(0));
  const auto b64 = [](const char *s) {
    return rt::base64(reinterpret_cast<const uint8_t *>(s), std::string(s).size());
  };
  TEST_ASSERT_TRUE(b64("") == "");
  TEST_ASSERT_TRUE(b64("f") == "Zg==");
  TEST_ASSERT_TRUE(b64("fo") == "Zm8=");
  TEST_ASSERT_TRUE(b64("foo") == "Zm9v");
  TEST_ASSERT_TRUE(b64("foobar") == "Zm9vYmFy");
  const uint8_t high[] = {0xff, 0xfe, 0x00};
  TEST_ASSERT_TRUE(rt::base64(high, 3) == "//4A");
  TEST_ASSERT_TRUE(rt::is_png(std::string("\x89PNG\r\n\x1a\n\x00", 9)));
  TEST_ASSERT_TRUE(!rt::is_png(std::string("\x89PNG\r\n\x1a\n", 8)));
  TEST_ASSERT_TRUE(!rt::is_png("GIF89a....."));
  return 0;
}

} // namespace

extern "C" int test_remote_trophies_suite(void) {
  int failures = 0;
  failures += onion_test_run("remote_trophies.set_ids", test_set_ids);
  failures += onion_test_run("remote_trophies.parse_unlock", test_parse_unlock);
  failures += onion_test_run("remote_trophies.job_order", test_job_order);
  failures += onion_test_run("remote_trophies.values", test_values);
  return failures;
}
