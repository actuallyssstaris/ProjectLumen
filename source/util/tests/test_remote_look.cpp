/* Host tests for the console hero files (connect/look_rules.hpp): which paths
   ShellUI may name for each use, and the Range header of the file routes. */
#include "test_harness.h"

#include "connect/look_rules.hpp"

#include <string>

namespace {

namespace rules = web::look_rules;
using rules::Range;
using rules::Use;

Range range(const char *header, long long size, long long *first, long long *last) {
  *first = *last = -7;
  return rules::parse_range(header, size, first, last);
}

int test_ranges() {
  long long a = 0, b = 0;
  TEST_ASSERT_TRUE(range("", 1000, &a, &b) == Range::Whole);
  TEST_ASSERT_TRUE(range("bytes=0-1", 1000, &a, &b) == Range::Part); /* Safari's probe */
  TEST_ASSERT_TRUE(a == 0 && b == 1);
  TEST_ASSERT_TRUE(range("bytes=100-199", 1000, &a, &b) == Range::Part);
  TEST_ASSERT_TRUE(a == 100 && b == 199);
  TEST_ASSERT_TRUE(range("bytes=900-5000", 1000, &a, &b) == Range::Part); /* clipped */
  TEST_ASSERT_TRUE(a == 900 && b == 999);
  TEST_ASSERT_TRUE(range("bytes=999-999", 1000, &a, &b) == Range::Part);
  TEST_ASSERT_TRUE(a == 999 && b == 999);
  TEST_ASSERT_TRUE(range("bytes=500-", 1000, &a, &b) == Range::Part);
  TEST_ASSERT_TRUE(a == 500 && b == 999);
  TEST_ASSERT_TRUE(range("bytes=-100", 1000, &a, &b) == Range::Part);
  TEST_ASSERT_TRUE(a == 900 && b == 999);
  TEST_ASSERT_TRUE(range("bytes=-5000", 1000, &a, &b) == Range::Part); /* whole file */
  TEST_ASSERT_TRUE(a == 0 && b == 999);
  /* invalid -> 416 */
  TEST_ASSERT_TRUE(range("bytes=1000-", 1000, &a, &b) == Range::Unsatisfiable);
  TEST_ASSERT_TRUE(range("bytes=1000-1001", 1000, &a, &b) == Range::Unsatisfiable);
  TEST_ASSERT_TRUE(range("bytes=200-100", 1000, &a, &b) == Range::Unsatisfiable);
  TEST_ASSERT_TRUE(range("bytes=-0", 1000, &a, &b) == Range::Unsatisfiable);
  TEST_ASSERT_TRUE(range("bytes=-", 1000, &a, &b) == Range::Unsatisfiable);
  TEST_ASSERT_TRUE(range("bytes=", 1000, &a, &b) == Range::Unsatisfiable);
  TEST_ASSERT_TRUE(range("bytes=abc", 1000, &a, &b) == Range::Unsatisfiable);
  TEST_ASSERT_TRUE(range("bytes=1x-2", 1000, &a, &b) == Range::Unsatisfiable);
  TEST_ASSERT_TRUE(range("bytes=0-1,5-6", 1000, &a, &b) == Range::Unsatisfiable);
  TEST_ASSERT_TRUE(range("items=0-1", 1000, &a, &b) == Range::Unsatisfiable);
  TEST_ASSERT_TRUE(range("bytes=--5", 1000, &a, &b) == Range::Unsatisfiable);
  TEST_ASSERT_TRUE(range("bytes=99999999999999999999-", 1000, &a, &b) == Range::Unsatisfiable);
  TEST_ASSERT_TRUE(range("bytes=0-", 0, &a, &b) == Range::Unsatisfiable);
  TEST_ASSERT_TRUE(range("bytes=-1", 0, &a, &b) == Range::Unsatisfiable);
  return 0;
}

int test_paths() {
  TEST_ASSERT_TRUE(rules::util_path("/user/data/AniketosHEN/ShellUI/videos/a.mp4") ==
                   "/data/AniketosHEN/ShellUI/videos/a.mp4");
  TEST_ASSERT_TRUE(rules::util_path("/mnt/usb0/AniketosHEN/videos/a.mp4") ==
                   "/mnt/usb0/AniketosHEN/videos/a.mp4");
  TEST_ASSERT_TRUE(rules::util_path("/username/x") == "/username/x");

  TEST_ASSERT_TRUE(rules::allowed("/data/AniketosHEN/ShellUI/videos/Beach loop.MP4", Use::Background));
  TEST_ASSERT_TRUE(rules::allowed("/data/AniketosHEN/ShellUI/background/sky.jpg", Use::Background));
  TEST_ASSERT_TRUE(rules::allowed("/mnt/usb3/AniketosHEN/videos/a.m4v", Use::Background));
  TEST_ASSERT_TRUE(!rules::allowed("/mnt/usb8/AniketosHEN/videos/a.mp4", Use::Background));
  TEST_ASSERT_TRUE(!rules::allowed("/mnt/usb0/AniketosHEN/videosX/a.mp4", Use::Background));
  TEST_ASSERT_TRUE(!rules::allowed("/mnt/usb0/AniketosHEN/videos/a.png", Use::Background));
  TEST_ASSERT_TRUE(!rules::allowed("/data/AniketosHEN/ShellUI/videos/../../../etc/passwd.mp4",
                                   Use::Background));
  TEST_ASSERT_TRUE(!rules::allowed("/data/AniketosHEN/ShellUI/videos/.hidden.mp4", Use::Background));
  TEST_ASSERT_TRUE(!rules::allowed("/data/AniketosHEN/ShellUI/videos/", Use::Background));
  TEST_ASSERT_TRUE(!rules::allowed("/data/AniketosHEN/ShellUI/videos.mp4", Use::Background));
  TEST_ASSERT_TRUE(!rules::allowed("/data/AniketosHEN/ShellUI/videos/a.elf", Use::Background));
  TEST_ASSERT_TRUE(!rules::allowed("/user/data/AniketosHEN/ShellUI/videos/a.mp4", Use::Background));
  TEST_ASSERT_TRUE(!rules::allowed("/data/AniketosHEN/ShellUI/avatars/me.gif", Use::Background));
  TEST_ASSERT_TRUE(!rules::allowed("/system/common/lib/libkernel.sprx", Use::Background));
  TEST_ASSERT_TRUE(!rules::allowed("", Use::Background));
  TEST_ASSERT_TRUE(!rules::allowed(std::string("/data/AniketosHEN/ShellUI/videos/a\nb.mp4"),
                                   Use::Background));

  TEST_ASSERT_TRUE(rules::allowed("/data/AniketosHEN/ShellUI/particles/star.png", Use::Particle));
  TEST_ASSERT_TRUE(rules::allowed("/data/AniketosHEN/ShellUI/particles/builtin/snow_a.png", Use::Particle));
  TEST_ASSERT_TRUE(!rules::allowed("/data/AniketosHEN/ShellUI/particles/builtin/x.mp4", Use::Particle));
  TEST_ASSERT_TRUE(!rules::allowed("/data/AniketosHEN/ShellUI/particles/builtin/a/b.png", Use::Particle));

  TEST_ASSERT_TRUE(rules::allowed("/data/AniketosHEN/ShellUI/avatars/me.gif", Use::Avatar));
  TEST_ASSERT_TRUE(rules::allowed("/system_data/priv/cache/profile/0x1EA2F4DA/avatar.png", Use::Avatar));
  TEST_ASSERT_TRUE(!rules::allowed("/system_data/priv/cache/profile/0x1EA2F4DA/online.json", Use::Avatar));
  TEST_ASSERT_TRUE(!rules::allowed("/system_data/priv/cache/profile/0x1EA2F4/avatar.png", Use::Avatar));
  TEST_ASSERT_TRUE(!rules::allowed("/system_data/priv/cache/profile/0x1EA2F4DZ/avatar.png", Use::Avatar));
  TEST_ASSERT_TRUE(!rules::allowed("/system_data/priv/cache/profile/0x../../avatar.png", Use::Avatar));
  TEST_ASSERT_TRUE(!rules::allowed("/system_data/priv/cache/profile/0x1EA2F4DA/avatar.png", Use::Background));
  TEST_ASSERT_TRUE(!rules::allowed("/data/AniketosHEN/ShellUI/avatars/cache/me_fit.gif", Use::Avatar));
  return 0;
}

int test_types_and_urls() {
  TEST_ASSERT_STREQ("video/mp4", rules::media_type("/x/a.M4V"));
  TEST_ASSERT_STREQ("image/jpeg", rules::media_type("/x/a.jpeg"));
  TEST_ASSERT_STREQ("image/webp", rules::media_type("/x/a.webp"));
  TEST_ASSERT_STREQ("", rules::media_type("/x/a.elf"));
  TEST_ASSERT_TRUE(rules::url_segment("my cat.gif") == "my%20cat.gif");
  TEST_ASSERT_TRUE(rules::url_segment("a/b?#%") == "a%2Fb%3F%23%25");
  TEST_ASSERT_TRUE(rules::url_segment("\xc5\xbc.png") == "%C5%BC.png");
  return 0;
}

} // namespace

extern "C" int test_remote_look_suite(void) {
  int failures = 0;
  failures += onion_test_run("remote_look.ranges", test_ranges);
  failures += onion_test_run("remote_look.paths", test_paths);
  failures += onion_test_run("remote_look.types_and_urls", test_types_and_urls);
  return failures;
}
