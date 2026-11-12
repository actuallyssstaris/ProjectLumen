/* Bluetooth audio for AniketosHEN.
 * Ported from HearBridge-PS5 (https://github.com/X-F1REBALL-X/HearBridge-PS5),
 * Copyright (C) 2026 X-F1REBALL-X, licensed under GPL-3.0-or-later. */
/* Software gain with a soft limiter (no wraparound, no hard clip).
 * Developed by X-F1REBALL-X. */
#ifndef BT_AUDIO_GAIN_H
#define BT_AUDIO_GAIN_H

#include <stdint.h>

#define BTA_LIMIT_KNEE 0.80f   /* linear below this, soft curve above, max < 1 */

/* Parse a gain file text ("4", "2.5"): returns percent (0..500), or -1. */
int  gain_parse_pct(const char *text);
/* Format percent as the gain file text ("4.00\n"). */
void gain_format(int pct, char *out, int max);
/* Limiter envelope back to unity (new stream). */
void gain_limiter_reset(void);
/* pcm *= gain_milli/1000 then the limiter (stereo-linked, soft knee,
 * instant attack, ~100 ms release). Returns output peak x1000. */
int  gain_apply_soft(int16_t *pcm, int samples, int gain_milli);

struct bta_eq_s;
/* Same with the equalizer between gain and limiter (interleaved stereo,
 * samples = frames * 2): pcm -> EQ -> gain -> limiter (no EQ preamp).
 * eq NULL or off: exactly gain_apply_soft(). */
int  gain_apply_soft_eq(int16_t *pcm, int samples, int gain_milli, void *eq);

#endif
