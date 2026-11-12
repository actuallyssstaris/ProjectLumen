/* Bluetooth audio for AniketosHEN.
 * Ported from HearBridge-PS5 (https://github.com/X-F1REBALL-X/HearBridge-PS5),
 * Copyright (C) 2026 X-F1REBALL-X, licensed under GPL-3.0-or-later. */
/* Per-headset settings (codec, latency target, equalizer), one small text
 * file per Bluetooth address under /data/AniketosHEN/bt_audio/prefs/.
 * Parsing and formatting are pure so the host tests cover them. */
#ifndef BT_AUDIO_HSPREFS_H
#define BT_AUDIO_HSPREFS_H

#include "bta_paths.h"

#define BTA_PREFS_DIR BTA_STATE_DIR "/prefs"

enum { BTA_CODEC_AUTO = 0, BTA_CODEC_SBC = 1, BTA_CODEC_SBC_HQ = 2, BTA_CODEC_SBC_XQ = 3, BTA_CODEC_N };

#define BTA_EQ_BANDS   5
#define BTA_EQ_MAX_DB 12

#define BTA_LAT_MIN_MS      40
#define BTA_LAT_MAX_MS     400
#define BTA_LAT_DEFAULT_MS 200

typedef struct {
    int codec;               /* BTA_CODEC_* (what the user picked) */
    int auto_no_xq;          /* auto: SBC-XQ did not hold on this link, use SBC */
    int latency_ms;          /* media queue target */
    int eq_on;
    int eq_db[BTA_EQ_BANDS];  /* -12..+12 dB per band */
    int gain_pct;            /* software gain, -1 = not in the file yet */
    int gain_user;           /* 1 = the user set gain_pct for this headset */
    int hs_vol;              /* headset volume 0..127 the user set, -1 none */
    int held_codec;          /* codec that actually held last time, 0 = none */
    int held_bp;             /* bitpool that held with it, 0 = none */
    int night;               /* night mode (dynamic range compression) */
    int lat_auto;            /* adaptive latency: 1 on, 0 the slider, -1 not in the file */
    int lat_learned;         /* adaptive latency: level that held last time, ms (0 none) */
} bta_prefs;

/* Start values for a headset the user has not set: software gain in the
 * middle of the slider, headset volume 50 %. */
#define BTA_PREFS_GAIN_DEFAULT 250
#define BTA_PREFS_HS_VOL_DEFAULT 64

void bta_prefs_default(bta_prefs *p);
/* Adaptive latency on? Files from before it: on unless the user moved the
 * slider off the 200 ms default (their own value is kept). */
int  bta_prefs_lat_auto(const bta_prefs *p);
/* Gain to use: the user's own for this headset, else BTA_PREFS_GAIN_DEFAULT.
 * Old files carry an automatically saved gain= with no gain_user=1: ignored. */
int  bta_prefs_gain(const bta_prefs *p);
/* Headset volume to send on connect: the user's, else 64 (50 %). */
int  bta_prefs_hs_volume(const bta_prefs *p);
/* A headset with no saved file: keep whatever else was copied off the page,
 * but the buffer target is the default (200 ms), not an old 1 s mode. */
void bta_prefs_new_headset(bta_prefs *p);
/* Parse "key=value" lines; unknown keys and bad values are ignored. */
void bta_prefs_parse(bta_prefs *p, const char *text);
int  bta_prefs_format(const bta_prefs *p, char *out, int max);
const char *bta_codec_key(int codec);        /* "auto", "sbc", "hq", "xq" */
int  bta_codec_from_key(const char *s);      /* -1 if unknown */
/* <dir>/<AABBCCDDEEFF>.txt from a wire-order (little-endian) address. */
void bta_prefs_path(const char *dir, const unsigned char addr[6], char *out, int max);
/* 1 if a file was read. */
int  bta_prefs_load(const char *dir, const unsigned char addr[6], bta_prefs *p);
int  bta_prefs_save(const char *dir, const unsigned char addr[6], const bta_prefs *p);

#endif
