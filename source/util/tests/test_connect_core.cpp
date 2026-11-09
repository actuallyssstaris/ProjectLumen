/* Host tests for Connect from PC & Phone's pure core (shellui/connect_core). */
#include "test_harness.h"

#include "connect_core.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace {

/* Pixels of a PNG from Png::Encode (stored deflate blocks, one IDAT). */
std::vector<uint8_t> raw_rows(const std::vector<uint8_t> &png) {
  std::vector<uint8_t> raw;
  const size_t idat = 8 + 25; /* magic + IHDR chunk */
  if (png.size() < idat + 10 || std::string(png.begin() + idat + 4,
                                            png.begin() + idat + 8) != "IDAT")
    return raw;
  size_t at = idat + 8 + 2; /* chunk length + type, zlib header */
  for (bool last = false; !last && at + 5 <= png.size();) {
    last = png[at] & 1;
    const size_t len = png[at + 1] | (png[at + 2] << 8);
    at += 5;
    if (at + len > png.size())
      return {};
    raw.insert(raw.end(), png.begin() + at, png.begin() + at + len);
    at += len;
  }
  return raw;
}

bool dark(const std::vector<uint8_t> &raw, int side, int x, int y) {
  const uint8_t *p = &raw[static_cast<size_t>(y) * (side * 4 + 1) + 1 + x * 4];
  return p[0] == 0 && p[1] == 0 && p[2] == 0 && p[3] == 255;
}

int test_ports() {
  TEST_ASSERT_TRUE(connect_port_allowed(8080));
  TEST_ASSERT_TRUE(connect_port_allowed(1024));
  TEST_ASSERT_TRUE(connect_port_allowed(65535));
  TEST_ASSERT_TRUE(!(connect_port_allowed(80)));
  TEST_ASSERT_TRUE(!(connect_port_allowed(1023)));
  TEST_ASSERT_TRUE(!(connect_port_allowed(65536)));
  TEST_ASSERT_TRUE(!(connect_port_allowed(-8080)));
  for (long own : {9020L, 9021L, 9047L, 9048L})
    TEST_ASSERT_TRUE(!(connect_port_allowed(own)));
  return 0;
}

int test_url_and_name() {
  const std::string url = connect_url("192.168.0.104", 8080);
  const std::string name = connect_qr_name("192.168.0.104", 8080);
  TEST_ASSERT_STREQ("http://192.168.0.104:8080/", url.c_str());
  TEST_ASSERT_STREQ("qr_192.168.0.104_8080.png", name.c_str());
  /* with an mDNS host name the card shows <host>.local */
  const std::string bare = connect_address("", "192.168.0.104");
  TEST_ASSERT_STREQ("192.168.0.104", bare.c_str());
  const std::string local = connect_address("ps5-living-room", "192.168.0.104");
  TEST_ASSERT_STREQ("ps5-living-room.local", local.c_str());
  const std::string local_url = connect_url(local, 5055);
  TEST_ASSERT_STREQ("http://ps5-living-room.local:5055/", local_url.c_str());
  const std::string local_qr = connect_qr_name(local, 5055);
  TEST_ASSERT_STREQ("qr_ps5-living-room.local_5055.png", local_qr.c_str());
  return 0;
}

int test_hostname() {
  TEST_ASSERT_TRUE(connect_hostname_valid(""));
  TEST_ASSERT_TRUE(connect_hostname_valid("a"));
  TEST_ASSERT_TRUE(connect_hostname_valid("ps5-living-room-2"));
  TEST_ASSERT_TRUE(connect_hostname_valid(std::string(40, 'z')));
  TEST_ASSERT_TRUE(!connect_hostname_valid(std::string(41, 'z')));
  TEST_ASSERT_TRUE(!connect_hostname_valid("-ps5"));
  TEST_ASSERT_TRUE(!connect_hostname_valid("ps5-"));
  TEST_ASSERT_TRUE(!connect_hostname_valid("-"));
  TEST_ASSERT_TRUE(!connect_hostname_valid("PS5"));
  TEST_ASSERT_TRUE(!connect_hostname_valid("ps5.local"));
  TEST_ASSERT_TRUE(!connect_hostname_valid("ps5 room"));
  TEST_ASSERT_TRUE(!connect_hostname_valid("ps5_room"));
  return 0;
}

