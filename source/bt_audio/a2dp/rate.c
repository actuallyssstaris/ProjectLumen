/* Bluetooth audio for AniketosHEN.
 * Ported from HearBridge-PS5 (https://github.com/X-F1REBALL-X/HearBridge-PS5),
 * Copyright (C) 2026 X-F1REBALL-X, licensed under GPL-3.0-or-later. */
/* Developed by X-F1REBALL-X. */
#include "rate.h"
#include <string.h>

#define DOWN_GAP_MS   300   /* at most one step down per this */
#define UP_CALM_MS   4000   /* no late packet this long before stepping up */
#define UP_GAP_MS    2000   /* and at most one step up per this */
#define CAP_HOLD_MS 30000   /* a bitpool that congested the link: retry after this */
#define LATE_CALM_MS  200   /* late packets this long: not calm (no step up) */
#define LATE_MS       600   /* late packets this long: -1 */
#define LATE_BIG_MS   300   /* half the room late this long: -3 */

int bta_frames_per_packet(int mtu, int frame_len)
{
    int n;
    if (frame_len <= 0) return 1;
    n = (mtu - BTA_MEDIA_HDR) / frame_len;
    if (n > 15) n = 15;
    if (n < 1) n = 1;
    return n;
}

int bta_media_queue_cap(int pkt_ms, int target_ms)
{
    int n;
    if (pkt_ms < 1) pkt_ms = 1;
    if (target_ms < 0) target_ms = 0;
    n = (target_ms + pkt_ms / 2) / pkt_ms;
    return n < BTA_QUEUE_MIN_PKTS ? BTA_QUEUE_MIN_PKTS : n;
}

void bta_rate_init(bta_rate *r, int lo, int hi, int start, long now_ms)
{
    r->lo = lo > BTA_RATE_FLOOR ? lo : BTA_RATE_FLOOR;
    r->hi = hi < BTA_RATE_CEIL ? hi : BTA_RATE_CEIL;
    if (r->lo > hi) r->lo = hi;           /* range above the floor: stay inside it */
    if (r->hi < lo) r->hi = lo;
    if (r->lo > r->hi) r->lo = r->hi;
    r->cur = start < r->lo ? r->lo : start > r->hi ? r->hi : start;
    r->t_down = r->t_up = -100000;
    r->t_calm = now_ms;
    r->last_drops = 0;
    r->downs = r->ups = 0;
    r->cap = 0;
    r->t_cap = -100000;
    r->t_late = -1;
    r->hold_until = -100000;
}

void bta_rate_set_ceiling(bta_rate *r, int cfg_hi, int ceil)
{
    int hi = cfg_hi < ceil ? cfg_hi : ceil;
    if (hi < r->lo) hi = r->lo;
    r->hi = hi;
    if (r->cur > hi) r->cur = hi;
}

void bta_rate_not_calm(bta_rate *r, long now_ms)
{
    r->t_calm = now_ms;
}

void bta_rate_hold_floor(bta_rate *r, long now_ms, long until)
{
    r->hold_until = until;
    if (r->cur != r->lo) {
        r->cur = r->lo;
        r->t_down = now_ms;
        r->downs++;
    }
    r->t_calm = until;
}

