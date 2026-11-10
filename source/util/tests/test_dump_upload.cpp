/* Host tests for Send app dumps: index.txt lines, what gets sent, header
   values and the relay's replies (dump_upload.hpp). */
#include "test_harness.h"

#include "dump_upload.hpp"

#include <string>
#include <vector>

using namespace onion::dump_upload;

/* the macro keeps a char pointer: hold the string until it is compared */
#define ASSERT_STR(expected, expr)                                             \
  do {                                                                         \
    const std::string held__ = (expr);                                         \
    TEST_ASSERT_STREQ(expected, held__.c_str());                               \
  } while (0)

namespace {

const char *kLine =
    "2026-11-08 21:28:52 app=\"rnps-search (NPXS40015) [8f2c-uuid]\" "
    "file=rnps-search_NPXS40015_11.0.0_21163.hbc version=11.0.0+21163 "
    "rnps=0.70.6-6.61 commit=dea6836b format=hermes container=2765376 "
    "payload@0xb20 size=2762144 sha1=29b4cacf0c20df9781511e7f071b7beca514a05c";

int test_reads_an_index_line() {
  Entry e;
  TEST_ASSERT_TRUE(ParseIndexLine(kLine, &e));
  TEST_ASSERT_STREQ("rnps-search_NPXS40015_11.0.0_21163.hbc", e.file.c_str());
  TEST_ASSERT_STREQ("rnps-search", e.app.c_str());
  TEST_ASSERT_STREQ("NPXS40015", e.title_id.c_str());
  TEST_ASSERT_STREQ("11.0.0+21163", e.version.c_str());
  TEST_ASSERT_STREQ("29b4cacf0c20df9781511e7f071b7beca514a05c", e.sha1.c_str());
  TEST_ASSERT_EQ_U64(2762144u, static_cast<unsigned long long>(e.size));
  return 0;
}

int test_older_and_bad_lines() {
  Entry e;
  /* before manifests: no version, still sent */
  TEST_ASSERT_TRUE(ParseIndexLine(
      "2026-10-01 10:00:00 app=\"rnps-home (NPXS40002) [g]\" "
      "file=rnps-home_NPXS40002_1234.hbc format=hermes container=9 "
      "payload@0x0 size=1234 sha1=29B4CACF0C20DF9781511E7F071B7BECA514A05C",
      &e));
  TEST_ASSERT_STREQ("", e.version.c_str());
  TEST_ASSERT_STREQ("29b4cacf0c20df9781511e7f071b7beca514a05c", e.sha1.c_str());
  /* no sha1: kept, computed later */
  TEST_ASSERT_TRUE(ParseIndexLine("x app=\"? \" file=a.hbc size=5", &e));
  TEST_ASSERT_STREQ("", e.sha1.c_str());
  TEST_ASSERT_STREQ("", e.title_id.c_str());
  /* never a path out of the folder */
  TEST_ASSERT_TRUE(!ParseIndexLine("x app=\"a\" file=../x.hbc size=5", &e));
  TEST_ASSERT_TRUE(!ParseIndexLine("x app=\"a\" file=a/b.hbc size=5", &e));
  TEST_ASSERT_TRUE(!ParseIndexLine("x app=\"a\" file=.hidden size=5", &e));
  TEST_ASSERT_TRUE(!ParseIndexLine("garbage", &e));
  TEST_ASSERT_TRUE(!ParseIndexLine("x app=\"unterminated file=a.hbc", &e));
  /* a file= inside the app text does not count */
  TEST_ASSERT_TRUE(ParseIndexLine("x app=\"a file=evil\" file=good.hbc", &e));
  TEST_ASSERT_STREQ("good.hbc", e.file.c_str());
  const std::vector<Entry> all =
      ParseIndex(std::string(kLine) + "\r\nnoise\n\n" + kLine);
  TEST_ASSERT_EQ_U64(2u, all.size());
  return 0;
}

int test_chooses_what_to_send() {
  std::vector<Entry> entries(5);
  const char *sha[] = {"1111111111111111111111111111111111111111",
                       "2222222222222222222222222222222222222222",
                       "3333333333333333333333333333333333333333",
                       "1111111111111111111111111111111111111111", ""};
  for (int i = 0; i < 5; i++)
    entries[i].sha1 = sha[i];
  const std::set<std::string> have = {sha[1]};
  const std::set<std::string> sent = {sha[2]};
  std::vector<size_t> plan = ToSend(entries, have, sent, 60);
  TEST_ASSERT_EQ_U64(1u, plan.size()); /* the duplicate and "" are skipped */
  TEST_ASSERT_EQ_U64(0u, plan[0]);
  plan = ToSend(entries, {}, {}, 2);
  TEST_ASSERT_EQ_U64(2u, plan.size());
  TEST_ASSERT_EQ_U64(1u, plan[1]);
  TEST_ASSERT_EQ_U64(0u, ToSend(entries, {}, {}, 0).size());
  return 0;
}

int test_header_values_and_names() {
  ASSERT_STR("unknown", HeaderValue(""));
  ASSERT_STR("a__c", HeaderValue("a\r\nc"));
  ASSERT_STR("x", HeaderValue("  x  "));
  ASSERT_STR("caf__", HeaderValue("caf\xc3\xa9"));
  TEST_ASSERT_EQ_U64(120u, HeaderValue(std::string(500, 'a')).size());
  TEST_ASSERT_TRUE(IsFirmwareName("11.40"));
  TEST_ASSERT_TRUE(!IsFirmwareName("unknown"));
  TEST_ASSERT_TRUE(!IsFirmwareName(".."));
  TEST_ASSERT_TRUE(!IsFirmwareName("1/2"));
  return 0;
}

int test_relay_base() {
  ASSERT_STR("https://relay.example",
             RelayBase("https://relay.example/aniketoshen/report"));
  ASSERT_STR("https://relay.example:8443/x",
             RelayBase("https://relay.example:8443/x/aniketoshen/report"));
  ASSERT_STR("https://relay.example", RelayBase("https://relay.example/report"));
  ASSERT_STR("http://h", RelayBase("http://h"));
  ASSERT_STR("", RelayBase(""));
  ASSERT_STR("", RelayBase("ftp://h/aniketoshen/report"));
  return 0;
}

int test_relay_replies() {
  const std::string sha = "29b4cacf0c20df9781511e7f071b7beca514a05c";
  Have have = ParseHave("{\"ok\":true,\"firmware\":\"11.40\",\"complete\":false,"
                        "\"have\":[\"" + sha + "\",\"junk\",5],\"max_gz_bytes\":8388608}");
  TEST_ASSERT_TRUE(have.ok);
  TEST_ASSERT_TRUE(!have.complete);
  TEST_ASSERT_EQ_U64(1u, have.sha1s.size());
  TEST_ASSERT_TRUE(have.sha1s.count(sha) == 1);
  TEST_ASSERT_EQ_U64(8388608u, static_cast<unsigned long long>(have.max_gz_bytes));
  TEST_ASSERT_TRUE(ParseHave("{\"ok\":true,\"complete\":true}").complete);
  TEST_ASSERT_TRUE(!ParseHave("{\"ok\":false}").ok);
  TEST_ASSERT_TRUE(!ParseHave("<html>").ok);
  ASSERT_STR("new", ParseStored("{\"ok\":true,\"stored\":\"new\"}"));
  ASSERT_STR("complete", ParseStored("{\"ok\":true,\"stored\":\"complete\"}"));
  ASSERT_STR("", ParseStored("{\"ok\":true,\"stored\":\"other\"}"));
  ASSERT_STR("", ParseStored("{\"ok\":false,\"stored\":\"new\"}"));
  const std::set<std::string> sent =
      ParseSentList(sha + "\nnot a sha\n" + std::string(40, 'A') + "\r\n");
  TEST_ASSERT_EQ_U64(2u, sent.size());
  TEST_ASSERT_TRUE(sent.count(std::string(40, 'a')) == 1);
  return 0;
}

} // namespace

extern "C" int test_dump_upload_suite(void) {
  int failures = 0;
  failures += onion_test_run("dump_upload.reads_an_index_line", test_reads_an_index_line);
  failures += onion_test_run("dump_upload.older_and_bad_lines", test_older_and_bad_lines);
  failures += onion_test_run("dump_upload.chooses_what_to_send", test_chooses_what_to_send);
  failures += onion_test_run("dump_upload.header_values_and_names",
                             test_header_values_and_names);
  failures += onion_test_run("dump_upload.relay_base", test_relay_base);
  failures += onion_test_run("dump_upload.relay_replies", test_relay_replies);
  return failures;
}
