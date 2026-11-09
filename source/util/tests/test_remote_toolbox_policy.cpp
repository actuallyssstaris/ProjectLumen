/* Host tests for what the web remote may do with a Toolbox row
 * (shellui/src/remote/toolbox_policy.cpp). */
#include "test_harness.h"

#include "remote/toolbox_policy.hpp"
#include "toolbox_route.hpp"

#include <string>

using namespace remote_toolbox;

namespace {

int test_classes() {
  TEST_ASSERT_TRUE(classify("id_log_level") == RowClass::Plain);
  TEST_ASSERT_TRUE(classify("id_payload_run_abc") == RowClass::Trusted);
  TEST_ASSERT_TRUE(classify("id_external_sprx_x") == RowClass::Trusted);
  TEST_ASSERT_TRUE(classify("id_payload_delay_abc") == RowClass::Plain);
  TEST_ASSERT_TRUE(classify("id_disp_titleids") == RowClass::Trusted);
  TEST_ASSERT_TRUE(classify("id_kbm-all-l0-name") == RowClass::Plain);
  TEST_ASSERT_TRUE(classify("id_connect_port") == RowClass::Disconnects);
  TEST_ASSERT_TRUE(classify("id_connect_trust_all") == RowClass::ConsoleOnly);
  TEST_ASSERT_TRUE(classify("id_update_reboot") == RowClass::Confirm);
  TEST_ASSERT_TRUE(classify("id_payload_remove_x") == RowClass::Confirm);
  TEST_ASSERT_TRUE(classify("id_pldc_remove") == RowClass::Confirm);
  TEST_ASSERT_TRUE(classify("id_pldc_remove_source_2") == RowClass::Confirm);
  TEST_ASSERT_TRUE(classify("id_download_cheats") == RowClass::ConsoleOnly);
  TEST_ASSERT_TRUE(classify("id_pldc_pick_3") == RowClass::ConsoleOnly);
  TEST_ASSERT_TRUE(classify("id_pldc_add_pick_x") == RowClass::ConsoleOnly);
  TEST_ASSERT_TRUE(classify("id_external_plugin_run_foo") ==
                   RowClass::ConsoleOnly);
  TEST_ASSERT_TRUE(classify("id_pin_set") == RowClass::ConsoleOnly);
  TEST_ASSERT_TRUE(classify("id_kbm-all-l0-input") == RowClass::ConsoleOnly);
  TEST_ASSERT_TRUE(classify("id_kbm-all-l0-b1-suspend") == RowClass::ConsoleOnly);
  /* KBM structure edits tell the web which page to open or close */
  TEST_ASSERT_TRUE(classify("id_kbm-all-l0-addbind") == RowClass::Plain);
  TEST_ASSERT_TRUE(classify("id_kbm-all-l0-b1-delbind") == RowClass::Plain);
  TEST_ASSERT_TRUE(classify("id_kbm-PPSA01234-newtpl") == RowClass::Plain);
  TEST_ASSERT_TRUE(classify("id_kbm-PPSA01234-delete") == RowClass::Plain);
  /* SDK plugin rows run plugin code */
  TEST_ASSERT_TRUE(classify("id_onion_ui_abc_reload") == RowClass::Trusted);
  return 0;
}

int test_rows() {
  const std::string xml =
      "<?xml version=\"1.0\"?>\n<setting_list id=\"root\" title=\"T\">\n"
      "<toggle_switch id=\"id_a\" title=\"A &amp; B &gt; C\" value=\"1\"/>\n"
      "<list id=\"id_b\" title=\"B\">\n<list_item id=\"id_b_0\" title=\"x/y\"/>\n"
      "</list>\n<label id=\"id_c\" title=\"C\"/>\n<user_custom id=\"id_d\"/>\n"
      "</setting_list>\n";
  const std::vector<Row> found = rows(xml);
  TEST_ASSERT_EQ_INT(6, static_cast<int>(found.size()));
  TEST_ASSERT_STREQ("setting_list", found[0].kind.c_str());
  TEST_ASSERT_STREQ("id_a", found[1].id.c_str());
  TEST_ASSERT_STREQ("toggle_switch", found[1].kind.c_str());
  TEST_ASSERT_STREQ("A & B > C", found[1].title.c_str());
  TEST_ASSERT_STREQ("list_item", found[3].kind.c_str());
  TEST_ASSERT_STREQ("label", found[4].kind.c_str());
  TEST_ASSERT_STREQ("user_custom", found[5].kind.c_str());
  TEST_ASSERT_TRUE(actionable(found[1].kind));
  TEST_ASSERT_TRUE(actionable(found[2].kind));
  TEST_ASSERT_TRUE(!actionable(found[4].kind));
  TEST_ASSERT_TRUE(!actionable("link"));
  TEST_ASSERT_TRUE(!actionable("user_custom"));
  return 0;
}

int test_resources() {
  const std::string prefix(toolbox::kSettingsPluginsPrefix);
  TEST_ASSERT_TRUE(resource_for("", "ROOT") == "ROOT");
  TEST_ASSERT_TRUE(resource_for("root", "ROOT") == "ROOT");
  const std::string center = prefix + "pldc_center.xml";
  const std::string kbm = prefix + "kbm.xml";
  TEST_ASSERT_TRUE(resource_for("pldc_center.xml", "ROOT") == center);
  TEST_ASSERT_TRUE(resource_for(kbm, "ROOT") == kbm);
  TEST_ASSERT_TRUE(resource_for("../x.xml", "ROOT").empty());
  TEST_ASSERT_TRUE(resource_for("a/b.xml", "ROOT").empty());
  TEST_ASSERT_TRUE(resource_for("notxml", "ROOT").empty());
  return 0;
}

} // namespace

extern "C" int test_remote_toolbox_policy_suite(void) {
  int fails = 0;
  fails += onion_test_run("remote_toolbox.classes", test_classes);
  fails += onion_test_run("remote_toolbox.rows", test_rows);
  fails += onion_test_run("remote_toolbox.resources", test_resources);
  return fails;
}
