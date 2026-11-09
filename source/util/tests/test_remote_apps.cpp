/* Host tests for the remote control API's game library rules (remote_apps.hpp). */
#include "test_harness.h"

#include "remote_apps.hpp"

#include <cstdint>
#include <string>

namespace {

namespace apps = remote_apps;

int test_title_ids() {
  TEST_ASSERT_TRUE(apps::valid_title_id("PPSA01234"));
  TEST_ASSERT_TRUE(apps::valid_title_id("CUSA00001"));
  TEST_ASSERT_TRUE(apps::valid_title_id("LAPY20009"));
  TEST_ASSERT_TRUE(!apps::valid_title_id("NPXS40017")); /* system titles */
  TEST_ASSERT_TRUE(!apps::valid_title_id("ppsa01234"));
  TEST_ASSERT_TRUE(!apps::valid_title_id("PPSA0123"));
  TEST_ASSERT_TRUE(!apps::valid_title_id("PPSA012345"));
  TEST_ASSERT_TRUE(!apps::valid_title_id("PPS101234"));
  TEST_ASSERT_TRUE(!apps::valid_title_id("PPSA0123A"));
  TEST_ASSERT_TRUE(!apps::valid_title_id("../../etc"));
  TEST_ASSERT_TRUE(!apps::valid_title_id(std::string("PPSA\0" "1234", 9)));
  TEST_ASSERT_TRUE(!apps::valid_title_id(""));
  TEST_ASSERT_TRUE(apps::sony_prefix("PPSA01234"));
  TEST_ASSERT_TRUE(apps::sony_prefix("CUSA00001"));
  TEST_ASSERT_TRUE(!apps::sony_prefix("LAPY20009"));
  return 0;
}

/* A param.sfo with the given (key, fmt, value) entries. */
std::string sfo(const std::initializer_list<std::pair<std::string, std::string>> &strings,
                const std::initializer_list<std::pair<std::string, uint32_t>> &ints) {
  std::string keys, data, index;
  auto le16 = [](std::string &s, uint32_t v) { s += char(v & 0xff); s += char(v >> 8 & 0xff); };
  auto le32 = [&](std::string &s, uint32_t v) { le16(s, v & 0xffff); le16(s, v >> 16); };
  auto entry = [&](const std::string &key, uint16_t fmt, const std::string &value) {
    le16(index, static_cast<uint32_t>(keys.size()));
    le16(index, fmt);
    le32(index, static_cast<uint32_t>(value.size()));
    le32(index, static_cast<uint32_t>(value.size()));
    le32(index, static_cast<uint32_t>(data.size()));
    keys += key + '\0';
    data += value;
  };
  for (const auto &s : strings)
    entry(s.first, 0x0204, s.second + '\0');
  for (const auto &i : ints) {
    std::string v;
    le32(v, i.second);
    entry(i.first, 0x0404, v);
  }
  const uint32_t count = static_cast<uint32_t>(strings.size() + ints.size());
  std::string out("\0PSF", 4);
  le32(out, 0x101);
  le32(out, 20 + count * 16);
  le32(out, 20 + count * 16 + static_cast<uint32_t>(keys.size()));
  le32(out, count);
  return out + index + keys + data;
}

int test_sfo() {
  const std::string d = sfo({{"TITLE", "Bloodborne"}, {"CONTENT_ID", "UP9000-CUSA00900_00-BLOODBORNE0000NA"},
                             {"APP_VER", "01.09"}, {"VERSION", "01.00"}, {"CATEGORY", "gd"}},
                            {{"SYSTEM_VER", 0x05050000}});
  cJSON *j = apps::sfo_json(d);
  TEST_ASSERT_TRUE(j != nullptr);
  TEST_ASSERT_TRUE(std::string(onion_cjson::string_item(j, "TITLE", "")) == "Bloodborne");
  TEST_ASSERT_TRUE(onion_cjson::item(j, "SYSTEM_VER")->valuedouble == 0x05050000);
  apps::Meta m = apps::meta_from_sfo("CUSA00900", j);
  TEST_ASSERT_TRUE(m.title == "Bloodborne" && m.version == "01.09" && m.platform == "ps4");
  TEST_ASSERT_TRUE(m.category == "game");
  TEST_ASSERT_TRUE(m.content_id == "UP9000-CUSA00900_00-BLOODBORNE0000NA");
  cJSON_Delete(j);

  j = apps::sfo_json(sfo({{"TITLE", "Media"}, {"CATEGORY", "gde"}}, {}));
  TEST_ASSERT_TRUE(apps::meta_from_sfo("CUSA00127", j).category == "app");
  TEST_ASSERT_TRUE(apps::meta_from_sfo("LAPY20009", j).category == "homebrew");
  cJSON_Delete(j);

  /* VERSION only; no TITLE falls back to the id */
  j = apps::sfo_json(sfo({{"VERSION", "01.00"}}, {}));
  m = apps::meta_from_sfo("CUSA00001", j);
  TEST_ASSERT_TRUE(m.version == "01.00" && m.title == "CUSA00001");
  cJSON_Delete(j);

  /* Garbage and truncation never read out of bounds. */
  TEST_ASSERT_TRUE(apps::sfo_json("") == nullptr);
  TEST_ASSERT_TRUE(apps::sfo_json(std::string("PSF\0", 4) + std::string(40, '\0')) == nullptr);
  for (size_t cut = 0; cut < d.size(); ++cut)
    cJSON_Delete(apps::sfo_json(d.substr(0, cut)));
  std::string bad = d;
  bad[16] = '\xff'; /* huge entry count */
  bad[17] = '\xff';
  cJSON_Delete(apps::sfo_json(bad));
  return 0;
}

int test_param_json() {
  const char *text =
      "\xEF\xBB\xBF{\"contentId\":\"UP9000-PPSA01234_00-ASTRO0000000000\","
      "\"contentVersion\":\"01.002.000\",\"applicationCategoryType\":0,"
      "\"localizedParameters\":{\"defaultLanguage\":\"ja-JP\","
      "\"en-US\":{\"titleName\":\"Astro\"},\"ja-JP\":{\"titleName\":\"Astro JP\"}}}";
  cJSON *j = apps::param_json(std::string(text) + std::string(3, '\0'));
  TEST_ASSERT_TRUE(j != nullptr);
  apps::Meta m = apps::meta_from_param("PPSA01234", j);
  TEST_ASSERT_TRUE(m.title == "Astro JP" && m.version == "01.002.000");
  TEST_ASSERT_TRUE(m.platform == "ps5" && m.category == "game");
  TEST_ASSERT_TRUE(m.content_id == "UP9000-PPSA01234_00-ASTRO0000000000");
  cJSON_Delete(j);

  j = apps::param_json("{\"applicationCategoryType\":65536,\"masterVersion\":\"01.00\","
                       "\"localizedParameters\":{\"defaultLanguage\":\"de-DE\","
                       "\"en-US\":{\"titleName\":\"YouTube\"}}}");
  m = apps::meta_from_param("PPSA01650", j);
  TEST_ASSERT_TRUE(m.category == "app" && m.title == "YouTube" && m.version == "01.00");
  TEST_ASSERT_TRUE(apps::meta_from_param("ITEM00001", j).category == "homebrew");
  cJSON_Delete(j);

  j = apps::param_json("{}");
  TEST_ASSERT_TRUE(apps::meta_from_param("PPSA00001", j).title == "PPSA00001");
  cJSON_Delete(j);
  TEST_ASSERT_TRUE(apps::param_json("[1,2]") == nullptr);
  TEST_ASSERT_TRUE(apps::param_json("not json") == nullptr);
  TEST_ASSERT_TRUE(apps::param_json("") == nullptr);
  return 0;
}

} // namespace

extern "C" int test_remote_apps_suite(void) {
  int failures = 0;
  failures += onion_test_run("remote_apps.title_ids", test_title_ids);
  failures += onion_test_run("remote_apps.sfo", test_sfo);
  failures += onion_test_run("remote_apps.param_json", test_param_json);
  return failures;
}
