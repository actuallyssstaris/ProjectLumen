/* Bluetooth audio for AniketosHEN.
 * Ported from HearBridge-PS5 (https://github.com/X-F1REBALL-X/HearBridge-PS5),
 * Copyright (C) 2026 X-F1REBALL-X, licensed under GPL-3.0-or-later. */
/* 5-band equalizer on the PCM before SBC encoding: low shelf (bass),
 * three peaking bands, high shelf (treble). Biquads from the RBJ audio EQ
 * cookbook, float, per channel. A preamp of minus the largest boost keeps
 * headroom; the soft limiter in gain.c catches what is left.
 * Pure (no libm: the payload imports only what 1.0.2 did), host tested.
 * Developed by X-F1REBALL-X. */
#ifndef BT_AUDIO_EQ_H
#define BT_AUDIO_EQ_H

#define BTA_EQ_NB 5

typedef struct { float b0, b1, b2, a1, a2; } bta_biquad;

typedef struct bta_eq_s {
    int on;                    /* enabled and at least one band != 0 dB */
    int db[BTA_EQ_NB];
    float preamp;              /* linear, <= 1 */
    int active[BTA_EQ_NB];      /* band does anything */
    bta_biquad bq[BTA_EQ_NB];
    float z[BTA_EQ_NB][2][2];   /* per band, per channel: transposed DF-II state */
} bta_eq;

extern const int  bta_eq_hz[BTA_EQ_NB];   /* 80, 250, 1000, 3500, 10000 */

void  bta_eq_init(bta_eq *e);
/* New settings (dB per band, -12..12). Keeps the filter state, so a change
 * while streaming does not click. */
void  bta_eq_set(bta_eq *e, int on, const int db[BTA_EQ_NB], int sample_rate);
/* Interleaved stereo float in place (no preamp). */
void  bta_eq_process(bta_eq *e, float *lr, int frames);
/* Response of the current settings at hz, in dB (filters only). */
float bta_eq_response_db(const bta_eq *e, float hz, int sample_rate);

/* Small math without libm (exported for the tests). */
double bta_sin(double x);
double bta_cos(double x);
double bta_pow10(double x);
double bta_sqrt(double x);
double bta_log10(double x);

#endif
