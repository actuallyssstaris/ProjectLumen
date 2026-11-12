/* Host tests for the pure parts of the Bluetooth audio engine
 * (source/bt_audio, ported from HearBridge-PS5 by X-F1REBALL-X): the
 * pairing crypto against the published vectors (FIPS-197 C.1, RFC 4493, as
 * the original's tests/test_bt_crypto.c checks them), the SBC encoder's
 * frame shape, the paired headsets file, and the Toolbox's volume: its
 * mapping onto the headset volume and the software gain, and that both are
 * kept per headset. Nothing of the engine is stubbed: the Makefile builds
 * those sources as they are (BT_AUDIO_SRCS). */
#include "test_harness.h"

#include "ctl.h"
#include "hsprefs.h"
#include "paired.h"
#include "sbc.h"
#include "smp_crypto.h"
#include "volume.h"

#include <sys/stat.h>

#include <stdio.h>
#include <string.h>
#include <unistd.h>

static void from_hex(const char *text, uint8_t *out, size_t count) {
  for (size_t i = 0; i < count; ++i) {
    unsigned value = 0;
    sscanf(text + 2 * i, "%2x", &value);
    out[i] = (uint8_t)value;
  }
}

static int test_crypto_vectors(void) {
  uint8_t key[16], block[16], out[16], want[16], message[64];
  from_hex("000102030405060708090a0b0c0d0e0f", key, 16);
  from_hex("00112233445566778899aabbccddeeff", block, 16);
  from_hex("69c4e0d86a7b0430d8cdb78070b4c55a", want, 16);
  smp_e(key, block, out);
  TEST_ASSERT_MEMEQ(want, out, 16);

  from_hex("2b7e151628aed2a6abf7158809cf4f3c", key, 16);
  from_hex("6bc1bee22e409f96e93d7e117393172aae2d8a571e03ac9c9eb76fac45af8e51"
           "30c81c46a35ce411e5fbc1191a0a52eff69f2445df4f9b17ad2b417be66c3710",
           message, 64);
  from_hex("bb1d6929e95937287fa37d129b756746", want, 16);
  smp_cmac(key, message, 0, out);
  TEST_ASSERT_MEMEQ(want, out, 16);
  from_hex("dfa66747de9ae63030ca32611497c827", want, 16);
  smp_cmac(key, message, 40, out);
  TEST_ASSERT_MEMEQ(want, out, 16);
  from_hex("51f0bebf7e3b9d92fc49741779363cfe", want, 16);
  smp_cmac(key, message, 64, out);
  TEST_ASSERT_MEMEQ(want, out, 16);
  return 0;
}

/* 48 kHz joint stereo, 16 blocks, 8 subbands, bitpool 53: what most
 * headsets take. A frame starts with the SBC syncword and has the length
 * the packer counts on. */
static int test_sbc_frame(void) {
  sbc_config config;
  int16_t pcm[2 * 128];
  unsigned char frame[512];
  memset(&config, 0, sizeof config);
  config.sample_rate = 48000;
  config.channels = 2;
  config.bitpool = 53;
  config.joint_stereo = 1;
  sbc_encoder *encoder = sbc_encoder_open(&config);
  TEST_ASSERT_TRUE(encoder != NULL);
  TEST_ASSERT_EQ_INT(128, sbc_encoder_frame_samples(encoder));
  for (int i = 0; i < 128; ++i)
    pcm[2 * i] = pcm[2 * i + 1] = (int16_t)((i % 48 - 24) * 500);
  const int bytes = sbc_encoder_encode(encoder, pcm, 128, frame, sizeof frame);
  TEST_ASSERT_EQ_INT((int)sbc_encoder_frame_bytes(encoder), bytes);
  TEST_ASSERT_EQ_INT(0x9C, frame[0]);
  TEST_ASSERT_EQ_INT(53, frame[2]);
  /* a lower bitpool shortens the next frame */
  TEST_ASSERT_EQ_INT(30, sbc_encoder_set_bitpool(encoder, 30));
  TEST_ASSERT_TRUE(sbc_encoder_encode(encoder, pcm, 128, frame, sizeof frame) <
                   bytes);
  sbc_encoder_close(encoder);
  return 0;
}

