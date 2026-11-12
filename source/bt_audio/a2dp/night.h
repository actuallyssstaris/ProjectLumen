/* Bluetooth audio for AniketosHEN.
 * Ported from HearBridge-PS5 (https://github.com/X-F1REBALL-X/HearBridge-PS5),
 * Copyright (C) 2026 X-F1REBALL-X, licensed under GPL-3.0-or-later. */
/* Night mode: a gentle dynamic range compressor on the game audio before
 * the equalizer / gain / limiter and the SBC encoder. Loud bits (explosions)
 * come down, quiet bits (dialogue, footsteps) come up; silence stays silent.
 * Interleaved stereo s16, stereo-linked, pure C so the host tests run it.
 * Developed by X-F1REBALL-X. */
#ifndef BT_AUDIO_NIGHT_H
#define BT_AUDIO_NIGHT_H

#include <stdint.h>

#define BTA_NIGHT_THRESH_DB  (-30.f)  /* compress above this */
#define BTA_NIGHT_RATIO        4.f
#define BTA_NIGHT_MAKEUP_DB    9.f    /* lift for quiet sound */
#define BTA_NIGHT_FLOOR_DB   (-62.f)  /* below this: no lift (keeps hiss down) */
#define BTA_NIGHT_CEIL         0.89f  /* -1 dBFS output ceiling */

typedef struct {
    int   on;
    float env;      /* level follower (linear, 0..1) */
    float gain;     /* smoothed gain (linear) */
    float a_env, r_env, a_g, r_g;   /* per-sample coefficients */
} bta_night;

void  bta_night_init(bta_night *n, int rate);
void  bta_night_set(bta_night *n, int on);   /* off -> on starts from unity */
/* Static curve: gain in dB for a level in dBFS (exported for the tests). */
float bta_night_curve_db(float level_db);
/* In place. Off: untouched. */
void  bta_night_process(bta_night *n, int16_t *pcm, int frames);
/* Gain right now in tenths of a dB (status / tests). */
int   bta_night_gain_db10(const bta_night *n);

#endif
