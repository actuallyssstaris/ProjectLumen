/* Host tests for what the Bluetooth headphones page and the util daemon
 * exchange (bt_audio_status.hpp), and for the engine's paired list as that
 * reply carries it. */
#include "test_harness.h"

#include "bt_audio_status.hpp"

extern "C" {
#include "paired.h"
}

#include <string>

namespace {

namespace bs = bt_audio_status;

int test_addresses() {
  TEST_ASSERT_TRUE(bs::address_ok("AA:BB:CC:DD:EE:0f"));
  TEST_ASSERT_TRUE(!bs::address_ok("AA:BB:CC:DD:EE"));
  TEST_ASSERT_TRUE(!bs::address_ok("AA:BB:CC:DD:EE:0G"));
  TEST_ASSERT_TRUE(!bs::address_ok("AA-BB-CC-DD-EE-0F"));
  TEST_ASSERT_TRUE(!bs::address_ok("AA:BB:CC:DD:EE:0F "));
  TEST_ASSERT_TRUE(!bs::address_ok("forget AA:BB:CC:DD:EE:0F"));
  TEST_ASSERT_TRUE(!bs::address_ok(std::string("AA:BB:CC:DD:EE:0\0", 17)));
  TEST_ASSERT_TRUE(!bs::address_ok(""));
  TEST_ASSERT_TRUE(bs::address_key("AA:BB:CC:DD:EE:0F") == "AABBCCDDEE0F");
  TEST_ASSERT_TRUE(bs::address_from_key("AABBCCDDEE0F") == "AA:BB:CC:DD:EE:0F");
  /* an element id that is not an address names nothing */
  TEST_ASSERT_TRUE(bs::address_from_key("AABBCCDDEE").empty());
  TEST_ASSERT_TRUE(bs::address_from_key("AABBCCDDEE0F00").empty());
  TEST_ASSERT_TRUE(bs::address_from_key("../../etc/pwd").empty());
  return 0;
}

int test_round_trip() {
  bs::Status status;
  status.running = true;
  status.state = "streaming";
  status.detail = "connected WH-1000XM4";
  status.device = "WH-1000XM4";
  status.codec = "SBC";
  status.battery = 80;
  status.volume = 45;
  status.usb_adapter = true;
  status.saved = {{"AA:BB:CC:DD:EE:01", "WH-1000XM4", true},
                  {"AA:BB:CC:DD:EE:02", "Buds \"Pro\" <2>", false}};
  status.found = {{"AA:BB:CC:DD:EE:03", "", false}};
  bs::Status back;
  TEST_ASSERT_TRUE(bs::unpack(bs::pack(status), &back));
  TEST_ASSERT_TRUE(back.running && back.usb_adapter);
  TEST_ASSERT_TRUE(back.state == "streaming" && back.device == "WH-1000XM4");
  TEST_ASSERT_TRUE(back.detail == status.detail && back.codec == "SBC");
  TEST_ASSERT_EQ_INT(80, back.battery);
  TEST_ASSERT_EQ_INT(45, back.volume);
  /* an answer without a volume, or with a wild one, shows none or the edge */
  TEST_ASSERT_TRUE(bs::unpack("{\"state\":\"off\"}", &back) && back.volume == -1);
  TEST_ASSERT_TRUE(bs::unpack("{\"state\":\"streaming\",\"volume\":900}", &back) &&
                   back.volume == 100);
  TEST_ASSERT_TRUE(bs::unpack(bs::pack(status), &back));
  TEST_ASSERT_TRUE(back.saved == status.saved);
  TEST_ASSERT_TRUE(back.found == status.found);
  /* not an answer of ours */
  TEST_ASSERT_TRUE(!bs::unpack("", &back));
  TEST_ASSERT_TRUE(!bs::unpack("Nothing", &back));
  TEST_ASSERT_TRUE(!bs::unpack("[]", &back));
  TEST_ASSERT_TRUE(!bs::unpack("{\"running\":true}", &back));
  TEST_ASSERT_TRUE(back.state == "streaming"); /* left as it was */
  return 0;
}

/* Many devices with long names still fit one IPC message; the saved ones
 * are all kept and names are cut on a character boundary. */
int test_reply_limit() {
  bs::Status status;
  status.state = "waiting-selection";
  const std::string long_name(40, 'x');
  for (int i = 0; i < 40; ++i) {
    char address[18];
    std::snprintf(address, sizeof(address), "AA:BB:CC:DD:%02X:%02X", i / 8, i);
    bs::Device device{address, long_name + "\xE2\x84\xA2" + long_name, false};
    if (i < 8)
      status.saved.push_back(device);
    status.found.push_back(device);
  }
  const std::string packed = bs::pack(status);
  TEST_ASSERT_TRUE(packed.size() <= bs::kReplyLimit);
  bs::Status back;
  TEST_ASSERT_TRUE(bs::unpack(packed, &back));
  TEST_ASSERT_EQ_INT(8, static_cast<int>(back.saved.size()));
  TEST_ASSERT_TRUE(!back.found.empty() && back.found.size() <= bs::kMaxFound);
  TEST_ASSERT_TRUE(back.found[0].address == "AA:BB:CC:DD:00:00");
  TEST_ASSERT_TRUE(back.found[0].name.size() <= bs::kNameLimit);
  /* the cut fell before the three-byte character, not inside it */
  TEST_ASSERT_TRUE(bs::short_name(std::string(46, 'x') + "\xE2\x84\xA2") ==
                   std::string(46, 'x'));
  TEST_ASSERT_TRUE(bs::short_name("short") == "short");
  return 0;
}

/* The engine's saved.json, as paired_json writes it, read for the reply. */
int test_engine_lists() {
  headset_ini list[PAIRED_MAX] = {};
  int count = 0;
  headset_ini device = {};
  const unsigned char first[6] = {0x01, 0xEE, 0xDD, 0xCC, 0xBB, 0xAA};
  const unsigned char second[6] = {0x02, 0xEE, 0xDD, 0xCC, 0xBB, 0xAA};
  std::memcpy(device.addr, first, 6);
  std::snprintf(device.name, sizeof(device.name), "Quote \" and \\ slash");
  device.ok = device.have_addr = 1;
  paired_put(list, &count, PAIRED_MAX, &device);
  std::memcpy(device.addr, second, 6);
  std::snprintf(device.name, sizeof(device.name), "Second");
  paired_put(list, &count, PAIRED_MAX, &device);
  char json[4096];
  const int length = paired_json(list, count, first, json, sizeof(json));
  TEST_ASSERT_TRUE(length > 0);
  const std::vector<bs::Device> saved =
      bs::devices_from(std::string(json, static_cast<size_t>(length)), 8);
  TEST_ASSERT_EQ_INT(2, static_cast<int>(saved.size()));
  TEST_ASSERT_TRUE(saved[0].address == "AA:BB:CC:DD:EE:02" &&
                   saved[0].name == "Second" && !saved[0].current);
  TEST_ASSERT_TRUE(saved[1].address == "AA:BB:CC:DD:EE:01" && saved[1].current);
  TEST_ASSERT_TRUE(saved[1].name == "Quote \" and \\ slash");
  /* a search result, as the engine writes devices.json */
  const std::vector<bs::Device> found = bs::devices_from(
      "{\n  \"version\": 1,\n  \"scanned_ms\": 5,\n  \"devices\": [\n"
      "    {\"index\": 0, \"addr\": \"AA:BB:CC:DD:EE:03\", \"name\": \"Buds\", "
      "\"cod\": \"240404\", \"kind\": \"headphones\", \"rssi\": -48},\n"
      "    {\"index\": 1, \"addr\": \"bad\", \"name\": \"x\", \"rssi\": null}\n"
      "  ]\n}\n",
      16);
  TEST_ASSERT_EQ_INT(1, static_cast<int>(found.size()));
  TEST_ASSERT_TRUE(found[0].address == "AA:BB:CC:DD:EE:03" &&
                   found[0].name == "Buds");
  TEST_ASSERT_TRUE(bs::devices_from("not json", 16).empty());
  return 0;
}

/* The two volume buttons: steps of 5 from wherever the headphones' own
 * buttons left it, never past the ends; a command carries plain digits. */
int test_volume_buttons() {
  TEST_ASSERT_EQ_INT(45, bs::volume_step(43, true));
  TEST_ASSERT_EQ_INT(40, bs::volume_step(43, false));
  TEST_ASSERT_EQ_INT(50, bs::volume_step(45, true));
  TEST_ASSERT_EQ_INT(40, bs::volume_step(45, false));
  TEST_ASSERT_EQ_INT(100, bs::volume_step(98, true));
  TEST_ASSERT_EQ_INT(100, bs::volume_step(100, true));
  TEST_ASSERT_EQ_INT(0, bs::volume_step(3, false));
  TEST_ASSERT_EQ_INT(0, bs::volume_step(0, false));
  TEST_ASSERT_EQ_INT(5, bs::volume_step(0, true));
  for (int percent = 0; percent <= 100; ++percent) {
    TEST_ASSERT_TRUE(bs::volume_step(percent, true) % bs::kVolumeStep == 0);
    TEST_ASSERT_TRUE(bs::volume_step(percent, true) >= percent);
    TEST_ASSERT_TRUE(bs::volume_step(percent, false) <= percent);
    TEST_ASSERT_EQ_INT(percent, bs::volume_from_text(std::to_string(percent)));
  }
  TEST_ASSERT_EQ_INT(-1, bs::volume_from_text(""));
  TEST_ASSERT_EQ_INT(-1, bs::volume_from_text("101"));
  TEST_ASSERT_EQ_INT(-1, bs::volume_from_text("-5"));
  TEST_ASSERT_EQ_INT(-1, bs::volume_from_text("5 "));
  TEST_ASSERT_EQ_INT(-1, bs::volume_from_text("1e2"));
  TEST_ASSERT_EQ_INT(-1, bs::volume_from_text("0050"));
  TEST_ASSERT_EQ_INT(-1, bs::volume_from_text("AA:BB:CC:DD:EE:0F"));
  return 0;
}

} // namespace

extern "C" int test_bt_audio_suite(void) {
  int failures = 0;
  failures += onion_test_run("bt_audio.addresses", test_addresses);
  failures += onion_test_run("bt_audio.round_trip", test_round_trip);
  failures += onion_test_run("bt_audio.reply_limit", test_reply_limit);
  failures += onion_test_run("bt_audio.engine_lists", test_engine_lists);
  failures += onion_test_run("bt_audio.volume_buttons", test_volume_buttons);
  return failures;
}
