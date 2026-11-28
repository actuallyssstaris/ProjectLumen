#!/usr/bin/env python3
"""Write source/include/onion/firmware_profiles.h from firmware-profiles.json.

    python3 scripts/gen_firmware_profiles.py          # write the header
    python3 scripts/gen_firmware_profiles.py --check  # fail if it is stale
"""
import json
import sys
from pathlib import Path

root = Path(__file__).resolve().parent.parent
src = root / "firmware-profiles.json"
dst = root / "source/include/onion/firmware_profiles.h"

STATUS = {"stable": "ONION_FW_STABLE", "experimental": "ONION_FW_EXPERIMENTAL",
          "untested": "ONION_FW_UNTESTED", "incompatible": "ONION_FW_INCOMPATIBLE"}


def version_code(text):
    major, minor = text.split(".")
    return f"0x{int(major):02d}{int(minor):02d}0000u"


def render():
    profiles = json.loads(src.read_text())["profiles"]
    rows = []
    for fw, p in sorted(profiles.items(), key=lambda kv: tuple(map(int, kv[0].split(".")))):
        rows.append(f"    {{{version_code(fw)}, {STATUS[p['status']]}, "
                    f"{'true' if p['fpkg'] else 'false'}}}, /* {fw} */")
    return f"""/* Generated from firmware-profiles.json by
 * scripts/gen_firmware_profiles.py. Edit the JSON, not this file. */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef enum {{
  ONION_FW_UNKNOWN = 0,
  ONION_FW_STABLE,
  ONION_FW_EXPERIMENTAL,
  ONION_FW_UNTESTED,
  ONION_FW_INCOMPATIBLE,
}} onion_fw_status;

typedef struct {{
  uint32_t version; /* 0xMMmm0000, as sceKernelGetProsperoSystemSwVersion */
  onion_fw_status status;
  bool fpkg;
}} onion_fw_profile;

static const onion_fw_profile kOnionFirmwareProfiles[] = {{
{chr(10).join(rows)}
}};

/* NULL for a firmware with no profile. */
static inline const onion_fw_profile *onion_fw_profile_find(uint32_t version) {{
  const uint32_t key = version & 0xffff0000u;
  for (size_t i = 0; i < sizeof(kOnionFirmwareProfiles) / sizeof(kOnionFirmwareProfiles[0]); ++i)
    if (kOnionFirmwareProfiles[i].version == key)
      return &kOnionFirmwareProfiles[i];
  return NULL;
}}

static inline const char *onion_fw_status_name(onion_fw_status status) {{
  switch (status) {{
  case ONION_FW_STABLE: return "stable";
  case ONION_FW_EXPERIMENTAL: return "experimental";
  case ONION_FW_UNTESTED: return "untested";
  case ONION_FW_INCOMPATIBLE: return "incompatible";
  default: return "unknown";
  }}
}}
"""


text = render()
if "--check" in sys.argv:
    if not dst.exists() or dst.read_text() != text:
        print(f"{dst.relative_to(root)} is stale: run scripts/gen_firmware_profiles.py")
        sys.exit(1)
else:
    dst.write_text(text, newline="\n")
    print(f"wrote {dst.relative_to(root)}")
