/* Host tests for the web remote's cheats (remote_cheats.hpp): the folder
   index, version picking, the list the site gets and toggle keys. */
#include "test_harness.h"

#include "remote_cheats.hpp"

#include <string>

namespace {

namespace rc = remote_cheats;

int test_versions() {
  TEST_ASSERT_TRUE(rc::compare_versions("1.10", "1.9") > 0);
  TEST_ASSERT_TRUE(rc::compare_versions("01.002", "01.010") < 0);
  TEST_ASSERT_EQ_INT(0, rc::compare_versions("01.002", "1.2"));
  TEST_ASSERT_TRUE(rc::compare_versions("1.2", "1.2.1") < 0);
  TEST_ASSERT_EQ_INT(0, rc::compare_versions("01.000.000", "01.000.000"));
  TEST_ASSERT_TRUE(rc::version_token("01.04") == "01.04");
  TEST_ASSERT_TRUE(rc::version_token("unknown") == "");
  TEST_ASSERT_TRUE(rc::version_token("") == "");
  return 0;
}

int test_index() {
  const rc::Index index = rc::index({".", "..", "readme.txt", ".hidden.json",
                                     "CUSA05786_01.04.json", "CUSA05786_01.04_eboot.bin.json",
                                     "CUSA05786_01.10_e4bf73bd.shn", "cusa05786_01.09.mc4",
                                     "PPSA12345_01.000.000_9a1bc234.mc4", "NPXS20001_01.00.json"});
  TEST_ASSERT_EQ_INT(2, static_cast<int>(index.size()));
  const rc::Title &t = index.at("CUSA05786");
  TEST_ASSERT_EQ_INT(4, t.files);
  TEST_ASSERT_EQ_INT(3, static_cast<int>(t.versions.size()));
  TEST_ASSERT_STREQ("01.10", t.versions[0].c_str()); /* newest first */
  TEST_ASSERT_STREQ("01.09", t.versions[1].c_str());
  TEST_ASSERT_STREQ("01.04", t.versions[2].c_str());
  TEST_ASSERT_TRUE(index.count("PPSA12345") == 1);
  TEST_ASSERT_TRUE(index.count("NPXS20001") == 0); /* system apps are no games */

  TEST_ASSERT_TRUE(rc::pick(t, "01.09", "01.04") == "01.09");   /* asked */
  TEST_ASSERT_TRUE(rc::pick(t, "", "01.04") == "01.04");        /* installed */
  TEST_ASSERT_TRUE(rc::pick(t, "../x", "01.04") == "01.04");    /* unknown ask */
  TEST_ASSERT_TRUE(rc::pick(t, "", "02.00") == "01.10");        /* newest */
  TEST_ASSERT_TRUE(rc::has_version(t, "01.04"));
  TEST_ASSERT_TRUE(!rc::has_version(t, ""));
  TEST_ASSERT_TRUE(rc::pick(rc::Title{}, "", "01.00") == "");
  return 0;
}

int test_groups() {
  const std::string service =
      R"({"mode":"runtime","sessionId":"cheat-1-77-9","canToggle":true,"name":"Game",
          "authors":["A"],"cheats":[{"key":"dup"}],
          "groups":[{"format":"JSON","sourceId":"","process":"","authors":["A","",7],
                     "cheats":[{"key":"|/data/c/X.json|0","name":"Inf HP","enabled":true,"description":"Health"},
                               {"key":"","name":"no key"},
                               {"key":"|/data/c/X.json|1","name":"Inf Ammo","enabled":false}]},
                    {"format":"SHN","authors":[],"cheats":[]}]})";
  int count = -1;
  cJSON *groups = rc::groups(service, &count);
  TEST_ASSERT_TRUE(cJSON_IsArray(groups));
  TEST_ASSERT_EQ_INT(2, count);
  TEST_ASSERT_EQ_INT(1, cJSON_GetArraySize(groups)); /* the empty group is dropped */
  const cJSON *g = cJSON_GetArrayItem(groups, 0);
  TEST_ASSERT_STREQ("JSON", onion_cjson::string_item(g, "format", ""));
  TEST_ASSERT_EQ_INT(1, cJSON_GetArraySize(onion_cjson::item(g, "authors")));
  const cJSON *c = cJSON_GetArrayItem(onion_cjson::item(g, "cheats"), 0);
  TEST_ASSERT_STREQ("Inf HP", onion_cjson::string_item(c, "name", ""));
  TEST_ASSERT_STREQ("Health", onion_cjson::string_item(c, "description", "x"));
  TEST_ASSERT_TRUE(onion_cjson::bool_item(c, "enabled"));
  c = cJSON_GetArrayItem(onion_cjson::item(g, "cheats"), 1);
  TEST_ASSERT_STREQ("", onion_cjson::string_item(c, "description", "x"));
  TEST_ASSERT_TRUE(!onion_cjson::bool_item(c, "enabled"));
  cJSON_Delete(groups);
  TEST_ASSERT_TRUE(rc::groups("not json", &count) == nullptr);
  TEST_ASSERT_TRUE(rc::groups(R"({"groups":{}})", &count) == nullptr);
  return 0;
}

int test_keys() {
  TEST_ASSERT_TRUE(rc::valid_key("|/data/AniketosHEN/cheats/CUSA05786_01.04.json|3"));
  TEST_ASSERT_TRUE(rc::valid_key("e4bf73bd|/data/AniketosHEN/cheats/a.shn|0"));
  TEST_ASSERT_TRUE(!rc::valid_key(""));
  TEST_ASSERT_TRUE(!rc::valid_key("no-separators"));
  TEST_ASSERT_TRUE(!rc::valid_key("a|b\n|1"));
  TEST_ASSERT_TRUE(!rc::valid_key("|" + std::string(1100, 'a') + "|1"));
  return 0;
}

} // namespace

extern "C" int test_remote_cheats_suite(void) {
  int failures = 0;
  failures += onion_test_run("remote_cheats.versions", test_versions);
  failures += onion_test_run("remote_cheats.index", test_index);
  failures += onion_test_run("remote_cheats.groups", test_groups);
  failures += onion_test_run("remote_cheats.keys", test_keys);
  return failures;
}
