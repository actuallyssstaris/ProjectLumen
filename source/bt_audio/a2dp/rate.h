/* Bluetooth audio for AniketosHEN.
 * Ported from HearBridge-PS5 (https://github.com/X-F1REBALL-X/HearBridge-PS5),
 * Copyright (C) 2026 X-F1REBALL-X, licensed under GPL-3.0-or-later. */
/* Developed by X-F1REBALL-X.
 * Adaptive SBC bitpool: steps down quickly when the radio falls behind
 * (media queue growing or packets dropped), creeps back up after a calm
 * period. Pure logic, no I/O, so the host test can simulate a slow link. */
#ifndef BTA_RATE_H
#define BTA_RATE_H

#define BTA_RATE_FLOOR 22   /* lowest bitpool we step down to (if the range allows) */
/* Highest bitpool we step up to: the A2DP high-quality value for 48 kHz
 * joint stereo (~345 kbit/s). The sink's own advertised maximum (and the
 * range accepted in SET_CONFIGURATION) is the real limit; the controller
 * only climbs while the link returns credits with headroom. */
#define BTA_RATE_CEIL  53

/* Packets that normally sit in the media queue on a healthy link and are
 * NOT congestion: the pacer holds up to PACE_TARGET_PKTS (3, acl_pool.h)
 * until their due time, and the stream loop runs up to ~40 ms (one more
 * packet) ahead of the audio clock. Only packets beyond this are late. */
#define BTA_RATE_SLACK 4

typedef struct {
    int lo, hi;            /* allowed range (configured range ∩ floor/ceiling) */
    int cur;
    long t_down, t_up, t_calm;  /* ms: last decrease, last increase, start of calm */
    long last_drops;
    int downs, ups;
    int cap;               /* temporary ceiling after congestion at cap+1 (0 = none) */
    long t_cap;            /* when that ceiling was set */
    long t_late;           /* since when packets beyond the slack wait (-1 none) */
    long hold_until;       /* a dip: stay at the floor until then */
} bta_rate;

/* lo/hi = configured bitpool range, start = first bitpool. hi is capped at
 * BTA_RATE_CEIL; bta_rate_set_ceiling() lifts that for high-quality modes. */
void bta_rate_init(bta_rate *r, int lo, int hi, int start, long now_ms);
/* Highest bitpool to climb to (still within the configured range). */
void bta_rate_set_ceiling(bta_rate *r, int cfg_hi, int ceil);

/* Call often (every packet or so). queue = media packets waiting,
 * qmax = queue capacity, drops = total media packets dropped so far.
 * Returns the bitpool to use from now on.
 *  - down: a drop (-4); late packets (beyond BTA_RATE_SLACK) filling half
 *    the room for 300 ms (-3) or staying for 600 ms (-1); at most one step
 *    per 300 ms. Short bursts that drain by themselves do not count.
 *  - up: after 4 s without a drop, step down or late packets lasting
 *    200 ms, +2 per 2 s while
 *    8 or more below the top, then +1. A bitpool that congested the link
 *    is not tried again for 30 s. */
int bta_rate_update(bta_rate *r, long now_ms, int queue, int qmax, long drops);
/* 1 when nothing has been dropped or late for the calm window: safe to
 * remember this bitpool, and the only time the controller steps up. */
int bta_rate_settled(const bta_rate *r, long now_ms);
/* The link stays slow although the queue looks calm (credits returned
 * without headroom): restart the calm period. */
void bta_rate_not_calm(bta_rate *r, long now_ms);
/* A dip (linktune.h): the floor right away and until `until`, no step up;
 * the calm period starts when the hold ends. */
void bta_rate_hold_floor(bta_rate *r, long now_ms, long until);

/* Whole SBC frames per media packet that fit the peer's L2CAP MTU:
 * RTP header 12 + SBC media header 1 + n * frame_len <= mtu, n <= 15
 * (4-bit count), at least 1. Recompute whenever the bitpool changes. */
#define BTA_MEDIA_HDR 13
int bta_frames_per_packet(int mtu, int frame_len);

/* Media queue depth (packets waiting for the radio) = worst-case added
 * latency before the oldest packet is dropped. Low latency (default):
 * ~200 ms, for games. Stable: ~1 s (the 1.0.x behaviour), rides out
 * longer radio stalls without dropouts. */
#define BTA_QUEUE_LOW_MS     200
#define BTA_QUEUE_STABLE_MS 1000
#define BTA_QUEUE_MIN_PKTS     4
/* Packets that hold about target_ms of audio at pkt_ms per packet
 * (rounded to nearest), at least BTA_QUEUE_MIN_PKTS. */
int bta_media_queue_cap(int pkt_ms, int target_ms);

/* Latency target picked on the page (per headset), ms. */
#define BTA_LAT_MIN_MS        40
#define BTA_LAT_MAX_MS       400   /* by hand; Auto stays within BTA_LAT_AUTO_MAX_MS */
#define BTA_QUEUE_FLOOR_PKTS   8   /* btlink never queues fewer packets */
int bta_latency_clamp(int ms);
/* Below the default target the packets get shorter, so the queue floor
 * (BTA_QUEUE_FLOOR_PKTS) still fits in target_ms. Frames/packet ceiling,
 * 0 = no ceiling (MTU fit). */
int bta_latency_frames_cap(int target_ms, int rate_hz, int samples_per);

