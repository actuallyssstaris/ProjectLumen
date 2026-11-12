/* Bluetooth audio for AniketosHEN.
 * Ported from HearBridge-PS5 (https://github.com/X-F1REBALL-X/HearBridge-PS5),
 * Copyright (C) 2026 X-F1REBALL-X, licensed under GPL-3.0-or-later. */
/* diag.h - plain-text diagnostics report ("key: value" lines).
 *
 * Collected while the engine starts (firmware, model, credentials, USB
 * devices, audio libraries) and kept in memory. diag_save() writes it to a
 * file (/data/AniketosHEN/bt_audio/diag.txt on the console) so it can be
 * fetched over FTP.
 * Thread-safe. Developed by X-F1REBALL-X. */
#ifndef BT_AUDIO_DIAG_H
#define BT_AUDIO_DIAG_H

#include <stddef.h>

#define DIAG_MAX_ENTRIES 96
#define DIAG_KEY_MAX     40
#define DIAG_VAL_MAX     480

/* Forget everything; `path` (may be NULL) is where diag_save() writes. */
void diag_init(const char *path);

/* Change where diag_save() writes (NULL = nowhere) without clearing. */
void diag_set_path(const char *path);

/* Set `key` to the formatted value. An existing key keeps its position and
 * gets the new value; a new key is appended (silently dropped when full).
 * Newlines in the value are turned into spaces. */
void diag_set(const char *key, const char *fmt, ...) __attribute__((format(printf, 2, 3)));

/* Render the report into out (always NUL-terminated when cap > 0).
 * Returns the length written. */
int diag_text(char *out, size_t cap);

/* Write the report to the path given to diag_init(). 0 on success, -1 on
 * error (errno set) or when no path was given. */
int diag_save(void);

#endif