/* Saved, loaded again, newest first; a forgotten one is gone. */
static int test_paired_file(void) {
  char path[512];
  headset_ini list[PAIRED_MAX], loaded[PAIRED_MAX], device;
  int count = 0;
  snprintf(path, sizeof path, "%s/bt_audio_paired_test.ini", ONION_DATA_ROOT);
  memset(list, 0, sizeof list);
  memset(&device, 0, sizeof device);
  TEST_ASSERT_TRUE(headset_parse_addr("AA:BB:CC:DD:EE:01", device.addr));
  snprintf(device.name, sizeof device.name, "First");
  memset(device.link_key, 0x11, sizeof device.link_key);
  device.ok = device.have_addr = 1;
  paired_put(list, &count, PAIRED_MAX, &device);
  TEST_ASSERT_TRUE(headset_parse_addr("AA:BB:CC:DD:EE:02", device.addr));
  snprintf(device.name, sizeof device.name, "Second");
  paired_put(list, &count, PAIRED_MAX, &device);
  TEST_ASSERT_EQ_INT(2, count);
  TEST_ASSERT_TRUE(paired_save(path, list, count));
  TEST_ASSERT_EQ_INT(2, paired_load(path, loaded, PAIRED_MAX));
  TEST_ASSERT_STREQ("Second", loaded[0].name);
  TEST_ASSERT_MEMEQ(list[1].link_key, loaded[1].link_key, 16);
  TEST_ASSERT_TRUE(paired_drop(loaded, &count, device.addr));
  TEST_ASSERT_EQ_INT(1, count);
  TEST_ASSERT_STREQ("First", loaded[0].name);
  TEST_ASSERT_TRUE(!headset_parse_addr("AA:BB:CC:DD:EE", device.addr));
  unlink(path);
  return 0;
}

/* Percent there and back on both ways, and what the listener hears: silence
 * at 0, the headset's starting loudness at 100, never louder for less. */
static int test_volume_mapping(void) {
  int last_absolute = -1, last_software = -1;
  TEST_ASSERT_EQ_INT(0, bta_volume_from_percent(0));
  TEST_ASSERT_EQ_INT(64, bta_volume_from_percent(50));
  TEST_ASSERT_EQ_INT(127, bta_volume_from_percent(100));
  TEST_ASSERT_EQ_INT(127, bta_volume_from_percent(250));
  TEST_ASSERT_EQ_INT(0, bta_volume_from_percent(-5));
  TEST_ASSERT_EQ_INT(-1, bta_volume_percent(-1));
  TEST_ASSERT_EQ_INT(100, bta_volume_percent(200));
  TEST_ASSERT_EQ_INT(BTA_PREFS_GAIN_DEFAULT, bta_gain_from_percent(100));
  TEST_ASSERT_EQ_INT(0, bta_gain_from_percent(0));
  TEST_ASSERT_EQ_INT(100, bta_gain_percent(500)); /* a gain from before the Toolbox */
  TEST_ASSERT_EQ_INT(0, bta_gain_percent(-1));
  for (int percent = 0; percent <= 100; ++percent) {
    const int absolute = bta_volume_from_percent(percent);
    const int software = bta_gain_from_percent(percent);
    TEST_ASSERT_EQ_INT(percent, bta_volume_percent(absolute));
    TEST_ASSERT_EQ_INT(percent, bta_gain_percent(software));
    /* the headset's volume scales the gain it starts with; the software
       way moves that gain itself */
    const int heard_absolute =
        ctl_effective_gain_milli(BTA_PREFS_GAIN_DEFAULT, 0, absolute);
    const int heard_software = ctl_effective_gain_milli(software, 0, -1);
    TEST_ASSERT_TRUE(heard_absolute >= last_absolute);
    TEST_ASSERT_TRUE(heard_software >= last_software);
    last_absolute = heard_absolute;
    last_software = heard_software;
  }
  TEST_ASSERT_EQ_INT(0, ctl_effective_gain_milli(bta_gain_from_percent(0), 0, -1));
  TEST_ASSERT_EQ_INT(0, ctl_effective_gain_milli(BTA_PREFS_GAIN_DEFAULT, 0,
                                                 bta_volume_from_percent(0)));
  TEST_ASSERT_EQ_INT(last_software, last_absolute); /* 100 % is the same both ways */
  return 0;
}

/* Absolute volume as soon as the headset says so; software gain only once a
 * headset had its time to say it; nothing to show before that. */
