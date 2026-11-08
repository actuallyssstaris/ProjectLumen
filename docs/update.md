# HEN Update Manager

The HEN Update Manager checks the AniketosHEN releases on git.etawen.dev
(Forgejo) for a newer build and downloads it after an explicit confirmation.
The downloaded build starts the next time the player loads AniketosHEN, with
whatever loader they use: the AniketosHEN.elf they load (the unpacker) checks
the staged build and hands it to the elfldr instead of its own bootstrapper
([Chain-load on start](#chain-load-on-start)). AniketosHEN never restarts
itself.

## Manifest

There is one channel, the latest release of
[Alex0/AniketosHEN](https://git.etawen.dev/Alex0/AniketosHEN/releases). Forgejo
has no `/releases/latest/download/<file>` link, so the check takes two requests:

1. `GET https://git.etawen.dev/api/v1/repos/Alex0/AniketosHEN/releases/latest`
   (at most 256 KiB of JSON). Its `assets[]` must contain one named
   `update.json` whose `browser_download_url` is HTTPS on `git.etawen.dev` and
   whose `size` is 1 byte to 64 KiB; no such asset is reported as
   **No release found**.
2. `GET` that `browser_download_url`, for example
   `https://git.etawen.dev/Alex0/AniketosHEN/releases/download/v0.05a/update.json`.

Both requests, and the ELF download, are pinned to `git.etawen.dev` and do not
follow redirects (Forgejo serves release attachments directly). Without an
account they only work while the repository is public.

`update.json` is a single JSON object:

```json
{
  "version": "0.05a",
  "tag": "v0.05a",
  "channel": "stable",
  "published_at": "2026-11-07T12:00:00Z",
  "url": "https://git.etawen.dev/Alex0/AniketosHEN/releases/download/v0.05a/AniketosHEN.elf",
  "sha256": "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef",
  "size": 1048576,
  "summary": "Short release summary",
  "sig": "Hlq9c2GJmLPsLW/VWQUNJRWWn6vnZiDHGM7uBugZwRglVG6Frf/oz4VhsnX8RpTSnqM/C8SN4RXohuOgB5KhAQ=="
}
```

Validation rules:

- the manifest is at most 64 KiB and must be a JSON object;
- `version` is 1-32 characters of letters, digits, `.`, `_`, `+`, `-` and must
  contain a digit; a leading `v` is accepted;
- `tag` normalises to the same version;
- `channel` is `stable`;
- `published_at` is non-empty, printable and at most 40 characters;
- `url` is HTTPS, at most 2048 characters, on `git.etawen.dev` and ends in
  `.elf`;
- `sha256` is 64 lowercase hex characters (a `sha256:` prefix is accepted and
  removed);
- `size` is an integer from 1 byte to 64 MiB;
- `summary` is non-empty, printable and at most 300 characters;
- `sig` is 88 base64 characters: the Ed25519 signature of
  `AniketosHEN|<version>|<size>|<sha256>` (for example
  `AniketosHEN|0.05a|1048576|0123...cdef`) under the release key built into
  util ([Signing](#signing)). A manifest without `sig` (0.04t and older) or
  with a signature that does not verify is refused as **The release signature
  is not valid**; util checks it on every fetch and again when it reads its
  cached copy.

`ONIONHEN_VERSION` from `<onion/version.h>` is compared with `version` through
`onion::payload_catalog::compare_versions`, with a leading `v` stripped. A
development or dirty build (`dirty`, `unknown` or empty) is shown as
**Development build** and never produces a boot notification.

## Boot check

Automatic checks are **on by default** (`[update] auto_check=true`; a config
written by 0.04o/0.04p, which still has the old `channel` key, is switched on
once). The util daemon starts a detached thread after boot. The thread waits
for a local IPv4 address for up to 60 seconds, fetches the manifest, caches it
and sends a notification when the release is newer, once per version
(`update/notified.txt` holds the version last announced). It never downloads
automatically.

## Manual flow

**Toolbox > HEN Update Manager** shows only the installed version and the last
check time. When a newer build exists it adds **Update available: version** and
the single action button changes from **Check for updates now** to
**Download version** and then to **Reboot to apply**.

When the unpacker set a version aside ([Rollback](#rollback)), the page shows
**Update *version* did not start and is no longer tried automatically**, and
while that version is the latest release the action button is **Try again**:
it downloads the version again, which clears `rejected.json` and `attempt`,
so the next load tries it again.

**Update options** is a separate page with the `auto_check` switch. **Latest release** opens the latest-release page, which renders
the cached manifest and a **Download** button.

The progress page polls the util service and shows the `check`, `download`,
`verify` and `save` phases. Back cancels the running task. Successful checks and
downloads return to the previous page automatically.

## Download and apply

The download:

1. reads the cached manifest for the selected channel;
2. streams the asset over HTTPS, enforcing the manifest size and the 64 MiB
   cap;
3. hashes the bytes with SHA-256 while writing into
   `/data/AniketosHEN/update/tmp/AniketosHEN.elf.part.XXXXXX`;
4. verifies the SHA-256 and the ELF header (`0x7f ELF`, ELFCLASS64, x86-64);
5. `fsync`s, sets mode `0644` and atomically renames the file to
   `/data/AniketosHEN/update/AniketosHEN.elf`;
6. writes `/data/AniketosHEN/update/ready.json` atomically, with the
   manifest's signature;
7. deletes `rejected.json` and `attempt`: a new download starts counting
   failed starts from zero.

Only the latest ELF is kept; there is no backup. A failed download removes its
temporary file and leaves any previous update untouched.

`ready.json` (format 1):

```json
{
  "format": 1,
  "version": "0.05a",
  "sha256": "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef",
  "size": 1048576,
  "sig": "Hlq9c2GJmLPsLW/VWQUNJRWWn6vnZiDHGM7uBugZwRglVG6Frf/oz4VhsnX8RpTSnqM/C8SN4RXohuOgB5KhAQ==",
  "summary": "Short release summary",
  "downloaded_at": 1793544000
}
```

The update page then shows **Update ready: version**, the saved path, **The new
version starts the next time you load AniketosHEN.** and **Reboot to apply**,
which asks for confirmation and calls `sceSystemServiceRequestReboot()` for a
clean start. **Delete downloaded update** removes the ELF and `ready.json`.

At every util start, a `ready.json` without `format` or `sig` (written by
0.04t) is deleted with its ELF, and so is a staged version older than the
running one. A staged version equal to the running one stays: it is the build
the unpacker is starting.

## Chain-load on start

Players load AniketosHEN through itsPLK's autoloaders (Y2JB, Lua, WebKit,
BD-JB), the Payload Manager or a PC/phone sender; each ends with the ELF they
keep sent to the elfldr on port 9021. That ELF is the unpacker
(`source/unpacker`). After its conflict check and the start lock, before it
sends its own bootstrapper, `update_chain_run()` does this:

1. Read `ready.json`. Nothing staged, a file it cannot use, or a version not
   newer than its own (`onion_version_compare`, the order the Update Manager
   uses) ends here: the common case reads one small file. A development build
   (`dirty`, `unknown`) never chains.
2. A file named `skip_update` in `/data/AniketosHEN/` or
   `/mnt/usb0`-`usb7/AniketosHEN/` turns chaining off: our own build starts.
3. Read the staged ELF into memory and verify it: the size, the SHA-256, the
   Ed25519 signature over the same string the release signed (TweetNaCl,
   vendored in `third_party/tweetnacl`, against the key built in), the ELF
   magic, and the plain-text tag `AniketosHEN version=<version>;` naming the
   version in `ready.json`. Every AniketosHEN.elf carries its own tag.
4. Apply the [rollback](#rollback) rules from `attempt`.
5. Write and `fsync` `attempt`, then send the same buffer to 127.0.0.1:9021
   and exit. The new build's unpacker sees `ready.json` naming itself and
   starts normally: at most one hop.

Any failure (a file that cannot be written, the elfldr refusing the ELF)
starts our own embedded bootstrapper as before. A staged build that does not
verify is set aside at once (`ready.json` becomes `rejected.json`) with
**Update V failed its check; back on W. You can download it again in HEN
Update Manager**.

At the first start of a handed-over build util shows **Updated to V**
(`applied.txt` keeps the version it announced). Once the start reaches
"running" (util marks it about 90 s after the bootstrapper is done, see
`<onion/boot_safety.h>`), util deletes `attempt` when it names the running
version.

The players' loader keeps the old ELF, so every start goes through the old
unpacker and one hop. Updating the loader's copy removes the hop.

### Rollback

A single kernel panic can be bad luck, so a version is never blocked for
good. A start counts as failed when the start before it was the staged
version (`"sent":1` in `attempt`) and either that start was cut short by a
restart (`onion_boot_guard_previous_cut_short()`: `.boot_state` never reached
"running", was not ended on purpose, and the console restarted since), or
three handovers in a row never reached "running".

- One failed start: this start runs our own build, with **Update V did not
  start last time; started W this time, it will be tried again next start**.
  The update stays staged and `attempt` keeps `"failed":1`, `"sent":0`, so a
  crash of our own build is not held against it. The next start tries V
  again.
- A second failed start in a row: `ready.json` is renamed to
  `rejected.json`, `attempt` is deleted and the player sees **Update V did not
  start twice; back on W. You can try it again in HEN Update Manager**.
- A start of V that reaches "running" deletes `attempt`: the count starts
  over.

util never refuses to download a rejected version; downloading it (**Try
again**) clears `rejected.json` and `attempt`. The boot check still announces
each version only once (`notified.txt`).

### Formats

The unpacker is frozen in players' loaders once released, so its files are
small JSON objects with `"format":1`. Readers accept any format of 1 or more
and ignore fields they do not know; a later writer that changes what a field
means must give it a new name. `ready.json` is above; `rejected.json` is the
same file renamed.

`attempt`, written by the unpacker:

```json
{"format":1,"version":"0.05a","count":1,"failed":0,"sent":1}
```

- `count`: handovers of `version` since it last reached "running" (reset by a
  failed start);
- `failed`: failed starts of `version` in a row;
- `sent`: 1 when the start this file was written for was `version`, 0 when
  the unpacker started its own build instead.

### Payload autostart

The bootstrapper's payload autostart, which also starts the Payload Manager's
autostart entries, skips any ELF that carries the `AniketosHEN version=` tag
(a copy of AniketosHEN would start a second bootstrapper) and logs it. The
`update/` folder is never a payload folder.

## Files

| Path | Purpose |
| --- | --- |
| `/data/AniketosHEN/update/latest-stable.json` | Last stable manifest response |
| `/data/AniketosHEN/update/notified.txt` | Version the boot check last announced |
| `/data/AniketosHEN/update/check.json` | Last check time (`fetched_at`) and error |
| `/data/AniketosHEN/update/AniketosHEN.elf` | Downloaded update |
| `/data/AniketosHEN/update/ready.json` | Staged update: read by the unpacker and the Toolbox |
| `/data/AniketosHEN/update/attempt` | Handovers and failed starts of the staged version |
| `/data/AniketosHEN/update/rejected.json` | A version set aside after it did not start or verify |
| `/data/AniketosHEN/update/applied.txt` | Version whose first start util announced |
| `/data/AniketosHEN/skip_update`, `/mnt/usbN/AniketosHEN/skip_update` | Turns chaining off (any content) |
| `/data/AniketosHEN/update/tmp/` | `.part` download files |

## Security

- HTTPS only, with the embedded CA bundle and host verification enabled;
  every update request is pinned to `git.etawen.dev` and follows no redirects.
- The release API reply is capped at 256 KiB, the manifest at 64 KiB and the
  ELF at 64 MiB.
- The manifest channel must match the requested channel.
- The asset must be on `git.etawen.dev` and end in `.elf`.
- SHA-256 is mandatory; there is no hash-less path.
- Every release is signed with Ed25519; util checks the manifest and the
  unpacker checks the staged file again before it starts anything. An
  all-zero key (the placeholder) rejects everything.
- The ELF header is validated before the file becomes visible as the update.
- All metadata writes use a temporary file, `fsync` and an atomic rename.

## Settings

```ini
[update]
# auto_check checks git.etawen.dev for a newer AniketosHEN build at boot.
# Available values: true, false
auto_check=true
```

## Signing

Releases are signed with an Ed25519 key kept outside the repository. Its
public half is `ONION_UPDATE_PRODUCTION_PUBKEY_HEX` in
`source/include/onion/update_key.h`; until it is set there, every update is
rejected and a Release build stops at configure time.

```shell
tools/gen_update_key.py ~/keys/aniketoshen_update.pem   # prints the public key (64 hex)
```

`tools/sign_update.py <AniketosHEN.elf> <version> <key.pem>` checks the ELF
(magic, at most 64 MiB, the `AniketosHEN version=<version>;` tag) and prints
`{"version","size","sha256","sig"}`; `--expect-pubkey HEX` refuses another
key, `--ready DIR` also writes `DIR/AniketosHEN.elf` and `DIR/ready.json` as
util would stage them. Both tools use the `cryptography` package when
installed, else the `openssl` command (OpenSSL 3; macOS's LibreSSL lacks
Ed25519).

Test builds can trust their own key: `ANIKETOSHEN_UPDATE_PUBKEY=<hex>`
(environment of `scripts/build.sh`, or the CMake option). A Release build
without a real key needs `ANIKETOSHEN_ALLOW_UNSIGNED_UPDATES=ON` and then
rejects every update. `release_hen.sh` refuses both.

## Releasing

`scripts/release_hen.sh` builds and publishes a release:

```shell
FORGEJO_TOKEN=... ANIKETOSHEN_REPORT_URL=... HEN_SIGNING_KEY=~/keys/aniketoshen_update.pem \
  ./scripts/release_hen.sh 0.05a "Short summary"
```

The second argument is a summary string (at most 300 characters, shown in the
Update Manager), or an existing file whose contents are used. The release notes are
[`release-notes/next.md`](../release-notes/next.md), where every player-facing
change is added as it is made (see [AGENTS.md](../AGENTS.md)); `NOTES_FILE` names
another file. Its `## Fixed` section becomes Fixes on the Discord card and the
other sections Added. After the release, empty it for the next one. The script builds Release with `ANIKETOSHEN_VERSION=<version>` and the
crash-report relay from `ANIKETOSHEN_REPORT_URL` (required; the address is not
kept in the repository), copies `build/bin/AniketosHEN.elf`, writes
`AniketosHEN.elf.sha256`, signs it with `HEN_SIGNING_KEY` (required; its
public half must match the key in `update_key.h`), generates `update.json`
with the signature and publishes through the
Forgejo API with `curl`: `POST /api/v1/repos/Alex0/AniketosHEN/releases`
(tagged at the current `HEAD`, which must be pushed), one
`POST .../releases/{id}/assets?name=<file>` per file, then a check that
`releases/latest` names the new tag and its `update.json`. `FORGEJO_TOKEN`
(write access to the repository) is sent only through a pipe to `curl`, never
printed or stored. `FORGEJO_URL` and `FORGEJO_REPOSITORY` override
`https://git.etawen.dev` and `Alex0/AniketosHEN`; consoles only accept
`git.etawen.dev`. On macOS it runs inside the Linux build image (it
uses GNU `stat`/`date`/`sha256sum`); mount the key there read-only and point
`HEN_SIGNING_KEY` at the mounted path.

Releases use tag `v<version>` and become the latest release; the asset URL
is `https://git.etawen.dev/Alex0/AniketosHEN/releases/download/v<version>/AniketosHEN.elf`.

`published_at` uses `SOURCE_DATE_EPOCH` when set (useful for reproducible test
builds); otherwise it is the current UTC time. The JSON object is written with a
fixed field order and two-space indentation.
