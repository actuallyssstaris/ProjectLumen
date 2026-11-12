/* Bluetooth audio for AniketosHEN.
 * Ported from HearBridge-PS5 (https://github.com/X-F1REBALL-X/HearBridge-PS5),
 * Copyright (C) 2026 X-F1REBALL-X, licensed under GPL-3.0-or-later. */
/* USB ACL transmit path decisions, pure so the host test can drive them.
 *  - A Disconnection Complete frees the handle's controller buffers: frames
 *    still queued for that handle are dropped, not sent into a dead link.
 *  - The spare bulk OUT pipe only covers a stalled primary. If the
 *    controller completes nothing sent on it (no Number Of Completed
 *    Packets at all), it is not an ACL pipe on this chip (Marvell 1286:2059
 *    0x02): go back to the primary and do not use the spare again.
 *  - Any disconnect also puts the transmitter back on the primary, so a
 *    new link never starts on the spare.
 * Developed by X-F1REBALL-X. */
#ifndef BT_AUDIO_TXPATH_H
#define BT_AUDIO_TXPATH_H

#define BTA_SPARE_PROVE_MS 1000   /* spare must see a completion within this */

/* ACL handle of a raw ACL frame (no H4 byte), -1 if too short. */
int bta_acl_frame_handle(const unsigned char *f, int n);
/* Handle of a successful Disconnection Complete event (code, len, params),
 * -1 for any other event. */
int bta_evt_disc_handle(const unsigned char *ev, int n);
/* 1 for a Number Of Completed Packets event that frees at least one packet. */
int bta_evt_is_nocp(const unsigned char *ev, int n);

typedef struct {
    int  on_spare;               /* transmitting on the spare pipe */
    int  spare_bad;              /* spare proved useless: never again */
    long t_switch;               /* when we moved onto the spare */
    unsigned long sent_spare;    /* frames completed by USB on the spare */
    unsigned long nocp_spare;    /* completion events seen since */
} bta_txpath;

void bta_txpath_init(bta_txpath *t);
/* Primary stalled: 1 = move to the spare now (it exists and is not bad). */
int  bta_txpath_stall(bta_txpath *t, int spare_open, long now);
void bta_txpath_sent(bta_txpath *t);
void bta_txpath_nocp(bta_txpath *t);
/* 1 = go back to the primary now (spare never completed anything);
 * marks the spare bad. */
int  bta_txpath_check(bta_txpath *t, long now);
/* A handle disconnected: 1 = go back to the primary (we were on the spare). */
int  bta_txpath_disc(bta_txpath *t);

#endif
