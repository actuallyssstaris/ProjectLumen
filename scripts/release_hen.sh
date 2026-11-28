#!/usr/bin/env bash
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
FORGEJO_URL="${FORGEJO_URL:-https://git.etawen.dev}"
REPO="${LUMEN_REPO:-ssstaris/ProjectLumen}"
API="${FORGEJO_URL}/api/v1/repos/${REPO}"

usage() {
  cat <<'EOF'
Usage: scripts/release_hen.sh <version> [summary|summary-file]

Builds Lumen Release, generates update.json and publishes the release
(tag v<version>) on git.etawen.dev/$LUMEN_REPO through the Forgejo API.
LUMEN_REPO (owner/name; the same value is baked into the build as the
update source), FORGEJO_TOKEN (a token with write:repository), LUMEN_REPORT_URL (the
crash-report relay baked into the build) and HEN_SIGNING_KEY (path to the
Ed25519 release key, a PEM kept outside the repository) are required. The release is tagged
at the current HEAD, which must already be pushed. NOTES_FILE (default
release-notes/next.md) is the Markdown release notes; "## Added" / "## Fixed"
sections with "- " items are what the Discord bot announces. Without it the notes are the summary.
EOF
}

die() { printf 'error: %s\n' "$*" >&2; exit 1; }
log() { printf '==> %s\n' "$*"; }

