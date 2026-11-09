/* Host tests for Discord Rich Presence (remote_presence.hpp): the port 8000
   line and the GET /api/v1/presence object. */
#include "test_harness.h"

#include "remote_presence.hpp"

#include <string>

namespace {

namespace rp = remote_presence;

int test_line() {
  TEST_ASSERT_TRUE(rp::line("PPSA01341") == "PPSA01341\n");
  TEST_ASSERT_TRUE(rp::line("CUSA00900") == "CUSA00900\n");
  TEST_ASSERT_TRUE(rp::line("") == "No game running\n");
  TEST_ASSERT_TRUE(rp::lookup_id("PPSA01341"));
  TEST_ASSERT_TRUE(rp::lookup_id("NPXS40017"));
  TEST_ASSERT_TRUE(rp::lookup_id("LAPY20009"));
  TEST_ASSERT_TRUE(!rp::lookup_id("../../etc"));
  TEST_ASSERT_TRUE(!rp::lookup_id("NPXS4001/"));
  TEST_ASSERT_TRUE(!rp::lookup_id(""));
  return 0;
}

int test_platform() {
  remote_apps::Meta ps4{"Bloodborne", "", "", "ps4", "game"};
  remote_apps::Meta hb{"Itemzflow", "", "", "ps4", "homebrew"};
  remote_apps::Meta ps5{"Astro", "", "", "ps5", "game"};
  TEST_ASSERT_STREQ("ps4", rp::platform("CUSA00900", &ps4));
  TEST_ASSERT_STREQ("homebrew", rp::platform("ITEM00001", &hb));
  TEST_ASSERT_STREQ("ps5", rp::platform("PPSA01341", &ps5));
  TEST_ASSERT_STREQ("ps4", rp::platform("CUSA00900", nullptr));
  TEST_ASSERT_STREQ("ps5", rp::platform("PPSA01341", nullptr));
  TEST_ASSERT_STREQ("ps5", rp::platform("NPXS40017", nullptr));
  TEST_ASSERT_STREQ("homebrew", rp::platform("LAPY20009", nullptr));
  return 0;
}

int test_json() {
  rp::State s;
  s.enabled = true;
  s.title_id = "PPSA01341";
  s.name = "Astro's Playroom";
  s.platform = "ps5";
  s.since = 1762690000;
  cJSON *o = rp::to_json(s, 1762690125);
  TEST_ASSERT_EQ_INT(125, onion_cjson::int_item(o, "elapsed", -1));
  cJSON_Delete(o);
  o = rp::to_json(s, 1762689000); /* the clock went back: never negative */
  TEST_ASSERT_EQ_INT(0, onion_cjson::int_item(o, "elapsed", -1));
  cJSON_Delete(o);
  o = rp::to_json(s);
  TEST_ASSERT_TRUE(cJSON_IsTrue(onion_cjson::item(o, "enabled")));
  TEST_ASSERT_STREQ("playing", onion_cjson::string_item(o, "state", ""));
  TEST_ASSERT_STREQ("PPSA01341", onion_cjson::string_item(o, "title_id", ""));
  TEST_ASSERT_STREQ("Astro's Playroom", onion_cjson::string_item(o, "name", ""));
  TEST_ASSERT_STREQ("ps5", onion_cjson::string_item(o, "platform", ""));
  TEST_ASSERT_EQ_INT(1762690000, onion_cjson::int_item(o, "since", 0));
  TEST_ASSERT_TRUE(cJSON_IsNull(onion_cjson::item(o, "icon_url")));
  TEST_ASSERT_STREQ("/api/v1/apps/PPSA01341/icon", onion_cjson::string_item(o, "icon", ""));
  cJSON_Delete(o);

  s.name.clear(); /* no param file: the id stands in */
  o = rp::to_json(s);
  TEST_ASSERT_STREQ("PPSA01341", onion_cjson::string_item(o, "name", ""));
  cJSON_Delete(o);

  rp::State idle;
  o = rp::to_json(idle);
  TEST_ASSERT_TRUE(cJSON_IsFalse(onion_cjson::item(o, "enabled")));
  TEST_ASSERT_STREQ("idle", onion_cjson::string_item(o, "state", ""));
  for (const char *key : {"title_id", "name", "platform", "since", "elapsed", "icon_url", "icon",
                          "version", "content_id", "store_url", "trophies"})
    TEST_ASSERT_TRUE(cJSON_IsNull(onion_cjson::item(o, key)));
  cJSON_Delete(o);
  return 0;
}

rp::State astro() {
  rp::State s;
  s.enabled = true;
  s.title_id = "PPSA01341";
  s.name = "Astro's Playroom";
  s.platform = "ps5";
  s.category = "game";
  s.version = "01.000.002";
  s.content_id = "UP9000-PPSA01341_00-ASTROSPLAYROOM00";
  s.since = 1762690000;
  s.hen_version = "0.04t";
  s.model = "PS5 Slim";
  s.trophies.known = true;
  s.trophies.earned = 34;
  s.trophies.total = 78;
  s.trophies.percent = 45;
  s.trophies.last_name = "Bot Bash";
  s.trophies.last_at = 1762690100;
  return s;
}

int test_store_model_percent() {
  const std::string cid = "UP9000-PPSA01341_00-ASTROSPLAYROOM00";
  const std::string store = rp::store_url("PPSA01341", "game", cid);
  TEST_ASSERT_STREQ("https://store.playstation.com/product/UP9000-PPSA01341_00-ASTROSPLAYROOM00",
                    store.c_str());
  TEST_ASSERT_TRUE(rp::store_url("PPSA01341", "homebrew", cid).empty());
  TEST_ASSERT_TRUE(rp::store_url("PPSA01342", "game", cid).empty()); /* another title's */
  TEST_ASSERT_TRUE(rp::store_url("LAPY20009", "game", "IV0000-LAPY20009_00-LAPYLAUNCHER0000").empty());
  TEST_ASSERT_TRUE(rp::store_url("PPSA01341", "game", "").empty());
  TEST_ASSERT_TRUE(rp::store_url("PPSA01341", "game", "UP9000-PPSA01341_00-ASTRO/../PLAYRO").empty());
  TEST_ASSERT_STREQ("PS5 Slim", rp::model_name("CFI-2016"));
  TEST_ASSERT_STREQ("PS5 Pro", rp::model_name("CFI-7016"));
  TEST_ASSERT_STREQ("PS5", rp::model_name("CFI-1216A"));
  TEST_ASSERT_STREQ("PS5", rp::model_name(""));

  cJSON *reply = cJSON_Parse(
      "{\"id\":\"NPWR12345_00\",\"earned\":{\"platinum\":0,\"gold\":1,\"silver\":2,"
      "\"bronze\":10,\"all\":13},\"total\":{\"platinum\":1,\"gold\":2,\"silver\":4,"
      "\"bronze\":20,\"all\":27},\"last\":{\"name\":\"Bot Bash\",\"at\":1762690100}}");
  rp::Trophies t = rp::trophies_from(reply);
  TEST_ASSERT_TRUE(t.known && !t.platinum);
  TEST_ASSERT_EQ_INT(13, t.earned);
  TEST_ASSERT_EQ_INT(27, t.total);
  TEST_ASSERT_EQ_INT(38, t.percent); /* 300 of 780 points, not 13 of 27 trophies */
  TEST_ASSERT_STREQ("Bot Bash", t.last_name.c_str());
  TEST_ASSERT_EQ_INT(1762690100, static_cast<int>(t.last_at));
  cJSON_Delete(reply);
  reply = cJSON_Parse("{\"earned\":{\"platinum\":1,\"all\":1},\"total\":{\"platinum\":1,"
                      "\"all\":1},\"last\":null}");
  t = rp::trophies_from(reply);
  TEST_ASSERT_TRUE(t.platinum);
  TEST_ASSERT_EQ_INT(100, t.percent);
  TEST_ASSERT_TRUE(t.last_name.empty());
  cJSON_Delete(reply);
  TEST_ASSERT_TRUE(!rp::trophies_from(nullptr).known);
  return 0;
}

int test_hidden_list() {
  std::string list;
  TEST_ASSERT_TRUE(rp::set_hidden(&list, "PPSA01341", true));
  TEST_ASSERT_TRUE(rp::set_hidden(&list, "CUSA00900", true));
  TEST_ASSERT_TRUE(rp::set_hidden(&list, "PPSA01341", true)); /* twice: once */
  TEST_ASSERT_STREQ("PPSA01341,CUSA00900", list.c_str());
  TEST_ASSERT_TRUE(rp::is_hidden(list, "CUSA00900"));
  TEST_ASSERT_TRUE(rp::set_hidden(&list, "PPSA01341", false));
  TEST_ASSERT_STREQ("CUSA00900", list.c_str());
  TEST_ASSERT_TRUE(!rp::set_hidden(&list, "NPXS40017", true));
  TEST_ASSERT_TRUE(!rp::set_hidden(&list, "../etc", true));
  TEST_ASSERT_EQ_INT(1, static_cast<int>(rp::hidden_ids("junk,,CUSA00900,x").size()));
  list.clear();
  for (int i = 0; i < 20; ++i)
    TEST_ASSERT_TRUE(rp::set_hidden(&list, "CUSA000" + std::to_string(10 + i), true));
  TEST_ASSERT_TRUE(!rp::set_hidden(&list, "CUSA00099", true)); /* full */
  TEST_ASSERT_TRUE(list.size() + sizeof("discord_presence_hidden=") < 256); /* one ini line */
  TEST_ASSERT_TRUE(rp::set_hidden(&list, "CUSA00010", false));
  return 0;
}

int test_privacy() {
  rp::State s = astro();
  cJSON *o = rp::to_json(s, 1762690112);
  TEST_ASSERT_STREQ("full", onion_cjson::string_item(o, "privacy", ""));
  TEST_ASSERT_STREQ("01.000.002", onion_cjson::string_item(o, "version", ""));
  TEST_ASSERT_STREQ("UP9000-PPSA01341_00-ASTROSPLAYROOM00",
                    onion_cjson::string_item(o, "content_id", ""));
  TEST_ASSERT_TRUE(std::string(onion_cjson::string_item(o, "store_url", "")).find(
                       "https://store.playstation.com/product/") == 0);
  TEST_ASSERT_STREQ("0.04t", onion_cjson::string_item(o, "hen_version", ""));
  TEST_ASSERT_STREQ("PS5 Slim", onion_cjson::string_item(o, "model", ""));
  const cJSON *tr = onion_cjson::item(o, "trophies");
  TEST_ASSERT_EQ_INT(34, onion_cjson::int_item(tr, "earned", -1));
  TEST_ASSERT_EQ_INT(78, onion_cjson::int_item(tr, "total", -1));
  TEST_ASSERT_EQ_INT(45, onion_cjson::int_item(tr, "percent", -1));
  TEST_ASSERT_TRUE(cJSON_IsFalse(onion_cjson::item(tr, "platinum")));
  TEST_ASSERT_STREQ("Bot Bash", onion_cjson::string_item(onion_cjson::item(tr, "last"), "name", ""));
  TEST_ASSERT_EQ_INT(12, onion_cjson::int_item(onion_cjson::item(tr, "last"), "ago", -1));
  cJSON_Delete(o);

  s.show = rp::kShowGame;
  o = rp::to_json(s);
  TEST_ASSERT_STREQ("game", onion_cjson::string_item(o, "privacy", ""));
  TEST_ASSERT_STREQ("Astro's Playroom", onion_cjson::string_item(o, "name", ""));
  TEST_ASSERT_TRUE(cJSON_IsNull(onion_cjson::item(o, "trophies")));
  cJSON_Delete(o);

  /* hidden or "just playing": nothing that names the game leaves the console */
  for (int pass = 0; pass < 2; ++pass) {
    s.show = pass ? rp::kShowMinimal : rp::kShowFull;
    s.hidden = pass ? "" : "CUSA00900,PPSA01341";
    o = rp::to_json(s);
    TEST_ASSERT_STREQ("minimal", onion_cjson::string_item(o, "privacy", ""));
    TEST_ASSERT_STREQ("playing", onion_cjson::string_item(o, "state", ""));
    for (const char *key : {"title_id", "name", "platform", "version", "content_id", "store_url",
                            "icon", "trophies"})
      TEST_ASSERT_TRUE(cJSON_IsNull(onion_cjson::item(o, key)));
    TEST_ASSERT_TRUE(cJSON_IsNumber(onion_cjson::item(o, "elapsed")));
    char *text = cJSON_PrintUnformatted(o);
    TEST_ASSERT_TRUE(std::string(text).find("Astro") == std::string::npos);
    TEST_ASSERT_TRUE(std::string(text).find("PPSA01341") == std::string::npos);
    cJSON_free(text);
    cJSON_Delete(o);
  }

  /* homebrew: never a store link */
  s = astro();
  s.title_id = "LAPY20009";
  s.category = "homebrew";
  s.content_id = "IV0000-LAPY20009_00-LAPYLAUNCHER0000";
  o = rp::to_json(s);
  TEST_ASSERT_TRUE(cJSON_IsNull(onion_cjson::item(o, "store_url")));
  TEST_ASSERT_TRUE(cJSON_IsNull(onion_cjson::item(o, "content_id")));
  cJSON_Delete(o);
  return 0;
}

} // namespace

extern "C" int test_remote_presence_suite(void) {
  int failures = 0;
  failures += onion_test_run("remote_presence.line", test_line);
  failures += onion_test_run("remote_presence.platform", test_platform);
  failures += onion_test_run("remote_presence.json", test_json);
  failures += onion_test_run("remote_presence.store_model_percent", test_store_model_percent);
  failures += onion_test_run("remote_presence.hidden_list", test_hidden_list);
  failures += onion_test_run("remote_presence.privacy", test_privacy);
  return failures;
}