int test_qr_picture() {
  int side = -1;
  const std::vector<uint8_t> png =
      connect_qr_png("http://192.168.0.104:8080/", 8, &side);
  TEST_ASSERT_TRUE(side == 232 || side == 264); /* version 2 or 3, 2-module quiet zone */
  TEST_ASSERT_EQ_INT(0x89, png[0]);
  TEST_ASSERT_EQ_INT(side, (png[16] << 24) | (png[17] << 16) |
                               (png[18] << 8) | png[19]);
  const std::vector<uint8_t> raw = raw_rows(png);
  TEST_ASSERT_EQ_INT(side * (side * 4 + 1), static_cast<int>(raw.size()));
  /* quiet zone white; top-left finder (rounded): dark ring, light ring,
     dark centre, light separator after it */
  TEST_ASSERT_TRUE(!(dark(raw, side, 0, 0)));
  TEST_ASSERT_TRUE(!(dark(raw, side, 15, 44)));
  TEST_ASSERT_TRUE(dark(raw, side, 16 + 4, 44));
  TEST_ASSERT_TRUE(!(dark(raw, side, 28, 28)));
  TEST_ASSERT_TRUE(dark(raw, side, 44, 44));
  TEST_ASSERT_TRUE(dark(raw, side, 44, 16 + 4));
  TEST_ASSERT_TRUE(!dark(raw, side, 16 + 7 * 8 + 4, 44)); /* separator */
  return 0;
}

int test_qr_look() {
  /* a 4x4 red logo: the middle of the code is red-ish, not a module */
  std::vector<uint8_t> logo(4 * 4 * 4);
  for (size_t i = 0; i < logo.size(); i += 4) {
    logo[i] = 255;
    logo[i + 3] = 255;
  }
  QrLook look;
  look.from = 0x0050C0;
  look.to = 0x001030;
  look.logo_rgba = logo.data();
  look.logo_side = 4;
  int side = -1;
  const std::vector<uint8_t> png =
      connect_qr_png("http://192.168.0.104:5055/", look, &side);
  TEST_ASSERT_TRUE(side > 0 && side <= 296);
  look.max_side = 312; /* the card's plate: the code fills it */
  int plate = -1;
  (void)connect_qr_png("http://192.168.0.104:5055/", look, &plate);
  TEST_ASSERT_TRUE(plate > 280 && plate <= 312);
  look.quiet = 1; /* the card: the picture is the plate, corners see-through */
  look.corner = 12;
  int card = -1;
  const std::vector<uint8_t> card_png =
      connect_qr_png("http://192.168.0.104:5055/", look, &card);
  TEST_ASSERT_TRUE(card > 250 && card <= 312);
  const std::vector<uint8_t> card_raw = raw_rows(card_png);
  const auto alpha = [&](int x, int y) {
    return card_raw[static_cast<size_t>(y) * (card * 4 + 1) + 1 + x * 4 + 3];
  };
  TEST_ASSERT_EQ_INT(0, alpha(0, 0));
  TEST_ASSERT_EQ_INT(0, alpha(card - 1, card - 1));
  TEST_ASSERT_EQ_INT(255, alpha(card / 2, 0));
  TEST_ASSERT_EQ_INT(255, alpha(12, 12));
  const std::vector<uint8_t> raw = raw_rows(png);
  const uint8_t *mid = &raw[static_cast<size_t>(side / 2) * (side * 4 + 1) + 1 +
                            (side / 2) * 4];
  TEST_ASSERT_TRUE(mid[0] > 200 && mid[1] < 60 && mid[2] < 60);
  TEST_ASSERT_EQ_INT(0x000000, static_cast<int>(connect_qr_ink(0x000000)));
  TEST_ASSERT_EQ_INT(0x0080FF, static_cast<int>(connect_qr_ink(0x0080FF)));
  const uint32_t yellow = connect_qr_ink(0xFFFF00);
  TEST_ASSERT_TRUE(((yellow >> 16) & 0xff) < 160); /* darkened for contrast */

  /* the longest .local address (40-letter name, conflict suffix, 5-digit
     port) still fits the card's plate with the logo */
  look.from = 0x000000;
  look.to = 0x000000;
  const std::string longest =
      connect_url(connect_address(std::string(40, 'a') + "-9", "10.0.0.1"), 65535);
  int long_side = -1;
  const std::vector<uint8_t> long_png = connect_qr_png(longest, look, &long_side);
  TEST_ASSERT_TRUE(!long_png.empty());
  TEST_ASSERT_TRUE(long_side > 250 && long_side <= 312);
  return 0;
}

int test_qr_refuses_bad_input() {
  int side = -1;
  TEST_ASSERT_TRUE(connect_qr_png("", 8, &side).empty());
  TEST_ASSERT_EQ_INT(0, side);
  TEST_ASSERT_TRUE(connect_qr_png("http://x/", 0, &side).empty());
  TEST_ASSERT_TRUE(connect_qr_png(std::string(400, 'a'), 8, &side).empty());
  TEST_ASSERT_EQ_INT(0, side);
  return 0;
}

} // namespace

extern "C" int test_connect_core_suite(void) {
  int failures = 0;
  failures += onion_test_run("connect_core.ports", test_ports);
  failures += onion_test_run("connect_core.url_and_name", test_url_and_name);
  failures += onion_test_run("connect_core.hostname", test_hostname);
  failures += onion_test_run("connect_core.qr_picture", test_qr_picture);
  failures += onion_test_run("connect_core.qr_look", test_qr_look);
  failures += onion_test_run("connect_core.qr_refuses_bad_input",
                             test_qr_refuses_bad_input);
  return failures;
}