int bta_rate_update(bta_rate *r, long now, int queue, int qmax, long drops)
{
    int dropped = drops > r->last_drops, step = 0;
    int late = queue - BTA_RATE_SLACK, room = qmax - BTA_RATE_SLACK;
    long late_ms = 0;

    r->last_drops = drops;
    if (now < r->hold_until) {            /* a dip: floor, nothing else */
        r->cur = r->lo;
        r->t_calm = r->hold_until;
        r->t_late = -1;
        return r->cur;
    }
    if (room < 2) room = 2;
    /* Late packets only count once they persist: bursty completion events
     * (e.g. a 96 ms gap) fill the queue for a moment and it drains again
     * by itself; a link that is really too slow keeps it full. */
    if (late > 0) {
        if (r->t_late < 0) r->t_late = now;
        late_ms = now - r->t_late;
    } else {
        r->t_late = -1;
    }
    if (dropped) step = -4;                                          /* lost audio */
    else if (late > 0 && late * 2 >= room && late_ms >= LATE_BIG_MS) step = -3;
    else if (late > 0 && late_ms >= LATE_MS) step = -1;              /* stays behind */

    if (step < 0) {
        r->t_calm = now;
        if (now - r->t_down >= DOWN_GAP_MS && r->cur > r->lo) {
            if (step <= -3) {             /* this bitpool is too much for the link */
                r->cap = r->cur - 1;
                r->t_cap = now;
            }
            r->cur += step;
            if (r->cur < r->lo) r->cur = r->lo;
            r->t_down = now;
            r->t_late = late > 0 ? now : -1;   /* judge the new bitpool afresh */
            r->downs++;
        }
        return r->cur;
    }
    if (late_ms >= LATE_CALM_MS) {        /* not calm */
        r->t_calm = now;
        return r->cur;
    }
    if (now - r->t_calm >= UP_CALM_MS && now - r->t_up >= UP_GAP_MS &&
        now - r->t_down >= UP_CALM_MS && r->cur < r->hi) {
        int top = r->hi;
        if (r->cap && now - r->t_cap < CAP_HOLD_MS && r->cap < top) top = r->cap;
        if (r->cur < top) {
            r->cur += r->cur + 8 <= top ? 2 : 1;
            if (r->cur > top) r->cur = top;
            r->t_up = now;
            r->ups++;
        }
    }
    return r->cur;
}

int bta_rate_settled(const bta_rate *r, long now)
{
    if (!r || r->t_late >= 0) return 0;
    if (now - r->t_calm < UP_CALM_MS) return 0;
    if (now - r->t_down < UP_CALM_MS) return 0;
    return 1;
}

int bta_latency_clamp(int ms)
{
    return ms < BTA_LAT_MIN_MS ? BTA_LAT_MIN_MS : ms > BTA_LAT_MAX_MS ? BTA_LAT_MAX_MS : ms;
}

int bta_latency_frames_cap(int target_ms, int rate_hz, int samples_per)
{
    int n;
    if (target_ms >= BTA_QUEUE_LOW_MS || rate_hz <= 0 || samples_per <= 0) return 0;
    n = (int)((long)target_ms * rate_hz / ((long)BTA_QUEUE_FLOOR_PKTS * samples_per * 1000L));
    return n < 2 ? 2 : n;
}

void bta_latency_estimate(bta_latency *o, int pkt_ms, int queue_x10, int radio_gap_ms,
                         int sink_x10)
{
    o->capture_ms = BTA_CAPTURE_MS;
    o->packet_ms = pkt_ms > 0 ? pkt_ms : 0;               /* filling one packet */
    o->queue_ms = queue_x10 > 0 ? (queue_x10 * o->packet_ms + 5) / 10 : 0;
    /* One completion gap on average before the controller has sent it. */
    o->radio_ms = radio_gap_ms > 0 ? (radio_gap_ms > 500 ? 500 : radio_gap_ms) : 0;
    o->sink_reported = sink_x10 > 0;
    o->sink_ms = sink_x10 > 0 ? (sink_x10 + 5) / 10 : BTA_SINK_TYPICAL_MS;
    o->total_ms = o->capture_ms + o->packet_ms + o->queue_ms + o->radio_ms + o->sink_ms;
}

void bta_lat_backoff_init(bta_lat_backoff *b)
{
    b->extra_ms = b->bad_s = b->good_s = 0;
}

int bta_lat_effective(const bta_lat_backoff *b, int target)
{
    int t = bta_latency_clamp(target), e;
    if (t >= BTA_QUEUE_LOW_MS) return t;
    e = t + b->extra_ms;
    return e > BTA_QUEUE_LOW_MS ? BTA_QUEUE_LOW_MS : e;
}

