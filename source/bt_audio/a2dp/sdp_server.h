/* Bluetooth audio for AniketosHEN.
 * Ported from HearBridge-PS5 (https://github.com/X-F1REBALL-X/HearBridge-PS5),
 * Copyright (C) 2026 X-F1REBALL-X, licensed under GPL-3.0-or-later. */
/* Small SDP server for the records Bluetooth audio offers to the headset:
 * A2DP Source, AVRCP Target (Category 2, absolute volume) and AVRCP
 * Controller (Category 2). Pure byte-in/byte-out, host testable.
 * Developed by X-F1REBALL-X. */
#ifndef BT_AUDIO_SDP_SERVER_H
#define BT_AUDIO_SDP_SERVER_H

/* Handle one SDP request PDU; writes the response PDU. Returns its length,
 * or 0 if nothing should be sent. rsp_max should be >= the channel MTU. */
int sdp_server_handle(const unsigned char *req, int len,
                      unsigned char *rsp, int rsp_max);

#endif
