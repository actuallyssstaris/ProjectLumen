#include "daemon_boot_guard.hpp"

#include <onion/boot_safety.h>
#include <onion/log.h>
#include <onion/ready.h>

#include <pthread.h>
#include <unistd.h>

namespace {
bool s_was_working = false;

/* util's rule (report_sender.cpp): the clock starts when the bootstrapper
   sent its last payload. Without that signal util alone decides. */
void *mark_running_thread(void *) {
  constexpr int kDoneWaitSeconds = 30 * 60;
  int waited = 0;
  for (; waited < kDoneWaitSeconds &&
         !onion_ready_is_set(ONION_FLAG_BOOTSTRAP_DONE);
       ++waited)
    sleep(1);
  if (waited == kDoneWaitSeconds)
    return nullptr;
  for (unsigned left = ONION_BOOT_RUNNING_AFTER_SECONDS; left;)
    left = sleep(left);
  if (!onion_boot_guard_mark_running(ONION_BOOT_STATE_PATH))
    LOG_WARN("could not mark this start as running");
  return nullptr;
}
} // namespace

void boot_guard_mark_running_later() {
  pthread_t thread = nullptr;
  if (pthread_create(&thread, nullptr, mark_running_thread, nullptr) == 0)
    pthread_detach(thread);
}

/* Leaving WORKING is the console going to rest mode, turning off or
   restarting: chosen by the user, not a crash, so a start cut short by it
   must not make the next one more cautious (<onion/boot_safety.h>). */
void boot_guard_note_power_state(DaemonPowerState state) {
  if (state == DaemonPowerState::Working) {
    s_was_working = true;
  } else if (s_was_working) {
    s_was_working = false;
    if (!onion_boot_guard_mark_ended(ONION_BOOT_STATE_PATH))
      LOG_WARN("rest: could not record the power action for the boot guard");
  }
}
