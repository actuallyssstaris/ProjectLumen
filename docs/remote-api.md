# Remote control API (`/api/v1`)

The web page of **Toolbox → Connect from PC & Phone** controls the console
through this API. It is served by util's web server on the port set in the
Toolbox (same origin as the page). Code: `source/util/source/connect/`
(server, sessions, events) and `source/util/source/connect/api/` (one file per
domain below). Toolbox and Shell Menu requests are run by ShellUI over the
remote bridge, so they behave exactly like a press on the TV.

## Conventions

- **Envelope.** Every JSON answer is either `{"data": ...}` or
  `{"error": {"code": "...", "message": "..."}}`. `code` is stable and meant
  for code; `message` is English for people.
- **Bodies** are JSON objects (`Content-Type: application/json`, at most
  64 KiB), except the payload upload, which is the raw file.
- **Ids, never paths.** Payloads are named by their identity
  `p` + 16 lower-case hex digits (the same id the Toolbox and the bootstrapper
  use). The API never takes a file path.
- **Status codes**: 200 OK, 201 created, 202 accepted (work continues in the
  background), 4xx refused (see the table), 5xx the console could not do it.
- Changes made here act on the same files as the Toolbox; payload autostart
  changes apply at the next HEN start, like on the console.

## Security and guards

| Guard | Meaning |
|---|---|
| Public | Anyone on the network. |
| Authed | A valid session cookie (`aks`, HttpOnly, SameSite=Strict) when a PIN is set; open when no PIN is set. 401 `unauthorized` otherwise. |
| Mutating | `X-AK: 1` header and an `Origin` whose host equals `Host`. The server demands this on **every** non-GET/HEAD request anyway (403 `forbidden`). |
| Dangerous | Authed + Mutating, and either a PIN is set or this session was approved on the TV within the last 10 minutes. Else 403 `approval_required`: ask for approval (`POST /console/identity/approval`) and retry. |
| Streamed | The body is not buffered; `Content-Length` 1 byte to 64 MiB (413 above). |
| Large | With Streamed: no 64 MiB cap (package and image uploads); the route checks free space instead. |

