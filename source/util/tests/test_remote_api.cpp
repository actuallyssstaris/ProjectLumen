/* Host tests for the remote control API's payload rules (connect/payload_rules). */
#include "test_harness.h"

#include "connect/payload_rules.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace {

namespace rules = web::payload_rules;

int test_ids() {
  TEST_ASSERT_TRUE(rules::valid_id("p0123456789abcdef"));
  TEST_ASSERT_TRUE(!rules::valid_id("p0123456789ABCDEF")); /* lower case only */
  TEST_ASSERT_TRUE(!rules::valid_id("p0123456789abcde"));
  TEST_ASSERT_TRUE(!rules::valid_id("p0123456789abcdef0"));
  TEST_ASSERT_TRUE(!rules::valid_id("q0123456789abcdef"));
  TEST_ASSERT_TRUE(!rules::valid_id("p0123456789abcdeg"));
  TEST_ASSERT_TRUE(!rules::valid_id("../../etc/passwd"));
  TEST_ASSERT_TRUE(!rules::valid_id(""));
  /* The identity every HEN part computes is accepted. */
  char id[ONION_PAYLOAD_IDENTITY_SIZE];
  TEST_ASSERT_TRUE(onion_payload_identity_from_path(
      "/data/lumen/payloads/ftpsrv.elf", id, sizeof(id)));
  TEST_ASSERT_TRUE(rules::valid_id(id));
  return 0;
}

int test_priorities() {
  TEST_ASSERT_EQ_INT(999, rules::priority_for_rank(0));
  TEST_ASSERT_EQ_INT(989, rules::priority_for_rank(1));
  TEST_ASSERT_EQ_INT(9, rules::priority_for_rank(99));
  TEST_ASSERT_EQ_INT(0, rules::priority_for_rank(100));
  TEST_ASSERT_EQ_INT(0, rules::priority_for_rank(5000));
  /* Enabling puts the payload last; a re-enable does not duplicate it. */
  const std::vector<std::string> now = {"a", "b", "c"};
  TEST_ASSERT_TRUE((rules::order_with(now, "d") ==
                    std::vector<std::string>{"a", "b", "c", "d"}));
  TEST_ASSERT_TRUE((rules::order_with(now, "a") ==
                    std::vector<std::string>{"b", "c", "a"}));
  return 0;
}

int test_order() {
  const std::vector<std::string> enabled = {"a", "b", "c"};
  TEST_ASSERT_TRUE(rules::valid_order({"c", "a", "b"}, enabled));
  TEST_ASSERT_TRUE(rules::valid_order({}, {}));
  TEST_ASSERT_TRUE(!rules::valid_order({"a", "b"}, enabled));          /* missing */
  TEST_ASSERT_TRUE(!rules::valid_order({"a", "b", "c", "d"}, enabled)); /* extra */
  TEST_ASSERT_TRUE(!rules::valid_order({"a", "a", "b"}, enabled));      /* twice */
  TEST_ASSERT_TRUE(!rules::valid_order({"a", "b", "x"}, enabled));      /* unknown */
  return 0;
}

int test_delay() {
  TEST_ASSERT_TRUE(rules::valid_delay(0));
  TEST_ASSERT_TRUE(rules::valid_delay(15));
  TEST_ASSERT_TRUE(rules::valid_delay(300));
  TEST_ASSERT_TRUE(!rules::valid_delay(301));
  TEST_ASSERT_TRUE(!rules::valid_delay(-1));
  return 0;
}