/* Rough end-to-end delay, PS5 capture to the headset's speaker. Only an
 * estimate: the console's own audio path before capture is not counted,
 * and without a sink delay report the headset's buffer is a typical value. */
#define BTA_CAPTURE_MS      21   /* one 1024-frame capture read at 48 kHz */
#define BTA_SINK_TYPICAL_MS 150  /* A2DP sink jitter buffer when it reports nothing */
typedef struct {
    int total_ms, capture_ms, packet_ms, queue_ms, radio_ms, sink_ms;
    int sink_reported;          /* sink_ms came from an AVDTP delay report */
} bta_latency;
/* queue_x10 = average backlog in packets x10; sink_x10 = delay report
 * (1/10 ms, 0 = none). */
void bta_latency_estimate(bta_latency *o, int pkt_ms, int queue_x10, int radio_gap_ms,
                         int sink_x10);

/* Low buffer targets (under BTA_QUEUE_LOW_MS) use short packets; when the
 * link then drops packets the target in effect steps back up by
 * BTA_LAT_STEP_MS after BTA_LAT_BAD_S seconds with drops (never above
 * BTA_QUEUE_LOW_MS), and one step down again after BTA_LAT_GOOD_S clean
 * seconds. The slider value itself is never changed. */
#define BTA_LAT_STEP_MS   30
#define BTA_LAT_BAD_DPM    6     /* drops per minute that make a bad second */
#define BTA_LAT_BAD_S      5
#define BTA_LAT_GOOD_S    60
typedef struct { int extra_ms, bad_s, good_s; } bta_lat_backoff;
void bta_lat_backoff_init(bta_lat_backoff *b);
/* Once a second: target = slider value, dpm = smoothed drops per minute.
 * Returns the target in effect (target + step-back). */
int  bta_lat_backoff_tick(bta_lat_backoff *b, int target_ms, int drops_per_min);
/* Target in effect without a tick (after the slider moved). */
int  bta_lat_effective(const bta_lat_backoff *b, int target_ms);

/* Adaptive latency ("Auto", per headset): the buffer target goes down in
 * small steps while the link stays drop-free and up when an occasional
 * radio stall overflows it. The lowest level that dropped is remembered,
 * so it settles just above it; after a long clean stretch it tries below
 * once more. A buffer only fixes occasional stalls: at most
 * BTA_LAT_AUTO_MAX_RAISES steps above where the stream started and never
 * above BTA_LAT_AUTO_MAX_MS. A high drop rate means the link cannot carry
 * the stream at all (credits / airtime): no raise, and a raise already
 * made is undone (more buffer only adds delay). Fed once a second with the
 * packets dropped in that second. */
#define BTA_LAT_AUTO_MIN_MS     60
#define BTA_LAT_AUTO_MAX_MS    260
#define BTA_LAT_AUTO_TRUST_MS  250   /* a saved start level above this: start at 200 */
#define BTA_LAT_AUTO_UP_MS      40   /* step up after drops */
#define BTA_LAT_AUTO_MAX_RAISES  2   /* steps above the start level per stream */
#define BTA_LAT_AUTO_DOWN_MS    10   /* step down after a clean stretch */
#define BTA_LAT_AUTO_WIN_S      10   /* drops counted over the last 10 s */
#define BTA_LAT_AUTO_BAD_DROPS   3   /* ... this many: a stall the buffer can cover */
#define BTA_LAT_AUTO_LINK_DROPS 15   /* ... this many (90/min): the link, not the buffer */
#define BTA_LAT_AUTO_GOOD_S     45   /* clean seconds before each step down */
#define BTA_LAT_AUTO_GOOD_DROP_S 90  /* ... once this stream has dropped at all */
#define BTA_LAT_AUTO_DOWN_WATCH_S 20 /* drops this soon after a step down: it caused them */
#define BTA_LAT_AUTO_REPROBE_S 1800  /* clean at the floor this long: try below it */
#define BTA_LAT_AUTO_SETTLE_S    3   /* after a change: the queue drains to the new cap */
#define BTA_LAT_AUTO_START_S    10   /* stream start: link setup drops do not count */
typedef struct {
    int cur_ms;       /* target in effect */
    int start_ms;     /* where this stream started (raises are counted from it) */
    int fail_ms;      /* highest level that dropped (0 = none known) */
    int win[BTA_LAT_AUTO_WIN_S], wi;   /* drops per second, last 10 s */
    int good_s;       /* clean seconds since the last drop / change */
    int ignore_s;     /* seconds left whose drops are not counted */
    int safe_ms;      /* level held clean before a probe below the floor (0 none) */
    int link_bad;     /* drop rate too high for a buffer to help */
    int since_s;      /* counted seconds since the last change */
    int prev_ms;      /* level before the last step down */
    int down_s;       /* seconds since that step down (-1: none being watched) */
    int floor_ms;     /* a step down to below this flooded: not again this stream */
    int had_drops;    /* this stream dropped (after its start): slower steps down */
    int recover;      /* set with a revert: the caller trims the queue, then clears it */
} bta_lat_auto;
/* start_ms: the level learned last time for this headset (0 = 200 ms). */
void bta_lat_auto_init(bta_lat_auto *a, int start_ms);
/* Once a second. Returns the target in effect; *changed set to -1 / 0 / +1.
 * a->link_bad tells the caller the drops are a link problem. */
int  bta_lat_auto_tick(bta_lat_auto *a, int dropped_this_s, int *changed);
int  bta_lat_auto_clamp(int ms);

#endif
