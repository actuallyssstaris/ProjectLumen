/* Host tests for the remote control API's trophy rules (remote_trophies.hpp). */
#include "test_harness.h"

#include "remote_trophies.hpp"

#include <cstdint>
#include <string>
#include <tuple>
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

/* A TROPHY.UCP's header and entry table (as on an 11.40 PS5): @entries of
   name, offset, size. */
std::string ucp(const std::vector<std::tuple<std::string, uint64_t, uint64_t>> &entries) {
  std::string out(rt::kUcpHeader + entries.size() * rt::kUcpEntry, '\0');
  const auto put = [&](size_t at, uint64_t v, size_t n) {
    for (size_t i = 0; i < n; ++i)
      out[at + i] = static_cast<char>(v >> (8 * (n - 1 - i)));
  };
  put(0, 0xB228C60Au, 4);
  put(4, 1, 4);
  put(16, entries.size(), 4);
  put(20, rt::kUcpEntry, 4);
  size_t at = rt::kUcpHeader;
  for (const auto &[name, offset, size] : entries) {
    out.replace(at, name.size(), name);
    put(at + 32, offset, 8);
    put(at + 40, size, 8);
    at += rt::kUcpEntry;
  }
  return out;
}

int test_ucp_icon() {
  uint64_t offset = 0, size = 0;
  /* REANIMAL's set (NPWR44742_00): one icon of 796892 bytes, over ShellUI's 512 KiB */
  const std::string one = ucp({{"icon0_en-US.png", 3232, 796892}, {"trop0000.png", 800128, 10874},
                               {"tropconf.json", 1110112, 7700}});
  TEST_ASSERT_TRUE(rt::ucp_table_size(one.substr(0, rt::kUcpHeader)) == one.size());
  TEST_ASSERT_TRUE(rt::ucp_icon(one, 1166704, &offset, &size));
  TEST_ASSERT_TRUE(offset == 3232 && size == 796892);
  /* en-US over the other languages, wherever it is listed */
  const std::string many = ucp({{"gr0001_en-US.png", 100, 5}, {"icon0_de-DE.png", 200, 6},
                                {"icon0_en-US.png", 300, 7}, {"icon0_pl-PL.png", 400, 8}});
  TEST_ASSERT_TRUE(rt::ucp_icon(many, 1000, &offset, &size) && offset == 300 && size == 7);
  /* no en-US: the first icon0 */
  const std::string other = ucp({{"icon0_pl-PL.png", 400, 8}, {"icon0_de-DE.png", 200, 6}});
  TEST_ASSERT_TRUE(rt::ucp_icon(other, 1000, &offset, &size) && offset == 400 && size == 8);
  /* an icon past the file's end is skipped */
  const std::string past = ucp({{"icon0_en-US.png", 990, 11}, {"icon0_de-DE.png", 200, 6}});
  TEST_ASSERT_TRUE(rt::ucp_icon(past, 1000, &offset, &size) && offset == 200);
  TEST_ASSERT_TRUE(!rt::ucp_icon(ucp({{"icon0_en-US.png", 2000, 1}}), 1000, &offset, &size));
  TEST_ASSERT_TRUE(!rt::ucp_icon(ucp({{"icon0_en-US.png", 5, ~0ull}}), 1000, &offset, &size));
  TEST_ASSERT_TRUE(!rt::ucp_icon(ucp({{"icon0_en-US.png", 5, 0}}), 1000, &offset, &size));
  /* no set icon at all */
  TEST_ASSERT_TRUE(!rt::ucp_icon(ucp({{"trop0000.png", 100, 5}, {"icon0.json", 200, 5}}), 1000,
                                 &offset, &size));
  /* a short table, another magic, entry size or count */
  TEST_ASSERT_TRUE(!rt::ucp_icon(many.substr(0, many.size() - 1), 1000, &offset, &size));
  std::string bad = many;
  bad[0] = 0;
  TEST_ASSERT_TRUE(rt::ucp_table_size(bad) == 0 && !rt::ucp_icon(bad, 1000, &offset, &size));
  bad = many;
  bad[23] = 0x20;
  TEST_ASSERT_TRUE(rt::ucp_table_size(bad) == 0);
  TEST_ASSERT_TRUE(rt::ucp_table_size(ucp({})) == 0);
  bad = many;
  bad[17] = 0x10; /* over kUcpMaxEntries */
  TEST_ASSERT_TRUE(rt::ucp_table_size(bad) == 0);
  TEST_ASSERT_TRUE(rt::ucp_table_size(many.substr(0, rt::kUcpHeader - 1)) == 0);
  return 0;
}

} // namespace

extern "C" int test_remote_trophies_suite(void) {
  int failures = 0;
  failures += onion_test_run("remote_trophies.set_ids", test_set_ids);
  failures += onion_test_run("remote_trophies.parse_unlock", test_parse_unlock);
  failures += onion_test_run("remote_trophies.job_order", test_job_order);
  failures += onion_test_run("remote_trophies.values", test_values);
  failures += onion_test_run("remote_trophies.ucp_icon", test_ucp_icon);
  return failures;
}
