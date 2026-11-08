/* Copyright (C) 2026 OnionHEN
 *
 * How far an ELF injection got (libNineS inject_elf), and whether a failure
 * at that point may be tried again (host-testable).
 */

#pragma once

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
  ONION_INJECT_ATTACH = 0, /* attaching to the process */
  ONION_INJECT_LOAD,       /* mapping the ELF into it (remote mmap/mprotect) */
  ONION_INJECT_BOOTSTRAP,  /* payload args, stager memory, mprotect, copy */
  ONION_INJECT_THREAD,     /* stager handed to the target: its thread may run */
  ONION_INJECT_DONE,
} onion_inject_stage;

/* Before the stager runs nothing of the module executes in the target, so a
 * failure there may be tried again. From ONION_INJECT_THREAD on the module's
 * thread may already run (a busy target can start it seconds later): a second
 * injection would load a second copy over it. */
static inline bool onion_inject_failure_retryable(onion_inject_stage stage) {
  return stage < ONION_INJECT_THREAD;
}

static inline const char *onion_inject_stage_name(onion_inject_stage stage) {
  switch (stage) {
  case ONION_INJECT_ATTACH:
    return "attach";
  case ONION_INJECT_LOAD:
    return "ELF load";
  case ONION_INJECT_BOOTSTRAP:
    return "bootstrap";
  case ONION_INJECT_THREAD:
    return "thread start";
  case ONION_INJECT_DONE:
    return "done";
  }
  return "?";
}

#ifdef __cplusplus
}
#endif
