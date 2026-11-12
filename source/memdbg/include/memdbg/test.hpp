/* The smallest test harness: CHECK counts failures, TEST_MAIN reports them. */
#pragma once

#include <cstdio>

namespace memdbg_test {
inline int &failures() { static int count; return count; }
inline int &checks() { static int count; return count; }
} // namespace memdbg_test

#define CHECK(condition)                                                                 \
  do {                                                                                   \
    memdbg_test::checks()++;                                                             \
    if (!(condition)) {                                                                  \
      memdbg_test::failures()++;                                                         \
      std::fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #condition); \
    }                                                                                    \
  } while (0)

#define TEST_MAIN(body)                                                                  \
  int main() {                                                                           \
    body;                                                                                \
    std::printf("%s: %d checks, %d failed\n", __FILE__, memdbg_test::checks(),           \
                memdbg_test::failures());                                                \
    return memdbg_test::failures() ? 1 : 0;                                              \
  }
