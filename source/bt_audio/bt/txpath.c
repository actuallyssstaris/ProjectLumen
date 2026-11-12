/* Bluetooth audio for AniketosHEN.
 * Ported from HearBridge-PS5 (https://github.com/X-F1REBALL-X/HearBridge-PS5),
 * Copyright (C) 2026 X-F1REBALL-X, licensed under GPL-3.0-or-later. */
/* Developed by X-F1REBALL-X. See txpath.h. */
#include "txpath.h"
#include <string.h>

int bta_acl_frame_handle(const unsigned char *f, int n)
{
    if (!f || n < 4) return -1;
    return (f[0] | (f[1] << 8)) & 0x0FFF;
}

int bta_evt_disc_handle(const unsigned char *ev, int n)
{
    if (!ev || n < 6 || ev[0] != 0x05 || ev[2] != 0) return -1;
    return (ev[3] | (ev[4] << 8)) & 0x0FFF;
}

int bta_evt_is_nocp(const unsigned char *ev, int n)
{
    int k, m;
    if (!ev || n < 3 || ev[0] != 0x13) return 0;
    m = ev[2];
    for (k = 0; k < m && 3 + k * 4 + 3 < n; k++)
        if (ev[3 + k * 4 + 2] | ev[3 + k * 4 + 3]) return 1;
    return 0;
}

void bta_txpath_init(bta_txpath *t)
{
    memset(t, 0, sizeof *t);
}

int bta_txpath_stall(bta_txpath *t, int spare_open, long now)
{
    if (t->on_spare || t->spare_bad || !spare_open) return 0;
    t->on_spare = 1;
    t->t_switch = now;
    t->sent_spare = t->nocp_spare = 0;
    return 1;
}

void bta_txpath_sent(bta_txpath *t)
{
    if (t->on_spare) t->sent_spare++;
}

void bta_txpath_nocp(bta_txpath *t)
{
    if (t->on_spare) t->nocp_spare++;
}

int bta_txpath_check(bta_txpath *t, long now)
{
    if (!t->on_spare || t->nocp_spare || !t->sent_spare) return 0;
    if (now - t->t_switch < BTA_SPARE_PROVE_MS) return 0;
    t->on_spare = 0;
    t->spare_bad = 1;
    return 1;
}

int bta_txpath_disc(bta_txpath *t)
{
    if (!t->on_spare) return 0;
    t->on_spare = 0;
    return 1;
}
