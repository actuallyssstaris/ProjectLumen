/* Host tests for the DualShock 4 bridge's shared rules
 * (onion/ds4_bridge.hpp): what a sample becomes for a PS5 game, how a
 * dropped controller is bridged over, and what the agent answers to the
 * game's pad calls. */
#include "test_harness.h"

#include <onion/ds4_bridge.hpp>

#include <cstddef>
#include <cstring>

using namespace onion::ds4;

namespace {

PadData Held() {
  PadData pad{};
  pad.buttons = 0x4000; /* Cross */
  pad.lx = 30;
  pad.ly = 128;
  pad.rx = 200;
  pad.ry = 128;
  pad.connected = 1;
  pad.count = 3;
  pad.timestamp = 777;
  return pad;
}

/* What libScePad leaves for a DualShock 4 in a PS5 game. */
PadData NotConnected() {
  PadData pad{};
  pad.lx = pad.ly = pad.rx = pad.ry = 128;
  return pad;
}

int test_identity() {
  TEST_ASSERT_TRUE(IsDualShock4(0x054c, 0x05c4));
  TEST_ASSERT_TRUE(IsDualShock4(0x054c, 0x09cc));
  TEST_ASSERT_TRUE(IsDualShock4(0x054c, 0x0ba0)); /* the USB wireless adaptor */
  TEST_ASSERT_TRUE(!IsDualShock4(0x054c, 0x0ce6)); /* DualSense */
  TEST_ASSERT_TRUE(!IsDualShock4(0x054c, 0x0df2)); /* DualSense Edge */
  TEST_ASSERT_TRUE(!IsDualShock4(0x054c, 0));
  TEST_ASSERT_TRUE(!IsDualShock4(0x045e, 0x05c4));
  TEST_ASSERT_TRUE(IsDualSense(0x054c, 0x0ce6) && IsDualSense(0x054c, 0x0df2));
  TEST_ASSERT_TRUE(!IsDualSense(0x054c, 0x09cc));
  return 0;
}

int test_normalize_touch() {
  PadData pad = Held();
  NormalizeSample(&pad); /* no finger: both marked as not touching */
  TEST_ASSERT_EQ_INT(0x80, pad.touch[0].finger & 0x80);
  TEST_ASSERT_EQ_INT(0x80, pad.touch[1].finger & 0x80);

  pad = Held();
  pad.fingers = 1;
  pad.touch[0] = {100, 471, 5, {}};
  pad.touch[1] = {0, 300, 0x80, {}}; /* not touching: left alone */
  NormalizeSample(&pad);
  TEST_ASSERT_EQ_INT(540, pad.touch[0].y); /* the middle stays the middle */
  TEST_ASSERT_EQ_INT(100, pad.touch[0].x);
  TEST_ASSERT_EQ_INT(5, pad.touch[0].finger);
  TEST_ASSERT_EQ_INT(300, pad.touch[1].y);

  pad.touch[0].y = 0;
  NormalizeSample(&pad);
  TEST_ASSERT_EQ_INT(0, pad.touch[0].y);
  pad.touch[0].y = 941; /* the pad's last line is the last of 1080 */
  NormalizeSample(&pad);
  TEST_ASSERT_EQ_INT(1079, pad.touch[0].y);
  pad.touch[0].y = 1000; /* not a DualShock 4 coordinate: untouched */
  NormalizeSample(&pad);
  TEST_ASSERT_EQ_INT(1000, pad.touch[0].y);
  return 0;
}

int test_normalize_sticks() {
  PadData pad = Held();
  pad.lx = 116;
  pad.ly = 140;
  pad.rx = 115;
  pad.ry = 141;
  NormalizeSample(&pad);
  TEST_ASSERT_EQ_INT(128, pad.lx);
  TEST_ASSERT_EQ_INT(128, pad.ly);
  TEST_ASSERT_EQ_INT(115, pad.rx); /* just outside the resting band */
  TEST_ASSERT_EQ_INT(141, pad.ry);
  TEST_ASSERT_EQ_U64(0x4000, pad.buttons);
  return 0;
}

int test_neutral_sample() {
  PadData out;
  memset(&out, 0xee, sizeof(out));
  NeutralSample(&out, Held());
  TEST_ASSERT_EQ_U64(0, out.buttons);
  TEST_ASSERT_EQ_INT(128, out.lx);
  TEST_ASSERT_EQ_INT(128, out.ry);
  TEST_ASSERT_EQ_INT(0, out.l2);
  TEST_ASSERT_EQ_INT(1, out.connected);
  TEST_ASSERT_EQ_INT(3, out.count); /* the same connection, not a new one */
  TEST_ASSERT_EQ_U64(777, out.timestamp);
  TEST_ASSERT_EQ_INT(0x80, out.touch[0].finger);
  TEST_ASSERT_EQ_INT(0x80, out.touch[1].finger);
  TEST_ASSERT_TRUE(out.quat[3] == 1.0f);
  return 0;
}

int test_drop_grace() {
  uint64_t dropped = 0;
  TEST_ASSERT_TRUE(FeedFor(true, 1000, &dropped) == Feed::Sample);
  TEST_ASSERT_EQ_U64(0, dropped);
  TEST_ASSERT_TRUE(FeedFor(false, 2000, &dropped) == Feed::Neutral);
  TEST_ASSERT_TRUE(FeedFor(false, 2000 + kDropGraceMs - 1, &dropped) ==
                   Feed::Neutral);
  TEST_ASSERT_TRUE(FeedFor(false, 2000 + kDropGraceMs, &dropped) == Feed::None);
  TEST_ASSERT_TRUE(FeedFor(false, 900000, &dropped) == Feed::None);
  /* back again: the next drop gets its whole grace */
  TEST_ASSERT_TRUE(FeedFor(true, 900001, &dropped) == Feed::Sample);
  TEST_ASSERT_TRUE(FeedFor(false, 900002, &dropped) == Feed::Neutral);
  /* a clock that reads 0 still starts the grace */
  dropped = 0;
  TEST_ASSERT_TRUE(FeedFor(false, 0, &dropped) == Feed::Neutral);
  TEST_ASSERT_TRUE(dropped != 0);
  return 0;
}

int test_packet() {
  Packet packet{};
  packet.magic = kPacketMagic;
  packet.version = kPacketVersion;
  packet.size = sizeof(packet);
  packet.user_id = 0x10000001;
  packet.sequence = 1;
  TEST_ASSERT_TRUE(ValidPacket(&packet, sizeof(packet)));
  TEST_ASSERT_TRUE(!ValidPacket(&packet, sizeof(packet) - 1));
  TEST_ASSERT_TRUE(!ValidPacket(&packet, sizeof(packet) + 1));
  Packet bad = packet;
  bad.magic ^= 1;
  TEST_ASSERT_TRUE(!ValidPacket(&bad, sizeof(bad)));
  bad = packet;
  bad.version = 2;
  TEST_ASSERT_TRUE(!ValidPacket(&bad, sizeof(bad)));
  bad = packet;
  bad.user_id = -1;
  TEST_ASSERT_TRUE(!ValidPacket(&bad, sizeof(bad)));
  bad = packet;
  bad.sequence = 0;
  TEST_ASSERT_TRUE(!ValidPacket(&bad, sizeof(bad)));
  return 0;
}

int test_answer_state() {
  const PadData sample = Held();
  bool translated = false;

  /* the game's own record says "not connected": the sample replaces it */
  PadData out = NotConnected();
  TEST_ASSERT_EQ_INT(0, AnswerState(0, &out, sample, &translated));
  TEST_ASSERT_TRUE(translated);
  TEST_ASSERT_TRUE(memcmp(&out, &sample, sizeof(sample)) == 0);

  /* libScePad refused the call: still answered */
  out = NotConnected();
  TEST_ASSERT_EQ_INT(
      0, AnswerState(static_cast<int32_t>(0x80920003), &out, sample, &translated));
  TEST_ASSERT_TRUE(translated && out.connected == 1);

  /* the system has the controller: the game gets libScePad's record */
  out = NotConnected();
  out.buttons = kPadIntercepted;
  const PadData before = out;
  TEST_ASSERT_EQ_INT(0, AnswerState(0, &out, sample, &translated));
  TEST_ASSERT_TRUE(!translated);
  TEST_ASSERT_TRUE(memcmp(&out, &before, sizeof(before)) == 0);
  return 0;
}

int test_answer_queue() {
  const PadData sample = Held();
  bool translated = false;
  uint32_t delivered = 0;

  PadData out[2] = {NotConnected(), NotConnected()};
  TEST_ASSERT_EQ_INT(1, AnswerQueue(0, out, sample, 7, &delivered, &translated));
  TEST_ASSERT_TRUE(translated);
  TEST_ASSERT_EQ_U64(7, delivered);
  TEST_ASSERT_TRUE(memcmp(&out[0], &sample, sizeof(sample)) == 0);

  /* nothing new since: no sample is reported, but out[0] is not left as the
     disconnected record libScePad wrote */
  out[0] = NotConnected();
  TEST_ASSERT_EQ_INT(0, AnswerQueue(1, out, sample, 7, &delivered, &translated));
  TEST_ASSERT_TRUE(!translated);
  TEST_ASSERT_EQ_INT(1, out[0].connected);
  TEST_ASSERT_EQ_U64(0x4000, out[0].buttons);

  /* the source published again */
  TEST_ASSERT_EQ_INT(1, AnswerQueue(0, out, sample, 8, &delivered, &translated));
  TEST_ASSERT_EQ_U64(8, delivered);

  /* the system has the controller: libScePad's samples and count stand */
  out[0] = NotConnected();
  out[0].buttons = kPadIntercepted;
  TEST_ASSERT_EQ_INT(2, AnswerQueue(2, out, sample, 9, &delivered, &translated));
  TEST_ASSERT_TRUE(!translated);
  TEST_ASSERT_EQ_U64(8, delivered);
  TEST_ASSERT_EQ_U64(kPadIntercepted, out[0].buttons);
  return 0;
}

int test_answer_controller_info() {
  uint8_t info[kExtControllerInfoSize];
  uint16_t size[2];
  float density;
  int32_t state[2];

  /* libScePad failed: everything is ours */
  memset(info, 0xcc, sizeof(info));
  TEST_ASSERT_EQ_INT(
      0, AnswerControllerInfo(static_cast<int32_t>(0x80920007), info, 4, false));
  memcpy(&density, info, sizeof(density));
  memcpy(size, info + 4, sizeof(size));
  memcpy(state, info + 12, sizeof(state));
  TEST_ASSERT_TRUE(density == 1.0f);
  TEST_ASSERT_EQ_INT(1920, size[0]);
  TEST_ASSERT_EQ_INT(1080, size[1]);
  TEST_ASSERT_EQ_INT(13, info[8]);
  TEST_ASSERT_EQ_INT(13, info[9]);
  TEST_ASSERT_EQ_INT(1, info[10]);
  TEST_ASSERT_EQ_INT(4, info[11]); /* the sample's connection number */
  TEST_ASSERT_EQ_INT(1, state[0]);
  TEST_ASSERT_EQ_INT(0, state[1]);
  TEST_ASSERT_EQ_INT(0, info[20]);
  TEST_ASSERT_EQ_INT(0, info[27]);
  TEST_ASSERT_EQ_INT(0xcc, info[28]); /* the 28-byte form ends there */

  /* libScePad answered with a usable touch pad: kept, only made connected */
  memset(info, 0, sizeof(info));
  const float native_density = 44.86f;
  const uint16_t native_size[2] = {1920, 1080};
  memcpy(info, &native_density, sizeof(native_density));
  memcpy(info + 4, native_size, sizeof(native_size));
  info[8] = 30;
  info[9] = 31;
  info[10] = 2;
  info[24] = 0x5a;
  TEST_ASSERT_EQ_INT(0, AnswerControllerInfo(0, info, 9, false));
  memcpy(&density, info, sizeof(density));
  memcpy(state, info + 12, sizeof(state));
  TEST_ASSERT_TRUE(density == native_density);
  TEST_ASSERT_EQ_INT(30, info[8]);
  TEST_ASSERT_EQ_INT(31, info[9]);
  TEST_ASSERT_EQ_INT(1, info[10]);
  TEST_ASSERT_EQ_INT(9, info[11]);
  TEST_ASSERT_EQ_INT(1, state[0]);
  TEST_ASSERT_EQ_INT(0x5a, info[24]);

  /* the DualShock 4's own 942 lines: told as 1080, as the samples are */
  const uint16_t ds4_size[2] = {1920, 942};
  memcpy(info + 4, ds4_size, sizeof(ds4_size));
  TEST_ASSERT_EQ_INT(0, AnswerControllerInfo(0, info, 9, false));
  memcpy(size, info + 4, sizeof(size));
  TEST_ASSERT_EQ_INT(1080, size[1]);
  TEST_ASSERT_EQ_INT(13, info[8]);

  /* the extended form: its tail is ours only when libScePad failed */
  memset(info, 0xcc, sizeof(info));
  TEST_ASSERT_EQ_INT(0, AnswerControllerInfo(-1, info, 1, true));
  TEST_ASSERT_EQ_INT(1, info[28]);
  TEST_ASSERT_EQ_INT(0, info[29]);
  TEST_ASSERT_EQ_INT(0, info[47]);
  memset(info, 0xcc, sizeof(info));
  memcpy(info + 4, native_size, sizeof(native_size));
  TEST_ASSERT_EQ_INT(0, AnswerControllerInfo(0, info, 1, true));
  TEST_ASSERT_EQ_INT(0xcc, info[28]);
  TEST_ASSERT_EQ_INT(0xcc, info[47]);
  return 0;
}

/* Any daemon must be able to switch off and retire any agent. */
int test_control_page_head() {
  TEST_ASSERT_EQ_INT(0, offsetof(ControlPage, magic));
  TEST_ASSERT_EQ_INT(8, offsetof(ControlPage, layout));
  TEST_ASSERT_EQ_INT(12, offsetof(ControlPage, page_size));
  TEST_ASSERT_EQ_INT(16, offsetof(ControlPage, wanted));
  TEST_ASSERT_EQ_INT(0, offsetof(ControlPage, read_hooks) % 8);
  return 0;
}

} // namespace

extern "C" int test_ds4_bridge_suite(void) {
  int failures = 0;
  failures += onion_test_run("ds4_identity", test_identity);
  failures += onion_test_run("ds4_normalize_touch", test_normalize_touch);
  failures += onion_test_run("ds4_normalize_sticks", test_normalize_sticks);
  failures += onion_test_run("ds4_neutral_sample", test_neutral_sample);
  failures += onion_test_run("ds4_drop_grace", test_drop_grace);
  failures += onion_test_run("ds4_packet", test_packet);
  failures += onion_test_run("ds4_answer_state", test_answer_state);
  failures += onion_test_run("ds4_answer_queue", test_answer_queue);
  failures += onion_test_run("ds4_answer_controller_info",
                             test_answer_controller_info);
  failures += onion_test_run("ds4_control_page_head", test_control_page_head);
  return failures;
}
