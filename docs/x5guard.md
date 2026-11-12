# x5Guard™

x5Guard™ is AniketosHEN's guard inside ShellUI. A guard is made of
**shields**; each shield stops one kind of action that would cost the user the
jailbreak and reports it. The first shield is the **PlayStation Network
Blocker** (`Shield::PsnBlocker`): no PSN sign-in, no PSN connection, no system
update. User-facing behaviour is in the [README](../README.md#x5guard).

The [Built-in DNS](#built-in-dns) (a port of nanoDNS, in the util daemon)
sinkholes PSN's servers at the DNS level; the shields work on the interface,
so the user is never invited into a sign-in or an update.

## Layout

| Path | Role |
| --- | --- |
| `source/shellui/include/x5guard/guard.hpp`, `src/x5guard/guard.cpp` | Core: `Enabled(Shield)`, `Report(Shield, event, detail)`, `BlockedCount()`, `LastBlocked()` |
| `source/shellui/include/x5guard/guard_banner.hpp`, `src/x5guard/guard_banner.cpp` | `ShowBanner(utf8)`: the top banner |
| `source/shellui/include/x5guard/psn_shield.hpp`, `src/x5guard/psn_shield.cpp`, `psn_shield_js.inc` | JS shield (`X5Guard::PsnShield`) for the React Native apps |
| `source/shellui/include/x5guard/native_shields.hpp`, `src/x5guard/native_shields.cpp` | Native shields: detours on managed ShellUI methods |
| `source/libonion_settings/include/onion/shell_menu_settings.def` | `x5guard_psn_blocker` (default `true`), `x5guard_alerts` (default `true`) |
| `source/shellui/include/x5guard/diag.hpp`, `src/x5guard/diag.cpp` | Diagnostics: `Note`, `Scope`, `FeatureOff`, `WriteReport` (see [Diagnostics](#diagnostics)) |
| `source/shellui/include/x5guard/dumper.hpp`, `dumper_format.hpp`, `src/x5guard/dumper.cpp`, `dumper_storage.cpp` | System UI Dumper (see [System UI Dumper](#app-dumper)); setting `x5guard_dumper` (default `false`) |
| `source/shellui/src/toolbox_xml.cpp`, `toolbox_values.cpp` | Toolbox → x5Guard™ page and its Diagnostics and System UI Dumper pages |
| `source/util/include/x5guard_dns.hpp`, `source/util/source/x5guard_dns.cpp` | Built-in DNS, pure part: rules file, masks, DNS packets (see [Built-in DNS](#built-in-dns)) |
| `source/util/include/x5guard_dns_service.hpp`, `source/util/source/x5guard_dns_service.cpp` | Built-in DNS server thread in the util daemon; setting `x5guard_dns` (default `false`) |

The `src/x5guard/*.cpp` files are picked up by the ShellUI CMake glob.

## Flow

```
RN app (JS shield)  --console.log("ANIKETOS:x5guard|<event>|<detail>")-->  script_injector console_log_hook --+
managed detour (native shield) ------------------------------------------------------------------------------+--> X5Guard::Report
                                                                                                                  |  counter, last text
                                                                                                                  |  rate limit
                                                                                                                  |  /data/AniketosHEN/x5guard.log (capped)
                                                                                                                  +--> ShowBanner (if x5guard_alerts)
```

**Core (`guard.cpp`).** `Report` builds the banner `<warning sign U+26A0 U+FE0E>
x5Guard™ <what> blocked` (template `x5guard.banner_fmt`), where `<what>` is the
stopped call or link itself, uncut (`SigninUtility.Open()`,
`psaccounts:signin`, `NUC294`); the longer technical label (`guard_policy.hpp`)
is what Toolbox shows as Last blocked. It counts the block, appends a line to
`x5guard.log` (size-capped) and shows the banner unless Guard alerts is off. A
rate limit (the same block once per 2.5 s, any banner once per 0.4 s) keeps one
user action, which often trips several hooks at once, to one banner. Any
thread may call it.

**Banner (`guard_banner.cpp`).** The notification overlay's
`PersistentToast` template, the one Remote Play's "connected" pill uses, sent
with `sceNotificationSendById` (looked up by name at install, priority High).
Text is UTF-8, console glyphs (private-use code points) render. The overlay
draws it in fixed white; the warning sign is a yellow emoji, and the JS
shield in the overlay paints `x5Guard™` the same yellow as a nested Text. Apps that
ShellUI starts with itself run before the script hook is in, so the
notification overlay is reloaded once a few seconds after the HEN is up
(`PsnShield::Tick`). Each banner shown also queues the system's own warning
sound (PUI `Application.PlaySystemSound`, `DisabledWidgetPressed`), played on
the UI thread on the next frame.

**JS shield (`psn_shield`).** `script_injector` evaluates
`psn_shield_js.inc` before the bundle of each app `WantsApp()` accepts
(`elysion` for the store, `universal-checkout`, `millennium-falcon` and the
`rnps-*` apps: explore hub, control center, profile, settings, trophy, game
hub, library, media gallery, capture menu, agent popup, action cards,
notification overlay, system modal dialog). The script wraps the sign-in and
update entry points of `NativeModules` (`VshNMPsnShellUISigninUtility`,
`VshNMSystemUpdaterModule`, `VshNMSystemModalDialogModule`,
`VshNMApplicationLinkingPSModule`, `VshNMSettingsSystem`, ...), turns the
call into a no-op and logs the report line. The switch is read when an app
opens, so a change applies to apps opened afterwards.

**Native shields (`native_shields.cpp`).** Detours on managed ShellUI methods
that reach PSN without going through an RN app (error dialog sign-in, network
test, sign-up, update launch). They are installed next to the other managed
detours and report `native.*` events.

## Event catalog

| Code | What was stopped |
| --- | --- |
| `signin.utility` | `VshNMPsnShellUISigninUtility.Open` |
| `signin.link` | `psaccounts:signin` deep link |
| `signin.app` | an app launched for sign-in (closed) |
| `update.link` | `pssmdlg` `SystemUpdaterDialog` / pssettings update links |
| `update.dialog` | `SystemModalDialog.Open` of a `SystemUpdater*` dialog |
| `update.app` | the updater dialog app (closed at launch) |
| `update.process` | `VshNMSystemUpdaterModule.<method>` |
| `update.auto` | registry write of the automatic download/install switches |
| `update.feature` | System Feature Updates (`CheckRnpsApps`) |
| `update.check` | update availability query; silent (counted and logged, no banner) |
| `notify.drop` | a system notification inviting sign-in or an update; detail is the NUC id or `Pup` |
| `native.*` | managed detours: `native.errordialog`, `native.nettest`, `native.signup`, `native.launchupdate`, ... |

`detail` is the technical name of what was stopped (method, link, use case
id). Add a code to the label table in `guard.cpp` when you add one here.

## Adding a shield

1. Add a value to `enum class Shield` in `guard.hpp` and a bool setting
   (`x5guard_<name>`) to `shell_menu_settings.def`; map it in `Enabled()`.
2. Add a switch row to the x5Guard™ page of the Toolbox and its `x5guard.*`
   strings to all 14 files in `source/i18n/`, translated.
3. Put the hooks in a new `src/x5guard/<name>.cpp`. Check `Enabled()` at the
   moment of the action, not at install time, so the switch works without a
   reload.
4. Call `Report(shield, "<area>.<what>", detail)` for each stop and add the
   codes and labels to the catalog above and in `guard.cpp`.
5. README (no version), a line in `release-notes/next.md`.

## Resolving things dynamically

Nothing is tied to a firmware: no offsets, no addresses, no per-firmware
tables.

- RN apps are matched by the executor's app name (`elysion`, `rnps-...`).
- Native modules are found by name on `NativeModules` and wrapped only if the
  method exists; a missing module or method is skipped.
- Dialogs, notifications and links are recognised by their use case id,
  `msgid` / NUC id, URL scheme (`psaccounts:`, `pssmdlg:`) or dialog type
  name.
- Managed detours resolve class and method by name through the Mono runtime;
  sysmodule functions by NID.

## Safety rules

- **Fail soft.** If a name is not found, log once and leave that path alone;
  never crash ShellUI. An unblocked path is better than a restart loop.
- **No boot-path hooks.** Nothing is installed in code that runs during
  ShellUI start-up before Home is up; a fault there means a console that does
  not boot to Home.
- **Runtime only.** Nothing is written outside `/data/AniketosHEN`; no system
  file or registry default is changed by the guard itself.
- **No side effects before verified.** A new hook starts log-only; it blocks
  only once the log shows it fires for the right action and nothing else.
- JS injected into an app is ASCII only; non-ASCII text (the banner glyph,
  `™`) stays native.

## Diagnostics

### Purpose

AniketosHEN finds everything at runtime by name, NID or shape, so it runs on
every firmware without per-firmware tables. The price is that a lookup can
miss on a firmware nobody tested: a method gained an argument, a byte shape
moved, an app renamed a module. Without diagnostics the feature just does
nothing and the player says "X is broken on 11.40". With diagnostics every
dynamic resolve the ShellUI module makes is noted, a miss is logged at once
with its component, its target and the evidence of how far the lookup got,
and a report lists all of it with the firmware and the console model. One log
or one sent report should be enough to find and fix the lookup.

Diagnostics never change behaviour. A note is cheap (a counter and, on a
miss, one log line), bounded and thread-safe; nothing in it may crash, block
or slow the UI.

### What is noted

`X5Guard::Diag::Kind` says what kind of thing was looked for:

| Kind | Looked for | Example `what` |
| --- | --- | --- |
| `Image` | a managed assembly image (`getDLLimage`, `LoadedImage`) | `Sce.Vsh.UILib.dll` |
| `Class` | a managed class (`mono_class_from_name`, `NestedClass`) | `Sce.Vsh.ErrorDialog.PropertyGenerator` |
| `Method` | a managed method (`Get_Address_of_Method`, `MethodOf`) | `Sce.Vsh.ErrorDialog.PropertyGenerator.OpenLink/2` (`/argc`) |
| `Field` | a managed field or property | `Sce.Vsh.ShellUI.TopMenu.HomeMenuView._items` |
| `Enum` | an enum member read by name | `Sce.Vsh.Notification.Priority.High` |
| `Detour` | an `InstallDetour` | the detoured method |
| `Symbol` | a native symbol (dlsym, NID) | `libSceNotification: sceNotificationSendById` |
| `Pattern` | a byte-shape scan in native code | `libSceAudioOut: capture` |
| `Script` | a shape a page (RN) script looks for | `NativeModules.VshNMSystemUpdaterModule.startUpdate` |
| `File` | a file or folder the feature needs | `/data/AniketosHEN/fonts/` |
| `Other` | anything else | |

A **hit** is only counted. A **miss** is logged once and kept in the report:
the same component, kind and target are one entry with a miss count, so a
lookup retried every few seconds does not flood the log. The number of
entries is capped at 512 distinct (component, kind, target) keys; what does
not fit is counted as `overflow`.

### Components and scopes

Every note belongs to a **component**: a short, stable CamelCase name of the
feature (`OSK`, `PadSpeaker`, `CustomFont`, `HomeVideo`, `HomeTabs`,
`ShellMenu`, `PsnShield`, `NativeShields`, `GuardBanner`, `Toolbox`,
`CheatsMenu`, `TrophyTools`, `ContentInfo`, `WebTiles`, `HomeScript`, ...).
Component names are report keys; do not rename one without a reason.

`Diag::Scope s("PadSpeaker");` at a feature's install or entry point makes
every note made on that thread, down through the shared helpers, belong to
that component until the scope ends. Scopes nest; the inner one wins and the
outer one comes back. Without a scope a note goes to `unscoped`; a lot of
`unscoped` notes in a report means a feature's entry point needs a scope.
`Note(..., component)` overrides the scope for a single note (used by the
script route, which knows its component from the line).

### Where notes come from

- **Managed chokepoints.** The Mono helpers every feature goes through
  (image, class, method, field, enum lookups in `mono_runtime.cpp`,
  `mono_utils.cpp` and the reflection helpers) note each result, so most
  features are covered without their own code.
- **Detour observer.** `libonion_detour` reports every failed
  `InstallDetour` through a failure callback registered from `prx.cpp`, noted
  as `Detour`.
- **Native resolves.** Symbol and NID lookups and byte-shape scans (hardware,
  theme, embedded assets, the guard banner) note `Symbol` and `Pattern` at
  the point where they decide, with the evidence of each step in `detail`.
- **Page scripts.** An injected RN script cannot call C++; it prints one
  console line per shape it looked for:

  ```
  ANIKETOS:diag|<component>|<what>|<0|1>|<detail>
  ```

  `script_injector`'s `console_log_hook` turns it into
  `Note(Kind::Script, what, ok == 1, detail, component)`. Keep the line
  ASCII and without `|` in the fields.
- **Features giving up.** `FeatureOff(component, reason)` where a feature
  turns itself off (fail soft).

### Log lines

Misses and features turned off go to the ShellUI log
(`/data/AniketosHEN/AniketosHEN_shellui.log`, also on klog) as they happen:

```
[X5GUARD:DIAG] MISS <component> <kind> <what> | <detail>
[X5GUARD:DIAG] FEATURE OFF <component>: <reason>
```

Grep `X5GUARD:DIAG` for all of them. A copy is appended to
`/data/AniketosHEN/x5guard_diag.log` (size-capped) so the lines of earlier
starts survive a reboot. Hits are not logged.

### Report

`/data/AniketosHEN/x5guard_diag.json`, schema 1:

```json
{
  "schema": 1,
  "hen": "<AniketosHEN version>",
  "firmware": "13.42",
  "model": "<console model>",
  "uptime_s": 312,
  "hits": 1874,
  "misses": 2,
  "overflow": 0,
  "components": [
    {
      "name": "PadSpeaker",
      "hits": 6,
      "misses": 1,
      "features_off": ["<reason>"],
      "missing": [
        {
          "kind": "Pattern",
          "what": "libSceAudioOut: capture",
          "misses": 1,
          "detail": "string found, lea found, no prologue within 0x400",
          "first_s": 41
        }
      ]
    }
  ]
}
```

`uptime_s` is seconds since the HEN started; `first_s` is when that miss was
first seen, on the same clock. `features_off` lists the reasons a component
gave up (up to 8 reasons per component). The report holds no user names, IDs,
IP addresses or serials.

It is written about 45 s after the HEN starts (when the Home features are
installed), then again when new misses arrive, at most every 30 s, and when
**Write report** is chosen in **Toolbox → x5Guard™ → Diagnostics**.

### Sending

**Toolbox → x5Guard™ → Diagnostics → Send report** sends the report through
the same relay as the error reports (`ANIKETOSHEN_REPORT_URL`), scrubbed the
same way, with the local user names removed before it leaves the console. It
is also sent on its own: after a report is written, its `MissingSignature()`
(the sorted list of missing targets and feature-off reasons, without counts
or times) is compared with `/data/AniketosHEN/x5guard_diag.sent`; when it
differs, `Diag::Tick` asks util (`BREW_UTIL_SEND_X5GUARD_DIAG`) to send it and
records the signature, so the same problems are sent once, not at every
start. Both follow `x5guard_diag_send` (Toolbox → x5Guard™ → Diagnostics →
Send reports automatically, on by default), not `[reports] send`; with it off
nothing leaves the console. The report's text leads with `firmware: <fw>` and
a one-line summary, which the relay's card shows. Then comes a compact copy
of the report under `== x5guard_diag.json ==` (`x5guard_diag_send.cpp`): one
line of valid JSON, scrubbed, that always fits the 12 KB report. It keeps the
totals and every component with a miss or a feature off, with its missing
targets; components with only hits become `"ok":{"<name>":<hits>}`
(`"compact":1` marks the shape). When that is still too big, it drops, in
order, the `ok` names (a count in `ok_components`), `last_detail`, detail
text past 48 bytes, all detail text, the latest missing targets of the
longest lists (`dropped_missing`) and last whole components
(`dropped_components`), and sets `"truncated":1`. The log tail fills what is
left. The full file stays on the console as it is. The relay
keeps kind `x5guard-diag` reports apart from crash reports, for the
maintainers only.

### How to diagnose a broken feature from a report

1. Check `firmware` and `model`, then find the component of the broken
   feature. No component at all means its entry point has no scope or was
   never reached; look for `unscoped` misses and `FEATURE OFF` lines.
2. Read `missing` in order of `first_s`: the first miss usually causes the
   later ones (no class means no method, no detour).
3. `detail` says how far the lookup got. Fix the lookup so it accepts both the
   old and the new shape; never branch on the firmware number.
4. Check the fix on the reporting firmware and on one that worked before.

The lines in the examples show the format; names and details are
illustrative.

**Example 1: a method whose argument count changed.**

```
[X5GUARD:DIAG] MISS NativeShields Method Sce.Vsh.ErrorDialog.PropertyGenerator.OpenLink/2 | class found, OpenLink exists with argc 3
```

The class is there and the method name is there; only the argument count
moved. Read the method's signature in that firmware's assembly, check what
the new argument is, and resolve by name and argc for each known signature
(the detour then reads the arguments it needs by position for that shape).
The `Detour` miss for the same method that follows goes away with it.

**Example 2: a byte pattern that moved (the pad speaker on 13.42).**

```
[X5GUARD:DIAG] MISS PadSpeaker Pattern libSceAudioOut: capture | string found, lea found, no prologue within 0x400
[X5GUARD:DIAG] FEATURE OFF PadSpeaker: capture function not found
```

The scan found the anchor string and the instruction that references it, but
not the function start within its window. Dump the module from that firmware,
look at the code around the `lea`: the function grew, so the window or the
prologue shape is too narrow. Widen the search to the real start (walk back
to the previous function boundary, or match on the call shape instead of a
fixed prologue) and keep every step reporting its own evidence.

**Example 3: a shape a page script looks for.**

```
ANIKETOS:diag|PsnShield|NativeModules.VshNMSystemUpdaterModule.startUpdate|0|module present, method missing
[X5GUARD:DIAG] MISS PsnShield Script NativeModules.VshNMSystemUpdaterModule.startUpdate | module present, method missing
```

The app still has the module but the method was renamed or split. Dump the
app's bundle on that firmware, find what the update button calls now, and add
that name to the list the script wraps (keep the old one for older
firmwares). The script stays ASCII.

### How to add a new lookup

- Note at the point of truth, where the code knows whether the lookup worked:
  `if (!Diag::Note(Diag::Kind::Symbol, "libSceFoo: sceFooBar", fn != nullptr,
  "module loaded, NID not exported")) return;`. Lookups made through the
  managed chokepoints are already noted; do not note them twice.
- `what` names the target the same way every time (it is a dedupe key);
  `detail` is the evidence on a miss: which step passed and which failed.
- Open a `Diag::Scope` at the feature's install or entry point with a stable
  component name.
- Call `Diag::FeatureOff(component, reason)` where the feature gives up,
  once, with a reason a developer can act on.
- No notes per frame: note at install or on the first use, never in a frame
  or input callback. A per-frame lookup caches its result and notes once.
- No user data in `what` or `detail`: no user IDs, account or PSN names, IP
  addresses, serials, paths under a user's folder, or passwords.
- Page scripts print `ANIKETOS:diag|...` once per shape per app start, not
  per render.

## Built-in DNS

A port of [nanoDNS](https://github.com/drakmor/nanoDNS) 0.4 (drakmor,
GPL-3.0) into the util daemon, so no `nanodns.elf` has to run beside the HEN.
The console is pointed at it the same way as at nanoDNS: the user sets the
DNS to `127.0.0.1` in the PS5's network settings; nothing in the system is
changed by the HEN.

- **Switch.** `x5guard_dns` (Toolbox → x5Guard™ → Built-in DNS, off by
  default). The press saves the setting and reloads util's settings;
  `LoadSettings()` calls `x5guard_dns_apply()`, which starts or stops the
  server thread (idempotent; a stop joins within about half a second and
  closes every socket).
- **Rules.** `/data/AniketosHEN/x5guard_dns.ini` in nanoDNS's format
  (`[general] bind/bind6`, `[upstream] server/timeout_ms`,
  `[overrides] mask=IPv4`, `[exceptions] mask`; `log`, `debug` and `quiet`
  are accepted and unused). Missing file: `/data/nanodns/nanodns.ini` is
  copied, else nanoDNS's defaults are written. Read at start only. Caps: 8
  upstream servers, 512 overrides, 512 exceptions, 256 KB, timeout 10 s.
- **Answers.** Only a standard query with one question is served; anything
  else (short, oversized, a response, another opcode, a compression pointer
  or reserved label type in the question, a name over 255 bytes) gets no
  answer. An exception goes upstream. The first matching override answers
  A and ANY with its address (TTL 60) and every other type with an empty
  answer. Everything else goes upstream unchanged: the servers are asked in
  turn, the one that answered last first, each with an equal share of what
  is left of `timeout_ms`; a reply counts only when it is a response with
  the same id that repeats the question. No server answered: SERVFAIL.
- **Limits.** One thread, one request at a time, no cache (as nanoDNS). It
  holds at most four descriptors: the IPv4 and IPv6 listeners, one upstream socket
  that exists only while a request is passed on, and the log.
- **A taken port.** The listeners are bound without `SO_REUSEADDR`, so a
  second DNS server on port 53 (a `nanodns.elf` still running) makes the
  bind fail with `EADDRINUSE` whichever address either listens on. The
  state becomes `busy` (holder `nanodns.elf` when that process exists), one
  toast and one log line say so, the bind is tried again every 5 s and the
  server takes over when the port is free. Any other bind error is `failed`
  with its errno, retried the same way.
- **State.** `/data/AniketosHEN/x5guard_dns.json` (`x5guard_dns_status_json()`),
  rewritten on a change of state and at most every 30 s for the counters;
  the Toolbox page reads it when it is built (no IPC on the UI thread).
- **Logs.** `[X5GUARD:DNS]` lines in the util log for start, stop, the rules
  and a taken port; one line per request in
  `/data/AniketosHEN/x5guard_dns.log` (starts over past 256 KB).
- **Tests.** `util/tests/test_x5guard_dns.cpp`.

## System UI Dumper

The system decrypts each React Native app bundle through one ioctl
(`0xC0105203`, `ioctl_hook` in `hook_functions.cpp`) when it loads the app.
With `x5guard_dumper` on, `X5Guard::Dumper::OnDecrypted` writes that output,
before any of our own bundle patches, to
`/data/AniketosHEN/dumps/rnps/<firmware>/<name><ext>` (files and `index.txt`
mode 0644):

- The buffer is an `RNPSHEDR` file (+0x1c payload offset, +0x24 plain size).
  Only the payload is saved; its first bytes give the format:
  `e5 d1 0b fb` RAM bundle (`.rambundle`), `c6 1f bc 03 …` Hermes (`.hbc`),
  anything else plain JS (`.js`). A buffer that is not an `RNPSHEDR` file is
  saved whole (`.bin`). `dumper_format.hpp` holds this and the file names
  (host-tested in `util/tests/test_x5guard_dumper.cpp`).
- `<name>` comes from the app RunScript is loading on that thread
  (script_injector sets it around the original call). When its title id
  parses ('rnps-home (NPXS40002) [guid]'), `/system_ex/rnps/apps/<id>/manifest.json`
  is read and the name is `<applicationName>_<titleId>_<applicationVersion>`
  ('+' becomes '_'), e.g. `rnps-home_NPXS40002_5.1.1_13983.rambundle`.
  Without a readable manifest it is `<app>_<size>`; bundles decrypted outside
  RunScript (ShellUI's own early apps, the shared `NPXS40141` DLL) are
  `unknown_<size>`. ShellUI decrypts most of those before the HEN loads, so
  they need a reload to be seen.
- Once per name and size per session (`ForgetSaved` clears that after
  **Delete saved bundles**). A file on disk with the same name and size is
  not written again; another size of the same version is saved as
  `<name>_<size>`.
- Each file: a line in `index.txt` (time, app, file, format, container size,
  payload offset and size, SHA-1, and from the manifest `version=`, `rnps=`
  and an 8-character `commit=`), the same line in the ShellUI log under
  `[X5GUARD:DUMP]`, and the x5Guard banner (`ShowBanner`): the saves are
  collected and `ShowPendingBanner` (UI thread, from `PsnShield::Tick`) shows
  one banner per burst, "System UI Dumper: rnps-home 13.0.0 saved (1.8 MB, Hermes)"
  or "4 apps saved, last …" (`x5guard.dump.banner_*_fmt`). A failure gets
  `x5guard.dump.banner_failed_fmt` and a `Dumper` note in
  Diagnostics.
- **Dump system apps now** sets the setting and asks for the same reload the
  presence dot uses (`shellui_request_presence_reload`, Home and Control
  Center), plus a reload of the notification overlay `NPXS40011`
  (`shellui_request_overlay_reload`, 6 s later so the button's toast, which
  the overlay draws, is seen first). Both are applied on the UI thread and
  never into an app that is still starting (the overlay's start is noted by
  script_injector like Home's). Other apps are saved when the player opens
  them.
- The page shows the folder's size and file count (`FolderUsage` in
  `dumper_storage.cpp`, read when the page opens; at most 3 levels and 4096
  entries). **Delete saved bundles** asks to confirm (the button's system
  dialog), then `DeleteAll` removes the folder with `rmtree` and calls
  `ForgetSaved`, so the next load of each app writes it again; the toast says
  deleted, nothing to delete or failed.

A RAM bundle is an index table plus modules; unpack it with any RN RAM-bundle
tool (the modules are `__haul_application.l(id, fn)` or `__d(fn, id)`).

## Testing

- Klog over TCP port 3232 (the `klogsrv` payload) shows the live kernel log,
  including the ShellUI module's lines.
- `ANIKETOS:` lines from injected scripts land in
  `/data/AniketosHEN/AniketosHEN_shellui.log`; grep `ANIKETOS:x5guard` to see
  every report the JS shield sent.
- `/data/AniketosHEN/x5guard.log` lists every block with its code and detail;
  the Toolbox page shows the count and the last one.
- `grep X5GUARD:DIAG` in the ShellUI log, or read
  `/data/AniketosHEN/x5guard_diag.json`, to see every lookup that missed.
- Test passively on one console first: open the screen, press the button,
  read the log. No load or busy-loop tests on a console.
