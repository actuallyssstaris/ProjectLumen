#!/usr/bin/env bash
# Signs out/lumen.elf and writes out/update.json for a GitHub release.
# Usage: ci_sign_release.sh <version> <tag> <channel>. HEN_SIGNING_KEY holds the PEM.
set -euo pipefail
version="$1" tag="$2" channel="$3"
key="$RUNNER_TEMP/release.pem"
umask 077
printf '%s\n' "$HEN_SIGNING_KEY" > "$key"
pub=$(grep -oE '"[0-9a-f]{64}"' source/include/onion/update_key.h | head -n1 | tr -d '"')
python3 tools/sign_update.py --expect-pubkey "$pub" out/lumen.elf "$version" "$key" > out/signed.json
rm -f "$key"
url="https://github.com/${GITHUB_REPOSITORY}/releases/download/${tag}/lumen.elf"
python3 - "$version" "$tag" "$url" "$channel" > out/update.json <<'PY'
import hashlib, json, sys, time
version, tag, url, channel = sys.argv[1:]
# The console refuses an empty summary: use the commit subject.
import subprocess
summary = subprocess.run(["git", "log", "-1", "--format=%s"], capture_output=True, text=True).stdout.strip()
summary = "".join(c for c in summary if c.isprintable())[:300] or ("Lumen " + version)
elf = open("out/lumen.elf", "rb").read()
sig = json.load(open("out/signed.json"))["sig"]
# The manifest tag must match the version; "dev" is only the release name.
json.dump({"version": version, "tag": tag if channel == "stable" else version, "channel": channel,
           "published_at": time.strftime("%Y-%m-%dT%H:%M:%SZ", time.gmtime()),
           "url": url, "sha256": hashlib.sha256(elf).hexdigest(),
           "size": len(elf), "summary": summary, "sig": sig}, sys.stdout, indent=2)
PY
rm -f out/signed.json
(cd out && sha256sum lumen.elf > lumen.elf.sha256)
