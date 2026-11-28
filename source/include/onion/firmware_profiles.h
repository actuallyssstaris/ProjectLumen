/* Generated from firmware-profiles.json by
 * scripts/gen_firmware_profiles.py. Edit the JSON, not this file. */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef enum {
  ONION_FW_UNKNOWN = 0,
  ONION_FW_STABLE,
  ONION_FW_EXPERIMENTAL,
  ONION_FW_UNTESTED,
  ONION_FW_INCOMPATIBLE,
} onion_fw_status;

typedef struct {
  uint32_t version; /* 0xMMmm0000, as sceKernelGetProsperoSystemSwVersion */
  onion_fw_status status;
  bool fpkg;
} onion_fw_profile;

static const onion_fw_profile kOnionFirmwareProfiles[] = {
    {0x04030000u, ONION_FW_UNTESTED, false}, /* 4.03 */
    {0x04500000u, ONION_FW_UNTESTED, false}, /* 4.50 */
    {0x04510000u, ONION_FW_UNTESTED, false}, /* 4.51 */
    {0x05000000u, ONION_FW_UNTESTED, false}, /* 5.00 */
    {0x05020000u, ONION_FW_UNTESTED, false}, /* 5.02 */
    {0x05100000u, ONION_FW_UNTESTED, false}, /* 5.10 */
    {0x05500000u, ONION_FW_UNTESTED, false}, /* 5.50 */
    {0x06000000u, ONION_FW_UNTESTED, false}, /* 6.00 */
    {0x06020000u, ONION_FW_UNTESTED, false}, /* 6.02 */
    {0x06500000u, ONION_FW_UNTESTED, false}, /* 6.50 */
    {0x07000000u, ONION_FW_UNTESTED, false}, /* 7.00 */
    {0x07010000u, ONION_FW_UNTESTED, false}, /* 7.01 */
    {0x07200000u, ONION_FW_UNTESTED, false}, /* 7.20 */
    {0x07400000u, ONION_FW_UNTESTED, false}, /* 7.40 */
    {0x07600000u, ONION_FW_UNTESTED, false}, /* 7.60 */
    {0x07610000u, ONION_FW_UNTESTED, false}, /* 7.61 */
    {0x08000000u, ONION_FW_UNTESTED, false}, /* 8.00 */
    {0x08200000u, ONION_FW_UNTESTED, false}, /* 8.20 */
    {0x08400000u, ONION_FW_UNTESTED, false}, /* 8.40 */
    {0x08600000u, ONION_FW_UNTESTED, false}, /* 8.60 */
    {0x09000000u, ONION_FW_UNTESTED, false}, /* 9.00 */
    {0x09200000u, ONION_FW_UNTESTED, false}, /* 9.20 */
    {0x09400000u, ONION_FW_UNTESTED, false}, /* 9.40 */
    {0x09600000u, ONION_FW_UNTESTED, false}, /* 9.60 */
    {0x10000000u, ONION_FW_UNTESTED, false}, /* 10.00 */
    {0x10010000u, ONION_FW_UNTESTED, false}, /* 10.01 */
    {0x10200000u, ONION_FW_UNTESTED, false}, /* 10.20 */
    {0x10400000u, ONION_FW_UNTESTED, false}, /* 10.40 */
    {0x10600000u, ONION_FW_UNTESTED, false}, /* 10.60 */
    {0x11000000u, ONION_FW_EXPERIMENTAL, false}, /* 11.00 */
    {0x11200000u, ONION_FW_EXPERIMENTAL, false}, /* 11.20 */
    {0x11400000u, ONION_FW_UNTESTED, false}, /* 11.40 */
    {0x11600000u, ONION_FW_EXPERIMENTAL, false}, /* 11.60 */
    {0x12000000u, ONION_FW_EXPERIMENTAL, true}, /* 12.00 */
    {0x12020000u, ONION_FW_EXPERIMENTAL, true}, /* 12.02 */
    {0x12200000u, ONION_FW_EXPERIMENTAL, true}, /* 12.20 */
    {0x12400000u, ONION_FW_EXPERIMENTAL, true}, /* 12.40 */
    {0x12600000u, ONION_FW_EXPERIMENTAL, true}, /* 12.60 */
    {0x12700000u, ONION_FW_EXPERIMENTAL, true}, /* 12.70 */
    {0x13000000u, ONION_FW_EXPERIMENTAL, true}, /* 13.00 */
    {0x13200000u, ONION_FW_EXPERIMENTAL, true}, /* 13.20 */
    {0x13400000u, ONION_FW_EXPERIMENTAL, true}, /* 13.40 */
    {0x13420000u, ONION_FW_EXPERIMENTAL, true}, /* 13.42 */
    {0x13600000u, ONION_FW_STABLE, true}, /* 13.60 */
};

/* NULL for a firmware with no profile. */
static inline const onion_fw_profile *onion_fw_profile_find(uint32_t version) {
  const uint32_t key = version & 0xffff0000u;
  for (size_t i = 0; i < sizeof(kOnionFirmwareProfiles) / sizeof(kOnionFirmwareProfiles[0]); ++i)
    if (kOnionFirmwareProfiles[i].version == key)
      return &kOnionFirmwareProfiles[i];
  return NULL;
}

static inline const char *onion_fw_status_name(onion_fw_status status) {
  switch (status) {
  case ONION_FW_STABLE: return "stable";
  case ONION_FW_EXPERIMENTAL: return "experimental";
  case ONION_FW_UNTESTED: return "untested";
  case ONION_FW_INCOMPATIBLE: return "incompatible";
  default: return "unknown";
  }
}
