/* Bluetooth audio for AniketosHEN.
 * Ported from HearBridge-PS5 (https://github.com/X-F1REBALL-X/HearBridge-PS5),
 * Copyright (C) 2026 X-F1REBALL-X, licensed under GPL-3.0-or-later. */
/* Headsets forgotten this run: never auto-connected or accepted again until
 * they are paired again (their own call is turned down so it does not hold
 * the radio). And when a Forget may delete the saved key. Pure.
 * Developed by X-F1REBALL-X. */
#ifndef BT_AUDIO_FORGOT_H
#define BT_AUDIO_FORGOT_H

#define BTA_FORGOT_MAX 8

void bta_forgot_add(const unsigned char addr[6]);
int  bta_forgot_has(const unsigned char addr[6]);
void bta_forgot_clear(const unsigned char addr[6]);   /* paired / picked again */
int  bta_forgot_count(void);
const unsigned char *bta_forgot_at(int i);

enum { BTA_FORGET_NOW = 0, BTA_FORGET_AFTER_DISCONNECT = 1 };
/* The connected (streaming) headset is disconnected cleanly first; its key,
 * settings and list entry go once Disconnection Complete is in. */
int  bta_forget_action(int is_current, int streaming);

#endif
