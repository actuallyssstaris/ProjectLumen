/* Bluetooth audio for AniketosHEN.
 * Ported from HearBridge-PS5 (https://github.com/X-F1REBALL-X/HearBridge-PS5),
 * Copyright (C) 2026 X-F1REBALL-X, licensed under GPL-3.0-or-later. */
/* Developed by X-F1REBALL-X. */
#include "ctl.h"
#include "rate.h"

#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

static long mono_s(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long)ts.tv_sec;
}

long ctl_uptime_s(const bta_ctl_t *c) { return mono_s() - c->t0_s; }

bta_ctl_t bta_shared;

void ctl_init(bta_ctl_t *c)
{
    memset(c, 0, sizeof *c);
    pthread_mutex_init(&c->mu, NULL);
    c->gain_pct = BTA_GAIN_DEFAULT_PCT;
    c->req_hs_volume = -1;
    c->hs_volume = -1;
    c->key_vol = 1;
    c->chip_vid = c->chip_pid = -1;
    c->bt_pref[0] = 0;
    c->bt_nodes_n = 0;
    c->bt_adapters_n = 0;
    c->req_adapter = 0;
    c->battery = -1;
    c->batt_pct = -1;
    c->batt_src = 0;
    c->batt_none = 0;
    c->link_rssi = 127;
    c->link_lq = -1;
    c->link_score = -1;
    c->latency_ms = BTA_QUEUE_LOW_MS;
    c->latency_auto = 1;
    strcpy(c->state, "starting");
    c->t0_s = mono_s();
}

/* Headset volume 0..127 scales the base gain linearly (127 = full base
 * gain), so the headset's own volume buttons / app move our level too. */
int ctl_effective_gain_milli(int gain_pct, int muted, int hs_volume)
{
    long g;
    if (muted) return 0;
    if (gain_pct < 0) gain_pct = 0;
    if (gain_pct > BTA_GAIN_MAX_PCT) gain_pct = BTA_GAIN_MAX_PCT;
    {
        /* Up to 100 %: linear. Above, the boost follows pct^1.43 so the top
         * of the slider uses the headroom the quiet console capture leaves
         * (500 % = x10, +20 dB); the limiter keeps it clean. */
        static const int pts[5] = { 1000, 2694, 4818, 7262, 10000 };   /* 100..500 % */
        if (gain_pct <= 100) g = (long)gain_pct * 10;
        else {
            int k = (gain_pct - 100) / 100, f = (gain_pct - 100) % 100;
            if (k >= 4) g = pts[4];
            else g = pts[k] + (long)(pts[k + 1] - pts[k]) * f / 100;
        }
    }
    if (hs_volume >= 0) g = g * (hs_volume > 127 ? 127 : hs_volume) / 127;
    return (int)g;
}

void ctl_clear_link(bta_ctl_t *c, int drop_device)
{
    if (drop_device) c->device[0] = 0;
    c->hs_volume = -1;
    c->avrcp = 0;
    c->battery = -1;
    c->batt_pct = -1;
    c->batt_src = 0;
    c->batt_none = 0;
    c->link_rssi = 127;
    c->link_lq = -1;
    c->link_score = -1;
    c->drops_min = 0;
    c->pkts = c->frames = c->empty_reads = c->dropped = 0;
    c->peak_milli = c->out_peak_milli = 0;
    c->codec[0] = 0;
    c->codec_avail = 0;
    c->xq_low = 0;
    c->sample_rate = c->bitpool = c->backlog = 0;
    c->per_packet = c->bitpool_lo = c->bitpool_hi = 0;
}

void ctl_event_locked(bta_ctl_t *c, const char *line)
{
    if (!c || !line || !line[0]) return;
    if (c->event_n && strcmp(c->events[c->event_n - 1], line) == 0) return;
    if (c->event_n >= BTA_EVENT_N) {
        memmove(c->events[0], c->events[1], sizeof c->events[0] * (BTA_EVENT_N - 1));
        c->event_n = BTA_EVENT_N - 1;
    }
    snprintf(c->events[c->event_n], sizeof c->events[0], "%s", line);
    c->event_n++;
}

void ctl_event(bta_ctl_t *c, const char *line)
{
    if (!c || !line || !line[0]) return;
    CTL_LOCK(c);
    ctl_event_locked(c, line);
    CTL_UNLOCK(c);
}
