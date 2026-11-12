/* SPDX-License-Identifier: GPL-3.0-or-later
 *
 * DualShock 4 in PS5 games, daemon side: puts the DualShock 4 agent into
 * each started game while the Shell Menu's toggle is on and switches it with
 * the toggle. The work runs on the service's own thread, never on the shared
 * lifecycle worker.
 */
#pragma once

#include <onion/app_lifecycle.hpp>

namespace onion::daemon::ds4 {

/** Lifecycle subscriber (BigAppStarted / BigAppExited): only remembers the
 *  game and wakes the service thread. */
onion::lifecycle::ISubscriber &subscriber();

} // namespace onion::daemon::ds4
