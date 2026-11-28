#!/usr/bin/env python3
"""Fail if BUILD-INPUTS.json and scripts/sync_dependencies.sh disagree."""
import json
import re
import sys
from pathlib import Path

root = Path(__file__).resolve().parent.parent
inputs = json.loads((root / "BUILD-INPUTS.json").read_text())["inputs"]
script = (root / "scripts" / "sync_dependencies.sh").read_text()


def var(name):
    m = re.search(rf'^\s*{name}="([^"]*)"', script, re.M)
    return m.group(1) if m else None


bad = []
for key, prefix in (("kstuff", "KSTUFF"), ("shadowmountplus", "SHADOWMOUNT")):
    entry = inputs[key]
    for field in ("version", "sha256"):
        found = var(f"{prefix}_{field.upper()}")
        if found != entry[field]:
            bad.append(f"{key}.{field}: json={entry[field]} script={found}")

for line in bad:
    print(line)
sys.exit(1 if bad else 0)
