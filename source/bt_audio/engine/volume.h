/* Bluetooth audio for AniketosHEN.
 * Ported from HearBridge-PS5 (https://github.com/X-F1REBALL-X/HearBridge-PS5),
 * Copyright (C) 2026 X-F1REBALL-X, licensed under GPL-3.0-or-later. */
/* volume.h - one volume in percent for the Toolbox, over the two the
 * original's page had: the headset's own AVRCP absolute volume (0..127, kept
 * per headset as hs_vol) and the software gain before the encoder (0..500,
 * kept per headset as gain). A headset that takes absolute volume is set
 * that way, and the Toolbox follows its buttons; one that takes none gets
 * the software gain, so the Toolbox always has an effect. Pure. */
#ifndef BT_AUDIO_VOLUME_H
#define BT_AUDIO_VOLUME_H

/* btlink_avrcp_state() bits */
#define BTA_AVRCP_ABSOLUTE 2   /* the headset uses absolute volume */
#define BTA_AVRCP_RENDERS  8   /* the headset applies the volume itself */

/* 100 % of the software gain: the gain a headset starts with
 * (BTA_PREFS_GAIN_DEFAULT). */
#define BTA_VOLUME_GAIN_FULL 250
/* A headset says within the first seconds of a stream whether it takes
 * absolute volume: 3 s of SBC frames (128 samples each at 48 kHz). */
#define BTA_VOLUME_SETTLE_FRAMES 1125

enum { BTA_VOLUME_UNKNOWN = 0, BTA_VOLUME_ABSOLUTE, BTA_VOLUME_SOFTWARE };

/* Which of the two the Toolbox moves. frames: SBC frames of this stream. */
static inline int bta_volume_mode(int avrcp_state, long frames)
{
    if (avrcp_state & (BTA_AVRCP_ABSOLUTE | BTA_AVRCP_RENDERS)) return BTA_VOLUME_ABSOLUTE;
    return frames >= BTA_VOLUME_SETTLE_FRAMES ? BTA_VOLUME_SOFTWARE : BTA_VOLUME_UNKNOWN;
}

static inline int bta_volume_clamp_percent(int percent)
{
    return percent < 0 ? 0 : percent > 100 ? 100 : percent;
}

/* percent <-> absolute volume 0..127 (as the original's page: pct * 127 / 100) */
static inline int bta_volume_from_percent(int percent)
{
    return (bta_volume_clamp_percent(percent) * 127 + 50) / 100;
}

static inline int bta_volume_percent(int volume)
{
    if (volume < 0) return -1;                 /* not reported yet */
    return ((volume > 127 ? 127 : volume) * 100 + 63) / 127;
}

/* percent <-> software gain 0..BTA_VOLUME_GAIN_FULL */
static inline int bta_gain_from_percent(int percent)
{
    return (bta_volume_clamp_percent(percent) * BTA_VOLUME_GAIN_FULL + 50) / 100;
}

static inline int bta_gain_percent(int gain_pct)
{
    if (gain_pct < 0) gain_pct = 0;
    return bta_volume_clamp_percent((gain_pct * 100 + BTA_VOLUME_GAIN_FULL / 2) / BTA_VOLUME_GAIN_FULL);
}

/* The percent the Toolbox shows, -1 = not known (yet). */
static inline int bta_volume_now(int mode, int hs_volume, int gain_pct)
{
    if (mode == BTA_VOLUME_ABSOLUTE) return bta_volume_percent(hs_volume);
    if (mode == BTA_VOLUME_SOFTWARE) return bta_gain_percent(gain_pct);
    return -1;
}

#endif