int test_upload_names() {
  TEST_ASSERT_TRUE(rules::upload_name("ftpsrv.elf") == "ftpsrv.elf");
  TEST_ASSERT_TRUE(rules::upload_name("My%20Payload%201.0.ELF") == "my-payload-1-0.elf");
  TEST_ASSERT_TRUE(rules::upload_name("C:\\Users\\me\\x.elf") == "x.elf");
  TEST_ASSERT_TRUE(rules::upload_name("..%2F..%2Fx.elf") == "x.elf");
  TEST_ASSERT_TRUE(rules::upload_name("kstuff.elf") == "kstuff.elf");
  TEST_ASSERT_TRUE(rules::upload_name("").empty());
  TEST_ASSERT_TRUE(rules::upload_name(".elf").empty());
  TEST_ASSERT_TRUE(rules::upload_name("%20.elf").empty());
  TEST_ASSERT_TRUE(rules::upload_name("payload.bin").empty());
  TEST_ASSERT_TRUE(rules::upload_name("Trainer.plugin") == "trainer.plugin");
  TEST_ASSERT_TRUE(rules::upload_name(".plugin").empty());
  TEST_ASSERT_TRUE(rules::upload_name("elfldr.elf").empty());
  TEST_ASSERT_TRUE(rules::upload_name("ps5-ELFLDR-v2.elf").empty());
  TEST_ASSERT_TRUE(rules::upload_name("p0123456789abcdef.elf").empty()); /* staging */
  TEST_ASSERT_TRUE(rules::upload_name(std::string(300, 'a') + ".elf").empty());
  return 0;
}

std::vector<uint8_t> elf_header(uint8_t cls, uint8_t data, uint16_t machine) {
  std::vector<uint8_t> h(64, 0);
  h[0] = 0x7f, h[1] = 'E', h[2] = 'L', h[3] = 'F', h[4] = cls, h[5] = data;
  h[18] = machine & 0xff, h[19] = machine >> 8;
  return h;
}

int test_elf_header() {
  auto good = elf_header(2, 1, 0x3E);
  TEST_ASSERT_TRUE(rules::elf_header_error(good.data(), good.size()) == nullptr);
  TEST_ASSERT_TRUE(rules::elf_header_error(good.data(), rules::kHeaderBytes) == nullptr);
  TEST_ASSERT_STREQ("not_elf64", rules::elf_header_error(good.data(), 19));
  auto elf32 = elf_header(1, 1, 0x3E);
  TEST_ASSERT_STREQ("not_elf64", rules::elf_header_error(elf32.data(), elf32.size()));
  auto big_endian = elf_header(2, 2, 0x3E);
  TEST_ASSERT_STREQ("not_elf64",
                    rules::elf_header_error(big_endian.data(), big_endian.size()));
  auto arm = elf_header(2, 1, 0xB7);
  TEST_ASSERT_STREQ("not_x86_64", rules::elf_header_error(arm.data(), arm.size()));
  const std::string text = "MZ this is not an elf at all...";
  TEST_ASSERT_STREQ("not_elf64",
                    rules::elf_header_error(
                        reinterpret_cast<const uint8_t *>(text.data()), text.size()));
  return 0;
}

int test_tag_scanner() {
  const std::string tag = "Lumen version=";
  rules::TagScanner whole(tag);
  const std::string blob = std::string(1000, 'x') + tag + "0.04t;";
  TEST_ASSERT_TRUE(whole.feed(blob.data(), blob.size()));
  /* Split across pieces at every position, one byte at a time too. */
  for (size_t cut = 1; cut < tag.size(); ++cut) {
    rules::TagScanner split(tag);
    const std::string a = "abc" + tag.substr(0, cut), b = tag.substr(cut) + "def";
    TEST_ASSERT_TRUE(!split.feed(a.data(), a.size()));
    TEST_ASSERT_TRUE(split.feed(b.data(), b.size()));
  }
  rules::TagScanner bytes(tag);
  for (const char c : blob)
    bytes.feed(&c, 1);
  TEST_ASSERT_TRUE(bytes.found());
  rules::TagScanner none(tag);
  const std::string near = "Lumen versio=Lumen version";
  TEST_ASSERT_TRUE(!none.feed(near.data(), near.size()));
  return 0;
}

int test_tail_offset() {
  TEST_ASSERT_EQ_U64(0, rules::tail_offset(100, 1000));
  TEST_ASSERT_EQ_U64(0, rules::tail_offset(1000, 1000));
  TEST_ASSERT_EQ_U64(24, rules::tail_offset(1024, 1000));
  return 0;
}

