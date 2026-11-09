/* Host tests for the util <-> ShellUI remote bridge frames (remote_protocol). */
#include "test_harness.h"

#include "remote_protocol.hpp"

#include <cstring>
#include <string>

namespace rp = remote_protocol;

namespace {

int test_header_round_trip() {
  uint8_t raw[rp::kHeaderSize];
  TEST_ASSERT_TRUE(rp::encode_header({rp::Type::Reply, rp::kFlagError,
                                      0xA1B2C3D4u, 1234},
                                     raw));
  TEST_ASSERT_MEMEQ("AKRB", raw, 4);
  TEST_ASSERT_EQ_INT(3, raw[4]); /* little-endian type */
  TEST_ASSERT_EQ_INT(0xD4, raw[8]);
  rp::Header h;
  TEST_ASSERT_TRUE(rp::decode_header(raw, h));
  TEST_ASSERT_TRUE(h.type == rp::Type::Reply);
  TEST_ASSERT_EQ_INT(rp::kFlagError, h.flags);
  TEST_ASSERT_EQ_U64(0xA1B2C3D4u, h.id);
  TEST_ASSERT_EQ_U64(1234u, h.len);
  return 0;
}

int test_header_rejects_bad_input() {
  uint8_t raw[rp::kHeaderSize];
  rp::Header h;
  TEST_ASSERT_TRUE(!rp::encode_header({rp::Type::Event, 0, 0,
                                       rp::kMaxPayload + 1},
                                      raw));
  TEST_ASSERT_TRUE(!rp::encode_header({static_cast<rp::Type>(0), 0, 0, 0}, raw));
  TEST_ASSERT_TRUE(rp::encode_header({rp::Type::Ping, 0, 0, rp::kMaxPayload}, raw));
  TEST_ASSERT_TRUE(rp::decode_header(raw, h));

  uint8_t bad[rp::kHeaderSize];
  std::memcpy(bad, raw, sizeof(bad));
  bad[0] = 'X'; /* magic */
  TEST_ASSERT_TRUE(!rp::decode_header(bad, h));
  std::memcpy(bad, raw, sizeof(bad));
  bad[4] = 7; /* unknown type */
  TEST_ASSERT_TRUE(!rp::decode_header(bad, h));
  std::memcpy(bad, raw, sizeof(bad));
  bad[15] = 0xFF; /* length far over the cap: never allocated */
  TEST_ASSERT_TRUE(!rp::decode_header(bad, h));
  TEST_ASSERT_TRUE(!rp::decode_header(nullptr, h));
  return 0;
}

int test_frame() {
  const std::string f = rp::frame(rp::Type::Request, 9, "{\"a\":1}");
  TEST_ASSERT_EQ_U64(rp::kHeaderSize + 7, f.size());
  rp::Header h;
  TEST_ASSERT_TRUE(rp::decode_header(
      reinterpret_cast<const uint8_t *>(f.data()), h));
  TEST_ASSERT_EQ_U64(7u, h.len);
  TEST_ASSERT_STREQ("{\"a\":1}", f.c_str() + rp::kHeaderSize);
  TEST_ASSERT_EQ_U64(rp::kHeaderSize, rp::frame(rp::Type::Pong, 0, {}).size());
  TEST_ASSERT_TRUE(
      rp::frame(rp::Type::Reply, 1, std::string(rp::kMaxPayload + 1, 'x'))
          .empty());
  return 0;
}

int test_names() {
  TEST_ASSERT_TRUE(rp::name_ok("toolbox.page"));
  TEST_ASSERT_TRUE(rp::name_ok("shellui_unavailable"));
  TEST_ASSERT_TRUE(!rp::name_ok(""));
  TEST_ASSERT_TRUE(!rp::name_ok(nullptr));
  TEST_ASSERT_TRUE(!rp::name_ok("Toolbox"));
  TEST_ASSERT_TRUE(!rp::name_ok("a\"b"));
  TEST_ASSERT_TRUE(!rp::name_ok(std::string(49, 'a').c_str()));
  TEST_ASSERT_TRUE(rp::name_ok(std::string(48, 'a').c_str()));
  return 0;
}

int test_request_round_trip() {
  const std::string p =
      rp::request_payload("toolbox.press", "{\"id\":\"x\",\"value\":\"1\"}", 5000);
  std::string op, args;
  int timeout = 0;
  TEST_ASSERT_TRUE(rp::parse_request(p, op, args, timeout));
  TEST_ASSERT_STREQ("toolbox.press", op.c_str());
  TEST_ASSERT_STREQ("{\"id\":\"x\",\"value\":\"1\"}", args.c_str());
  TEST_ASSERT_EQ_INT(5000, timeout);

  TEST_ASSERT_TRUE(rp::parse_request(rp::request_payload("telemetry", "", 0),
                                     op, args, timeout));
  TEST_ASSERT_STREQ("{}", args.c_str());
  TEST_ASSERT_EQ_INT(0, timeout);

  TEST_ASSERT_TRUE(rp::request_payload("bad op", "{}", 1).empty());
  TEST_ASSERT_TRUE(rp::request_payload("ok", "{not json", 1).empty());
  TEST_ASSERT_TRUE(!rp::parse_request("{\"op\":\"x y\"}", op, args, timeout));
  TEST_ASSERT_TRUE(!rp::parse_request("[]", op, args, timeout));
  TEST_ASSERT_TRUE(!rp::parse_request("", op, args, timeout));
  return 0;
}

int test_events_and_errors() {
  std::string event, data;
  TEST_ASSERT_TRUE(rp::parse_event(
      rp::event_payload("changed", "{\"domain\":\"shellmenu\"}"), event, data));
  TEST_ASSERT_STREQ("changed", event.c_str());
  TEST_ASSERT_STREQ("{\"domain\":\"shellmenu\"}", data.c_str());
  TEST_ASSERT_TRUE(rp::event_payload("x\n", "{}").empty());

  /* the harness keeps a pointer: no temporaries in its arguments */
  const std::string good = rp::error_payload("console_only");
  const std::string evil = rp::error_payload("evil\"code");
  const std::string code = rp::error_code("{\"code\":\"console_only\"}");
  const std::string odd = rp::error_code("{\"code\":\"A B\"}");
  const std::string junk = rp::error_code("junk");
  TEST_ASSERT_STREQ("{\"code\":\"console_only\"}", good.c_str());
  TEST_ASSERT_STREQ("{\"code\":\"internal\"}", evil.c_str());
  TEST_ASSERT_STREQ("console_only", code.c_str());
  TEST_ASSERT_STREQ("internal", odd.c_str());
  TEST_ASSERT_STREQ("internal", junk.c_str());
  return 0;
}

} // namespace

extern "C" int test_remote_protocol_suite(void) {
  int failures = 0;
  failures += onion_test_run("remote_protocol.header_round_trip",
                             test_header_round_trip);
  failures += onion_test_run("remote_protocol.header_rejects_bad_input",
                             test_header_rejects_bad_input);
  failures += onion_test_run("remote_protocol.frame", test_frame);
  failures += onion_test_run("remote_protocol.names", test_names);
  failures += onion_test_run("remote_protocol.request_round_trip",
                             test_request_round_trip);
  failures += onion_test_run("remote_protocol.events_and_errors",
                             test_events_and_errors);
  return failures;
}
