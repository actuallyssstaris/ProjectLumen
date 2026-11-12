/* Bluetooth audio for AniketosHEN.
 * Ported from HearBridge-PS5 (https://github.com/X-F1REBALL-X/HearBridge-PS5),
 * Copyright (C) 2026 X-F1REBALL-X, licensed under GPL-3.0-or-later. */
/* Developed by X-F1REBALL-X. */
#include "forgot.h"

#include <string.h>

static unsigned char s_f[BTA_FORGOT_MAX][6];
static int s_n;

int bta_forgot_has(const unsigned char a[6])
{
    int i;
    for (i = 0; i < s_n; i++) if (!memcmp(s_f[i], a, 6)) return 1;
    return 0;
}

void bta_forgot_add(const unsigned char a[6])
{
    if (bta_forgot_has(a)) return;
    if (s_n == BTA_FORGOT_MAX) {                 /* oldest goes */
        memmove(s_f[0], s_f[1], (size_t)(BTA_FORGOT_MAX - 1) * 6);
        s_n--;
    }
    memcpy(s_f[s_n++], a, 6);
}

void bta_forgot_clear(const unsigned char a[6])
{
    int i;
    for (i = 0; i < s_n; i++)
        if (!memcmp(s_f[i], a, 6)) {
            memmove(s_f[i], s_f[i + 1], (size_t)(s_n - i - 1) * 6);
            s_n--;
            return;
        }
}

int bta_forgot_count(void) { return s_n; }
const unsigned char *bta_forgot_at(int i) { return i >= 0 && i < s_n ? s_f[i] : NULL; }

int bta_forget_action(int is_current, int streaming)
{
    return is_current && streaming ? BTA_FORGET_AFTER_DISCONNECT : BTA_FORGET_NOW;
}
