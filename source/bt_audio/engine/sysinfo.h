/* Bluetooth audio for AniketosHEN.
 * Ported from HearBridge-PS5 (https://github.com/X-F1REBALL-X/HearBridge-PS5),
 * Copyright (C) 2026 X-F1REBALL-X, licensed under GPL-3.0-or-later. */
/* sysinfo.h - console facts for the diagnostics report (firmware, model,
 * process credentials). Every system function is looked up at run time, so
 * a firmware without one only shows "unknown" instead of stopping the
 * payload from loading. Console only. */
#ifndef BT_AUDIO_SYSINFO_H
#define BT_AUDIO_SYSINFO_H

/* Address of a libkernel export by NID (tries libkernel_web, libkernel,
 * libkernel_sys), or NULL. */
void *sysinfo_libkernel_nid(const char *nid);

/* Fill the "firmware", "model", "process" ... diag keys and log them. */
void sysinfo_collect(void);

#endif