[[ $# -ge 1 && $# -le 2 ]] || { usage; exit 1; }
VERSION="$1"
CHANNEL="stable"
SUMMARY_ARG="${2:-}"
# Release builds send crash reports to the relay; its address stays out of the repo.
[[ -n "${LUMEN_REPORT_URL:-}" ]] || die "LUMEN_REPORT_URL is required (the crash-report relay URL)"
export LUMEN_REPORT_URL

[[ "$VERSION" =~ ^[0-9A-Za-z][0-9A-Za-z._+-]*$ ]] || die "invalid version: $VERSION"
[[ "$VERSION" != [vV]* ]] || die "version without the leading v: ${VERSION#[vV]}"
[[ ${#VERSION} -le 32 ]] || die "version is longer than 32 characters"
[[ "$VERSION" =~ [0-9] ]] || die "version must contain a digit"
[[ -n "${FORGEJO_TOKEN:-}" ]] || die "FORGEJO_TOKEN is required"
[[ "$REPO" =~ ^[A-Za-z0-9._-]+/[A-Za-z0-9._-]+$ ]] || die "LUMEN_REPO (owner/name) is required"
export LUMEN_REPO="$REPO"
command -v curl >/dev/null 2>&1 || die "curl is required"
command -v python3 >/dev/null 2>&1 || die "python3 is required"
command -v sha256sum >/dev/null 2>&1 || die "sha256sum is required"
[[ -n "${PS5_PAYLOAD_SDK:-}" ]] || die "PS5_PAYLOAD_SDK is required"
# Updates are signed; consoles trust only the key in update_key.h.
[[ -n "${HEN_SIGNING_KEY:-}" && -f "$HEN_SIGNING_KEY" ]] || die "HEN_SIGNING_KEY must name the release key (.pem)"
[[ -z "${LUMEN_UPDATE_PUBKEY:-}" && -z "${LUMEN_ALLOW_UNSIGNED_UPDATES:-}" ]] ||
  die "LUMEN_UPDATE_PUBKEY / LUMEN_ALLOW_UNSIGNED_UPDATES are for test builds only"
RELEASE_PUBKEY="$(grep -oE '"[0-9a-fA-F]{64}"' "${ROOT}/source/include/onion/update_key.h" | head -n 1 | tr -d '"')"
[[ -n "$RELEASE_PUBKEY" && ! "$RELEASE_PUBKEY" =~ ^0+$ ]] ||
  die "the release key in source/include/onion/update_key.h is still the placeholder"

if [[ -n "$SUMMARY_ARG" && -f "$SUMMARY_ARG" ]]; then
  SUMMARY="$(tr '\n' ' ' < "$SUMMARY_ARG" | sed 's/[[:space:]]\+/ /g; s/^ //; s/ $//')"
else
  SUMMARY="$SUMMARY_ARG"
fi
[[ -n "$SUMMARY" ]] || SUMMARY="Lumen ${VERSION}"

if [[ ${#SUMMARY} -gt 300 ]]; then
  SUMMARY="${SUMMARY:0:300}"
fi

TAG="v${VERSION}"
RELEASE_TAG="$TAG"
PRERELEASE="false"
NOTES=""
# The notes gathered since the last release, unless the caller names a file.
if [[ -z "${NOTES_FILE:-}" && -s "${ROOT}/release-notes/next.md" ]]; then
  NOTES_FILE="${ROOT}/release-notes/next.md"
fi
if [[ -n "${NOTES_FILE:-}" ]]; then
  [[ -f "$NOTES_FILE" ]] || die "NOTES_FILE not found: $NOTES_FILE"
  NOTES="$(cat "$NOTES_FILE")"
fi
[[ -n "$NOTES" ]] || NOTES="$SUMMARY"

TARGET="$(git -C "$ROOT" rev-parse HEAD)"
ASSET_BASE="${FORGEJO_URL}/${REPO}/releases/download/${RELEASE_TAG}"
ASSET_URL="${ASSET_BASE}/lumen.elf"

log "Building Release ${VERSION} (${CHANNEL})"
(
  cd "$ROOT"
  LUMEN_VERSION="$VERSION" \
    ./scripts/build.sh --release --jobs "${JOBS:-$(nproc)}"
)

ELF="${ROOT}/build/bin/lumen.elf"
[[ -f "$ELF" ]] || die "missing ${ELF}"

STAGE="$(mktemp -d)"
trap 'rm -rf "$STAGE"' EXIT
cp "$ELF" "${STAGE}/lumen.elf"
(
  cd "$STAGE"
  sha256sum lumen.elf > lumen.elf.sha256
)

SIZE="$(stat -c '%s' "${STAGE}/lumen.elf")"
SHA256="$(sha256sum "${STAGE}/lumen.elf" | awk '{print $1}')"
log "Signing ${VERSION}"
SIG="$(python3 "${ROOT}/tools/sign_update.py" --expect-pubkey "$RELEASE_PUBKEY" \
  "${STAGE}/lumen.elf" "$VERSION" "$HEN_SIGNING_KEY" |
  python3 -c 'import json,sys; print(json.load(sys.stdin)["sig"])')"
[[ ${#SIG} -eq 88 ]] || die "signing failed"

if [[ -n "${SOURCE_DATE_EPOCH:-}" ]]; then
  PUBLISHED_AT="$(date -u -d "@${SOURCE_DATE_EPOCH}" +%Y-%m-%dT%H:%M:%SZ)"
else
  PUBLISHED_AT="$(date -u +%Y-%m-%dT%H:%M:%SZ)"
fi

python3 - "$VERSION" "$TAG" "$CHANNEL" "$PUBLISHED_AT" "$ASSET_URL" "$SHA256" "$SIZE" "$SUMMARY" "$SIG" \
  > "${STAGE}/update.json" <<'PY'
import json
import sys

version, tag, channel, published_at, url, sha256, size, summary, sig = sys.argv[1:]
data = {
    "version": version,
    "tag": tag,
    "channel": channel,
    "published_at": published_at,
    "url": url,
    "sha256": sha256,
    "size": int(size),
    "summary": summary,
    "sig": sig,
}
json.dump(data, sys.stdout, ensure_ascii=False, indent=2)
sys.stdout.write("\n")
PY

python3 - "$RELEASE_TAG" "$TARGET" "$VERSION" "$PRERELEASE" "$NOTES" > "${STAGE}/release.json" <<'PY'
import json
import sys
tag, target, version, prerelease, notes = sys.argv[1:]
data = {
    "tag_name": tag,
    "target_commitish": target,
    "name": f"Lumen {version}",
    "body": notes,
    "draft": False,
    "prerelease": prerelease == "true",
}
json.dump(data, sys.stdout, ensure_ascii=False, indent=2)
sys.stdout.write("\n")
PY

# The token goes to curl through a pipe, never argv, a file or the output.
api() {
  curl -sS -f -H @<(printf 'Authorization: token %s\n' "$FORGEJO_TOKEN") \
    -H 'Accept: application/json' "$@"
}

RELEASE_JSON="${STAGE}/release-response.json"
log "Creating release ${RELEASE_TAG} at ${TARGET}"
api -X POST -H 'Content-Type: application/json' \
  --data-binary "@${STAGE}/release.json" \
  "${API}/releases" > "$RELEASE_JSON"
RELEASE_ID="$(python3 -c 'import json,sys; print(json.load(open(sys.argv[1]))["id"])' "$RELEASE_JSON")"

for asset in lumen.elf lumen.elf.sha256 update.json; do
  log "Uploading ${asset}"
  api -X POST -F "attachment=@${STAGE}/${asset}" \
    "${API}/releases/${RELEASE_ID}/assets?name=${asset}" >/dev/null
done

# The console finds update.json through this API call; check it names ours.
LATEST="$(api "${API}/releases/latest" | python3 -c 'import json,sys; d=json.load(sys.stdin); print(d["tag_name"], *[a["browser_download_url"] for a in d["assets"] if a["name"] == "update.json"])')"
[[ "$LATEST" == "${RELEASE_TAG} ${ASSET_BASE}/update.json" ]] || die "releases/latest is not ${RELEASE_TAG}: ${LATEST}"

printf '\nRelease published: %s/%s/releases/tag/%s\n' "$FORGEJO_URL" "$REPO" "$RELEASE_TAG"
printf 'Manifest: %s\n' "$ASSET_BASE/update.json"
