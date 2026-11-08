/* The Ed25519 key AniketosHEN updates are signed with (docs/update.md). */
#pragma once

#include <stdbool.h>
#include <stdint.h>

/* Public half of the release key (HEN_SIGNING_KEY), as the 64 hex characters
 * tools/gen_update_key.py prints. All zeros is the unset placeholder: it
 * rejects every update, and a Release build stops on it unless
 * ANIKETOSHEN_ALLOW_UNSIGNED_UPDATES is set. cmake/AniketosOptions.cmake
 * reads this line. */
#define ONION_UPDATE_PRODUCTION_PUBKEY_HEX                                     \
  "eccc400046ad40d56c666860a0dd07d0f9692cd190ef1f4cde200e2653f27f9f"

/* Test builds pass their own key with -DANIKETOSHEN_UPDATE_PUBKEY=<hex>. */
#ifndef ONION_UPDATE_PUBKEY_HEX
#define ONION_UPDATE_PUBKEY_HEX ONION_UPDATE_PRODUCTION_PUBKEY_HEX
#endif

/* @hex as 32 key bytes. False when it is not 64 hex characters or is all
 * zeros: an all-zero point is of small order, and a signature check against it
 * can be forged, so callers must reject every update then. */
static inline bool onion_update_parse_pubkey(const char *hex, uint8_t out[32]) {
  uint8_t any = 0;
  for (int i = 0; i < 64; ++i) {
    const char c = hex ? hex[i] : '\0';
    const int nibble = c >= '0' && c <= '9'   ? c - '0'
                       : c >= 'a' && c <= 'f' ? c - 'a' + 10
                       : c >= 'A' && c <= 'F' ? c - 'A' + 10
                                              : -1;
    if (nibble < 0)
      return false;
    if (i % 2 == 0)
      out[i / 2] = (uint8_t)(nibble << 4);
    else
      out[i / 2] |= (uint8_t)nibble;
    any |= (uint8_t)nibble;
  }
  return hex[64] == '\0' && any != 0;
}
