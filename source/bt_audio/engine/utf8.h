/* Bluetooth audio for AniketosHEN.
 * Ported from HearBridge-PS5 (https://github.com/X-F1REBALL-X/HearBridge-PS5),
 * Copyright (C) 2026 X-F1REBALL-X, licensed under GPL-3.0-or-later. */
/* Developed by X-F1REBALL-X. */
#ifndef BTA_UTF8_H
#define BTA_UTF8_H
#include <stddef.h>
/* In place: keeps valid UTF-8, turns invalid bytes into '?', control
 * characters into ' ', drops a sequence cut off at the end (truncated
 * names), trims trailing spaces. Returns the new length. */
size_t bta_utf8_clean(char *s);
/* Copies at most cap-1 bytes of src without splitting a character, then
 * cleans it. */
void bta_utf8_copy(char *dst, size_t cap, const char *src, size_t srclen);
#endif
