/* Host tests: when a Home / Control Center reload is held back. */
#include "test_harness.h"
#include "aniketos_shell/rn_scripts/rn_reload.hpp"

static int test_seen_start_holds_settle_time() {
  /* started at 10 s: held until 14 s */
  TEST_ASSERT_TRUE(rn_app_settling(10000, 10000, 0, kRnAppSettleMs));
  TEST_ASSERT_TRUE(rn_app_settling(13999, 10000, 0, kRnAppSettleMs));
  TEST_ASSERT_TRUE(!rn_app_settling(14000, 10000, 0, kRnAppSettleMs));
  /* a seen start wins over the hook time */
  TEST_ASSERT_TRUE(rn_app_settling(13000, 10000, 5000, kRnAppSettleMs));
  return 0;
}

static int test_unseen_start_uses_hook_time() {
  /* came into a starting ShellUI: Home's start never seen, hooks at 20 s */
  TEST_ASSERT_TRUE(rn_app_settling(20000, 0, 20000, kRnAppSettleMs));
  TEST_ASSERT_TRUE(rn_app_settling(23999, 0, 20000, kRnAppSettleMs));
  TEST_ASSERT_TRUE(!rn_app_settling(24000, 0, 20000, kRnAppSettleMs));
  return 0;
}

static int test_nothing_known_never_holds() {
  TEST_ASSERT_TRUE(!rn_app_settling(1000, 0, 0, kRnAppSettleMs));
  /* a start noted on another thread just after this reading */
  TEST_ASSERT_TRUE(rn_app_settling(1000, 1001, 0, kRnAppSettleMs));
  return 0;
}

extern "C" int test_rn_reload_policy_suite(void) {
  int failures = 0;
  failures += onion_test_run("rn_reload.seen_start",
                             test_seen_start_holds_settle_time);
  failures += onion_test_run("rn_reload.unseen_start_hook_time",
                             test_unseen_start_uses_hook_time);
  failures += onion_test_run("rn_reload.nothing_known",
                             test_nothing_known_never_holds);
  return failures;
}
