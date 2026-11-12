/* Bluetooth audio for AniketosHEN.
 * Ported from HearBridge-PS5 (https://github.com/X-F1REBALL-X/HearBridge-PS5),
 * Copyright (C) 2026 X-F1REBALL-X, licensed under GPL-3.0-or-later. */
/* Developed by X-F1REBALL-X.
 * Frames per media packet from what the link really delivers, once a
 * second. Pure logic (no I/O) so the host test can replay a slow link.
 *
 *  - Credits come back fast enough on average but packets still drop
 *    (bursty credit return): smaller packets, each credit is held for less.
 *  - Credits come back slower than packets are needed: bigger packets
 *    (fewer per second), up to the MTU fit. Shrinking here only raised the
 *    packets needed per second and locked in ~45 drops/s (hb7.log, OnePlus
 *    Buds Ace 2: 13 credits/s for 34 packets/s, 34 -> 42 -> 56 -> 75).
 *  - A sudden dip (drops with the queue half full after a calm stretch):
 *    hold the bitpool at its floor and change no packet size for
 *    BTA_TUNE_FREEZE_MS, so a short dip is not locked in.
 *  - 10 s without a new drop and credits with 20 % headroom: let the
 *    ceiling grow back, 2 frames per step. */
#ifndef BTA_LINKTUNE_H
#define BTA_LINKTUNE_H

#define BTA_TUNE_FREEZE_MS   5000
#define BTA_TUNE_RECOVER_MS 10000
#define BTA_TUNE_MIN_PP         5

typedef struct {
    int max_pp;          /* frames/packet ceiling, 0 = MTU fit */
    int jitter_s;        /* seconds in a row with bursty drops */
    long t_drop;         /* last second with a new drop */
    long t_change;       /* last ceiling change */
    long freeze_until;   /* dip: no size change, bitpool at its floor */
} bta_tune;

typedef struct {
    long now;            /* ms */
    int per_pkt;         /* frames/packet in use */
    int fit_pp;          /* frames/packet the MTU (and latency target) allow */
    double cred_pps;     /* credits returned per second */
    double need_pps;     /* packets per second at per_pkt */
    int new_drops;       /* media packets dropped since the last step */
    int backlog, cap;    /* media queue now / its capacity */
} bta_tune_in;

enum { BTA_TUNE_KEEP = 0, BTA_TUNE_SHRINK, BTA_TUNE_GROW, BTA_TUNE_RECOVER, BTA_TUNE_DIP };

void bta_tune_init(bta_tune *t);
/* One step (about once a second). Returns what changed; t->max_pp is the
 * new ceiling. BTA_TUNE_DIP: hold the bitpool at its floor until
 * t->freeze_until. */
int  bta_tune_step(bta_tune *t, const bta_tune_in *in);
/* 1 while a dip freeze runs. */
int  bta_tune_frozen(const bta_tune *t, long now);
const char *bta_tune_name(int action);

#endif