/* POST /sprx: names and folders as the daemon's plugin folders take them. */
int test_module_upload() {
  TEST_ASSERT_TRUE(rules::module_name("menu.sprx") == "menu.sprx");
  TEST_ASSERT_TRUE(rules::module_name("Game%20Patch.PRX") == "Game Patch.PRX");
  TEST_ASSERT_TRUE(rules::module_name("C%3A%5Cmods%5Cfps.sprx") == "fps.sprx");
  TEST_ASSERT_TRUE(rules::module_name("..%2F..%2Fx.sprx") == "x.sprx");
  TEST_ASSERT_TRUE(rules::module_name("plugin.elf") == "plugin.elf"); /* started beside the game */
  TEST_ASSERT_TRUE(rules::module_name("elfldr.elf").empty());
  TEST_ASSERT_TRUE(rules::module_name("my-ELFLDR.ELF").empty());
  TEST_ASSERT_EQ_U64(rules::kMaxModule, rules::module_max_size("menu.sprx"));
  TEST_ASSERT_EQ_U64(rules::kMaxUpload, rules::module_max_size("fps.ELF"));
  TEST_ASSERT_TRUE(rules::module_name("notes.txt").empty());
  TEST_ASSERT_TRUE(rules::module_name(".hidden.sprx").empty());
  TEST_ASSERT_TRUE(rules::module_name("a%3Db.sprx").empty()); /* '=' breaks config.ini */
  TEST_ASSERT_TRUE(rules::module_name("a%00.sprx").empty());
  TEST_ASSERT_TRUE(rules::module_name(std::string(130, 'a') + ".sprx").empty());
  TEST_ASSERT_TRUE(rules::module_name("").empty());

  TEST_ASSERT_TRUE(rules::title_folder("") == "all");
  TEST_ASSERT_TRUE(rules::title_folder("all") == "all");
  TEST_ASSERT_TRUE(rules::title_folder("ALL") == "all");
  TEST_ASSERT_TRUE(rules::title_folder("ppsa01234") == "PPSA01234");
  TEST_ASSERT_TRUE(rules::title_folder("CUSA00001") == "CUSA00001");
  TEST_ASSERT_TRUE(rules::title_folder("PPSA0123").empty());
  TEST_ASSERT_TRUE(rules::title_folder("../PPSA01").empty());
  TEST_ASSERT_TRUE(rules::title_folder("PPSA0123/").empty());
  TEST_ASSERT_TRUE(rules::title_folder("LAPY20009") == "LAPY20009"); /* homebrew */
  TEST_ASSERT_TRUE(rules::title_folder("PPSA0123A").empty());       /* 4 letters + 5 digits only */
  TEST_ASSERT_TRUE(rules::title_folder("1PSA01234").empty());
  TEST_ASSERT_TRUE(rules::title_folder("NPXS20001").empty());       /* system titles */
  TEST_ASSERT_TRUE(rules::title_folder("PPSA012345").empty());
  TEST_ASSERT_TRUE(rules::title_folder("..").empty());
  TEST_ASSERT_TRUE(rules::title_folder(" all").empty());
  return 0;
}

} // namespace

extern "C" int test_remote_api_suite(void) {
  int failures = 0;
  failures += onion_test_run("remote_api.ids", test_ids);
  failures += onion_test_run("remote_api.priorities", test_priorities);
  failures += onion_test_run("remote_api.order", test_order);
  failures += onion_test_run("remote_api.delay", test_delay);
  failures += onion_test_run("remote_api.upload_names", test_upload_names);
  failures += onion_test_run("remote_api.elf_header", test_elf_header);
  failures += onion_test_run("remote_api.tag_scanner", test_tag_scanner);
  failures += onion_test_run("remote_api.tail_offset", test_tail_offset);
  failures += onion_test_run("remote_api.module_upload", test_module_upload);
  return failures;
}
