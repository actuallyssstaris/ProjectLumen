/* Bluetooth headphones (Toolbox > System & Hardware): the console's sound on
 * Bluetooth headphones or a speaker.
 *
 * The engine (../../engine, a2dp, bt) is a port of HearBridge-PS5 by
 * X-F1REBALL-X: its own small Bluetooth host stack on the console's
 * Bluetooth chip or a USB Bluetooth adapter, the system's capture mix
 * (libSceAvcap2) and an SBC encoder. Here it runs on one thread of the util
 * daemon while the setting is on; nothing is hooked or patched, and with the
 * setting off the controller, the capture and the thread are gone. */
#pragma once

#include <string>

namespace bt_audio {

/* The Toolbox settings, on every (re)load: starts or stops the engine and
 * hands it the adapter choice (0 auto, 1 console chip, 2 USB adapter). */
void apply(bool enabled, int adapter);

/* For the Toolbox page: bt_audio_status::pack. Also tells the engine the
 * page is open (it listens for a saved headset more eagerly then). */
std::string status_json();

/* scan, connect <address>, forget <address>, disconnect, reconnect,
 * volume <0..100>; false: not running, unknown command or bad argument.
 * stop: the HEN is being unloaded and util is killed next: shutdown for
 * bt_audio_status::kUnloadWaitMs; always true. */
bool command(const std::string &name, const std::string &argument);

/* util is leaving: stop the engine and wait for it to close the controller
 * (the headset link is closed cleanly), at most wait_ms. The switch stays
 * as it is in the settings. */
void shutdown(int wait_ms);

} // namespace bt_audio