Always: the `Host` header must be an IP address, `localhost`, a single-label
name or a `.local`/`.lan`/`.home`/`.home.arpa`/`.internal` name (403
`forbidden_host`, against DNS rebinding), and a request a browser marks
`Sec-Fetch-Site: cross-site` (another site's page) gets 403 `forbidden`.
Login attempts are rate limited per
address and lock out after repeated wrong PINs.

Console identifiers (serial, IDPS, OpenPSID, MAC address, console name, user
name, account id) are only served by `GET /console/identity` and the account
routes, only to a session approved on the TV or to a paired browser (see
[Paired devices](#paired-devices)). Identity data is never written to disk and
the TV approval cache stays in RAM; only the hash of a paired browser's token
is persisted. A PIN alone never unlocks them. One
exception: the console name is in the network name announcement (see
[Your consoles](#your-consoles)), like the PS5's own Remote Play discovery
already tells it to the LAN.

**Access without approval** (Toolbox → Connect from PC & Phone, setting
`connect_server_trust_all`, off by default; the PS5 warns before turning it
on): every request counts as approved on the TV, so identity, payload
upload/send/run and every Dangerous row work without the TV dialog. A PIN, if
set, is still needed first. `GET /health` and `GET /session` say
`"trust_all": true` so the page can show it.

## Errors

| Code | Status | Meaning |
|---|---|---|
| `bad_request` | 400 | Malformed request, or the console refused the arguments |
| `invalid_json` | 400 | The body is not a JSON object |
| `invalid_param` | 400 | A path parameter is empty, too long or has slashes/control characters |
| `invalid_id` | 400 | Not a payload id (`p` + 16 hex digits), title id (4 capital letters + 5 digits, not `NPXS`), trophy set id (`NPWR12345_00`) or trophy id (0 to 4095) |
| `invalid_value` | 400 | A field is missing, of the wrong type or out of range |
| `invalid_order` | 400 | `ids` does not name every autostart payload exactly once |
| `invalid_name` | 400 | Upload name refused (payloads: not `.elf`, an elfldr, or a `p<16 hex>` name; plugins: not `.elf`; SPRX folders: not `.sprx`/`.prx`/`.elf`, an elfldr `.elf`, or `=`, `,`, a leading `.` or control characters; system icons: not `[A-Za-z0-9_@-]`) |
| `invalid_title` | 400 | `X-Title-Id` is not empty/`all` or a title id (4 letters + 5 digits, not NPXS) |
| `invalid_size` | 400 | Upload smaller than an ELF header |
| `incomplete` | 400 | The upload ended before `Content-Length` bytes |
| `not_text` | 400 | `files/text`: the body is not UTF-8 text |
| `invalid_tail` | 400 | `tail` is not 1 to 262144 |
| `invalid_action` | 400 | Unknown power action |
| `confirm_required` | 400 | A power action without `"confirm": true` |
| `not_actionable` | 400 | A Toolbox label/link row cannot be pressed |
| `rejected` | 400 | Unknown catalog source or item |
| `unauthorized` | 401 | Sign in with the PIN |
| `wrong_pin` | 401 | Wrong PIN |
| `forbidden` | 403 | Missing `X-AK: 1`, a foreign `Origin`, or `Sec-Fetch-Site: cross-site` |
| `forbidden_host` | 403 | `Host` is not a local name or address |
| `approval_required` | 403 | Needs a PIN or a TV approval of this session |
| `approval_pending` | 403 | The TV dialog for this session is still open |
| `no_session` | 403 | No session cookie; `POST /session` first (works without a PIN too) |
| `not_found` | 404 | No such route, payload, log, task, page, row or source (refetch the page) |
| `row_gone` | 404 | The Shell Menu row is not on that page any more (refetch it) |
| `method_not_allowed` | 405 | Wrong method (`Allow` lists the right ones) |
| `no_user` | 409 | Nobody is signed in on the PS5 (trophies are per user) |
| `exists` | 409 | A file with that name exists (resend with `X-Replace: 1`), the plugin id is installed under another file name, or the catalog source is already listed |
| `changed` | 409 | `files/text`: the file is not the one that was loaded any more (other size or mtime); load it again |
| `limit` | 409 | No room for another catalog source |
| `invalid_icon` | 400 | A Home tab icon that is not one of the console's symbols |
| `in_game` | 409 | Shell Menu changes are refused while a game runs |
| `busy` | 409 | Another upload, catalog, update or cheat download job runs, or a TV page transition |
| `starting` | 409 | This payload is already being started |
| `not_running` | 409 | Stop/cancel/close of something that does not run |
| `other_running` | 409 | Another game or app runs; close it first (`POST /apps/running/close`) |
| `kstuff_running` | 409 | kstuff already runs; a second one panics the console |
| `already_running` | 409 | ShadowMountPlus already runs |
| `hen_copy` | 409/422 | The file is AniketosHEN itself (409 on run, 422 on upload) |
| `not_removable` | 409 | Payloads on USB drives are not deleted |
| `console_only` | 409 | Do this on the PS5 itself |
| `approval_busy` | 409 | Another approval dialog is open |
| `length_required` | 411 | Upload without `Content-Length`, or an empty one (only `files/upload` takes `Content-Length: 0`: an empty file) |
| `payload_too_large` / `too_large` | 413 | Body over 64 KiB (JSON) or 64 MiB (upload; 16 MiB for `.sprx`/`.prx` in the plugin folders) |
| `not_elf64` / `not_x86_64` | 415 | The upload is not an x86-64 little-endian ELF64 |
| `not_plugin` | 415 | The ELF has no valid AniketosHEN plugin descriptor (the message says why) |
| `failed` | 422 | The console refused for another reason |
| `pin_locked` | 423 | The Toolbox PIN lock is on; unlock it on the PS5 |
| `too_many_requests`, `rate_limited`, `locked` | 429 | Slow down; `Retry-After` and `error.retry_in` say how long |
| `headers_too_large` | 431 | Headers over 8 KiB |
| `internal`, `io`, `thread_failed`, `session_failed` | 500 | The console could not save or start it |
| `not_implemented` | 501 | Chunked bodies or unknown methods |
| `unsupported` | 501 | This firmware's trophy service lacks a call the request needs |
| `unknown_op` | 501 | ShellUI is another build and lacks this operation |
| `bad_reply`, `daemon_failed` | 502 | ShellUI sent garbage / the HEN daemon refused or is down |
| `shellui_unavailable`, `shellui_busy`, `server_busy`, `too_many_streams` | 503 | ShellUI not connected / too many calls, connections or event streams |
| `unavailable` | 503 | The HEN daemon service a power action needs is not running |
| `shellui_timeout` | 504 | ShellUI did not answer in time |
| `http_version` | 505 | Only HTTP/1.1 and 1.0 |
| `no_space` | 507 | Not enough free space (64 MiB stay free; 1 GiB for packages and images) |
| `invalid_url` | 400 | `install-url` without an `http://`/`https://` URL |
| `not_pkg` | 415 | The upload does not start like a PS4/PS5 package |
| `bad_type` | 415 | A Shell Menu media upload whose contents do not match its extension |
| `mounted` | 409 | ShadowMountPlus has the image mounted (delete with `?force=1`) |
| `install_failed` | 422 | The system installer refused the package (the message has its error code) |
| `installer_unavailable` | 503 | The system installer could not be reached |
| `range_not_satisfiable` | 416 | A `Range` header that is not one byte range inside the file (`Content-Range: bytes */<size>`) |

## Health and session

### `GET /api/v1/health` (Public)
```json
{"data":{"name":"AniketosHEN","version":"0.04t","api":1,"pin":true,"trust_all":false,"shellui":true,"lang":"pl-PL"}}
```
`shellui` = the ShellUI end of the bridge is connected (Toolbox, Shell Menu,
live console data and approvals need it). `lang` = the HEN's language as one
of the 14 locale names of `source/i18n` (`en-US`, `pl-PL`, `ar-SA`, …): the
Toolbox language, or the console's system language when that is set to
System. The site shows itself in it unless the browser picked another one
(Settings & About > Language); its own texts are `/i18n/<lang>.json`, fetched
as `/i18n/<lang>.json?v=<version>` and revalidated on every load
(`Cache-Control: no-cache` with an ETag), like the pages and scripts.

Error messages: the site shows `errors.<code>` from its locale file for
every language but English; in English it keeps the server's `message`, which
names the exact thing (except a few codes the site words itself, such as
`network` and `shellui_unavailable`).

### `GET /api/v1/session` (Public)
```json
{"data":{"authed":true,"pin":true,"session":true,"approved":false,"approval_expires_in":0,"trust_all":false,"device":false,"device_expires_in":0,"device_label":""}}
```
With `trust_all` on, `approved` is `true` for every authed browser and
`approval_expires_in` stays 0 (it does not expire). `device` is `true` when the
request carries a valid `akd` cookie of a paired browser:
`device_expires_in` is the seconds left on it (0 = never) and `device_label`
is the name paired with it. A paired browser is never `approved`; dangerous
actions still need a fresh TV approval.

The `akd` cookie is `Path=/; HttpOnly; SameSite=Strict` with
`Max-Age=<seconds>`. A never-expiring device gets 400 days and the cookie is
sent again on every successful `GET /session`, so an actively used browser
keeps it. The cookie token is never stored on the console, only its salted
SHA-256.

### `POST /api/v1/session` (Mutating)
`{"pin":"1234"}` → 200 `{"data":{"authed":true,"pin":true}}` and
`Set-Cookie: aks=...`. Without a PIN set, any body (or none) gets a session:
a TV approval needs one to bind to. 401 `wrong_pin`; 429 `locked` /
`rate_limited` with `Retry-After`.

### `DELETE /api/v1/session` (Mutating)
Signs out and clears the cookie: `{"data":{"authed":false}}`.

## Events: `GET /api/v1/events` (Authed)

Server-Sent Events, at most 4 streams. Each event is
`event: <name>` + `data: <json>`. A ping comment comes every 15 s; a client
that falls more than 32 events behind gets `resync` and should refetch.

| Event | Data | When |
|---|---|---|
| `ready` | `{}` | The stream is open |
| `resync` | `{}` | Events were dropped; refetch everything shown |
| `changed` | `{"domain":"payloads"\|"plugins"\|"sprx"\|"toolbox"\|"shellmenu"\|"packages"\|"images"\|"cheats"\|"files", ...}` | Something in that domain changed (from the web or the TV); refetch it (`cheats`: a cheat was switched on the TV or the web) |
| `telemetry` | the `live` object of `GET /console` | Once a second while ShellUI is connected; while a stream is open ShellUI samples every 500 ms (off its UI thread), so each one is fresh |
| `task` | a catalog task object (see below) | When the Payload Center job changes (progress, phase, end); the current one again when a page connects |
| `update` | the `GET /update` object | When the HEN update check/download changes; the current one again when a page connects |
| `cheats` | the `GET /cheats/sync` object | When the cheat download changes; the current one again when a page connects |
| `sent` | `{"name":"ftpsrv.elf","launched":true}` | A send-only payload (`POST /payloads?save=0`) was started (or failed); its file is gone |
| `approval` | `{"request_id":3,"state":"allowed"\|"denied"\|"expired"\|"timeout"\|"unavailable"}` | A TV approval ended |
| `shellui` | `{"online":true}` | ShellUI connected or left |
| `app` | `{"title_id":"PPSA01234"\|null,"app_id":123,"running":true}` | The running game/app started, changed or closed (checked once a second); `title_id` null = nothing runs. Flip the `running` flags, no refetch needed |
| `install` | `{"id":"<package id>","name":"Game.pkg","state":"started"}` from `POST /packages/install`; from `install-url` the download task object (see Packages) | A package install started, or the web download moved on (once per percent) |
| `look` | `{}` | What `GET /console/look` answers changed (the Home video/picture or the particle settings, from the TV or the web); refetch it |
| `account` | `{}` | The signed-in user, or their avatar, changed; refetch `GET /console/account` (nothing identifying in the event) |
| `consoles` | the `GET /consoles` data | A console appeared, changed or left, or this console's name was announced |
| `presence` | the `GET /presence` data | The running title changed (checked once a second while a stream is open, every 5 s while Discord Rich Presence is on) or the setting was switched |
| `trophies` | `{"job":3,"id":"NPWR12345_00","lock":false,"finished":false,"done":4,"total":12,"last":<result>}`, and at the end the whole job (see Trophies) | A web trophy unlock or lock made a step / ended; refetch the set when `finished` |
| `saves` | the save job (see Save games): `{"job","kind","state","done","total","title_id",...}` | A save backup or restore moved on (about once a second) or ended |
| `files` | the file job (see Files): `{"job","kind","state","finished","done","total","unit","name",...}` | A web copy, move or delete moved on (about once a second) or ended; `changed` `{"domain":"files"}` follows |

util reads telemetry and the job states only while at least one event stream
is open; with no page open nothing is polled.

## Console

### `GET /api/v1/console` (Authed)
```json
{"data":{
  "model":"CFI-2016","firmware":"11.40","kernel_build":"...","soc":"...",
  "cpu_threads":16,"cpu_frequency_hz":3500000000,"base_clock_hz":...,
  "swap_bytes":...,"disc_drive":true,
  "hen_version":"0.04t","ip":"192.168.0.104",
  "game":{"title_id":"PPSA01234","version":"01.002","platform":"ps5"},
  "live":{"cpu_temperature_c":52,"soc_temperature_c":58,"fan_percent":31,
          "memory_total_mb":...,"memory_used_mb":...,"memory_free_mb":...,
          "storage_total_bytes":...,"storage_used_bytes":...,"storage_free_bytes":...,
          "uptime_seconds":3600,"local_ip":"...","shell_fps":60,"sampled_at_ms":...},
  "services":{"daemon":true,"kstuff":true,"toolbox":true},
  "update":{"installed":"0.04t","available":"0.04u","newer":true,"downloaded":false,"running":false},
  "shellui":true}}
```
`game` is `null` when no game runs; `game.fps` is there only while the game
OSD shows FPS (the daemon measures it only then). `services` are the HEN
parts that reported ready. `update` is the result of the last update check
(empty strings before one ran; `GET /update` has the whole job). Without ShellUI, the hardware keys and
`live` are missing/`null` and `firmware` comes from util. Live numbers then
arrive as SSE `telemetry` once a second.

### `GET /api/v1/console/identity` (Authed, needs a TV approval)
```json
{"data":{"system_name":"...","serial":"...","idps":"...","open_psid":"...",
         "mac":"aa:bb:cc:dd:ee:ff","user_name":"...","account_id":"...","expires_in":512}}
```
403 `approval_required` without an approval or a paired device,
`approval_pending` while the TV dialog is open. With `trust_all` on, or for a
paired device without a fresh cached approval (after a util restart), it is
read fresh through ShellUI's `identity` op; `expires_in` is 0. 501
`unknown_op` from a ShellUI without that op.

### `POST /api/v1/console/identity/approval` (Authed, Mutating)
Opens "A device wants to see console details" on the TV (on Home; it waits for
Home up to 60 s). 202:
```json
{"data":{"state":"pending","request_id":3,"expires_in":60}}
```
The answer arrives as SSE `approval` (and via `GET /session` →
`approved`). Allow approves this session for 10 minutes: identity data and
every Dangerous action. Already approved, or `trust_all` on → 200
`{"state":"allowed"}` (no dialog). One
dialog at a time: 409 `approval_busy`. 503 `shellui_unavailable`, 403
`no_session`.

## Paired devices

A browser that has been approved once can be paired: its `akd` cookie then
keeps `GET /console/identity`, `GET /console/account` and the avatar reads
working after a refresh or a util/HEN restart, until the device's absolute
expiry (0 = never). A pairing never opens anything else: every dangerous
action and `PUT /console/account/avatar` still need a fresh TV approval.
Devices are kept in `/data/AniketosHEN/connect/devices.json` (mode 0600, at
most 16; expired ones are dropped on load, before a new pairing and on every
write, and the oldest is evicted when full). Only the salted SHA-256 of each
token is stored. Changing the PIN forgets every paired device.

The expiry is the Toolbox row **Connect from PC & Phone → Device expiry**
(`connect_server_device_days`, days: 0 never, 7, 30, 90, 365; default 30).
It applies to new pairings; existing devices keep their absolute expiry.

### `POST /api/v1/device` (Authed, Mutating)
Called by the page after a successful approval (or at boot when the session is
already approved). Needs `req.approved` (a fresh TV approval or `trust_all`),
otherwise 403 `approval_required`. Creates or rotates this browser's device,
sets the `akd` cookie and answers:
```json
{"data":{"id":"3f2a9c0d1b2e4f56","label":"Chrome on Windows","expires_in":2592000}}
```
`expires_in` is in seconds, 0 for never. 500 `io` when the file cannot be
written (nothing is paired then).

### `GET /api/v1/devices` (Authed)
```json
{"data":{"online_count":1,"items":[{"id":"3f2a9c0d1b2e4f56","label":"Chrome on Windows",
                    "ip":"192.168.0.20","created":1762690000,
                    "expires_in":2592000,"current":true,"online":true}]}}
```
`current` marks the browser making the request; `online` is true when that
browser made a request in the last five minutes (the page polls the session
every minute while it is visible). `online_count` is the number of paired
browsers that are online now. Tokens, hashes and salts are
never returned.

### `DELETE /api/v1/devices/{id}` (Authed, Mutating)
Revokes one device. 404 `not_found` when no device has that id; 500 `io` when
the device file cannot be written (the device stays paired). Revoking the
current device also clears its cookie:
`{"data":{"id":"...","current":true}}`.

### `DELETE /api/v1/devices` (Authed, Mutating)
Revokes every device and clears the current cookie:
`{"data":{"revoked":true}}`.

### `DELETE /api/v1/device` (Authed, Mutating)
Forgets the current device and clears its cookie:
`{"data":{"revoked":true}}` (false when this browser had none).

## Console look and account

The page's console hero: Home's background and particles behind the PS5
picture, the signed-in user's avatar and name on it. ShellUI names the files
(`shellui/src/remote/look_remote.cpp`, ops `look.get`, `account.get`,
`account.avatars`, `account.set_avatar`); util serves only files inside the
HEN's own folders (`util/include/connect/look_rules.hpp`): the Home video and
picture folders (and `/mnt/usb<n>/AniketosHEN/videos`), the particle
pictures, the avatars folder and the system's profile picture
(`/system_data/priv/cache/profile/0x<user>/avatar.png`). Never a path from
the request. `?v=` in the URLs changes when the file changes, so a page can
cache by URL. Files are sent with `Cache-Control: private, max-age=3600`,
`Accept-Ranges: bytes`, and Range support: `bytes=a-b`, `bytes=a-` and
`bytes=-n` give 206 with `Content-Range`; anything else in `Range` (several
ranges, past the end, malformed) is 416 `range_not_satisfiable`.

### `GET /api/v1/console/look` (Authed)
```json
{"data":{
  "background":{"kind":"video","url":"/api/v1/console/look/background?v=9c1e2a5f6729b1c4e2d3","type":"video/mp4"},
  "particles":{"enabled":true,"style":6,"key":"snowfall","count":110,"hue":0,"speed":100,
               "colors":["#ffffff","#cfe8ff"],
               "image_urls":["/api/v1/console/look/particles/0?v=..."],
               "textures":[{"name":"dot.png","url":"/api/v1/console/look/particles/0?v=..."}],
               "preset":{"key":"snowfall","layers":[{"share":0.72,"textures":["dot"],"colors":[16777215],
                 "area":"top","x0":0,"y0":0,"x1":1,"y1":1,"direction":84,"spread":8,"speed_min":40,
                 "speed_max":75,"gravity_x":0,"gravity_y":0,"sway":14,"sway_hz":0.3,"size_min":5,
                 "size_max":14,"opacity_min":0.5,"opacity_max":0.95,"twinkle":0,"twinkle_hz":1,
                 "life_min":70,"life_max":90,"fade_in":1,"fade_out":2,"spin_min":0,"spin_max":0,
                 "rock":0,"depth_power":1.6,"additive":false,"align":false}]}}}}
```
Exactly what Home shows now: `kind` is `video`, `picture` or `none` (the Home
look is off, nothing is chosen or the file is gone; `url` and `type` are then
`null`). A video that failed on the console counts as its picture. `style` 0 =
the user's own pictures (`key` `pictures`, `colors` empty), n = built-in style
n - 1; `colors` have the hue turn applied; `count` is 20 to 150, `speed` a
percentage. `enabled` false: draw no particles. Not identity: no approval.
`preset` (built-in styles only) is the style itself, every field of
`ParticleSim::Layer` (`shellui/include/aniketos_shell/home/particle_sim.hpp`,
serialized by `ParticleSim::PresetJson`): sizes and speeds in pixels of a
1920x1080 screen, colours as 0xRRGGBB numbers before the hue turn, texture
names without `.png`. `textures` names each served picture by its file name
(`<name>.png`), the same urls as `image_urls`; style 0 lists the user's
pictures there. The page runs the console's simulation from these
(`js/tabs/console/particles.js`).
Also (Themes round 4, for the themes editor's Console look):
`"clock":{"twelve_hour":false,"hen_clock":true,"hen":{...}}` and
`"hen_icon":true`. `twelve_hour` is the console's own hour format as the
system clock shows it (`false` until ShellUI has seen that clock);
`hen_clock` says AniketosHEN's own clock is on (it is drawn in the stock
clock's place, so its box is `clock` or `ownClock` of
`GET /themes/preview`); `hen` is that clock's settings exactly as Home's
script gets them (`ShellClock::ScriptConfig`: `on, seconds, hour, am, pm,
date, order, ...`, colours and sizes). `hen_icon`: the Aniketos icon is in
the top bar (its box is `henIcon` of `GET /themes/preview`).
`clock.utc_offset` is the console's zone in minutes (from ShellUI's local
time) and `"time":{"epoch","offset"}` the console's clock when it answered
(`offset` = that zone, missing when ShellUI gave none), so the editor's
clocks show the console's time, not the browser's.
Round 5: `"font":{"custom":true,"file":"MyFont.ttf"}`: `custom` is true
while the console draws its text with a user's or theme's font (the swap
is in effect now), `file` its file name; `false` = the system font (SST).

### `GET /api/v1/console/look/background` (Authed)
The video (`video/mp4`) or picture (`image/png`, `image/jpeg`) Home shows,
streamed, with Range (see above). 404 `not_found` when there is none.

### `GET /api/v1/console/look/particles/{n}` (Authed)
Picture `n` of `image_urls` (`image/png`). 404 `not_found` when gone (the
built-in pictures are written once the style was shown on the console).

### `GET /api/v1/console/account` (Authed, needs a TV approval)
```json
{"data":{"name":"Alex","system_name":"PS5-123","avatar_url":"/api/v1/console/account/avatar?v=...","avatar_custom":true}}
```
The same gate as `GET /console/identity`: 403 `approval_required` /
`approval_pending`, a paired device, or Access without approval on. `avatar_url` is the
picture the PS5 shows now: the Shell Menu's own avatar when one is on
(`avatar_custom`), else the system's profile picture; `null` when there is
none to read. `name` is empty when nobody is signed in.

### `GET /api/v1/console/account/avatar` (Authed, needs a TV approval)
That picture (`image/gif`, `image/webp`, `image/png`, `image/jpeg`), with
Range. 404 `not_found`.

### `GET /api/v1/console/account/avatars` (Authed, needs a TV approval)
The choices of Shell Menu → Home → Profile → avatar:
```json
{"data":{"current":"cat.gif","items":[
  {"id":"default","name":"PS5 default","url":"/api/v1/console/account/avatars/default?v=..."},
  {"id":"cat.gif","name":"cat.gif","url":"/api/v1/console/account/avatars/cat.gif?v=...","animated":true}]}}
```
Ids are file names of the avatars folder (`/data/AniketosHEN/ShellUI/avatars`),
`default` is the PS5's own picture (its `url` is `null` when there is none).
`GET /api/v1/console/account/avatars/{id}` serves each one. A new picture or
GIF: upload it with `POST /shellmenu/media/avatar`, then choose it.

### `PUT /api/v1/console/account/avatar` (Authed, Mutating, needs a TV approval)
A paired device alone is not enough: this needs a fresh approval (or
`trust_all`).
`{"id":"cat.gif"}` or `{"id":"default"}` → 200 with the `GET /console/account`
object. It sets the Shell Menu's avatar rows exactly as the TV does (the file,
then the toggle; `default` turns the toggle off). 404 `not_found` for an id
that is not in the list (refetch), 409 `in_game`, 400 `invalid_value`.

## Your consoles

While the server runs, the console answers multicast DNS (RFC 6762) for
`<host>.local` (its LAN IPv4) and announces the DNS-SD service
`_aniketos._tcp.local` (SRV = `<host>.local:<port>`, TXT `id`, `name`,
`model`, `fw`, `ver`, `pin=0|1`), so the page can be opened at
`http://<host>.local:<port>/` even after the console gets a new address. It
also listens for the other consoles that do the same (a query every 60 s;
every record has a 120 s TTL, so a console that went away drops out after
2 minutes, or at once when it says goodbye).

`<host>` is the Toolbox setting `connect_server_hostname` (1-40 of
`A-Z a-z 0-9 -`, not starting or ending with `-`, used lower case); empty or
invalid = automatic: `ps5-` + the console name made into letters, digits and
hyphens (a name that already starts with `PS5-` keeps it once), else
`ps5-` + the first 4 hex digits of the id. If another device already uses the
name, the console takes `<host>-2`, `-3`... (`host` below and in the Toolbox
says which). `id` is 12 hex digits of a salted SHA-256 of the serial number:
stable, never the serial itself. UDP 5353 is shared with the PS5's own
responder; when it cannot be opened, `mdns` is `unavailable` and only the IP
address works.

### `GET /api/v1/consoles` (Authed)
No approval needed (only what the announcement already tells the LAN).
`?refresh=1` asks the network now; answers arrive within about a second as
SSE `consoles`.
```json
{"data":{
  "self":{"id":"3fa2c91b0d7e","host":"ps5-alex","url":"http://ps5-alex.local:5055/",
          "ip":"192.168.0.104","port":5055,"name":"Alex PS5","model":"CFI-2016",
          "fw":"11.40","ver":"0.04t","pin":true,"last_seen":1762690000},
  "items":[{"id":"9b01d2e3f4a5","host":"ps5-living-room",
            "url":"http://ps5-living-room.local:5055/","ip":"192.168.0.105","port":5055,
            "name":"Living room","model":"CFI-1216","fw":"13.42","ver":"0.04t",
            "pin":false,"last_seen":1762689990}],
  "mdns":"running"}}
```
`self.host` is `""` until the name is announced (then `self.url` uses the
IP). `items` = the other consoles heard and not expired, sorted by name, never
this one. `last_seen` = unix seconds of the last answer (this console: now).
`mdns`: `running`, `probing` (checking the name, or waiting for a network),
`off`, `unavailable`. `name` and `model` can be `""`.

## Payloads

The list covers every folder the Toolbox and the autostart scan:
`/data/AniketosHEN/payloads` (`internal`) and the `AniketosHEN`, `OnionHEN`
and `onionhen` folders of USB drives (`usb0`..`usb3`).

Payload object:
```json
{"id":"p3f2a9c0d1b2e4f56","name":"ftpsrv.elf","location":"internal","size":81234,
 "running":false,"starting":false,"autostart":true,"priority":999,"delay":0,
 "removable":true,"catalog":{"name":"ftpsrv","version":"1.2","source":"AniketosHEN Payloads"}}
```
`catalog` is `null` for payloads not installed from the catalog. `removable`
= on internal storage.

### `GET /api/v1/payloads` (Authed)
`{"data":{"autostart_enabled":true,"items":[<payload>...]}}` in load order
(priority high to low, then name). `autostart_enabled` is the Toolbox's master
switch. It is ShellUI's setting, so it is changed through its Toolbox row
(`POST /toolbox/pages/{resource}/rows/{id}` on the Autostart page), not here.

### `GET /api/v1/payloads/{id}` (Authed)
One payload object.

### `POST /api/v1/payloads` (Dangerous, Streamed): upload
Raw ELF body, headers `X-Filename: <percent-encoded name>.elf` and optionally
`X-Replace: 1`. The name becomes a slug (`My Payload.elf` →
`my-payload.elf`). Refused: names without `.elf`, elfldrs, `p<16 hex>.elf`.
The file is streamed to `payload_center/cache/tmp`, checked (x86-64 ELF64,
not an AniketosHEN copy, at most 64 MiB, 64 MiB free space left), then moved
to `/data/AniketosHEN/payloads/<name>`, where the Toolbox, the Home HEN menu
and autostart see it. Replacing a catalog item makes it a plain payload.
```
POST /api/v1/payloads
X-AK: 1
X-Filename: ftpsrv.elf
Content-Length: 81234
<bytes>
```
201 → `{"data":{<payload>...,"sha256":"9f86d0...","replaced":false}}`.
409 `exists` (send again with `X-Replace: 1`), 409 `busy`, 413, 415
`not_elf64`/`not_x86_64`, 422 `hen_copy`, 507 `no_space`.

### `POST /api/v1/payloads?save=0` (Dangerous, Streamed): send only
The same body and `X-Filename` (no `X-Replace`), but nothing is saved: the
file is streamed to `payload_center/cache/tmp/upload_send/<name>`, checked
like an upload, then started once through the private loader (port 9020) on a
worker thread and deleted as soon as the loader has mapped it. It never shows
in the Toolbox, the HEN menu or `GET /payloads`, and cannot be stopped from
here. The kstuff / ShadowMountPlus guards of `run` apply (409
`kstuff_running` / `already_running`, checked before the body is read). 202:
```json
{"data":{"name":"ftpsrv.elf","size":81234,"sha256":"9f86d0...","state":"starting"}}
```
The end arrives as SSE `sent` `{"name","launched"}` and the TV's usual
launched/failed toast. The upload slot stays taken until the launch ended
(409 `busy` for other uploads meanwhile; the loader waits up to 120 s). The
PID file is keyed by the name's stem: while a send-only payload of the same
name still runs, a second send keeps the running one.

### `POST /api/v1/payloads/{id}/run` (Dangerous)
Starts it through AniketosHEN's private loader (port 9020) in the background
and records its PID, like the Toolbox; the TV shows the usual launched/failed
toast. 202 `{<payload> with "starting":true}`; the end shows up as SSE
`changed {"domain":"payloads"}`. Already running → 200. Refused: 409
`kstuff_running` (a kstuff when kstuff runs), `already_running` (a second
ShadowMountPlus), `hen_copy`, `starting`.

### `POST /api/v1/payloads/{id}/stop` (Dangerous)
Kills only the process its PID file names. 200 `{<payload>}`; 409
`not_running`.

### `PATCH /api/v1/payloads/{id}` (Authed, Mutating)
Any of `{"autostart":true,"priority":0..999,"delay":0..300}` (the TV offers
delays 0-10 and 15 s). Turning autostart on puts the payload last: every
autostart payload is renumbered 999, 989, 979, … in the current order, then
`<file>.auto_start` is created. Off removes only the marker (a running payload
keeps running). Answers the list like `GET /payloads`. Turning autostart **on**
starts code at the next HEN start, so like its Toolbox rows it needs a PIN or
a TV approval (403 `approval_required`).
```json
{"autostart":true,"delay":5}
```

### `PUT /api/v1/payloads/order` (Authed, Mutating)
`{"ids":["p...","p..."]}`: every autostart payload exactly once, first loads
first. Priorities become 999, 989, … (floor 0). Answers the list. 400
`invalid_order` when the set differs (refetch and retry).

### `DELETE /api/v1/payloads/{id}` (Dangerous)
Internal payloads only: stops it if it runs, then deletes the ELF and its
`.json`, `.meta.json` and `.auto_start`. `{"data":{"id":"p..."}}`. USB → 409
`not_removable` (turn autostart off instead).

## Payload catalog

### `GET /api/v1/catalog` (Authed)
Built from the cached catalogs (refresh to download them):
```json
{"data":{
  "sources":[{"id":"1a2b3c4d","name":"AniketosHEN Payloads","url":"https://...","builtin":true,"fetched_at":1762650000}],
  "items":[{"source":"1a2b3c4d","id":"ftpsrv","name":"ftpsrv","version":"1.2","category":"Tools",
            "description":"...","updated":"2026-10-01","insecure":false,"unsupported":false,
            "installed":true,"identity":"p3f2a9c0d1b2e4f56","installed_version":"1.1",
            "autostart":false,"update":true}],
  "task":null}}
```
`insecure`/`unsupported` items cannot be installed (like on the TV).

### `POST /api/v1/catalog/refresh` (Authed, Mutating)
Optional body `{"source":"1a2b3c4d"}` (default: every source). 202 `{<task>}`;
409 `busy`; 400 `rejected`.

### `POST /api/v1/catalog/{source}/{item}/install` (Authed, Mutating)
Optional body `{"replace":true}`. 202 `{<task>}`; 409 `busy`; 400 `rejected`.

### `POST /api/v1/catalog/sources` (Dangerous)
`{"url":"https://...","name":"optional"}`: the Toolbox's "Add source"
(https only). 201 with the `GET /catalog` object; 409 `exists`/`limit`, 400
`invalid_value`. Refresh to download it.

### `DELETE /api/v1/catalog/sources/{source}` (Dangerous)
Removes an added source (built-in ones stay; 404 `not_found`). Answers the
`GET /catalog` object.

### `GET /api/v1/catalog/tasks/{id}` (Authed)
Task object (also pushed as SSE `task`; poll only without an event stream):
```json
{"data":{"task_id":7,"state":"running","phase":"download","progress":42,"completed":34000,
         "total":81234,"error":"","item":"ftpsrv","identity":""}}
```
`state` idle|running|ok|error; `phase` start|download|verify|install|cleanup;
`error` network|tls|hash|elf|space|io|rejected|cancelled|… Only the latest
task exists: an older id answers 404.

### `DELETE /api/v1/catalog/tasks/{id}` (Authed, Mutating)
Cancels it: `{<task>}`; 409 `not_running`.

## AniketosHEN update

The Toolbox's AniketosHEN update page, run by util's update service (the
same calls as the Toolbox, release channel `stable`). The TV shows the usual
"update available" / "downloaded" notifications.

### `GET /api/v1/update` (Authed)
```json
{"data":{"task_id":2,"state":"ok","phase":"","progress":-1,"error":"",
         "installed":"0.04t","version":"0.04u","summary":"...","size":1843200,
         "newer":true,"downloaded":false}}
```
`state` idle|running|ok|error; `progress` 0..100 while downloading, -1
when unknown; `error` network|tls|hash|elf|io|protocol|cancelled|…
`version`/`newer` are the last check's result, `downloaded` = a newer build is
staged and runs after a restart. Only the latest job exists.

### `POST /api/v1/update/check` (Authed, Mutating)
202 with the object above (`state":"running"`); 409 `busy`.

### `POST /api/v1/update/download` (Dangerous)
Downloads and stages the newer build (it runs at the next start, so a PIN or
a TV approval is needed). 202 / 409 `busy`. To finish, restart the console:
`POST /system/power {"action":"reboot","confirm":true}` (Dangerous).

### `DELETE /api/v1/update/tasks/{id}` (Authed, Mutating)
Cancels the running check/download: the object; 404 for an older id, 409
`not_running`.

## Cheats download

### `GET /api/v1/cheats/sync` (Authed)
```json
{"data":{"task_id":1,"state":"running","phase":"download","progress":42,
         "completed":20160000,"total":48000000,"error":"","mirror":"github","catalog":""}}
```
The Toolbox's "Download cheat collection" (util's cheat sync, default catalog
and mirror). `state`/`error` as for the update.

### `POST /api/v1/cheats/sync` (Authed, Mutating)
Starts the download: 202 with the object; 409 `busy`. The TV shows its
start/done notifications.

### `DELETE /api/v1/cheats/sync/tasks/{id}` (Authed, Mutating)
Cancels it: the object; 404 for an older id, 409 `not_running`.

## Cheats

The cheat files in `/data/AniketosHEN/cheats`
(`<TITLE_ID>_<VERSION>[_<PROCESS>][_<SOURCE_ID>].json|shn|mc4|ShnExt`, from
the download above or copied there by hand) and switching them in the running
game. util's own cheat engine does the work, the one the TV's in-game cheats
menu reaches over IPC: one live session per running game, shared by the TV
and the web, so a switch moved on either side shows on the other. A game's
files count only for its installed version (the version as the TV menu reads
it from the title's param file). Cheats change the running game's memory:
they can be switched only while that game runs, and every cheat is off again
when it closes (nothing is saved).

### `GET /api/v1/cheats` (Authed)
The installed titles that have cheat files, the running one first:
```json
{"data":{"items":[{"title_id":"PPSA01341","name":"Astro's Playroom","platform":"ps5",
                   "icon":"/api/v1/apps/PPSA01341/icon","version":"01.003.000",
                   "versions":["01.003.000"],"match":true,"files":2,"running":true}],
         "running":"PPSA01341","collection":{"titles":2841,"files":6120}}}
```
`version` is the installed one (null when unknown), `versions` the versions
the files are for (newest first), `match` whether one of them is the installed
version, `files` the number of files, `running` null when nothing runs.
`collection` counts every title and file in the folder, installed or not.

### `GET /api/v1/cheats/{title_id}[?version=01.002]` (Authed)
One game's cheats, grouped by file:
```json
{"data":{"title_id":"PPSA01341","name":"Astro's Playroom","installed":true,
         "icon":"/api/v1/apps/PPSA01341/icon","installed_version":"01.003.000",
         "version":"01.003.000","versions":["01.003.000"],"match":true,
         "running":true,"live":true,"session":"cheat-3-4123-77","reason":null,"count":9,
         "groups":[{"format":"JSON","authors":["TeeKay87"],
                    "cheats":[{"key":"|/data/AniketosHEN/cheats/PPSA01341_01.003.000.json|0",
                               "name":"Infinite health","description":"","enabled":false}]}]}}
```
`version` = the files shown: `?version=` when it has files, else the installed
version, else the newest. `live: true` = the game runs, `version` is its
installed version and its process matched the files: `enabled` is the live
state and `session` is what `toggle` needs. Otherwise `enabled` is false,
`session` null and `reason` says why: `not_running` (the game does not run;
also for titles that are not installed), `other_version` (the files are for
another version), `no_match` (no file fits the running process), `no_process`
(the running game's process could not be found yet; retry) or
`shellui_unavailable`. The running process comes from ShellUI (op
`apps.process`, the same lookup as the TV menu). 404 `not_found` when the game
has no cheat files, 422 `failed` when they cannot be read.

### `POST /api/v1/cheats/{title_id}/toggle` (Authed, Mutating)
`{"session":"cheat-3-4123-77","key":"<a cheat's key>","enabled":true}` turns
that cheat on or off in the running game: 200
`{"key":"...","enabled":true,"status":"Infinite health -> enabled"}` and SSE
`changed` `{"domain":"cheats"}`. 422 `failed` with the console's own message
when the session is not the live one any more (the game restarted, the files
changed) or the patch could not be written: refetch the game. 400
`invalid_value` without a session, a key or a boolean `enabled`. No TV
approval: the in-game menu needs none either, and the approval dialog only
shows on Home, which a running game hides.

## Plugins and SPRX

### `GET /api/v1/plugins` (Authed)
`{"data":[{"id":"...","name":"...","version":"...","running":true,"autostart":false}]}`

### `POST /api/v1/plugins` (Dangerous, Streamed): ELF plugin upload
Raw body, `X-Filename: <name>.elf`, optionally `X-Replace: 1`. The file must
carry the AniketosHEN plugin descriptor (checked with the daemon's own
`inspect_elf`, else 415 `not_plugin`) and is saved as
`/data/AniketosHEN/plugins/<plugin id>.elf`, where the daemon's folder
watcher picks it up (a running copy restarts with the new file; a new one
waits for `POST /plugins/{id}/start` or the next HEN start with autostart on). 201:
```json
{"data":{"id":"ANKT00001","name":"FPS tool","version":"1.0","size":51234,"sha256":"...","replaced":false}}
```
409 `exists` (same id: resend with `X-Replace: 1`; or that id is installed
under another file name: delete it first, since two files with one id make
the daemon skip both). Then SSE `changed {"domain":"plugins"}`; the watcher
may take a moment before `GET /plugins` lists it.

### `POST /api/v1/plugins/{id}/start|stop|reload` (Dangerous)
### `PATCH /api/v1/plugins/{id}` (Authed, Mutating) `{"autostart":true}`
`true` needs a PIN or a TV approval (403 `approval_required`), like the
Toolbox row.
### `DELETE /api/v1/plugins/{id}` (Dangerous)
Each answers the fresh plugin list; 502 `daemon_failed` when the HEN daemon
refuses or is down.

### `GET /api/v1/sprx` (Authed)
```json
{"data":[{"id":"...","path":"/data/AniketosHEN/sprx/x.sprx","enabled":true,"autostart":true,
          "priority":0,"loaded":false,"titles":["PPSA01234"],"prefixes":[],"source":"","error":""}]}
```
`source` = the GoldHEN `plugins.ini` it was imported from (read only there).

### `PATCH /api/v1/sprx/{id}` (Authed, Mutating) `{"enabled":false}`
`true` needs a PIN or a TV approval (403 `approval_required`), like the
Toolbox row.
### `DELETE /api/v1/sprx/{id}` (Dangerous)
Each answers the fresh SPRX list. There is no unload: a module already in a
game stays there.

### Game plugin folders
The daemon loads `.sprx`/`.prx` files from
`/data/AniketosHEN/pluginloader/<TITLEID>/` (one game) and `.../all/`
(every game) when a game starts, and starts `.elf` files there beside it
(README, Game plugins). Turning single files off per game stays on the
Toolbox's plugin pages.

#### `POST /api/v1/sprx` (Dangerous, Streamed): plugin folder upload
Raw body, `X-Filename: <name>.sprx|.prx|.elf`, `X-Title-Id: PPSA01234` (a
title id from `GET /apps`: 4 letters + 5 digits, not NPXS, upper-cased; `all`
or empty = every game), optionally `X-Replace: 1`. The server makes the
title's folder; the client never sends a path. x86-64 ELF64 only (not the HEN,
no elfldr), at most 16 MiB for `.sprx`/`.prx`, 64 MiB for `.elf`. Loaded (or,
an `.elf`, started) at the next start of that game. `kind` is
`sprx`/`prx`/`elf`. 201:
```json
{"data":{"title":"all","name":"menu.sprx","kind":"sprx","size":20480,"sha256":"...","replaced":false}}
```
400 `invalid_name` / `invalid_title`, 409 `exists`, 413, 415
`not_elf64`/`not_x86_64`. Then SSE `changed {"domain":"sprx"}`.

#### `GET /api/v1/sprx/folders` (Authed)
Every plugin file of the folders (also `.elf` ones put there by FTP):
```json
{"data":{"items":[{"title":"all","name":"menu.sprx","kind":"sprx","size":20480},
                  {"title":"PPSA01234","name":"trainer.elf","kind":"elf","size":81234}]}}
```

#### `DELETE /api/v1/sprx/folders/{title}/{name}` (Dangerous)
Deletes that file; answers the list above. 404 `not_found`, 400
`invalid_param`.

## Toolbox

Row icons: the XML's `icon="…/assets/icon_xml_<name>.png"` is served as
`GET /icons/toolbox/<name>.svg` (static, public, cached a day), the SVG the
TV's PNG is made from. `monitor` and `network` have no SVG source:
`/icons/toolbox/monitor.png`, `/icons/toolbox/network.png`. So: take the
file name, drop `icon_xml_` and `.png`, try `.svg`, fall back to `.png`. The
artwork is white, as on the TV.

### `GET /api/v1/toolbox/pages/{resource}` (Authed)
`resource` is `root` or the file a link names (`pldc_center.xml`,
percent-encoded). ShellUI renders the page as on the TV:
```json
{"data":{"resource":"root","xml":"<...>","unsafe":["id_..."],"confirm":["id_..."],
         "disconnects":["id_..."],"trusted":["id_..."]}}
```
`unsafe` rows are done on the PS5 only (409 `console_only`: they open a TV
page, keyboard or key capture); `confirm` rows are one-shot actions to
confirm in the page first; `disconnects` rows drop the connection; `trusted`
rows start code or reload Home. `confirm`, `disconnects` and `trusted` rows
need a PIN or a TV approval (403 `approval_required`). Sony's own pages and
the og_debug/superuser links answer 409 `console_only`; the Account and
Remote Play pages need a TV approval (they show the account id / make a
pairing PIN).

SDK plugin settings pages (`onion_ui_*.xml`, linked from the Plugins page)
render and act without touching the TV's Settings pages; their rows
(`id_onion_ui_*`) are `trusted` (they run the plugin's own code). A changed
plugin value arrives as SSE `changed {"domain":"toolbox"}`.

Still `unsafe` (on the PS5 only): the Toolbox PIN lock rows, Keyboard & mouse
key capture (`input`, `suspend`), the Payload Center rows that ask with the TV
keyboard or the pad (search, add source, reorder, pick), plugin run (its
progress page), and `id_download_cheats`, `id_update_check`,
`id_update_download`, which have their own endpoints above (the site runs
those instead).

### `POST /api/v1/toolbox/pages/{resource}/rows/{id}` (Authed, Mutating)
`{"value":"1"}` (toggle `"1"`/`"0"`, list item value, text, button `""`).
Answers the fresh page. A row that opens or closes pages on the TV
(Keyboard & mouse: add a layer/binding/output/macro/step, delete one) leaves
the TV's pages alone and tells the web where to go instead: `"open":"kbm-…xml"`
(open that page next) or `{"resource":…,"back":N}` without `xml` (the page is
gone: close it and the N-1 pages above it). 409 `console_only`, 423 `pin_locked`, 403
`approval_required`, 400 `not_actionable`, 404 `not_found`.

## Shell Menu

### `GET /api/v1/shellmenu/pages/{page}` (Authed)
`page` is `main` or a submenu row's `target`:
```json
{"data":{"page":"root","title":"...","rev":4,"rows":[
  {"type":"toggle","id":"12","title":"...","value":true},
  {"type":"slider","id":"13","title":"...","value":40,"min":0,"max":100,"step":5,"float":false,"text":"40"},
  {"type":"choice","id":"14","title":"...","value":1,"count":2,"text":"B","labels":["A","B"]},
  {"type":"colour","id":"15","title":"...","value":"#ff8800","rgb":"#ff8800"},
  {"type":"submenu","title":"...","target":"home_tab_detail.games"},
  {"type":"value","title":"...","value":"11.40","wide":false},
  {"type":"action","id":"16","title":"...","danger":"confirm","disconnects":true},
  {"type":"toggle","id":"40","title":"...","value":false,"trusted":true},
  {"type":"action","id":"41","title":"...","identity":true},
  {"type":"position","id":"42","title":"...","x":960,"y":540,"width":1920,"height":1080,"menu":450},
  {"type":"value","title":"Folder","value":"/data/AniketosHEN/ShellUI/videos","wide":false,
   "upload":{"kind":"video","folder":"/data/AniketosHEN/ShellUI/videos","exts":["mp4","m4v"],"max":4294967296}}]}}
```
Page names: `root` (or `main`), then each submenu row's `target`
(`home_tab_detail` takes `.games`, `.media` or a custom slot `.0`..).
A row is named by `id` (the option, plus its tab slot or title id). `labels`
is empty when the names cannot be listed (step with the value then).
`trusted` rows reload Home; `danger` rows reset, power off or delete a Home
tab (`"confirm"`), or put identifiers on the TV (`"reveal"`: DevKit info
while it is off; the web warns, then the TV shows no alert). Nothing in the
Shell Menu is console-only any more: `identity` rows (show serial number)
are answered by `GET /console/identity` with its own TV approval, never by
this API (409 `console_only`); the `position` row (move the menu, the TV's
stick) takes `{"value":"x,y"}` in screen pixels (`width` x `height`,
clamped; `menu` is the menu's width there). A choice with `"preview":"font"`
lists font file names (draw them with `GET /shellmenu/fonts/{name}`); one
with `"preview":"switch"` carries `styles`, the switch looks in label order
(`null` = the system's own, else `{name,w,h,clip,pieces:[{off,on,bw,s,d,
curve,cs,cd,path,ps,dip,snap}]}`, a look is `[x,y,w,h,"#aarrggbb" fill,
border]` in the style's own units; `s`/`d` seconds and delay, `curve` a CSS
cubic-bezier, `cs`/`cd` the colours' own timing when `cs` >= 0, `path`
`[[at,dx]...]` over `ps` s, `dip` fades while moving on, `snap` jumps off).
A `value` row whose value is a media folder gets `upload` (util adds it):
`kind`, `folder`, `exts`, `max` bytes, for `POST /shellmenu/media/{kind}`.

Action rows with `"input":"name"` or `"input":"icon"` (Home tab create,
rename, icon, also Games/Media) take the text instead of the TV keyboard:
`current` is what they hold now. Send `{"value":"Retro"}` (cut to 40 bytes;
empty = the default name) or, for icons, one of the console's own symbols
as text (U+E000..U+F8FF, e.g. `"\uF881"`; empty = the default icon; 400
`invalid_icon` otherwise). Delete tab is `{"action":true}` after the web's
own confirm. The
Information page never shows the console name or unmasked identifiers.

### `POST /api/v1/shellmenu/media/{kind}` (Dangerous, Streamed, Large): media upload
Raw body, `X-Filename` (percent-encoded), `X-Replace: 1` after 409 `exists`.
The file goes into the folder the HEN reads (through a hidden `.upload-*.part`
there, renamed when complete), then ShellUI lists the folder again
(`shellmenu.rescan`) and SSE `changed {"domain":"shellmenu"}` follows.

| `kind` | Folder | Types (first bytes checked) | Max |
|---|---|---|---|
| `video` | `/data/AniketosHEN/ShellUI/videos` | .mp4 .m4v (`ftyp`) | 4 GiB |
| `picture` | `/data/AniketosHEN/ShellUI/background` | .png .jpg .jpeg | 32 MiB |
| `avatar` | `/data/AniketosHEN/ShellUI/avatars` | .gif .webp .png .jpg .jpeg | 8 MiB |
| `icon` | `/data/AniketosHEN/ShellUI/icons` | .gif .webp .png .jpg .jpeg, named `<TITLEID>.<ext>` | 2 MiB |
| `particle` | `/data/AniketosHEN/ShellUI/particles` | .png | 2 MiB |
| `font` | `/data/AniketosHEN/fonts` | .otf .ttf (TrueType or CFF) | 32 MiB |

Game icons: send `?title=PPSA01234` (any file name; the extension is kept) or
name the file after the game. Another picture of the same game in another
format is 409 `exists` without `X-Replace: 1`, and is deleted with it (the HEN
shows one per game). 201 `{"kind","name","folder","size","replaced"}`.
404 `not_found` (kind), 400 `invalid_name`, 413 `too_large`, 415 `bad_type`
(the contents do not match the extension), 409 `exists`/`busy` (one large
upload at a time, shared with packages and images), 507 `no_space` (1 GiB
stays free).

### `GET /api/v1/shellmenu/fonts/{name}` (Authed)
A font file of `/data/AniketosHEN/fonts` (a plain `.otf`/`.ttf` name) for
the site's preview, `font/otf` or `font/ttf`, `Cache-Control: private,
max-age=3600`. 400 `invalid_name`, 404 `not_found`, 413 `too_large` (over
16 MiB: no preview).

### `POST /api/v1/shellmenu/pages/{page}/rows/{row}` (Authed, Mutating)
Exactly one of `{"value": true | 40 | 1 | "#rrggbb" | "text"}` or `{"action": true}`
(`row` = the row's `id`). Answers the fresh page. 404 `row_gone` (refetch),
409 `console_only` / `in_game` (while a game runs the Shell Menu is
read-only), 403 `approval_required` for `trusted`/`danger` rows without a PIN
or approval, 504 `shellui_timeout` while the TV moves the menu or shows a
dialog.

<!-- Themes: routes of the ZhiThemes port (ws-docs / r2-docs; contracts r1 5.1, r2 5). -->
## Themes

Themes for Home and the system apps, a port of
[ZhiThemes](https://github.com/itsRealZhi/ZhiThemes) (ZhiThemes by Zhi -
modified for AniketosHEN; see [themes.md](themes.md)). Code:
`source/util/source/connect/api/themes*.cpp` and the shared format in
`source/themes/`. Every route works only inside `/data/AniketosHEN/themes`,
the picture library `/data/AniketosHEN/covers` and the avatars folder
`/data/AniketosHEN/ShellUI/avatars`, so writes, deletes included, are
Authed + Mutating without a TV approval. After every write SSE
`changed {"domain":"themes"}` follows. util's temporary files live in
`themes/.tmp/util/` (cleaned when util starts; ShellUI uses `.tmp/shellui/`).
Theme names in paths: `[A-Za-z0-9_][A-Za-z0-9._-]{0,39}`, except the reserved
words `fields log favourites enabled import import-zhithemes rebuild-aniketos
web fetch layout covers games preview avatars`; asset file names:
`[A-Za-z0-9_-][A-Za-z0-9._-]{0,79}`; `kind`: `wallpapers`, `icons`, `fonts`
(and `avatars`, read only). 400 `invalid_name` / `invalid_param` otherwise.
State changes on the console (on/off, use, reload, rebuild, import) go
through ShellUI's bridge ops `themes.*`, so they behave like the Shell Menu.

### `GET /api/v1/themes` (Authed)
`{"enabled", "active", "credit": "ZhiThemes by Zhi - modified for AniketosHEN",
"status": <ShellUI's themes.state, or null when ShellUI does not answer>,
"themes": [{"name","bytes","modified","wallpapers","icons","fonts","readable"}]}`.
`status` holds `enabled, customization, rescue, zhithemes_running, importing,
active, loaded, error` and per app (`home`, `hub`, `library`, `settings`,
`trophy`, `media`) `{injected, alive, left_out, errors}`.

### `GET /api/v1/themes/fields` (Authed)
The field catalog the editor is built from:
`{"groups":[{"id","ours"}], "fields":[{"key","type","stock","group","min","max",
"choices","asset","supported","ours","personal","native","js"}]}`. `type` is
`Bool`, `Num`, `Color`, `Choice`, `Text` or `File`; `ours` marks the
`aniketos_*` fields (★ in the site).

### `POST /api/v1/themes/enabled` (Authed, Mutating) `{"on": true}`
Turns Themes on or off (bridge `themes.set_enabled`); answers the state. The
first time on builds the *Aniketos* theme and copies ZhiThemes' themes.

### `POST /api/v1/themes` (Authed, Mutating) `{"name", "from"?}`
A new theme, stock or a copy of `from`. 201 with the body of
`GET /themes/{name}`; 409 `exists`.

### `GET /api/v1/themes/{name}` (Authed)
`{"name","active","modified","values":{key: value},"kept":[unknown keys],
"tokens":{...},"report":{"taken","unsafe","clamped","unknown","bad_tokens"}}`;
values are typed JSON (booleans, numbers, strings); `modified` is the file's
mtime (the editor compares it with the measured boxes of
`GET /themes/preview`).

### `PUT /api/v1/themes/{name}` (Authed, Mutating) `{"values": {key: value | null}}`
At most 64 KiB; `null` puts a field back to stock. Each value is checked by
the catalog: 400 `invalid_value` (with `field`, and `min`/`max` for a number
out of range; numbers are not clamped here, unlike a file import) or 400
`unknown_field`, and then nothing is written. A File value must name a file of
its kind inside the allowed media folders (see
[themes.md](themes.md#for-theme-makers-the-ztheme-format)); any other path is
400 `invalid_value` (a file import stores it as empty instead). The previous file is kept in `.backup/`. When the
theme is the active one ShellUI reloads it. Answers the GET body.

### `POST /api/v1/themes/{name}/use` (Authed, Mutating)
Makes it the active theme (bridge `themes.use`). 404 `not_found`,
422 `unreadable`.

### `POST /api/v1/themes/{name}/rename` (Authed, Mutating) `{"to"}`
Renames the file and its folder and fixes `active.txt`. 409 `exists`.

### `DELETE /api/v1/themes/{name}` (Authed, Mutating)
Deletes the theme and its folder. 409 `active_theme` for the theme in use.

### `GET /api/v1/themes/{name}/file` (Authed)
The `.ztheme` text as an attachment (`text/plain`).

### `GET /api/v1/themes/{name}/pack` (Authed)
A ZIP pack in ZhiThemes' layout (`theme.ztheme`, `zhitheme.json`,
`assets/{wallpapers,icons,fonts}/`) with the files of switched-on fields only,
and only files whose kind and extension fit their field and that resolve
inside the allowed media folders; personal fields are left stock and avatars,
the Layout and the picture library are never packed.

### `POST /api/v1/themes/import?name=` (Authed, Mutating, Streamed, Large)
Body: `.ztheme` text, or a ZIP pack (starts with `PK\x03\x04`).
`{"name","report"}`; 409 `exists` unless `X-Replace: 1` (a replaced theme
keeps its personal values). Packs: at most 4 GiB and 512 entries, stored or
deflated only, no absolute names, `..`, backslashes, links or devices, no
entry over 1 MiB with a compression ratio above 200; only `theme.ztheme`
(required, at most 2 MiB, must parse), `zhitheme.json` (at most 64 KiB) and
`assets/{wallpapers,icons,fonts}/<name>` are taken, the rest is skipped and
counted. Unpacked into `themes/.tmp/util/` first; any failure removes it. Name:
`?name=`, else the pack's name, else `themeName`, else `Imported`.

### `POST /api/v1/themes/import-zhithemes` (Authed, Mutating)
Copies `/data/ZhiThemes/Themes/*` again (bridge `themes.import_zhithemes`);
existing themes are never overwritten and the source is never changed.

### `POST /api/v1/themes/rebuild-aniketos` (Authed, Mutating)
Writes the *Aniketos* theme again from the user's settings (bridge
`themes.rebuild`; the old file goes to `.backup/`).

### `GET /api/v1/themes/{name}/assets` (Authed)
`{"wallpapers":[{"name","bytes","modified"}],"icons":[...],"fonts":[...]}`.

### `GET /api/v1/themes/{name}/assets/{kind}/{file}` (Authed)
The file, with `Range` support (416 `range_not_satisfiable`). `avatars` reads
`/data/AniketosHEN/ShellUI/avatars`.

### `PUT /api/v1/themes/{name}/assets/{kind}/{file}` (Authed, Mutating, Streamed, Large)
Raw bytes; `X-Replace: 1` after 409 `exists`.

| `kind` | Types | Max |
|---|---|---|
| `wallpapers` | .mp4 | 4 GiB |
| `wallpapers` | .png .jpg .jpeg | 32 MiB |
| `icons` | .png | 8 MiB |
| `fonts` | .ttf .otf | 32 MiB |

415 `bad_type`, 413 `too_large`, 507 `no_space`.

### `DELETE /api/v1/themes/{name}/assets/{kind}/{file}` (Authed, Mutating)

### `GET /api/v1/themes/log` (Authed)
`text/plain`: the credit line `ZhiThemes by Zhi - modified for AniketosHEN`
first, then the last 300 lines of the ShellUI log that contain `[THEMES]`.

### Web search for wallpapers
SteamGridDB and motionbgs.com only, over HTTPS; every redirect hop is checked
against `www.steamgriddb.com`, `cdn<digits>.steamgriddb.com` and
`motionbgs.com`. The SteamGridDB key is sent only to `www.steamgriddb.com`
and never returned or logged.

- `GET /api/v1/themes/web/key` (Authed): `{"set": bool}`.
  `PUT` (Authed, Mutating) `{"key": "" | "<32 hex>"}` stores it (mode 0600) or
  removes it.
- `GET /api/v1/themes/web/sgdb/search?q=` (Authed): games
  `[{"id","name","release_date"}]`; 400 `no_key`.
- `GET /api/v1/themes/web/sgdb/heroes?id=&page=` (Authed): 16:9 heroes
  `[{"id","url","thumb","width","height","mime"}]`; 400 `no_key`.
- `GET /api/v1/themes/web/sgdb/grids?id=&fmt=&page=&anim=0|1` (Authed):
  pictures for the picture library, `fmt` = `1x1` (grids 512x512, 1024x1024),
  `2x3` (grids 600x900, 342x482, 660x930), `92x43` (grids 460x215, 920x430),
  `16x9` (heroes) or `logo` (logos); `anim=1` only animated ones, `anim=0`
  only still ones. `{"data":[{"id","url","thumb","width","height","mime",
  "animated"}],"total","page"}`; 400 `no_key`.
- `GET /api/v1/themes/web/mbg/search?q=` or `?p=<page path>` (Authed):
  `{"items":[{"id","title","thumb","preview","page"}]}`, read from the site's
  pages on the console (no HTML reaches the browser).
- `GET /api/v1/themes/web/img?u=` (Authed): a thumbnail or preview of an
  allowed URL, buffered, at most 16 MiB, three at once (503 `busy`),
  cached for a day.
- `POST /api/v1/themes/{name}/assets/wallpapers/fetch` (Authed, Mutating)
  `{"url","file"}`: the console downloads the file into the theme's wallpapers
  (`{"job"}`); one job at a time (409 `busy`), at most 512 MiB, needs the size
  plus 256 MiB free.
- `POST /api/v1/themes/covers/fetch` (Authed, Mutating)
  `{"url","title","fmt"}`: the console downloads a picture into the picture
  library as the next free `<title>_<fmt>_<n>`; `{"job","file"}`. PNG and JPEG
  only (anything else fails the job with `convert_in_browser`); a motionbgs
  video for `fmt` `16x9` is saved as `.mp4` (at most 256 MiB). Same job rules
  as the wallpaper fetch.
- `GET /api/v1/themes/fetch/{job}` (Authed):
  `{"state": "running" | "done" | "failed", "bytes", "total", "file", "error"}`.

Proxied pictures (`/web/img`) and every picture route below are sent with
`X-Content-Type-Options: nosniff`.

### Home layout (folders, game order, picture choices)
The personal file `/data/AniketosHEN/themes/layout.json`, shared by all themes
(format in [themes.md](themes.md#your-home-layout-folders-game-order);
the code is `source/themes/source/layout.cpp`):
`{"format":1,"folders":[{"name","space":"game"|"media","pos","icon","color",
"alpha","titles":[...]}],"default_icon","order":{"game":[...],"media":[...]},
"covers":{"<title>":{"1x1":n,"2x3":n,"92x43":n,"logo":n}},
"backgrounds":{"<title>":n}}`. At most 64 folders of 1 to 40 bytes (no
control characters and none of `; : | , ' " \`), 256 titles each, a title in
one folder only; 512 titles per order list; `n` 0 to 999 (0 = the game's own
picture).

- `GET /api/v1/themes/layout` (Authed): the layout plus `"notes"` (entries
  dropped while reading) and an `ETag` header (`"<mtime>-<size>"`); a missing
  file is an empty layout.
- `PUT /api/v1/themes/layout` (Authed, Mutating): the whole layout, at most
  256 KiB, with `If-Match: <etag>` (`*` or none while the file does not exist).
  412 `changed` with the current layout and ETag when the console changed it
  meanwhile (the editor merges and retries); 400 `invalid_layout` with
  `path` and `reason` for any invalid entry (nothing is dropped silently here);
  409 `layout_format` for a file of another format. Written atomically with
  one backup; when Themes are on, Home reloads once.
- `GET /api/v1/themes/layout/tabs` (Authed), `PUT` (Authed, Mutating, at most
  16 KiB): AniketosHEN's custom Home tabs through ShellUI (ops
  `home_tabs.get` / `home_tabs.set`): `{"enabled","max","tabs":[{"slot",
  "name","icon","visible","titles":[...]}],"stock":[{"id":"games"|"media",
  "name","icon","visible"}],"bar":[{"id","name","icon","kind","slot"}]}`.
  `bar` is the top bar exactly as Home draws it, in its order: Games
  (`id` `game`) and Media (`media`) with `kind` `stock`, then every visible
  custom tab (`id` = Home's space id `aniketos-...`, `kind` `custom`, `slot`
  = the place whose icon field `aniketos_tabsCustom<slot+1>Icon` it takes).
  A theme never adds a tab. `bar` is the one list the editor reads (not
  `stock` + `tabs`). With a theme on, Home reports which custom tabs its own
  script went in with, and `bar` lists only those (`"bar_source":"home"`);
  without that report (Themes off, Home just started) it lists the saved
  tabs (`"bar_source":"settings"`). PUT takes `{"tabs","order","create","delete"}`
  (only the keys present change) and answers the same; 409 `slot_taken`,
  422 `bad_icon` or `bad_name`; 503 `no_shellui` while ShellUI does not answer.
  Home reloads once.
- `GET /api/v1/themes/games` (Authed): the installed games and apps for the
  editor, `[{"id","name","space","icon":"/api/v1/apps/<id>/icon","row"}]`
  (`row` = place in Home's row as ShellUI last reported it, or -1); system
  apps (`NPXS*`) are left out.
- `GET /api/v1/themes/preview` (Authed): the boxes Home's theme script
  measured, `{"measured","theme","theme_mtime","at","boxes":{"<id>":[x,y,w,h]},
  "row":{"game":[...],"media":[...]},"tiles":{...},"active"}` at 1920x1080
  (`id` one of `tabs tiles tileName clock ownClock search settings profile
  powerBtn trophyBtn padInfo folderStrip folderTitle hubTitle hubButtons`,
  and since round 4 `bar` (union of `tabs` and `system`), `system` (the
  right-hand group: search, settings, profile, clock) and `henIcon` (the
  Aniketos bar icon)); `{"measured":false}` while ShellUI does not answer.
  A report is sent after every box answered or after 1 s with the boxes
  that did; `tiles` falls back to the row's strand when the row wrapper
  gives no box; `folderTitle` is measured again when focus lands on a
  folder. `tiles` (round 4) is the row as Home draws it:
  `{"space":"game","stock_bg":"/system_ex/vsh_asset/bg_hub_default.dds",
  "spaces":{"game":{"at","focus","open","items":[{"id","name","kind","icon",
  "bg"}]}}}`: every tile in on-screen order (at most 64 a row), `kind`
  `store system game app folder web`, `icon` the picture on the tile and
  `bg` the art Home shows behind it when focused (console paths, `""` for
  a named texture or none), `focus` the focused tile's id, `open` the open
  folder's id, `space` the row drawn last, `stock_bg` the firmware's default
  background (from Home's own asset table).
  `tiles.tab_font` (when known) is the size Home draws the tab names at.
  Round 5: Home reports with Themes off too (the theme runtime goes in
  measure-only: no look, the reports only). `themed` (top level) and
  `tiles.theme` / `tiles.themed` say which look produced the data (`""` /
  `false` = stock Home). New box ids `tileFocus`, `tilePrev`, `tileNext`,
  `tileNext2` (the focused tile and its neighbours as drawn, from the
  carousel's slot views; the focus is the slot drawn wider than the others;
  `0,0,0,0` = not on screen, or no slot measured wider, as on 11.40 where the
  measure leaves out the transforms) and `groupL1` / `groupR1` (a theme's
  tabs-group badges);
  boxes are measured again about 0.6 s after each focus change, at most one
  report a second. `tiles` also has `tab_font_stock` (Home's own tab size),
  `font_sizes` (the console's FontSizePS sizes, without `5X`), `time_font` /
  `date_font` (the HEN clock's sizes, 0 = Home's / no date), `glyphs`
  (space id -> hex code point of the glyph in front of the tab name), `pad`
  (`{"pct","charging"}` as the theme's pad info shows it, or `null`) and
  `row_values` (the theme values the row used, plus `stock_tile` /
  `stock_focus`, Home's own sizes). `focus_frame.line_px` is the system
  focus frame's line thickness (FocusRenderWidget.LineThickness, 0 unknown).
  `items[].bg` comes from Home's own background cache (what Home shows
  behind a focused tile, system tiles' art included) once Home has looked a
  tile up in it. Row reports: at most one a second, coalesced, no cap.
- `GET /api/v1/themes/preview/file?path=<console path>` (Authed, read-only):
  one picture of `tiles` (an `icon`, a `bg` or `stock_bg`), only an exact
  path Home reported, only when its real path (links followed) is in
  `/user/appmeta`, `/system_data/priv/appmeta`, `/user/app`, `/system_ex`,
  `/system`, `/mnt/rnps` (the system apps' icons), `/user/catalog_downloader`
  (the art of catalog titles) or AniketosHEN's
  `covers`, `ShellUI/icons`, `web_tiles`; a zstd-packed texture
  (13.42's `*.dds.zst`) is unpacked and served when the result is a picture;
  type
  from the signature (`image/png`, `image/jpeg`, `image/gif`, `image/webp`,
  `image/vnd-ms.dds` for the firmware's DDS textures); at most 16 MiB;
  `X-Content-Type-Options: nosniff`, `Content-Security-Policy: sandbox`.
  400 `invalid_path`, 404 `not_reported` or `not_found`, 403 `outside`,
  415 `bad_type`, 413 `too_large`, 503 `shellui_unavailable` (answered at
  once for 3 s after ShellUI did not answer; the route never waits for
  ShellUI while holding its lock).

### Picture library
`/data/AniketosHEN/covers/<TITLEID>_<fmt>_<n>.<ext>` (`fmt` `1x1 2x3 92x43
16x9 logo`, `n` 1 to 999, `ext` `png jpg jpeg mp4`; no `.mp4` for `logo` and
`92x43`) and `covers/folders/<name>.png` (folder pictures).

- `GET /api/v1/themes/covers` (Authed):
  `{"files":[{"name","bytes","modified"}],"folders":[...]}`.
- `GET /api/v1/themes/covers/{file}`, `/covers/folders/{file}` (Authed): the
  file, with `Range`.
- `PUT` the same paths (Authed, Mutating, Streamed, Large): raw bytes, checked
  by name and content (PNG, JPEG or MP4 signature); pictures at most 16 MiB,
  videos 256 MiB, folder pictures 4 MiB; 415 `bad_type`, 413 `too_large`,
  507 `no_space`, 409 `exists` without `X-Replace: 1`.
- `DELETE` the same paths (Authed, Mutating): 404 `not_found`.
- `PUT /api/v1/themes/avatars/{file}` (Authed, Mutating, Streamed, Large):
  an avatar (`.png .jpg .jpeg .gif`, at most 8 MiB, signature checked) into
  `/data/AniketosHEN/ShellUI/avatars/`; 409 `exists` without `X-Replace: 1`.
  `DELETE` removes a file of that folder (never its cache).

Theme codes: `unknown_field`, `invalid_value` (400, with `field`, `min`,
`max`), `invalid_layout` (400, with `path`, `reason`), `no_key` (400),
`exists`, `active_theme`, `busy`, `slot_taken`, `layout_format` (409),
`changed` (412), `too_large` (413), `bad_type` (415), `unreadable`,
`bad_icon`, `bad_name` (422), `no_shellui` (503), `no_space` (507).

## Logs

### `GET /api/v1/logs` (Authed)
`{"data":[{"name":"hen","size":123456,"modified":1762650000}]}`: the logs
that exist among `hen`, `crash`, `util`, `util_crash`, `shellui`.

### `GET /api/v1/logs/{name}?tail=N` (Authed)
The last `N` bytes (default 65536, at most 262144), from a line start:
```json
{"data":{"name":"hen","size":123456,"truncated":true,"text":"..."}}
```
The text is scrubbed like error reports: IP and MAC addresses, console ids,
account ids and labelled user names are replaced.

## Games and apps

The installed titles as util reads them from the console's own title files
(`/user/app`, `/user/appmeta`, `/user/appmeta/external`; read only). Starting
and closing are done by ShellUI (ops `apps.launch`, `apps.close`,
`apps.running`), like a start from Home. Titles are named by their **title
id**: 4 capital letters + 5 digits (`PPSA01234`, `CUSA00001`, homebrew such
as `LAPY20009`); anything else, and system titles (`NPXS…`), is 400
`invalid_id`.

App object:
```json
{"title_id":"PPSA01234","title":"Astro's Playroom","content_id":"UP9000-PPSA01234_00-ASTROSPLAYROOM00",
 "version":"01.002.000","platform":"ps5","category":"game","location":"internal",
 "size":12345678,"hidden":false,"running":false,"icon":"/api/v1/apps/PPSA01234/icon"}
```
- `platform`: `ps5` (the title has a param.json) or `ps4` (param.sfo).
- `category`: `game`, `app` or `homebrew` (a title id prefix that is not
  Sony's). Media apps are `app`: their title files do not tell them from other
  apps (Home's Media row comes from the system database).
- `location`: `internal`, `external` (extended storage) or `dump` (installed
  from a folder, `mount.lnk`).
- `size`: the installed package's bytes, `null` when not known cheaply (dumps,
  extended storage).
- `hidden`: hidden from Home by AniketosHEN's Hidden apps (Shell Menu).
- `title`: the name in the title's default language; `version`: PS5
  `contentVersion`, PS4 `APP_VER` (else `VERSION`).

### `GET /api/v1/apps` (Authed)
```json
{"data":{"items":[<app>...],"running":{"title_id":"PPSA01234","app_id":123}|null,"scanned_at":1762650000}}
```
Sorted by title. The scan is cached and redone by itself when a title is
installed or removed (the title folders change); `?refresh=1` forces it.
`hidden` and `running` are always fresh. Without ShellUI the running title
comes from util's own lookup.

### `GET /api/v1/apps/{title_id}` (Authed)
The app object plus what the HEN can read about the title:
```json
{"data":{<app>...,"param":{...},"patch":{"size":1234567}|null,"mount_path":"/mnt/usb0/PPSA01234"|null}}
```
`param` is the whole param.json (PS5) or every param.sfo entry as
`{"KEY":"text"|number}` (PS4). `patch` = a PS4 update package
(`/user/patch/<id>/patch.pkg`); PS5 updates are already in `version`.
`mount_path` = the folder a dump is mounted from. Add-ons are not listed (only
the system's installer module knows them). 404 `not_found` when not installed.

### `GET /api/v1/apps/{title_id}/icon` (Authed)
The title's `icon0.png` (`image/png`, `Cache-Control: private, max-age=3600`,
`ETag`; `If-None-Match` → 304). 404 `not_found` when it has none: show a
placeholder.

### `GET /api/v1/apps/{title_id}/background` (Authed)
The title's background art: `pic1.png`, else `pic0.png` from the same meta
folders as the icon (PS4 titles keep the background in pic1, PS5 titles ship
only pic0, often 3840x2160 and several MB). Same caching as the icon
(`image/png`, `Cache-Control: private, max-age=3600`, `ETag`,
`If-None-Match` → 304); no other file can be asked for. 404 `not_found` when
the title has neither: fall back to the icon.

### `POST /api/v1/apps/{title_id}/launch` (Dangerous)
Starts the title for the signed-in user; the TV switches to it. 202
`{"data":{"title_id":"PPSA01234","app_id":123}}`. Already running → 200 with
`"already_running":true` (it is not brought to the front). 409
`other_running` when another game or app runs (the PS5 runs one at a time:
close it first), 404 `not_found` (not installed), 422 `failed` (the system
refused, e.g. nobody signed in), 503/504 `shellui_*`. A game may take longer
than the 15 s the API waits: on 504 watch for SSE `app`.

### `POST /api/v1/apps/running/close` (Dangerous)
### `POST /api/v1/apps/{title_id}/close` (Dangerous)
Closes the running game or app, like **Close game** on the console: unsaved
progress is lost, so confirm in the page first. The second form closes only
when that title is the one running. 200 `{"data":{"title_id":"PPSA01234","app_id":123}}`;
409 `not_running`, 422 `failed`.

Why Dangerous (a PIN or a TV approval): a title can be a homebrew package
that runs any code, a start takes over the TV, and a close throws away the
player's game; without a PIN anyone on the network could do either.

## Discord Rich Presence

For PC companion apps that show the running game on Discord. The Toolbox
setting **Connect from PC & Phone > Discord Rich Presence** (off by default)
says whether the player wants it; clients clear their Discord activity while
`enabled` is false.

### `GET /api/v1/presence` (Authed)
```json
{"data":{"enabled":true,"state":"playing","privacy":"full","title_id":"PPSA01341",
 "name":"Astro's Playroom","platform":"ps5","version":"01.000.002",
 "content_id":"UP9000-PPSA01341_00-ASTROSPLAYROOM00",
 "store_url":"https://store.playstation.com/product/UP9000-PPSA01341_00-ASTROSPLAYROOM00",
 "since":1762690000,"elapsed":125,"icon_url":null,"icon":"/api/v1/apps/PPSA01341/icon",
 "trophies":{"earned":34,"total":78,"percent":45,"platinum":false,
             "last":{"name":"Bot Bash","at":1762690100,"ago":25}},
 "hen_version":"0.04t","model":"PS5 Slim"}}
```
- `state` `idle`: nothing runs; every field about a title is null. System apps
  (NPXS...) count as playing, platform `ps5`.
- `privacy` (Toolbox **Connect > Show on Discord** and **Hidden games**):
  `full` everything; `game` no `trophies`; `minimal` (Show: just "Playing on
  PS5", or the running title is on the hidden list) only `state`, `since` and
  `elapsed`: `title_id`, `name`, `platform`, `version`, `content_id`,
  `store_url`, `icon` and `trophies` are null, and port 8000 sends `No game
  running`. The console drops them itself, so nothing about a hidden game
  reaches the PC.
- `name`: from the title's own param.json / param.sfo (offline, homebrew
  too); the title id when it has none. `platform`: `ps5`, `ps4` or `homebrew`.
  `version`: the param file's content / app version, null when it has none.
- `content_id`, `store_url`: only for a retail title (a Sony title id prefix
  such as PPSA or CUSA, not homebrew) whose content id names the same title;
  else null.
- `since`: unix seconds when the console first saw this title running;
  `elapsed`: seconds since then by the console's clock.
- `icon_url`: a public https picture for Discord; null today (the console
  knows none), so clients look one up by title id. `icon`: the console's own
  PNG (this API, local network only).
- `trophies` (privacy `full` only): the signed-in user's progress on the
  title's trophy set, read by ShellUI when the title starts and every 15 s
  after (from a cache until the played list changes); null when the title has
  no trophy set, nobody is signed in or it was not read yet. `percent` counts
  trophy points (bronze 15, silver 30, gold 90, platinum 180); `platinum`: it
  is earned; `last`: the newest unlocked trophy (`at` unix seconds, `ago`
  seconds before this answer by the console's clock), null when none.
- `hen_version`, `model` (`PS5`, `PS5 Slim` or `PS5 Pro` from the model
  number): always present.

### `GET /api/v1/presence/hidden` (Authed)
`{"data":{"hidden":["PPSA01341"],"max":20}}`: the titles Discord shows only
as "Playing on PS5".

### `PATCH /api/v1/presence/hidden` (Authed, Mutating)
Body `{"title_id":"PPSA01341","hidden":true}` hides a title (false shows it
again); answers like the GET. ShellUI saves the setting (op
`presence.hidden`) and util applies it. 400 `invalid_value` (not a title id or
no boolean), 409 `full` (20 already hidden).

SSE `presence` carries the same object.

### TCP 8000 (no HTTP, no auth; only while the setting is on)
etaHEN-compatible (`discord_rpc=1`), for existing PS5 Discord clients: on
connect, on every change and every 5 s the server sends one line,
`PPSA01341\n` or `No game running\n`. At most 4 clients; a fifth replaces
the oldest. Clients send nothing. mDNS TXT carries `rp=1` while it is on.

## Trophies

The trophy sets the **signed-in (foreground) user** has played, as the
Trophies app lists them, PS5 and PS4 sets alike. ShellUI reads and changes
them with the system's trophy calls (ops `trophies.*`), the same ones its
"Unlock All Trophies" / "Lock All Trophies" menus use. A set is named by its NP communication id
`NPWR12345_00` only (400 `invalid_id` otherwise); a set the user has not
played is 404 `not_found`. Every route: 409 `no_user` when nobody is signed
in, 501 `unsupported` when the firmware lacks a needed call, 503/504
`shellui_*`.

### `GET /api/v1/trophies` (Authed)
```json
{"data":{"items":[{"id":"NPWR12345_00","platform":"ps5","name":"Astro's Playroom",
  "total":{"platinum":1,"gold":3,"silver":10,"bronze":33,"all":47},
  "earned":{"platinum":0,"gold":1,"silver":4,"bronze":20,"all":25},
  "updated":1762650000,"icon":"/api/v1/trophies/NPWR12345_00/icon"}]}}
```
Latest change first. `updated` (Unix seconds) may be `null`. The first call
reads every set's name and can take a few seconds; names are kept after that.

### `GET /api/v1/trophies/{id}` (Authed)
The set object plus its trophies:
```json
{"data":{"id":"NPWR12345_00", "...": "as above",
  "trophies":[{"id":0,"name":"...","description":"...","grade":"platinum","group":0,
    "hidden":false,"unlocked":true,"unlocked_at":1762650000,
    "icon":"/api/v1/trophies/NPWR12345_00/trophies/0/icon"}]}}
```
`grade`: `platinum`, `gold`, `silver`, `bronze` (`unknown` if the system says
something else). `hidden` trophies come with their real name and description:
blur them until the player asks. `unlocked_at` is `null` while locked.

### `GET /api/v1/trophies/{id}/icon`, `GET /api/v1/trophies/{id}/trophies/{trophy}/icon` (Authed)
`image/png` (at most 512 KiB), `Cache-Control: private, max-age=86400`.
404 `not_found` when there is none (show a placeholder; PS4 sets may have
no icons on some firmwares).

### `POST /api/v1/trophies/{id}/unlock` (Dangerous)
`{"all": true}` unlocks the whole set in one call (as the TV's Unlock All),
or `{"ids": [3, 7, 12]}` (1 to 512 distinct trophy ids, 0 to 4095; 400
`invalid_value` otherwise). The platinum is tried last: unlocking the others
usually brings it by itself. The request waits until the job ends (at most
2 minutes) and answers 200 with the job:
```json
{"data":{"job":3,"id":"NPWR12345_00","name":"Astro's Playroom","all":false,"lock":false,
  "finished":true,"done":3,"total":3,"results":[
    {"id":3,"ok":true,"already":false,"error":null},
    {"id":7,"ok":true,"already":true,"error":null},
    {"id":12,"ok":false,"already":false,"error":"0x8055160B"}]}}
```
With `all`, `results` has one entry with `"id": null`. 202 with
`"finished": false` if it is still running after 2 minutes (follow SSE
`trophies`). One unlock or lock at a time: 409 `busy`. The TV shows one
notification per job. Unlocks are written to the player's trophy record like
any trophy earned in the game. `already` is true for a trophy that was
already unlocked.

### `POST /api/v1/trophies/{id}/lock` (Dangerous)
The reverse, with the same body, answers, SSE `trophies` and `busy` rule
(one job at a time across unlock and lock); the job carries `"lock": true`.
`{"all": true}` locks the whole set in one call (as the TV's Lock All).
With ids the platinum is locked first, then the others; locking other
trophies does not lock the platinum unless it is in `ids`. `already` is true
for a trophy that was already locked. It uses the same system lock call as
the TV's Lock Trophy / Lock All Trophies.

## Save games

Every user's PS5 saves (`/user/home/<user>/savedata_prospero/<TITLE>/`) and
PS4 saves (`.../savedata/<TITLE>/`), and backups of them as zip files in
`/data/AniketosHEN/saves/<stamp>/<user>/<TITLE>.zip`. A save is a flat folder
of sealed images: `sdimg_<slot>` (the system's own copies
`sdimg_sce_bu_<slot>` included) and, on PS4, each image's key `<slot>.bin`.
The images open only **on the console that made them and for the account
that made them**, so a backup is a restore point for the same user on the
same PS5; copying to another user or console is not offered. util never
writes the save database, the save meta folders or any other system file,
and never backs up or restores the save of a game that is running (409
`game_running`).

A user is named by their folder (8 lowercase hex digits, `1ea2f4da`), a
title by its id (`PPSA01234`), a backup by `{stamp}/{user}/{title}` where
`stamp` is `YYYY-MM-DD_HHMMSS` (UTC) plus `-auto` (taken before a restore)
or `-upload` (sent from a browser). Anything else is 400/404.

**Zip layout** (stored, not compressed: the images are sealed): `<TITLE>/`
with the save files, flat, plus `aniketos-save.json` at the top:
`{"format":1,"title_id","name","platform":"ps5"|"ps4","user","console","created","files","bytes","made_by"}`.
`console` is 16 hex digits of a salted SHA-256 of the console's OpenPSID (not
the id itself). Zips without the manifest (from other tools, `<TITLE>/sdimg_*`
like ps5upload's) are accepted with `force` on restore.

### `GET /api/v1/saves` (Authed)
```json
{"data":{"users":[{"id":"1ea2f4da","name":"Alex","signed_in":true}],
 "items":[{"user":"1ea2f4da","title_id":"PPSA03420","name":"Grand Theft Auto V","platform":"ps5",
   "icon":"/api/v1/apps/PPSA03420/icon","size":62914560,"modified":1762590000,"files":10,"running":false,
   "slots":[{"name":"SAVEDATAPROFILE","subtitle":"Profile","detail":"","size":6291456,"modified":1762590000}]}],
 "running":"PPSA03420"|null,"free_bytes":123456789,"folder":"/data/AniketosHEN/saves"}}
```
`name` of a user is `null` unless the session may see the console's identity
(TV approval or Access without approval, as `GET /console/identity`). Game
`name`: the installed game's, else the save's own title (PS5), else the id;
`icon` may be 404 for a game that is not installed. `slots` leave out the
system's backup copies; `subtitle`/`detail` are the PS5 save's own texts
(empty on PS4). `size`/`modified` cover every file of the save.

### `GET /api/v1/saves/backups` (Authed)
```json
{"data":{"items":[{"id":"2026-11-09_131500/1ea2f4da/PPSA03420","stamp":"2026-11-09_131500",
  "kind":"backup"|"auto"|"upload","user":"1ea2f4da","title_id":"PPSA03420",
  "name":"Grand Theft Auto V","size":62915000,"created":1762694100}],
 "free_bytes":123456789,"folder":"/data/AniketosHEN/saves"}}
```
Newest first.

### `POST /api/v1/saves/backup` (Authed, Mutating)
`{}` backs up every user's saves, `{"user":"1ea2f4da"}` one user's,
`{"user":"1ea2f4da","title_id":"PPSA03420"}` one game, all into one new
stamp folder. 202 with the job (below). 404 `not_found` (nothing to back
up), 409 `game_running` (that one game runs), 409 `busy` (a job runs), 507
`no_space` (free space on /data must stay above 256 MiB after it). In a
backup of several games the running one is skipped (`skipped`).

### `GET /api/v1/saves/job` (Authed) and SSE `saves`
The one job (backup or restore), also pushed as SSE `saves` about once a
second while it moves and at the end:
```json
{"job":4,"kind":"backup"|"restore","state":"running"|"ok"|"error","finished":false,
 "done":31457280,"total":62914560,"titles_done":1,"titles_total":3,
 "user":"1ea2f4da","title_id":"PPSA03420","stamp":"2026-11-09_131500",
 "made":["2026-11-09_131500/1ea2f4da/PPSA03420"],"skipped":["1ea2f4da/PPSA01650"],
 "error":"...","auto_backup":"2026-11-09_131700-auto/1ea2f4da/PPSA03420"}
```
`state` `idle` before the first job. SSE `changed {"domain":"saves"}` follows
every finished job, upload and delete.

### `POST /api/v1/saves/backups/{stamp}/{user}/{title}/restore` (Dangerous)
Body `{}` or `{"force":true}`. Puts the backup back into that user's save of
the game: the current save is backed up first (`-auto`, in `auto_backup`),
the zip is checked and unpacked next to the save folder (each file's CRC
checked), then each file replaces its namesake; files the backup does not
have stay. A failure before the last step changes nothing. 202 with the
job. Refusals before anything happens: 409 `no_save` (the user never saved
this game: start it once as that user and save; the save database needs
it), 409 `game_running`, 409 `other_console` / `other_user` (the manifest
says another PS5 or user made it; never overridable), 409 `unverified` (no
manifest: send `force`), 422 `bad_zip` (message says why), 507 `no_space`,
409 `busy`.

### `GET /api/v1/saves/backups/{stamp}/{user}/{title}/zip` (Authed)
The zip as a download (`application/zip`, `Content-Disposition: attachment;
filename="PPSA03420_2026-11-09_131500.zip"`), streamed from disk.

### `DELETE /api/v1/saves/backups/{stamp}/{user}/{title}` (Dangerous)
Removes the backup zip (and its emptied folders). 409 `busy` while it is
being restored.

### `POST /api/v1/saves/{user}/{title}/upload` (Dangerous, Streamed, Large)
The raw .zip as the body (at most 8 GiB, first bytes `PK\x03\x04`, else 415
`bad_type`). It is stored as a new `-upload` backup of that user's game,
then checked: one `<TITLE>/` folder for this title, flat, only save files
(PS4 images each with their `.bin`, never into a PS5 save), no links,
encrypted entries or traversal, at most 512 entries and 8 GiB; the Finder's
`__MACOSX/` and `.DS_Store` are ignored. A zip that fails is deleted again:
422 `bad_zip` with the reason. 409 `no_save` as for restore, 409 `busy`
(another upload), 507 `no_space` (1 GiB stays free). 201:
`{"id","title_id","user","files","bytes","check":""|"unverified"|"other_user"|"other_console"}`;
`check` says up front what a restore would answer.

## Packages

The `.pkg` files the Aniketos button's **Install packages** lists: `/data`
(its own files), `/data/pkg` and one folder below, and the root of each USB
drive (`/mnt/usb0`..`7`) and extended storage (`/mnt/ext0`, `ext1`); hidden
files are skipped, 200 at most. Installs go through ShellUI's op
`packages.install`, the very call the menu makes
(`sceAppInstUtilInstallByPackage`): the TV shows the same "Installation
started" notice and the progress is in the console's Downloads. A package is
named by its id, 16 lower-case hex digits (FNV-1a 64 of its path), only
valid until the file moves; 400 `invalid_id` / 404 `not_found` otherwise.

### `GET /api/v1/packages` (Authed)
```json
{"data":{"items":[{"id":"16a03901db6049ec","name":"Game.pkg","title":"Astro's Playroom",
  "title_id":"PPSA01234","content_id":"UP9000-PPSA01234_00-ASTROSPLAYROOM00",
  "version":"01.002.000","platform":"ps5","location":"internal","folder":"/data/pkg",
  "size":12345678901,"removable":true,"icon":"/api/v1/packages/16a03901db6049ec/icon"}],
  "free_bytes":200000000000}}
```
Title, ids and version come from the package's param.sfo (PS4) or
param.json (PS5), read once per file (kept until its size or date changes).
`platform` is `null` for a file that is no readable package (title = file
name then); `icon` is `null` when it has none. `location`: `internal`,
`usb0`..`usb7`, `ext0`/`ext1`. `free_bytes`: free space on `/data`.

### `GET /api/v1/packages/{id}/icon` (Authed)
The package's icon0.png (at most 1 MiB), `Cache-Control: private, max-age=3600`.

### `POST /api/v1/packages/upload` (Dangerous, Streamed, Large)
Raw body, `X-Filename` (percent-encoded) a `.pkg` name (no leading `.`, no
`/ \ :`, at most 200 bytes), `X-Replace: 1` to overwrite. No size cap: the
upload needs its size + 1 GiB free on `/data` (507 `no_space`). The file is
written to a hidden temp file in `/data/pkg` and renamed when complete; a
failed or cut upload leaves nothing (leftovers of a crash go at the next
start). The first bytes must be a package (415 `not_pkg`). One large upload
at a time (409 `busy`). 201 `<package> + "replaced"`, SSE `changed
{"domain":"packages"}`.

### `POST /api/v1/packages/install` (Dangerous) `{"id":"16a03901db6049ec"}`
202 `<package> + "state":"started"` and SSE `install` once the system took
it. 422 `install_failed` (message: the system's error code), 503
`installer_unavailable`, 503/504 `shellui_*`. The system does not report
install progress to the HEN: watch Downloads on the console.

### `POST /api/v1/packages/install-url` (Dangerous) `{"url":"https://...","install":true}`
util downloads the URL (http or https; redirects only to https, at most 3)
into `/data/pkg` and then installs it like above (`"install": false` only
downloads). 202 with the task:
```json
{"data":{"task":4,"state":"downloading","name":"Game.pkg","received":0,"total":null}}
```
`name`: the URL's last path segment when it is a good `.pkg` name, else
`download-<8 hex>.pkg`; a taken name gets `-2`, `-3`, ... `state`:
`downloading` → `installing` → `started`, or `downloaded` (no install),
`failed` (`error`: `no_space`, `not_pkg`, `network`, `tls`, `clock`,
`not_found`, `io`, an installer code like `0x80B2116F`,
`installer_unavailable`, `shellui_*`), `cancelled`. `total` is the server's
`Content-Length` (`null` if it sent none; the free-space check, size + 1 GiB,
runs once it is known); `id` is the package's id once saved. Progress comes
as SSE `install` (this object) once per percent. One download at a time
(409 `busy`). The temp file is hidden and removed on failure or cancel.

### `GET /api/v1/packages/tasks/{task}` (Authed)
The task object; 404 `not_found` for any but the latest task.

### `DELETE /api/v1/packages/tasks/{task}` (Authed, Mutating)
Cancels a running download: 202 with the task (it ends as `cancelled`
shortly after), 409 `not_running`.

### `DELETE /api/v1/packages/{id}` (Dangerous)
Deletes a package file on the internal storage (`removable`); 409
`not_removable` for drives. 200 `{"data":null}`, SSE `changed
{"domain":"packages"}`. An installed game stays installed.

## Game images (ShadowMountPlus)

Images ShadowMountPlus (the bundled payload) mounts and installs:
`.ffpkg` (`type` `ufs`), `.exfat` (`exfat`), `.ffpfs` (`pfs`). They are
found where it looks: the `scanpath=` lines of
`/data/shadowmount/config.ini`, or its defaults (`/data/homebrew`,
`/data/etaHEN/games`, `homebrew` and `etaHEN/games` on every USB drive and
`/mnt/ext0`/`ext1`, and those drives' roots), images in each scan folder,
one folder deeper with `scan_depth=2` (or `recursive_scan=1`); its
`backports` folders are skipped. Ids as for packages (`invalid_id`,
`not_found`). There is no rescan call: ShadowMountPlus watches its folders
and mounts a new image by itself (about 10 s after it is complete) and does
a full scan every minute.

### `GET /api/v1/images` (Authed)
```json
{"data":{"items":[{"id":"a1b2c3d4e5f60718","name":"PPSA01234.ffpkg","type":"ufs",
  "location":"usb0","folder":"/mnt/usb0/homebrew","size":53687091200,"mounted":true,
  "mount_path":"/mnt/shadowmnt/PPSA01234_04accad3","title":"Astro's Playroom",
  "title_id":"PPSA01234","version":"01.002.000"}],
  "shadowmount_running":true,"scan_depth":1,"upload_folder":"/data/homebrew"}}
```
`mounted`: ShadowMountPlus has it mounted (at `mount_path`, its own naming);
`title`/`title_id`/`version` only then, from the image's
`sce_sys/param.json`. `shadowmount_running`: the payload runs (start it
from Payloads; images are not mounted without it).

### `POST /api/v1/images/upload` (Dangerous, Streamed, Large)
Raw body, `X-Filename` an image name (`.ffpkg`, `.exfat`, `.ffpfs`; same
name rules as packages), `X-Replace: 1` to overwrite. Saved to
`upload_folder` (the first scan folder under `/data`, else `/data/homebrew`,
made if missing) through a hidden temp file, so ShadowMountPlus never sees a
half image. Size + 1 GiB must be free (507 `no_space`); one large upload at a
time (409 `busy`). 201 `<image> + "replaced"` and `"scanned"` (false when a
custom `scanpath=` list leaves `upload_folder` out: ShadowMountPlus will not
see it). SSE `changed {"domain":"images"}`. The content is not checked; a
wrong file just does not mount.

### `DELETE /api/v1/images/{id}` (Dangerous)
Deletes the image file (internal or drive). A mounted one is 409 `mounted`
unless `?force=1` (close its game first; ShadowMountPlus unmounts it on its
next scan). 200 `{"data":null}`, SSE `changed {"domain":"images"}`.

## Files

The web file manager. Paths are absolute console paths; the server resolves
each one with `realpath` (symlinks resolved) before any check
(`connect/files_rules.hpp`, `connect/files_tree.hpp`, host-tested). Rename,
move and delete resolve only the folder, so they act on a link itself,
never on its target.

- **Writable roots**: `/data` and every USB drive mounted now at
  `/mnt/usb<N>` (found at runtime; only real mount points). Extended
  storage (`/mnt/ext<N>`) is listed read-only until checked on a console
  (installed games there are system-managed).
  Nothing else is written, never a root itself (no rename/delete of `/data`
  or `/mnt/usb0`), and never a folder of another filesystem mounted inside
  one. A move or delete source must be inside a writable root too.
- **Readable**: the writable roots, plus a read-only `System` root `/`.
  `/dev` and `/proc` are refused (403 `forbidden`). Anything outside the
  writable roots needs a PIN or a TV approval (403 `approval_required`).
- **Never overwrite** (only `POST /files/text`, the text editor's save,
  replaces a file): upload, mkdir, rename, copy and move answer 409
  `exists` when the name is taken, unless the request has
  `on_conflict: "rename"`, which picks `name (2).ext`, `name (3).ext`...
  (a folder keeps its whole name: `v1.04 (2)`).
  Files are written to `<name>.ak-part` beside the target; an `O_EXCL`
  placeholder then takes the final name and the temp file is renamed onto
  that placeholder only (`/data` and exFAT have no hard links). A crash
  leaves `.ak-part` files or an empty file with the final name, never a
  replaced one (temp files are never removed to make room: a taken temp
  name moves on to `<name>.1.ak-part`). Lists, search and the `items` count
  hide dot names and `.ak-part` files unless `hidden=1`.
- **Names**: 1-255 bytes, no `/`, no NUL, not `.` or `..`, and new names do
  not end in `.ak-part`; paths up to 1024.
- Every write is Dangerous (PIN or TV approval): a file in a homebrew
  autostart folder runs code at the next boot.

Errors: 400 `bad_path` / `bad_name`, 403 `read_only` / `forbidden` /
`approval_required`, 404 `not_found`, 409 `exists` / `busy`, 507 `no_space`,
500 `io` (the console could not do it; the reason is in the daemon log).

### `GET /api/v1/files/roots` (Authed)
`[{"id":"data","path":"/data","label":"Internal storage","kind":"internal"|"usb"|"ext"|"system","writable":true,"total":N,"free":N}]`

### `GET /api/v1/files/list?path=&hidden=0|1` (Authed)
`{"path","root","writable","entries":[{"name","type":"file"|"dir"|"link"|"other","size","mtime","mode"}],"truncated"}`:
at most 5000 entries, folders first, by name; links are not followed.

### `GET /api/v1/files/stat?path=&hidden=0|1` (Authed)
`{"path","type","size","mtime","mode","writable","items"}` (`items` for folders;
`writable`: a folder can be written into, anything else changed).

### `GET /api/v1/files/download?path=&inline=0|1` (Authed)
The file, with Range (one range; 416 `range_not_satisfiable` otherwise). `attachment` and `application/octet-stream`; with
`inline=1` an image/video/audio/PDF type or `text/plain` for text files
(never HTML or SVG).

### `GET /api/v1/files/text?path=&max=65536` (Authed)
`{"text","truncated","encoding":"utf-8"|"binary","size","mtime"}`; `max` up to 1 MiB (else 400 `bad_max`);
`text` is empty for binary files; `size` and `mtime` are the file's, for `POST /files/text`. Download and text open regular files only
(a FIFO or device node is 400 `bad_path`, never opened).

### `GET /api/v1/files/search?path=&q=&type=file|dir|any&min_size=&max_size=&ext=&hidden=0|1` (Authed)
Recursive, case-insensitive substring of the name; `ext=jpg,png`; size
bounds (whole bytes, else 400 `bad_size`) and `ext` match files only; hidden
folders are not entered without `hidden=1`. `{"results":[{"path","name","type","size","mtime"}],"visited","truncated"}`;
stops at 2000 results, 200000 entries or 8 s. Links are not followed.

### `POST /api/v1/files/upload?dir=&name=&on_conflict=` (Dangerous, Streamed, Large)
The raw body is the file. One upload at a time (409 `busy`); 507 `no_space`
when the drive lacks the size (`/data` keeps 1 GiB free); 400 `incomplete`
when the body ends early. `Content-Length: 0` makes an empty file. 201 `{"path"}`.

### `POST /api/v1/files/text?path=&size=&mtime=` (Dangerous, Streamed)
The text editor's save, the one write over an existing file. The raw body
(UTF-8, up to 1 MiB, `Content-Length: 0` empties the file) replaces the
regular file at `path`, but only while it still has the `size` and `mtime`
`GET /files/text` gave: 409 `changed` otherwise (load it again). It is written
to a temp file beside the target and renamed over it, so a failed save leaves
the file as it was. `{"path","size","mtime"}`. 400 `not_text` (the body is not
UTF-8), 400 `incomplete`, 413 `too_large`, 507 `no_space`; it makes no new
file (404 `not_found`).

### `POST /api/v1/files/mkdir` (Dangerous) `{"path":"/data/new","on_conflict":"rename"}`
201 `{"path"}`.

### `POST /api/v1/files/rename` (Dangerous) `{"path","name","on_conflict"}`
200 `{"path"}` (same filesystem, never replacing).

### `POST /api/v1/files/copy`, `/move` (Dangerous) `{"paths":[...],"dest","on_conflict"}`, `POST /api/v1/files/delete` (Dangerous) `{"paths":[...]}`
Every path is checked first (4xx before anything starts: a folder into
itself, also through an alias, a target that is not a folder, or a move of
something already in that folder is 400 `bad_path`, a taken name 409
`exists`), and again before each item; the walk reaches every entry by
its full path and re-checks the folder each time (PS5 `*at` calls are
unreliable), so a folder renamed or swapped for a link meanwhile, or a
pulled drive, fails (`read_only` / `not_found`) instead of writing
elsewhere. Then one background job runs (409 `busy` while another runs,
500 `thread` when it cannot start): 202 with the job object
`{"job":3,"kind":"copy"|"move"|"delete","state":"running"|"ok"|"error"|"cancelled","finished","done","total","unit":"bytes"|"items","items_done","items_total","skipped","name","error","made":[paths],"failed":[paths]}`.
The job measures first; a copy into `/data` needs its whole size + 1 GiB
free, else the job ends with `error` `no_space` before anything is written
(checked again per file). An item that fails goes to `failed` and the job
carries on with the next (it stops on `no_space` / `read_only`); `error` is
the first failure's code. A folder copy that fails or is cancelled removes
the folder it made. Copies keep the source's modification time.
Move renames on one filesystem, else copies and deletes the source after a
whole copy. Copy skips links, devices and other filesystems' folders
(`skipped`); a move that skipped some keeps its source (`error`:
`partial`). Delete never goes into another filesystem.

### `GET /api/v1/files/jobs/{job}` (Authed), `DELETE /api/v1/files/jobs/{job}` (Authed, Mutating)
The job object; DELETE cancels a running job (unfinished `.ak-part` files and
the half-copied folder are removed), 409 `not_running` when it has ended.

## System icons

The console's own icon font and pictures, read at run time from fixed system
files and served read-only, so the site draws the PS5's glyphs and trophy cups
without shipping any of them. Nothing is cached on disk; the client never
sends a path.

| What | Files on the console |
|---|---|
| Icon font (private-use glyphs: clock U+F876, PS logos, battery, ...) | `/system_ex/common_ex/font2/PS4Icon.ttf` |
| Icon sets (PUI resource files, `texture` resources), searched in order | `/system_ex/vsh_asset/Sce.PlayStation.PUI_UI3.rco` (11.40: `iconid_*`, `emoji_*`), `/system_ex/vsh_asset/ReactNative.Components.CommonAssets.rco` (older firmwares: `iconid_*`; 11.40: `system_assets_*`) |

### `GET /api/v1/system/font` (Authed)
`font/ttf`, `Cache-Control: private, max-age=86400`; 404 `not_found` when
the file is missing or not a font. The site loads it with `FontFace` and reads
its `cmap` for the glyphs it really has (`js/ui/ps5icons.js`).

### `GET /api/v1/system/fonts` (Authed)
`{"fonts":[{"name":"SST-Roman.otf","size":1234,"type":"font/otf"}]}`: the
font files (`.otf`/`.ttf` with a font signature, plain names) listed at run
time in `/preinst/common/font` and `/system_ex/common_ex/font2` (a name in
both: the first). `?has=efce,efaa` (up to 16 hex code points) lists only
the fonts whose `cmap` maps all of them (only the table directory and the
`cmap` are read); 400 `invalid_has`.

### `GET /api/v1/system/fonts/{name}` (Authed)
One listed font, read-only: a plain name (`[A-Za-z0-9._-]`, `.otf`/`.ttf`,
else 400 `invalid_name`), opened without following a final link, its real
path inside its folder, a regular file with a font signature (415
`bad_type`), at most 32 MiB (413 `too_large`), 404 `not_found` otherwise.
`font/otf` or `font/ttf`, `Cache-Control: private, max-age=86400`,
`X-Content-Type-Options: nosniff`.

### `GET /api/v1/system/icons/{name}` (Authed)
`{name}` (`[A-Za-z0-9_@-]`, at most 96 characters, else 400 `invalid_name`)
is looked up in the icon sets' own tables of names, never opened as a path:
first the site's aliases `trophy_platinum`, `trophy_gold`, `trophy_silver`,
`trophy_bronze`, `trophy_hidden` (= `trophy_grade1_platinum` ...), then the
name with the prefixes `iconid_`, `emoji_`, `system_assets_` and as is; the
first set that has it wins. Examples: `controller_key_face_cross`
(`face_circle|square|triangle`, `arrow_up|down|left|right`, `l1`..`r3`,
`create`, `options`, `ps`, `analog_stick_l|r`), `trophies`, `ps_plus`.
`image/svg+xml` (with a sandboxing `Content-Security-Policy`) or `image/png`
(the texture's `src` file), `Cache-Control: private, max-age=86400`; 404
`not_found` when this firmware has no such picture (the site falls back to its
own icon or the code as text).

## System

### `POST /api/v1/system/power` (Dangerous)
`{"action":"reboot"|"shutdown"|"rest"|"restart_ui","confirm":true}` → 202
`{"data":{"action":"reboot"}}`. ShellUI runs it (its `system.power` op) after
saving its settings, as the Shell Menu's power page does; 503
`shellui_unavailable` without ShellUI. `restart_ui` also works when ShellUI
hangs or is gone (the HEN daemon restarts it).
