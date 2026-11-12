/* The Bluetooth audio engine, as the util daemon runs it (glue/service.cpp).
 * Ported from HearBridge-PS5 (https://github.com/X-F1REBALL-X/HearBridge-PS5),
 * Copyright (C) 2026 X-F1REBALL-X, licensed under GPL-3.0-or-later. */
#ifndef BT_AUDIO_ENGINE_H
#define BT_AUDIO_ENGINE_H

#ifdef __cplusplus
extern "C" {
#endif

/* Before every run, on the caller's thread: the state folder, the adapter
 * choice (see bta_engine_set_adapter) and a fresh bta_shared (ctl.h), so
 * status can be read from then on. */
void bta_engine_prepare(int adapter_choice);

/* Opens the Bluetooth controller and streams the console's sound to the
 * saved headset until bta_stop_requested(); returns once the controller, the
 * capture and its own threads are closed. One call at a time. */
void bta_engine_run(void);

/* Commands from the Toolbox, any thread, while the engine runs.
 * address: "XX:XX:XX:XX:XX:XX". 1 = accepted. */
int bta_engine_scan(void);
int bta_engine_connect(const char *address);
int bta_engine_forget(const char *address);
int bta_engine_disconnect(void);
int bta_engine_reconnect(void);
/* 0 auto (a USB adapter when one is plugged in), 1 the console's own chip,
 * 2 a USB adapter only. Saved; a running engine reopens Bluetooth. */
int bta_engine_set_adapter(int choice);
/* The volume in percent, for the headset that plays now and kept for it:
 * its absolute volume, or the software gain when it takes none (volume.h).
 * 0 = nothing is playing, or the headset's way is not known yet. */
int bta_engine_set_volume(int percent);

/* Toasts, by the glue: key is a notify.bt_audio.* catalog key, text its %s. */
void bta_notify(const char *key, const char *text);

#ifdef __cplusplus
}
#endif

#endif
