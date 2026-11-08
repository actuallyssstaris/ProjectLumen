/* Host tests for x5Guard diagnostics: dedupe, caps, cleaning, report JSON,
   the compact copy util sends. */
#include "test_harness.h"

#include "x5guard/diag_table.hpp"
#include "x5guard_diag_send.hpp"

#include <onion/report.h>
#include <onion_cjson.hpp>

#include <cstdio>
#include <string>

using namespace X5Guard::Diag;
using namespace X5Guard::Diag::Table;

namespace {

int Expect(const std::string &want, const std::string &got) {
  if (want == got)
    return 0;
  fprintf(stderr, "    want '%s'\n    got  '%s'\n", want.c_str(), got.c_str());
  return 1;
}

int test_dedupe() {
  Store store;
  TEST_ASSERT_TRUE(store.Note("OSK", Kind::Method, "A.B/1", true, "", 5) ==
                   Outcome::Hit);
  TEST_ASSERT_TRUE(store.Note("OSK", Kind::Method, "A.B/1", false, "first", 2500) ==
                   Outcome::FirstMiss);
  TEST_ASSERT_TRUE(store.Note("OSK", Kind::Method, "A.B/1", false, "second", 9000) ==
                   Outcome::Miss);
  /* same target, other kind or component: its own key */
  TEST_ASSERT_TRUE(store.Note("OSK", Kind::Field, "A.B/1", false, "", 0) ==
                   Outcome::FirstMiss);
  TEST_ASSERT_TRUE(store.Note("Pad", Kind::Method, "A.B/1", false, "", 0) ==
                   Outcome::FirstMiss);
  TEST_ASSERT_TRUE(store.Hits() == 1);
  TEST_ASSERT_TRUE(store.Misses() == 4);
  TEST_ASSERT_TRUE(store.MissingComponents() == "OSK, Pad");
  const std::string json = store.ReportJson(Context{});
  /* the hit came before the target's first miss: counted on the component */
  TEST_ASSERT_TRUE(json.find("\"what\":\"A.B/1\",\"misses\":2,\"hits\":0,"
                             "\"detail\":\"first\",\"last_detail\":\"second\","
                             "\"first_s\":2}") != std::string::npos);
  return 0;
}

int test_caps() {
  Store store;
  /* hits of targets that never missed take no slot */
  for (size_t i = 0; i < 3 * kMaxKeys; ++i)
    TEST_ASSERT_TRUE(store.Note("H", Kind::Symbol, std::to_string(i), true, "", 0) ==
                     Outcome::Hit);
  for (size_t i = 0; i < kMaxKeys; ++i)
    TEST_ASSERT_TRUE(store.Note("C", Kind::Symbol, std::to_string(i), false, "", 0) ==
                     Outcome::FirstMiss);
  TEST_ASSERT_TRUE(store.Note("C", Kind::Symbol, "new", false, "", 0) ==
                   Outcome::Full);
  TEST_ASSERT_TRUE(store.Note("C", Kind::Symbol, "new2", false, "", 0) ==
                   Outcome::Dropped);
  /* known keys still count past the cap, hits included */
  TEST_ASSERT_TRUE(store.Note("C", Kind::Symbol, "0", true, "", 0) ==
                   Outcome::Hit);
  TEST_ASSERT_TRUE(store.Note("C", Kind::Symbol, "0", false, "", 0) ==
                   Outcome::Miss);
  TEST_ASSERT_TRUE(store.Overflow() == 2);
  TEST_ASSERT_TRUE(store.Hits() == 3 * kMaxKeys + 1);
  TEST_ASSERT_TRUE(store.Misses() == kMaxKeys + 3);

  TEST_ASSERT_TRUE(store.FeatureOff("Font", "no file") == Off::First);
  TEST_ASSERT_TRUE(store.FeatureOff("Font", "no file") == Off::Known);
  TEST_ASSERT_TRUE(store.FeatureOff("Font", "bad glyph") == Off::Added);
  for (size_t i = 0; i < kMaxOffReasons; ++i)
    store.FeatureOff("Font", std::to_string(i));
  TEST_ASSERT_TRUE(store.FeatureOff("Font", "more") == Off::Known);
  return 0;
}

int test_clean() {
  int bad = 0;
  bad += Expect("ab c", Clean("a\nb\x01 c\x7f"));
  bad += Expect("a?b", Clean("a\xff" "b"));
  bad += Expect("\xC3\xA9", Clean("\xC3\xA9"));
  /* a truncated character is not valid UTF-8 */
  bad += Expect("x?", Clean("x\xC3"));
  bad += Expect(std::string(kMaxDetail, 'x'), Clean(std::string(500, 'x')));
  /* the cap never splits a character */
  const std::string cut = Clean("ab\xC3\xA9", 3);
  bad += Expect("ab", cut);
  return bad;
}

int test_json_escape() {
  int bad = 0;
  bad += Expect("\"a\\\"b\\\\c\\u000a\"", JsonString("a\"b\\c\n"));
  bad += Expect("\"\xC3\xA9\"", JsonString("\xC3\xA9"));
  return bad;
}

int test_report_order() {
  Store store;
  store.Note("Zeta", Kind::Method, "z", true, "", 0);
  store.Note("Alpha", Kind::Class, "a", true, "", 0);
  store.Note("Mid", Kind::Pattern, "p2", false, "no \"lea\"", 61000);
  store.Note("Mid", Kind::Class, "c1", false, "", 0);
  store.Note("Mid", Kind::Pattern, "p1", false, "", 0);
  store.FeatureOff("Off", "pattern missing");
  Context context;
  context.hen = "0.04r";
  context.firmware = "13.42";
  context.model = "CFI-1216A";
  context.uptime_s = 90;
  const std::string json = store.ReportJson(context);
  const std::string want =
      "{\"schema\":1,\"hen\":\"0.04r\",\"firmware\":\"13.42\","
      "\"model\":\"CFI-1216A\",\"uptime_s\":90,\"hits\":2,\"misses\":3,"
      "\"overflow\":0,\"components\":["
      "{\"name\":\"Mid\",\"hits\":0,\"misses\":3,\"features_off\":[],\"missing\":["
      "{\"kind\":\"Class\",\"what\":\"c1\",\"misses\":1,\"hits\":0,\"detail\":\"\",\"first_s\":0},"
      "{\"kind\":\"Pattern\",\"what\":\"p1\",\"misses\":1,\"hits\":0,\"detail\":\"\",\"first_s\":0},"
      "{\"kind\":\"Pattern\",\"what\":\"p2\",\"misses\":1,\"hits\":0,"
      "\"detail\":\"no \\\"lea\\\"\",\"first_s\":61}]},"
      "{\"name\":\"Off\",\"hits\":0,\"misses\":0,\"features_off\":[\"pattern missing\"],"
      "\"missing\":[]},"
      "{\"name\":\"Alpha\",\"hits\":1,\"misses\":0,\"features_off\":[],\"missing\":[]},"
      "{\"name\":\"Zeta\",\"hits\":1,\"misses\":0,\"features_off\":[],\"missing\":[]}"
      "]}\n";
  return Expect(want, json);
}

/* What util sends: the summary, then the compact JSON, which parses and fits
   even after the scrub onion_report_write runs over it. */
constexpr size_t kRoom = ONION_REPORT_MAX_BYTES - 288; /* as report_sender.cpp */

int CheckSent(const onion::x5guard_diag::Sent &sent, size_t room) {
  TEST_ASSERT_TRUE(!sent.json.empty());
  TEST_ASSERT_TRUE(sent.summary.size() + sent.json.size() <= room);
  TEST_ASSERT_TRUE(sent.json.find('\n') == std::string::npos);
  TEST_ASSERT_TRUE(static_cast<bool>(onion_cjson::Root(sent.json)));
  /* scrubbed again when written and when sent (with user names) */
  const char *const words[] = {"Mid", "Pad", nullptr};
  std::string text = sent.json;
  for (int pass = 0; pass < 2; ++pass) {
    std::string out(text.size() * 4 + 32, '\0');
    out.resize(onion_report_sanitize(text.data(), text.size(), &out[0],
                                     out.size(), pass ? words : nullptr));
    text = out;
    TEST_ASSERT_TRUE(static_cast<bool>(onion_cjson::Root(text)));
  }
  return 0;
}

int CountMissing(const cJSON *root) {
  int count = 0;
  const cJSON *component = nullptr;
  cJSON_ArrayForEach(component, onion_cjson::item(root, "components"))
    count += cJSON_GetArraySize(onion_cjson::item(component, "missing"));
  return count;
}

int test_sent_small() {
  Store store;
  store.Note("Zeta", Kind::Method, "z", true, "", 0);
  store.Note("Alpha", Kind::Class, "a", true, "", 0);
  store.Note("Mid", Kind::Pattern, "p2", false, "no \"lea\"", 61000);
  store.Note("Mid", Kind::Class, "c1", false, "", 0);
  store.Note("Mid", Kind::Pattern, "p1", false, "", 0);
  store.FeatureOff("Off", "pattern missing");
  Context context;
  context.hen = "0.04r";
  context.firmware = "13.42";
  context.model = "CFI-1216A";
  context.uptime_s = 90;
  const auto sent = onion::x5guard_diag::ForReport(store.ReportJson(context), kRoom);
  int bad = Expect("firmware: 13.42\nx5Guard diagnostics: 3 lookups missing "
                   "in Mid, Off (CFI-1216A).\n",
                   sent.summary);
  bad += CheckSent(sent, kRoom);
  const std::string head =
      "{\"schema\":1,\"hen\":\"0.04r\",\"firmware\":\"13.42\","
      "\"model\":\"CFI-1216A\",\"uptime_s\":90,\"hits\":2,\"misses\":3,"
      "\"overflow\":0,\"compact\":1,\"components\":[{\"name\":\"Mid\"";
  bad += Expect(head, sent.json.substr(0, head.size()));
  const std::string tail =
      "{\"name\":\"Off\",\"hits\":0,\"misses\":0,"
      "\"features_off\":[\"pattern missing\"],\"missing\":[]}],"
      "\"ok\":{\"Alpha\":1,\"Zeta\":1}}";
  bad += Expect(tail, sent.json.substr(sent.json.size() - tail.size()));
  TEST_ASSERT_TRUE(sent.json.find("\"detail\":\"no \\\"lea\\\"\"") != std::string::npos);
  TEST_ASSERT_TRUE(sent.json.find("truncated") == std::string::npos);
  return bad;
}

/* The tester report that came cut: 535 hits over 40 components, 55 misses
   with long details in 6. */
int test_sent_tester_report() {
  Store store;
  const std::string detail(150, 'x'); /* not hex: a long hex run is scrubbed */
  for (int c = 0; c < 40; ++c)
    for (int i = 0; i < 13 + (c < 15 ? 1 : 0); ++i)
      store.Note("Component" + std::to_string(c), Kind::Method,
                 "hit" + std::to_string(i), true, "", 0);
  for (int i = 0; i < 55; ++i)
    store.Note("Component" + std::to_string(i % 6), Kind::Method,
               "Sce.Vsh.Some.Class.Method" + std::to_string(i) + "/2", false,
               detail + "(" + std::to_string(i) + ")", i * 1000);
  store.FeatureOff("Font", "no glyph table");
  Context context;
  context.firmware = "5.50";
  const std::string full = store.ReportJson(context);
  TEST_ASSERT_TRUE(full.size() > kRoom);
  const auto sent = onion::x5guard_diag::ForReport(full, kRoom);
  int bad = CheckSent(sent, kRoom);
  onion_cjson::Root root(sent.json);
  TEST_ASSERT_TRUE(onion_cjson::int_item(root.get(), "hits") == 535);
  TEST_ASSERT_TRUE(onion_cjson::int_item(root.get(), "misses") == 55);
  TEST_ASSERT_TRUE(onion_cjson::int_item(root.get(), "truncated") == 1);
  TEST_ASSERT_TRUE(onion_cjson::int_item(root.get(), "ok_components") == 34);
  TEST_ASSERT_TRUE(cJSON_GetArraySize(onion_cjson::item(root.get(), "components")) == 7);
  /* every missing target is kept, its detail shortened */
  TEST_ASSERT_TRUE(CountMissing(root.get()) == 55);
  TEST_ASSERT_TRUE(onion_cjson::item(root.get(), "dropped_missing") == nullptr);
  TEST_ASSERT_TRUE(sent.json.find("\"detail\":\"" + std::string(48, 'x') + "\"") !=
                   std::string::npos);
  return bad;
}

/* A full table: targets go, the earliest of each component stay. */
int test_sent_full_table() {
  Store store;
  for (size_t i = 0; i < kMaxKeys; ++i)
    store.Note(i % 2 ? "Odd" : "Even", Kind::Symbol, "symbol" + std::to_string(i),
               false, std::string(150, 'x'), int64_t(i) * 1000);
  const auto sent = onion::x5guard_diag::ForReport(store.ReportJson(Context{}), kRoom);
  int bad = CheckSent(sent, kRoom);
  onion_cjson::Root root(sent.json);
  const int kept = CountMissing(root.get());
  TEST_ASSERT_TRUE(kept > 50 && kept < int(kMaxKeys));
  TEST_ASSERT_TRUE(onion_cjson::int_item(root.get(), "dropped_missing") ==
                   int(kMaxKeys) - kept);
  TEST_ASSERT_TRUE(sent.json.find("\"what\":\"symbol0\"") != std::string::npos);
  TEST_ASSERT_TRUE(sent.json.find("\"what\":\"symbol1\"") != std::string::npos);
  TEST_ASSERT_TRUE(sent.json.find("\"what\":\"symbol511\"") == std::string::npos);
  return bad;
}

/* A detail the scrub would break the JSON on (a label at its very end takes
   the closing quote): the detail text goes, the report stays valid. */
int test_sent_scrub_safe() {
  Store store;
  store.Note("Pad", Kind::Field, "f", false, "lookup failed for account:", 0);
  store.Note("Pad", Kind::Field, "g", false, "host=10.0.0.2 port 9", 0);
  const auto sent = onion::x5guard_diag::ForReport(store.ReportJson(Context{}), kRoom);
  int bad = CheckSent(sent, kRoom);
  TEST_ASSERT_TRUE(sent.json.find("10.0.0.2") == std::string::npos);
  onion_cjson::Root root(sent.json);
  TEST_ASSERT_TRUE(CountMissing(root.get()) == 2);
  return bad;
}

int test_sent_unreadable() {
  const auto sent = onion::x5guard_diag::ForReport("{\"schema\":1,\"hen", kRoom);
  TEST_ASSERT_TRUE(sent.json.empty());
  return Expect("x5Guard diagnostics: ? lookups missing.\n", sent.summary);
}

} // namespace

extern "C" int test_x5guard_diag_suite(void) {
  int failures = 0;
  failures += onion_test_run("x5guard_diag.dedupe", test_dedupe);
  failures += onion_test_run("x5guard_diag.caps", test_caps);
  failures += onion_test_run("x5guard_diag.clean", test_clean);
  failures += onion_test_run("x5guard_diag.json_escape", test_json_escape);
  failures += onion_test_run("x5guard_diag.report_order", test_report_order);
  failures += onion_test_run("x5guard_diag.sent_small", test_sent_small);
  failures += onion_test_run("x5guard_diag.sent_tester_report", test_sent_tester_report);
  failures += onion_test_run("x5guard_diag.sent_full_table", test_sent_full_table);
  failures += onion_test_run("x5guard_diag.sent_scrub_safe", test_sent_scrub_safe);
  failures += onion_test_run("x5guard_diag.sent_unreadable", test_sent_unreadable);
  return failures;
}
