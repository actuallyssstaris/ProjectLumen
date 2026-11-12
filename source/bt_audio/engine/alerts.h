/* Bluetooth audio for AniketosHEN.
 * Ported from HearBridge-PS5 (https://github.com/X-F1REBALL-X/HearBridge-PS5),
 * Copyright (C) 2026 X-F1REBALL-X, licensed under GPL-3.0-or-later. */
/* Low headset battery: one heads-up at 20 % and one at 10 %, per headset
 * connection; charging or full arms them again. Pure logic.
 * Developed by X-F1REBALL-X. */
#ifndef BT_AUDIO_ALERTS_H
#define BT_AUDIO_ALERTS_H

#define BTA_BATT_WARN1 20
#define BTA_BATT_WARN2 10

typedef struct { int fired; } bta_batt_alert;   /* bit 0: 20 %, bit 1: 10 % */

void bta_batt_alert_reset(bta_batt_alert *a);
/* level 0..100, -1 unknown; charging = on external power / full.
 * Returns the threshold to tell the user about now (20 or 10), else 0.
 * A drop straight past both says 10 and marks 20 as told too. */
int  bta_batt_alert_step(bta_batt_alert *a, int level, int charging);

#endif
