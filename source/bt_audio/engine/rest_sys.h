/* Bluetooth audio for AniketosHEN.
 * Ported from HearBridge-PS5 (https://github.com/X-F1REBALL-X/HearBridge-PS5),
 * Copyright (C) 2026 X-F1REBALL-X, licensed under GPL-3.0-or-later. */
/* Console side of rest mode: has the system asked to go to rest mode?
 * Everything is looked up at run time (no new imports); a firmware without
 * it just says "unknown" and the resume path still works after the wake.
 * Developed by X-F1REBALL-X. */
#ifndef BT_AUDIO_REST_SYS_H
#define BT_AUDIO_REST_SYS_H

/* 1 = we can watch for a rest request on this console. */
int bta_rest_sys_avail(void);
/* 1 = a rest mode request is pending right now. Cheap, poll every ~250 ms. */
int bta_rest_sys_going_down(void);

#endif
