/* Bluetooth audio for AniketosHEN.
 * Ported from HearBridge-PS5 (https://github.com/X-F1REBALL-X/HearBridge-PS5),
 * Copyright (C) 2026 X-F1REBALL-X, licensed under GPL-3.0-or-later. */
/* Developed by X-F1REBALL-X. */
#include "cswitch.h"
#include "hsprefs.h"

#include <string.h>

long bta_cs_delay(int attempt)
{
    static const long d[BTA_CS_TRIES] = { 1200, 1600, 2000, 2500 };
    if (attempt < 0) attempt = 0;
    return d[attempt < BTA_CS_TRIES ? attempt : BTA_CS_TRIES - 1];
}

void bta_cs_begin(bta_cswitch *c, int want, int no_xq)
{
    memset(c, 0, sizeof *c);
    c->want = want;
    c->no_xq = no_xq;
    c->step = BTA_CS_INPLACE;
}

static int reconnect(bta_cswitch *c)
{
    if (c->attempt >= BTA_CS_TRIES) return c->step = BTA_CS_GIVEUP;
    c->delay_ms = bta_cs_delay(c->attempt);
    c->attempt++;
    return c->step = BTA_CS_RECONNECT;
}

int bta_cs_next(bta_cswitch *c, int ok, int link_up)
{
    switch (c->step) {
    case BTA_CS_INPLACE:
        if (ok) return c->step = BTA_CS_DONE;
        if (link_up && c->want != BTA_CODEC_SBC) return c->step = BTA_CS_INPLACE_SBC;
        return reconnect(c);
    case BTA_CS_INPLACE_SBC:
        if (ok) return c->step = BTA_CS_DONE;
        return reconnect(c);
    case BTA_CS_RECONNECT:
        if (ok) return c->step = BTA_CS_DONE;
        return reconnect(c);
    default:
        return c->step;
    }
}
