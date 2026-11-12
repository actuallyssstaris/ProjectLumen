/* Bluetooth audio for AniketosHEN.
 * Ported from HearBridge-PS5 (https://github.com/X-F1REBALL-X/HearBridge-PS5),
 * Copyright (C) 2026 X-F1REBALL-X, licensed under GPL-3.0-or-later. */
/* adapter_pref.h - /data/AniketosHEN/bt_audio/adapter: which Bluetooth controller to use.
 *
 * Words: auto (default), internal, usb, or an explicit ugenX.Y node.
 * The Toolbox setting writes this; hci_usb_open() reads it on open/reopen. */
#ifndef BT_AUDIO_ADAPTER_PREF_H
#define BT_AUDIO_ADAPTER_PREF_H

#include "bta_paths.h"

#define BTA_ADAPTER_PATH BTA_STATE_DIR "/adapter"

enum {
    BTA_SEL_AUTO = 0,
    BTA_SEL_INTERNAL,
    BTA_SEL_USB,
    BTA_SEL_NODE
};

/* Read the preference file. Missing/blank = auto. On SEL_NODE, node is
 * filled with "/dev/ugenX.Y". */
int bta_adapter_selection(char *node, int cap);

/* Canonical word now in force ("auto", "internal", "usb", or "ugenX.Y"). */
void bta_adapter_pref_word(char *out, int cap);

/* Validate and write the preference. word is auto|internal|usb|ugenX.Y
 * (with or without /dev/). Returns 1 on success. */
int bta_adapter_pref_set(const char *word);

/* Host tests only: redirect the pref file. Empty/NULL clears. */
void bta_adapter_path_override(const char *path);

#endif
