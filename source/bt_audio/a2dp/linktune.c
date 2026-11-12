/* Bluetooth audio for AniketosHEN.
 * Ported from HearBridge-PS5 (https://github.com/X-F1REBALL-X/HearBridge-PS5),
 * Copyright (C) 2026 X-F1REBALL-X, licensed under GPL-3.0-or-later. */
/* Developed by X-F1REBALL-X. See linktune.h. */
#include "linktune.h"

#define LONG_AGO (-1000000000L)

void bta_tune_init(bta_tune *t)
{
    t->max_pp = 0;
    t->jitter_s = 0;
    t->t_drop = LONG_AGO;
    t->t_change = LONG_AGO;
    t->freeze_until = LONG_AGO;
}

int bta_tune_frozen(const bta_tune *t, long now)
{
    return now < t->freeze_until;
}

static int ceil_for(int pp, int fit)
{
    return pp >= fit ? 0 : pp;           /* at the fit: no ceiling */
}

int bta_tune_step(bta_tune *t, const bta_tune_in *in)
{
    long now = in->now;
    int calm_before = now - t->t_drop > 3000;    /* no drop in the last 3 s */
    if (in->new_drops > 0) t->t_drop = now;

    /* A dip: drops with the queue half full right after a calm stretch. */
    if (in->new_drops > 0 && calm_before && in->backlog * 2 > in->cap && !bta_tune_frozen(t, now)) {
        t->freeze_until = now + BTA_TUNE_FREEZE_MS;
        t->jitter_s = 0;
        return BTA_TUNE_DIP;
    }
    if (bta_tune_frozen(t, now)) return BTA_TUNE_KEEP;

    if (in->new_drops > 0) {
        if (in->cred_pps >= in->need_pps * 1.05) {
            /* enough credits on average: bursty return, smaller packets */
            if (++t->jitter_s >= 2 && in->per_pkt > BTA_TUNE_MIN_PP) {
                int pp = in->per_pkt - 2 < BTA_TUNE_MIN_PP ? BTA_TUNE_MIN_PP : in->per_pkt - 2;
                t->max_pp = ceil_for(pp, in->fit_pp);
                t->jitter_s = 0;
                t->t_change = now;
                return BTA_TUNE_SHRINK;
            }
            return BTA_TUNE_KEEP;
        }
        t->jitter_s = 0;
        if (in->cred_pps < in->need_pps && in->per_pkt < in->fit_pp) {
            /* the link is slow: fewer, bigger packets */
            int pp = in->per_pkt + 2;
            t->max_pp = ceil_for(pp, in->fit_pp);
            t->t_change = now;
            return BTA_TUNE_GROW;
        }
        return BTA_TUNE_KEEP;
    }
    t->jitter_s = 0;
    if (t->max_pp > 0 && now - t->t_drop >= BTA_TUNE_RECOVER_MS && now - t->t_change >= BTA_TUNE_RECOVER_MS &&
        in->cred_pps > in->need_pps * 1.2) {
        t->max_pp = ceil_for(t->max_pp + 2, in->fit_pp);
        t->t_change = now;
        return BTA_TUNE_RECOVER;
    }
    return BTA_TUNE_KEEP;
}

const char *bta_tune_name(int a)
{
    switch (a) {
    case BTA_TUNE_SHRINK:  return "smaller packets (bursty credits)";
    case BTA_TUNE_GROW:    return "bigger packets (slow link)";
    case BTA_TUNE_RECOVER: return "packets grow back";
    case BTA_TUNE_DIP:     return "dip: bitpool at its floor, packet size frozen";
    default:              return "keep";
    }
}
