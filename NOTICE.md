# NOTICE

AniketosHEN is a fork of **OnionHEN**
(<https://github.com/aydencharles/onionHEN>), which is itself derived from
**etaHEN** (<https://github.com/LightningMods/etaHEN>).

## Authorship

Most of the software in this repository was written before this fork, by:

- **麒麟/0xp0co** and the OnionHEN contributors — OnionHEN
  (<https://github.com/aydencharles/onionHEN>);
- **LightningMods** and the etaHEN contributors — etaHEN, the source base of
  OnionHEN;
- **John Törnblom** — elfldr and the PS5 payload SDK
  (<https://github.com/ps5-payload-dev>), on which the private loader and
  parts of the bootstrapper are built;
- **astrelsky** — libhijacker and libNidResolver;
- **buzzer-re** — NineS, from which `source/libNineS` is derived;
- **EchoStretch**, **sleirsgoevy** and contributors — kstuff-lite, embedded
  as `kstuff.elf`;
- **drakmor** — ShadowMountPlus (based on ShadowMount by VoidWhisper),
  embedded unmodified;
- **kokke** — tiny-AES-c; **Jouni Malinen** — base64; **Vyacheslav Patkov** —
  hde64; **Ben Hoyt** — inih; **Dave Gamble** — cJSON; **Rich Geldreich** —
  miniz; **Igor Pavlov** — LZMA SDK; **Steve Reid**, **Brad Conte**,
  **Jeffrey Walton** — SHA-1/SHA-256; **Sean Barrett**, **Jeff Roberts**,
  **Jorge L. Rodriguez** — stb; **Miles Fogle** — msf_gif; the **Keystone**,
  **curl**, **OpenSSL**, **libpsl**, **zstd**, **zlib**, **BearSSL** and
  **isa-l_crypto** authors;
- the Uiverse.io authors **Admin12121**, **zanina-yassine** and
  **ashif_6672**, whose switch designs the toggle styles redraw.

Their copyright notices (`Copyright (C) … OnionHEN / LightningMods`, John
Törnblom's and those of the other third-party authors) remain in every source
file exactly as upstream published them. Every third-party component, its
license and its upstream are listed in
[THIRD_PARTY_LICENSES.md](THIRD_PARTY_LICENSES.md); the *Credits* section of
[README.md](README.md) and the Toolbox *About* page carry the lineage.

AniketosHEN does not claim authorship of that work.

## License

OnionHEN is distributed under the GNU General Public License, version 3
(see [LICENSE](LICENSE); the per-file headers say "either version 3, or (at
your option) any later version"). AniketosHEN is distributed under the same
terms. Components under `third_party/` and files that carry their own notice
(for example `source/include/ini.h`, BSD-3-Clause) keep their own licenses.

## Changes made by this fork

**This is a modified version of OnionHEN.** AniketosHEN's maintainers,
AlexZero and Andriushka.exe, have modified OnionHEN (as of its commit
`b23ffe6`, 2026-09-12) since 2026-10-02; this notice was last updated on
2026-11-08, and the Git history records the date of every change. As
required by section 5(a) of the GPL, the modifications are:

- The project is named AniketosHEN in user-facing text, logs,
  notifications, documentation, build output (`AniketosHEN.elf`) and
  container/service names.
- Persistent data moved from `/data/OnionHEN` to `/data/AniketosHEN`
  (and the `/user/data` view of each). A one-time, non-destructive import of
  an existing OnionHEN data directory was added
  (`source/libonion_platform/source/migrate.c`).
- The settings library reads OnionHEN's `config.ini` as a fallback and accepts
  OnionHEN's `show_onionhen_options` key as an alias of
  `show_aniketoshen_options`.
- The project's identity is defined in one place
  (`source/include/onion/distribution.h`).
- The bug-report address in the crash notification became a build-time setting
  instead of OnionHEN's issue tracker.
- An OnionHEN lineage line and project link were added to the Toolbox *About*
  page.

- A Shell Menu (L1+R3) and shell-appearance features were added, written by
  this fork's maintainer. The visual references they follow (Akari,
  Apparition) are listed in
  [docs/shell-menu.md](docs/shell-menu.md). One crit-daemon command (restart of the
  system interface) and a `[shell_menu]` settings section were added for them.

- Features added by the fork, most of them in the ShellUI module
  (`source/shellui`) and looked up by name at run time rather than by
  firmware offset:
  - Home screen: video or picture background, particles, clock, tile shapes,
    custom game icons and avatars, configurable Home tabs, an avatar status
    dot, and a top-bar entry on firmware the byte patch has no profile for;
  - the top-bar button's menu: Toolbox, package installation from `/data`
    and external drives, payloads, cheats, the Internet connection switch,
    unloading;
  - Shell Menu: menu styles, an optional native (PUI3) rendering, a hardware
    information page (masked console identifiers shown only after a
    confirmation), toggle-switch styles, system look options;
  - Payload Manager (catalog, installs, updates, Autostart) and the HEN
    Update Manager (GitHub release check with SHA-256 verification);
  - x5Guard: the PlayStation Network Blocker and its Diagnostics;
  - PIN lock for the Toolbox, the Shell Menu and the HEN button menu;
  - keyboard and mouse for games (`source/kbm_agent`, `source/libonion_kbm`),
    a mouse pointer for the system UI, the Visual Cheats Menu, controller
    tools, game Options menu entries, error reports;
  - fixes: the firmware version is derived from the version number, selection
    in the Shell Menu no longer resets when a live reading changes.
- Settings added to `source/libonion_settings` for the above, and strings in
  all fourteen languages of `source/i18n`.
- License texts and notices for third-party components were added
  ([THIRD_PARTY_LICENSES.md](THIRD_PARTY_LICENSES.md), `third_party/licenses/`,
  `third_party/keystone/`, `source/libhijacker/LICENSE.txt`); comment lines
  pointing to them were added to `ini.h`, `base64.c`, `aes.c` and `mc4/aes.h`.

- Automatic fitting of large animated avatars to a 256×256 GIF (192×192 or
  128×128 when the 150 KB cap requires it), cached under the avatar directory.
  Three unmodified upstream single-header libraries under `third_party/`
  implement it: `stb/stb_image.h` (public domain / MIT, Sean Barrett and
  contributors), `stb/stb_image_resize2.h` (public domain, Jeff Roberts and
  Jorge L. Rodriguez) and `msf_gif/msf_gif.h` (MIT or public domain, Miles
  Fogle).

The kernel-side helpers, the cheat engine, the plugin runtime and the loaders
are as OnionHEN has them. Every OnionHEN name that was deliberately kept is
listed in [docs/aniketoshen-migration.md](docs/aniketoshen-migration.md).

## Embedded third-party binaries

- **ShadowMountPlus 1.7beta11** - <https://github.com/drakmor/ShadowMountPlus>
  - License: GPL-3.0 (its own bundled notices are in
    `third_party/licenses/shadowmountplus/`)
  - The unmodified `shadowmountplus.elf` release asset is downloaded and
    SHA-256 verified at build time by `scripts/sync_dependencies.sh`, then
    embedded in the bootstrapper.
- **kstuff-lite** (commit `aaf921e`) - <https://github.com/EchoStretch/kstuff-lite>
  - `kstuff.elf` is built from the `third_party/kstuff-lite` submodule and
    embedded in the bootstrapper. Its loader is GPL-3.0-or-later; its payload
    has no published license (see below).

## Not affiliated

AniketosHEN is not endorsed by, or affiliated with, the OnionHEN or etaHEN
projects or Sony Interactive Entertainment.

## Maintainer

AniketosHEN is made and maintained by AlexZero and Andriushka.exe. The
welcome notification's "made by" line names both, and the Toolbox *About →
Find me on* page links AlexZero's channels; they are not a claim of authorship over the OnionHEN and etaHEN code,
whose authors are credited under *About → Credits → Lineage*, in the README
and above. OnionHEN's donation page, donor list, contributor list, tester
list and donation links were **removed** from the Toolbox and the README
because they describe OnionHEN, not this fork; they are in OnionHEN's own
repository. The images those pages used were removed as well.

## Payload Center catalog

The default Payload Center catalog is published from this repository as
`payloads.json` and `icons.json`. It lists upstream payload releases; the
catalog and the payload binaries it lists remain the work of their respective
authors and are not part of this repository (except where a project is also
embedded as a plugin). This project only reads the catalog and downloads the
payloads the user selects.

The Payload Center client code added by this fork is distributed under the same
GNU GPL v3-or-later terms as the rest of AniketosHEN. The remote payloads are
covered by their own licenses; check each payload's project page before
redistributing it.

