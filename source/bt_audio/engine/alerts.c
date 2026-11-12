/* Bluetooth audio for AniketosHEN.
 * Ported from HearBridge-PS5 (https://github.com/X-F1REBALL-X/HearBridge-PS5),
 * Copyright (C) 2026 X-F1REBALL-X, licensed under GPL-3.0-or-later. */
/* Developed by X-F1REBALL-X. */
#include "alerts.h"

void bta_batt_alert_reset(bta_batt_alert *a)
{
    a->fired = 0;
}

int bta_batt_alert_step(bta_batt_alert *a, int level, int charging)
{
    if (charging) { a->fired = 0; return 0; }
    if (level < 0) return 0;
    if (level <= BTA_BATT_WARN2 && !(a->fired & 2)) { a->fired |= 3; return BTA_BATT_WARN2; }
    if (level <= BTA_BATT_WARN1 && !(a->fired & 1)) { a->fired |= 1; return BTA_BATT_WARN1; }
    return 0;
}
