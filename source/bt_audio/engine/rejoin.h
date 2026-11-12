/* Bluetooth audio for AniketosHEN.
 * Ported from HearBridge-PS5 (https://github.com/X-F1REBALL-X/HearBridge-PS5),
 * Copyright (C) 2026 X-F1REBALL-X, licensed under GPL-3.0-or-later. */
/* After the link drops: a short listen (so we do not page in the same
 * instant the host disconnected, some headsets ignore that), then one
 * page, then longer and longer gaps before the next ones (15 s, 45 s), then
 * only listen. Pages of the rejoin and the idle auto pages count against
 * one budget per drop (#29). Pure. */
#ifndef BT_AUDIO_REJOIN_H
#define BT_AUDIO_REJOIN_H

#define BTA_RE_PAGES 3

/* A clock gap counts as "the console slept" only past this: our own
 * blocking page (5 s) and listen slices must never look like a wake (they
 * did, so the headset was paged for ever and the DualSense dropped). */
#define BTA_WAKE_GAP_MS 30000

/* Background pages of the saved headset per idle window (then only listen
 * for it). A wake or a Connect press starts a new window. */
#define BTA_AUTO_PAGES 3
/* 1 while another background page is allowed (pages done so far). */
int bta_auto_page_ok(int done);
/* Idle: how long to wait before background page number `done` (backoff),
 * 0 = none left. */
int bta_auto_gap_ms(int done);


/* How long to listen before page number `pages` (0 = the first one).
 * 0 means no more pages: sit and accept an incoming connection. */
int bta_re_listen_ms(int pages);
/* 1 while a page is still allowed (pages already done is `pages`). */
int bta_re_paging(int pages);

/* Rest mode / resume. A loop that ticks every second or so sees a gap in
 * its clocks when the console slept (the monotonic clock may stop during
 * sleep while the wall clock does not, so both are checked). 1 = the
 * console was asleep for longer than gap_ms between the two ticks. */
int bta_resume_gap(long mono_prev, long mono_now, long real_prev, long real_now, long gap_ms);
/* The Bluetooth USB device went away (rest mode resets it): wait this long
 * before reopen attempt n (0 = first): quick at first, then every 5 s. */
int bta_reopen_delay_ms(int attempt);
/* After a resume or a reopen: background pages of the last headset for this
 * long (a fresh window, even if the idle one had already run out). */
#define BTA_RESUME_PAGE_WINDOW_MS 180000

/* Going into rest mode with a headset playing: stop its stream cleanly
 * first (the headset hears a normal disconnect instead of a link that just
 * dies), then bring it back on wake. going_down = the console asked for
 * rest mode, woke = a resume was seen (clock gap / Bluetooth reopened).
 * A rest request that never ends in sleep (cancelled) counts as a wake
 * after BTA_REST_GIVEUP_MS. */
enum { BTA_REST_NONE = 0, BTA_REST_STOP = 1, BTA_REST_RESUME = 2 };
#define BTA_REST_GIVEUP_MS 30000
typedef struct {
    int  down;        /* between rest request and wake */
    int  had_stream;  /* a headset was playing when it started */
    long quiet_since; /* down and no request seen since (ms), 0 = not yet */
} bta_rest;
void bta_rest_init(bta_rest *r);
int  bta_rest_step(bta_rest *r, int going_down, int woke, int streaming, long now_ms);

/* Scan window: inquiries (1.28 s units) are chained until the deadline.
 * How many still fit before it (500 ms margin); 0 = the scan is over.
 * The scan loop ends on the same rule, so it never spins re-asking for an
 * inquiry that will not start (hb10.log: every ~130 ms for ~1.2 s). */
int bta_scan_slots_left(long deadline, long now);

/* The headset hung up the fresh pairing link (Xbox Wireless Headset after
 * its SDP Device ID query, 0x13): it calls back on its own, sometimes a few
 * seconds later. Listen (page scan, accept it as the target) this long
 * before paging it: a page in that window keeps the radio busy and its call
 * is missed. */
#define BTA_PAIR_CALLBACK_MS 9000

#endif
