/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

/* DualShock 4 in PS5 games, the source. A PS5 game is given a DualShock 4
 * as a pad that is not connected, but ShellUI reads it like any controller.
 * While the Shell Menu's switch is on and a game runs, a thread here reads
 * each signed-in user's DualShock 4 through libScePad and sends the samples
 * to the DualShock 4 agent in the game (onion/ds4_bridge.hpp), which
 * answers the game's pad calls with them. A DualSense is never sent.
 *
 * Driven by the Shell Menu setting ds4_in_ps5_games. */
namespace Ds4Source {

/* UI thread, once a frame: starts or stops the source for the setting. */
void Tick();

} // namespace Ds4Source
