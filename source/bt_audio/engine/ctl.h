/* Bluetooth audio for AniketosHEN.
 * Ported from HearBridge-PS5 (https://github.com/X-F1REBALL-X/HearBridge-PS5),
 * Copyright (C) 2026 X-F1REBALL-X, licensed under GPL-3.0-or-later. */
/* Shared state between the streaming loop and the Toolbox (glue/service.cpp).
 * Developed by X-F1REBALL-X. */
#ifndef BT_AUDIO_CTL_H
#define BT_AUDIO_CTL_H

#include <pthread.h>

#define BTA_GAIN_DEFAULT_PCT 250   /* software base gain, middle of the slider */
#define BTA_GAIN_MAX_PCT     500

typedef struct {
    pthread_mutex_t mu;
    /* controls (Toolbox -> stream loop) */
    int gain_pct;          /* 0..500: software base gain */
    int gain_dirty;        /* persist gain_pct to the gain file */
    int muted;
    int tone;              /* web tone toggle (or the tone file) */
    int req_hs_volume;     /* 0..127 to send as SetAbsoluteVolume, -1 none */
    int req_connect, req_disconnect, req_stop, req_reset;
    int paused;            /* user pressed Disconnect: stay idle */
    int latency_ms;        /* media queue target, 60..1000 ms (per headset) */
    int codec_pref;        /* BTA_CODEC_* picked on the page (per headset) */
    int prefs_dirty;       /* per-headset settings changed: save them */
    int codec_avail;       /* bit per BTA_CODEC_* the current sink takes (0 = unknown) */
    int eq_on;             /* equalizer (per headset) */
    int eq_db[5];          /* -12..12 dB: 80 Hz shelf, 250, 1k, 3.5k, 10 kHz shelf */
    unsigned eq_seq;       /* bumped on every change (stream loop re-designs) */
    int night;             /* night mode compressor (per headset) */
    int night_db10;        /* its gain right now, tenths of a dB (status) */
    int batt_alert;        /* last low battery heads-up: 20 / 10, 0 none */
    unsigned batt_alert_seq; /* bumped with each one (the page toasts once) */
    int rest_watch;        /* 1 = rest mode requests can be seen */
    /* status (stream loop -> Toolbox) */
    char state[32];        /* idle / connecting / streaming / reconnecting / paused */
    char device[64];
    char detail[96];       /* full status line (e.g. "waiting-selection 3") */
    char why[16];          /* short disconnect reason key, "" if none */
    char devices_path[96]; /* devices.json written by the scan */
    int lat_total, lat_capture, lat_packet, lat_queue, lat_radio, lat_sink; /* estimate, ms */
    int lat_sink_reported; /* lat_sink from an AVDTP delay report */
    char select_path[96];  /* select.txt read by the chooser */
    char saved_path[96];   /* saved.json: paired headsets (no keys) */
    int hs_volume;         /* 0..127, -1 unknown */
    int avrcp;             /* btlink_avrcp_state() bits */
    long pkts, frames, empty_reads, uptime_s;
    int peak_milli;        /* capture peak x1000 (last second) */
    int out_peak_milli;    /* after gain/limiter */
    char codec[24];        /* e.g. "SBC" / "SBC-XQ" (empty = none) */
    int sample_rate, bitpool, backlog;
    int per_packet;        /* SBC frames per media packet */
    int bitpool_lo, bitpool_hi; /* adaptive range */
    long dropped;          /* media packets dropped (radio too slow) */
    int xq_low;            /* SBC-XQ held under BTA_XQ_LOW_BP: tell the page */
    int chip_vid, chip_pid; /* Bluetooth controller USB IDs, -1 until known */
    int bt_external;       /* 1: a USB adapter (ours alone), 0: console chip */
    char bt_node[20];      /* its ugen node, "" until known */
    char bt_pref[20];      /* auto|internal|usb|ugenX.Y from the adapter file */
#define BTA_BT_NODES_MAX 8
#define BTA_BT_ADAPTER_LABEL 24
    int bt_nodes_n;        /* candidate ugen nodes for Settings (legacy) */
    char bt_nodes[BTA_BT_NODES_MAX][20]; /* "ugenX.Y" without /dev/ */
    /* Real Bluetooth adapters for the Settings picker (hubs filtered out). */
    int bt_adapters_n;
    struct {
        char node[20];     /* ugenX.Y */
        char label[BTA_BT_ADAPTER_LABEL]; /* Realtek, CSR, Console chip, Realtek 2 */
        int vid, pid;
        int internal;      /* 1 = console chip */
    } bt_adapters[BTA_BT_NODES_MAX];
    int req_adapter;       /* page picked a controller: reopen Bluetooth */
#define BTA_EVENT_N   14
#define BTA_EVENT_LEN 80
    char events[BTA_EVENT_N][BTA_EVENT_LEN]; /* last codec switches / disconnects */
    int event_n;
    unsigned cmd_seq;      /* bumped by the web thread for each select.txt command */
    /* headset extras (stream loop -> web) */
    int battery;           /* AVRCP battery status 0..4, -1 unknown */
    long page_seen_ms;          /* last status request of the Toolbox page (monotonic ms) */
    unsigned long status_polls; /* status requests: the page is open while it moves */
    int batt_pct;          /* HFP battery percent 0..100, -1 unknown */
    int batt_src;          /* 0 none, 1 HF indicator (exact), 2 Apple (10 % steps) */
    int batt_none;         /* connected a while, the headset reported nothing */
    int hs_moves;          /* volume changes made on the headset itself */
    int key_vol;           /* earbud next / previous keys change the volume (all headsets, default on) */
    int key_vol_dirty;     /* write key_vol down */
    int link_rssi, link_lq; /* HCI Read RSSI (127 unknown) / Link Quality (-1 unknown) */
    int link_score;        /* 0..100, -1 unknown (linkq.h) */
    int drops_min;         /* media packets dropped per minute (smoothed) */
    int lat_backoff_ms;    /* low buffer target stepped back this much (drops) */
    int latency_auto;      /* adaptive latency on (per headset); the slider is manual */
    int lat_auto_ms;       /* adaptive latency: target in effect now, 0 = not streaming */
    int lat_normal_ms;     /* last delay estimate at the default 200 ms target, 0 none */
    long t0_s;             /* monotonic seconds at ctl_init (uptime base) */
} bta_ctl_t;

extern bta_ctl_t bta_shared;

void ctl_init(bta_ctl_t *c);
/* Zero the per-link status (counters, format, AVRCP, meters); with
 * drop_device also forget the device name. Caller holds the lock. */
void ctl_clear_link(bta_ctl_t *c, int drop_device);
/* Remember one short line for the page (codec switch or disconnect).
 * Drops the oldest when the list is full. Locks itself. */
void ctl_event(bta_ctl_t *c, const char *line);
/* Same, caller already holds the lock. */
void ctl_event_locked(bta_ctl_t *c, const char *line);
/* Seconds since the engine started. */
long ctl_uptime_s(const bta_ctl_t *c);
#define CTL_LOCK(c)   pthread_mutex_lock(&(c)->mu)
#define CTL_UNLOCK(c) pthread_mutex_unlock(&(c)->mu)

/* Effective software gain (x1000) from base gain, mute and headset volume.
 * hs_volume < 0 (no absolute volume) → base gain only. */
int ctl_effective_gain_milli(int gain_pct, int muted, int hs_volume);

#endif
