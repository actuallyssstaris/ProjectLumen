/* Host tests for the Shell Menu media uploads (connect/media_rules.hpp):
   which folder a kind goes to, the names it takes, the first-bytes checks. */
#include "test_harness.h"

#include "connect/media_rules.hpp"

#include <cstdint>
#include <string>

namespace {

namespace rules = web::media_rules;

const rules::Kind &kind(const char *name) { return *rules::find_kind(name); }

bool head(const char *name, const std::string &bytes) {
  const rules::HeadCheck check = rules::head_check(rules::extension(name));
  return check && check(reinterpret_cast<const uint8_t *>(bytes.data()), bytes.size());
}

int test_kinds() {
  TEST_ASSERT_TRUE(rules::find_kind("video") != nullptr);
  TEST_ASSERT_TRUE(rules::find_kind("../video") == nullptr);
  TEST_ASSERT_TRUE(rules::find_kind("") == nullptr);
  TEST_ASSERT_STREQ("/data/AniketosHEN/ShellUI/videos", kind("video").folder);
  TEST_ASSERT_STREQ("/data/AniketosHEN/fonts", kind("font").folder);
  /* the Shell Menu's folder rows name these exactly */
  TEST_ASSERT_TRUE(rules::kind_for_folder("/data/AniketosHEN/ShellUI/avatars") ==
                   rules::find_kind("avatar"));
  TEST_ASSERT_TRUE(rules::kind_for_folder("/data/AniketosHEN/ShellUI") == nullptr);
  TEST_ASSERT_TRUE(rules::kind_for_folder("USB: /AniketosHEN/videos") == nullptr);
  return 0;
}

int test_names() {
  TEST_ASSERT_TRUE(rules::file_name(kind("video"), "Beach%20loop.MP4") == "Beach loop.MP4");
  TEST_ASSERT_TRUE(rules::file_name(kind("video"), "clip.mkv").empty());
  TEST_ASSERT_TRUE(rules::file_name(kind("video"), ".mp4").empty());
  TEST_ASSERT_TRUE(rules::file_name(kind("video"), ".hidden.mp4").empty());
  TEST_ASSERT_TRUE(rules::file_name(kind("picture"), "a%0Ab.png").empty());
  TEST_ASSERT_TRUE(rules::file_name(kind("picture"), "dir%2F..%2Fx.png") == "x.png");
  TEST_ASSERT_TRUE(rules::file_name(kind("picture"), "..%2F..%2Fsystem%2Fx.png") == "x.png");
  TEST_ASSERT_TRUE(rules::file_name(kind("picture"), "me.gif").empty());
  TEST_ASSERT_TRUE(rules::file_name(kind("avatar"), "me.gif") == "me.gif");
  TEST_ASSERT_TRUE(rules::file_name(kind("particle"), "star.jpg").empty());
  TEST_ASSERT_TRUE(rules::file_name(kind("font"), "Inter.ttf") == "Inter.ttf");
  TEST_ASSERT_TRUE(rules::file_name(kind("font"), "Inter.woff2").empty());
  TEST_ASSERT_TRUE(rules::file_name(kind("video"), std::string(197, 'a') + ".mp4").empty());
  /* game icons: <TITLEID>.<ext>, upper-cased, never a system title */
  TEST_ASSERT_TRUE(rules::file_name(kind("icon"), "ppsa01234.gif") == "PPSA01234.gif");
  TEST_ASSERT_TRUE(rules::file_name(kind("icon"), "PPSA01234.WEBP") == "PPSA01234.webp");
  TEST_ASSERT_TRUE(rules::file_name(kind("icon"), "my game.png").empty());
  TEST_ASSERT_TRUE(rules::file_name(kind("icon"), "NPXS20001.png").empty());
  TEST_ASSERT_TRUE(rules::file_name(kind("icon"), "PPSA01234.mp4").empty());
  return 0;
}

int test_heads() {
  TEST_ASSERT_TRUE(head("a.mp4", std::string("\0\0\0\x20" "ftypisom", 12)));
  TEST_ASSERT_TRUE(!head("a.mp4", std::string("\0\0\0\x20" "moov", 8)));
  TEST_ASSERT_TRUE(head("a.png", std::string("\x89PNG\r\n\x1a\n\0", 9)));
  TEST_ASSERT_TRUE(!head("a.png", "GIF89a...."));
  TEST_ASSERT_TRUE(head("a.JPG", "\xff\xd8\xff\xe0"));
  TEST_ASSERT_TRUE(head("a.gif", "GIF89a.."));
  TEST_ASSERT_TRUE(head("a.gif", "GIF87a.."));
  TEST_ASSERT_TRUE(!head("a.gif", "\x89PNG\r\n\x1a\n"));
  TEST_ASSERT_TRUE(head("a.webp", std::string("RIFF\x10\0\0\0WEBPVP8 ", 16)));
  TEST_ASSERT_TRUE(!head("a.webp", std::string("RIFF\x10\0\0\0WAVEfmt ", 16)));
  TEST_ASSERT_TRUE(head("a.otf", "OTTO\0\x0a"));
  TEST_ASSERT_TRUE(head("a.ttf", std::string("\0\x01\0\0\0\x0a", 6)));
  TEST_ASSERT_TRUE(!head("a.ttf", "wOF2...."));
  TEST_ASSERT_TRUE(!head("a.ttf", "OT"));
  TEST_ASSERT_TRUE(rules::head_check(".mkv") == nullptr);
  return 0;
}

int test_font_preview_names() {
  TEST_ASSERT_TRUE(rules::font_preview_name("Inter.ttf"));
  TEST_ASSERT_TRUE(rules::font_preview_name("My Font.OTF"));
  TEST_ASSERT_TRUE(!rules::font_preview_name("../config.ini"));
  TEST_ASSERT_TRUE(!rules::font_preview_name("a/b.ttf"));
  TEST_ASSERT_TRUE(!rules::font_preview_name(".x.ttf"));
  TEST_ASSERT_TRUE(!rules::font_preview_name("x.png"));
  TEST_ASSERT_TRUE(!rules::font_preview_name(std::string("x\0.ttf", 6)));
  TEST_ASSERT_TRUE(!rules::font_preview_name(""));
  return 0;
}

} // namespace

extern "C" int test_remote_media_suite(void) {
  int failures = 0;
  failures += onion_test_run("remote_media.kinds", test_kinds);
  failures += onion_test_run("remote_media.names", test_names);
  failures += onion_test_run("remote_media.heads", test_heads);
  failures += onion_test_run("remote_media.font_preview_names", test_font_preview_names);
  return failures;
}