static int test_volume_mode(void) {
  TEST_ASSERT_EQ_INT(BTA_VOLUME_UNKNOWN, bta_volume_mode(0, 0));
  TEST_ASSERT_EQ_INT(BTA_VOLUME_UNKNOWN, bta_volume_mode(1 | 4, 500));
  TEST_ASSERT_EQ_INT(BTA_VOLUME_SOFTWARE,
                     bta_volume_mode(1 | 4, BTA_VOLUME_SETTLE_FRAMES));
  TEST_ASSERT_EQ_INT(BTA_VOLUME_ABSOLUTE, bta_volume_mode(BTA_AVRCP_ABSOLUTE, 0));
  TEST_ASSERT_EQ_INT(BTA_VOLUME_ABSOLUTE,
                     bta_volume_mode(BTA_AVRCP_RENDERS, 90000));
  TEST_ASSERT_EQ_INT(-1, bta_volume_now(BTA_VOLUME_UNKNOWN, 64, 250));
  TEST_ASSERT_EQ_INT(50, bta_volume_now(BTA_VOLUME_ABSOLUTE, 64, 250));
  TEST_ASSERT_EQ_INT(-1, bta_volume_now(BTA_VOLUME_ABSOLUTE, -1, 250));
  TEST_ASSERT_EQ_INT(100, bta_volume_now(BTA_VOLUME_SOFTWARE, -1, 250));
  TEST_ASSERT_EQ_INT(40, bta_volume_now(BTA_VOLUME_SOFTWARE, 64, 100));
  return 0;
}

/* Each headset keeps its own volume, on both ways, across a reload. */
static int test_volume_kept_per_headset(void) {
  char dir[512];
  const unsigned char first[6] = {0x01, 0xEE, 0xDD, 0xCC, 0xBB, 0xAA};
  const unsigned char second[6] = {0x02, 0xEE, 0xDD, 0xCC, 0xBB, 0xAA};
  bta_prefs prefs, loaded;
  snprintf(dir, sizeof dir, "%s/bt_audio_prefs_test", ONION_DATA_ROOT);
  mkdir(dir, 0755);
  /* a headset with absolute volume, set to 35 % */
  bta_prefs_default(&prefs);
  prefs.hs_vol = bta_volume_from_percent(35);
  TEST_ASSERT_TRUE(bta_prefs_save(dir, first, &prefs));
  /* one without, set to 60 % of the software gain */
  bta_prefs_default(&prefs);
  prefs.gain_pct = bta_gain_from_percent(60);
  prefs.gain_user = 1;
  TEST_ASSERT_TRUE(bta_prefs_save(dir, second, &prefs));

  bta_prefs_default(&loaded);
  TEST_ASSERT_TRUE(bta_prefs_load(dir, first, &loaded));
  TEST_ASSERT_EQ_INT(35, bta_volume_percent(bta_prefs_hs_volume(&loaded)));
  TEST_ASSERT_EQ_INT(100, bta_gain_percent(bta_prefs_gain(&loaded)));
  bta_prefs_default(&loaded);
  TEST_ASSERT_TRUE(bta_prefs_load(dir, second, &loaded));
  TEST_ASSERT_EQ_INT(60, bta_gain_percent(bta_prefs_gain(&loaded)));
  TEST_ASSERT_EQ_INT(-1, loaded.hs_vol); /* never set: the engine's 50 % on connect */
  /* a headset nobody set anything for starts at the defaults */
  bta_prefs_default(&loaded);
  loaded.hs_vol = -1;
  {
    const unsigned char third[6] = {0x03, 0xEE, 0xDD, 0xCC, 0xBB, 0xAA};
    char path[600];
    TEST_ASSERT_TRUE(!bta_prefs_load(dir, third, &loaded));
    TEST_ASSERT_EQ_INT(100, bta_gain_percent(bta_prefs_gain(&loaded)));
    bta_prefs_path(dir, first, path, (int)sizeof path);
    unlink(path);
    bta_prefs_path(dir, second, path, (int)sizeof path);
    unlink(path);
  }
  rmdir(dir);
  return 0;
}

int test_bt_audio_engine_suite(void) {
  int failures = 0;
  failures += onion_test_run("bt_audio.crypto_vectors", test_crypto_vectors);
  failures += onion_test_run("bt_audio.sbc_frame", test_sbc_frame);
  failures += onion_test_run("bt_audio.paired_file", test_paired_file);
  failures += onion_test_run("bt_audio.volume_mapping", test_volume_mapping);
  failures += onion_test_run("bt_audio.volume_mode", test_volume_mode);
  failures += onion_test_run("bt_audio.volume_kept_per_headset",
                             test_volume_kept_per_headset);
  return failures;
}