int bta_lat_auto_clamp(int ms)
{
    if (ms <= 0) return BTA_QUEUE_LOW_MS;
    return ms < BTA_LAT_AUTO_MIN_MS ? BTA_LAT_AUTO_MIN_MS : ms > BTA_LAT_AUTO_MAX_MS ? BTA_LAT_AUTO_MAX_MS : ms;
}

void bta_lat_auto_init(bta_lat_auto *a, int start_ms)
{
    memset(a, 0, sizeof *a);
    if (start_ms > BTA_LAT_AUTO_TRUST_MS) start_ms = 0;   /* not trusted: 200 ms */
    a->cur_ms = a->start_ms = bta_lat_auto_clamp(start_ms);
    a->ignore_s = BTA_LAT_AUTO_START_S;
    a->down_s = -1;
}

static int lat_auto_sum(const bta_lat_auto *a)
{
    int i, n = 0;
    for (i = 0; i < BTA_LAT_AUTO_WIN_S; i++) n += a->win[i];
    return n;
}

static void lat_auto_changed(bta_lat_auto *a)
{
    memset(a->win, 0, sizeof a->win);
    a->good_s = 0;
    a->since_s = 0;
    a->ignore_s = BTA_LAT_AUTO_SETTLE_S;
}

int bta_lat_auto_tick(bta_lat_auto *a, int d, int *changed)
{
    int sum, top;
    if (changed) *changed = 0;
    if (d < 0) d = 0;
    if (a->down_s >= 0) {
        /* Watching a step down: drops this soon mean the lower level caused
         * them (the Coral CM835: 200 -> 190 ms, then 350 drops/min). Back to
         * the level that held, at once, and never below it this stream.
         * Not a link problem: the link was clean at the level above. */
        int recent = d;
        int i;
        for (i = 0; i < BTA_LAT_AUTO_WIN_S; i++) recent += a->win[i];
        if (++a->down_s > BTA_LAT_AUTO_DOWN_WATCH_S) {
            a->down_s = -1;
        } else if (d >= BTA_LAT_AUTO_BAD_DROPS || recent >= BTA_LAT_AUTO_BAD_DROPS) {
            if (a->cur_ms > a->fail_ms) a->fail_ms = a->cur_ms;
            a->cur_ms = a->prev_ms > a->cur_ms ? a->prev_ms : a->cur_ms + BTA_LAT_AUTO_DOWN_MS;
            if (a->cur_ms > BTA_LAT_AUTO_MAX_MS) a->cur_ms = BTA_LAT_AUTO_MAX_MS;
            if (a->cur_ms > a->floor_ms) a->floor_ms = a->cur_ms;
            if (a->start_ms < a->floor_ms) a->start_ms = a->floor_ms;
            a->link_bad = 0;
            a->had_drops = 1;
            a->down_s = -1;
            a->safe_ms = 0;
            lat_auto_changed(a);
            a->ignore_s = BTA_LAT_AUTO_SETTLE_S + 2;   /* the trimmed queue refills */
            a->recover = 1;
            if (changed) *changed = 1;
            return a->cur_ms;
        }
    }
    if (a->ignore_s > 0) {
        a->ignore_s--;
        return a->cur_ms;
    }
    a->win[a->wi] = d;
    a->wi = (a->wi + 1) % BTA_LAT_AUTO_WIN_S;
    a->since_s++;
    if (d > 0) a->had_drops = 1;
    sum = lat_auto_sum(a);
    if (sum >= BTA_LAT_AUTO_LINK_DROPS) {
        /* Far more than a stall: the link cannot carry the stream. A
         * bigger buffer would only add delay, so no more raises; a smaller
         * one could only drop more, so the level is held as it is. */
        a->link_bad = 1;
        a->good_s = 0;
        return a->cur_ms;
    }
    if (sum == 0) a->link_bad = 0;
    if (d > 0) {
        a->good_s = 0;
        /* A further raise only after a full window at the raised level:
         * if the drops go on at a link-sized rate it never comes. */
        if (sum >= BTA_LAT_AUTO_BAD_DROPS && !a->link_bad &&
            (a->cur_ms <= a->start_ms || a->since_s >= BTA_LAT_AUTO_WIN_S)) {
            if (a->cur_ms > a->fail_ms) a->fail_ms = a->cur_ms;
            top = a->start_ms + BTA_LAT_AUTO_MAX_RAISES * BTA_LAT_AUTO_UP_MS;
            if (top > BTA_LAT_AUTO_MAX_MS) top = BTA_LAT_AUTO_MAX_MS;
            if (a->cur_ms < top) {
                /* A probe below the floor failed: straight back to the
                 * level that held, not a full step above it. */
                if (a->safe_ms > a->cur_ms && a->safe_ms <= a->cur_ms + BTA_LAT_AUTO_UP_MS)
                    a->cur_ms = a->safe_ms;
                else
                    a->cur_ms += BTA_LAT_AUTO_UP_MS;
                if (a->cur_ms > top) a->cur_ms = top;
                a->safe_ms = 0;
                lat_auto_changed(a);
                if (changed) *changed = 1;
            }
        }
        return a->cur_ms;
    }
    a->good_s++;
    if (a->cur_ms <= BTA_LAT_AUTO_MIN_MS) return a->cur_ms;
    if (a->cur_ms - BTA_LAT_AUTO_DOWN_MS < a->floor_ms) return a->cur_ms;   /* flooded below */
    if (a->cur_ms - BTA_LAT_AUTO_DOWN_MS <= a->fail_ms) {
        /* At the floor: stay, but try below it after a long clean stretch. */
        if (a->good_s < BTA_LAT_AUTO_REPROBE_S) return a->cur_ms;
        a->fail_ms = 0;
        a->safe_ms = a->cur_ms;
    } else if (a->good_s < (a->had_drops ? BTA_LAT_AUTO_GOOD_DROP_S : BTA_LAT_AUTO_GOOD_S)) {
        return a->cur_ms;
    }
    a->prev_ms = a->cur_ms;
    a->cur_ms -= BTA_LAT_AUTO_DOWN_MS;
    if (a->cur_ms < BTA_LAT_AUTO_MIN_MS) a->cur_ms = BTA_LAT_AUTO_MIN_MS;
    if (a->cur_ms < a->start_ms) a->start_ms = a->cur_ms;   /* raises count from the lowest held */
    lat_auto_changed(a);
    a->down_s = 0;
    if (changed) *changed = -1;
    return a->cur_ms;
}

int bta_lat_backoff_tick(bta_lat_backoff *b, int target, int dpm)
{
    int t = bta_latency_clamp(target);
    if (t >= BTA_QUEUE_LOW_MS) {               /* default buffer: nothing to step back */
        bta_lat_backoff_init(b);
        return t;
    }
    if (dpm >= BTA_LAT_BAD_DPM) {
        b->good_s = 0;
        if (++b->bad_s >= BTA_LAT_BAD_S && t + b->extra_ms < BTA_QUEUE_LOW_MS) {
            b->extra_ms += BTA_LAT_STEP_MS;
            b->bad_s = 0;
        }
    } else if (dpm == 0) {
        b->bad_s = 0;
        if (++b->good_s >= BTA_LAT_GOOD_S && b->extra_ms > 0) {
            b->extra_ms -= BTA_LAT_STEP_MS;
            if (b->extra_ms < 0) b->extra_ms = 0;
            b->good_s = 0;
        }
    } else {
        b->bad_s = 0;
    }
    if (t + b->extra_ms > BTA_QUEUE_LOW_MS) b->extra_ms = BTA_QUEUE_LOW_MS - t;
    return bta_lat_effective(b, t);
}
