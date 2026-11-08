#pragma once

#include "daemon_power_state.hpp"

/** Call on every power state poll: leaving WORKING marks the session ended
 *  for the boot guard. One thread only. */
void boot_guard_note_power_state(DaemonPowerState state);

/** Call once the Toolbox is online after the start: marks the start
 *  "running" ONION_BOOT_RUNNING_AFTER_SECONDS after the bootstrapper is done,
 *  as util does, so a stuck util cannot leave it unfinished. */
void boot_guard_mark_running_later();
