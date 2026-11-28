# Credits

Lumen is a fork of [AniketosHEN](https://git.etawen.dev/Alex0/AniketosHEN) by AlexZero, Andriushka.exe and contributors. Everything below is AniketosHEN's own credits section, kept as they wrote it. Lumen's changes are listed in [NOTICE.md](NOTICE.md).

---


AniketosHEN is a fork of
[OnionHEN](https://github.com/aydencharles/onionHEN). The code it started from
is the work of 麒麟/0xp0co and the OnionHEN contributors, built in turn
on etaHEN by LightningMods; the copyright notices in the upstream source files
are theirs and are unchanged. What the fork changed is listed in
[NOTICE.md](NOTICE.md).

### Added by AniketosHEN — not part of OnionHEN

Everything that OnionHEN does not have is credited to its original authors:

- **AlexZero** — author and maintainer of AniketosHEN: the Aniketos Shell Menu
  and its PS5/PUI implementations of every menu style, System look and Home
  screen customization, the HEN button menu, Home tabs, custom font
  and avatars (with automatic fitting of large animated avatars), Hide App, controller tools, keyboard and mouse for games, mouse control,
  the Visual Cheats Menu, game Information and trophy tools, error reports,
  the OnionHEN import and the AniketosHEN artwork.
- **Andriushka.exe** (negus_fire) — co-author and maintainer of AniketosHEN: the
  Payload Manager (catalog, installs and updates, included payloads, Add
  payload), the HEN Update Manager and the release flow, configurable
  Home tabs with system icons, and the Toolbox reorganisation.
- Designs the Shell Menu styles are recreated from (no code or assets of
  these projects are included):
  - **Akari** — [kernaltrap8/Akari](https://github.com/kernaltrap8/Akari), by kernaltrap8, original author **jordywastaken**; the order of the menu motion easings also follows Akari
  - **Anomaly** — the PS3 VSH menu by **Tazhys**, itself built on Akari
  - **Apparition** — [CF4x99/Apparition](https://github.com/CF4x99/Apparition), by **CF4x99**
  - **Kabuki** — a card in the style of [Kabuki](https://github.com/stupiditytries/kabuki-ps5) by **stupiditytries**, drawn with the console's own font, icons, switches, glass focus and sounds; where it cannot be drawn, the PS5 system's own pop-up menu by Sony Interactive Entertainment
- Toggle-switch styles, after switches published on [Uiverse.io](https://uiverse.io):
  Indicator and Indicator Light by **Admin12121**, Classic by **zanina-yassine**,
  Metal by **ashif_6672**; Skull is also from Uiverse.io (its author is not
  yet identified). Uiverse.io designs are MIT licensed.

### Based on

- [OnionHEN](https://github.com/aydencharles/onionHEN) — 麒麟/0xp0co and contributors; the project this one is forked from
- [etaHEN](https://github.com/LightningMods/etaHEN) — LightningMods and contributors; source base of OnionHEN
- [GoldHEN](https://github.com/GoldHEN/GoldHEN) — SiSTR0 and contributors; the PS4 all-in-one HEN this project takes after

### Referenced

- [kstuff-lite](https://github.com/EchoStretch/kstuff-lite) — EchoStretch, sleirsgoevy, and contributors; Rest Mode Toolbox recovery follows its SceSysCore `NOTE_EXEC` watch for `NPXS40087` and wait for `libSceNpTrophy.sprx` / `libSceNpTrophy2.sprx`
- [HEN-Cheats-Collection](https://github.com/TeeKay87/HEN-Cheats-Collection) — TeeKay87; the community cheat collection downloaded by the built-in cheat sync, with PS5_Xiexiyu's Chinese mirror
- [PHU Games Tools](https://github.com/ArkSama) — ArkSama; the in-game FPS counter follows PHU Games Tools skip-hook sampling

### Used or embedded

- [PS5 Payload SDK](https://github.com/ps5-payload-dev/sdk) — Prospero toolchain and headers
- [elfldr](https://github.com/ps5-payload-dev/elfldr) — John Törnblom; the private loader on port 9020 is built on its code; the external 9021 loader is not shipped
- [kstuff-lite](https://github.com/EchoStretch/kstuff-lite) — EchoStretch, sleirsgoevy, and contributors; optional `kstuff.elf`
- [ShadowMountPlus](https://github.com/drakmor/ShadowMountPlus) — drakmor and contributors; unmodified 1.7beta11 `shadowmountplus.elf`, GPL-3.0, loaded after `kstuff`
- [nanoDNS](https://github.com/drakmor/nanoDNS) — drakmor; x5Guard™'s Built-in DNS is a port of its code into the util daemon, GPL-3.0
- [PoorDS4](https://github.com/ItsBlurf/PoorDS4) — ItsBlurf, building on [Ghostcontrol](https://github.com/StonedModder/Ghostcontrol-PS5-USB-Controller-Patcher) by StonedModder; DualShock 4 in PS5 games is a port of its controller bridge into the HEN (ShellUI, the daemon and an agent in the game), GPL-3.0-or-later
- [Kabuki](https://github.com/stupiditytries/kabuki-ps5) — stupiditytries; the Kabuki-style ShellUI menus (card, veil and focus skins, the console's glass focus and sounds, one layout for the console and a PC preview) are a port of its code, GPL-3.0-or-later
- [ZhiThemes](https://github.com/itsRealZhi/ZhiThemes) — **ZhiThemes by Zhi - modified for AniketosHEN**; Themes are a port of its theme format, fields, page-script looks (folders and top-bar buttons included), focus-frame shape, power menu and web editor (Home preview, folders and mosaics, picture pickers, avatar maker) into AniketosHEN's injector, native Home features and Connect editor, GPL-3.0-or-later with a section 7(b) attribution term ([docs/licenses/ZhiThemes-NOTICE.txt](docs/licenses/ZhiThemes-NOTICE.txt)); ZhiThemes itself builds on OnionHEN and on parts of AniketosHEN
- [HearBridge-PS5](https://github.com/X-F1REBALL-X/HearBridge-PS5) — X-F1REBALL-X, with ZiZc3 (MediaTek fixes) and jamesst20 (USB adapters, Realtek uploader); Bluetooth headphones is a port of its code into the util daemon, GPL-3.0-or-later
- [onionHEN-ftpsrv-plugin](https://github.com/OnionBuddies/onionHEN-ftpsrv-plugin) — optional external FTP server plugin based on drakmor/ftpsrv
- [onionHEN-shadowmountplus-plugin](https://github.com/OnionBuddies/onionHEN-shadowmountplus-plugin) — optional external ShadowMount+ plugin based on Drakmor's project
- [libhijacker](https://github.com/astrelsky/libhijacker) — astrelsky; process hijack and kernel R/W
- [NineS](https://github.com/buzzer-re/NineS) — buzzer-re; ShellUI injection
- [cJSON](https://github.com/DaveGamble/cJSON) — JSON parsing
- [7-Zip LZMA SDK](https://www.7-zip.org/sdk.html) — unpacker decompression
- [miniz](https://github.com/richgel999/miniz) — cheat-file decompression
- [Keystone](https://www.keystone-engine.org/) — cheat engine assembler
- [stb_image and stb_image_resize2](https://github.com/nothings/stb) — Sean Barrett, Jeff Roberts, Jorge L. Rodriguez and contributors; avatar decoding and resizing
- [msf_gif](https://github.com/notnullnotvoid/msf_gif) — Miles Fogle; avatar GIF encoding
- [inih](https://github.com/benhoyt/inih) — Ben Hoyt; INI parsing (BSD-3-Clause)
- hde64 — Vyacheslav Patkov; instruction length decoding for detours
- [libNidResolver](https://github.com/astrelsky/libNidResolver) — astrelsky; NID symbol resolution
- [tiny-AES-c](https://github.com/kokke/tiny-AES-c) — kokke; cheat-file decryption
- SHA-1 by Steve Reid, base64 by Jouni Malinen, SHA-256 by Brad Conte
- libcurl, OpenSSL, libpsl, zstd, zlib and the Mozilla CA bundle — HTTPS, from the PS5 payload SDK's packages
- [PS5 photo](https://commons.wikimedia.org/wiki/File:PlayStation_5_and_DualSense_with_transparent_background.png) — Osh33m, CC BY-SA 4.0
- PS5 Slim and Pro photos — free to reuse

Licenses, copyright lines and upstreams of everything above are in
[THIRD_PARTY_LICENSES.md](THIRD_PARTY_LICENSES.md).

AniketosHEN exists because of the PS5 homebrew and reverse-engineering
community.

<br>

# Name and redistribution

The AniketosHEN artwork ([`assets/logo.png`](assets/logo.png) and
`source/bootstrapper/assets/aniketoshen_sicon.png`, which is built into the
HEN) is part of the program: its copyright is AlexZero's, and it is licensed
under the GPL-3.0-or-later like the rest of AniketosHEN. What the GPL does not
give are trademark rights. As an additional term under section 7(e) of the
GPLv3, no rights are granted under trademark law to use the names
**AniketosHEN**, **Aniketos** and **x5Guard**, or the AniketosHEN logo as a
mark that identifies a product:

- **Do not distribute this HEN, modified or not, under the AniketosHEN,
  Aniketos or x5Guard name, or with the logo as its brand,** without written
  permission from the maintainers, AlexZero and Andriushka.exe. Builds
  published under these names come only from the maintainers.
- A fork, rebuild or redistribution must use its own name and its own logo.
  The project identity is defined in one place,
  [`source/include/onion/distribution.h`](source/include/onion/distribution.h),
  together with the data folder, log names and build output name.
- Keep the credits: the copyright notices, [NOTICE.md](NOTICE.md) and the
  [Credits](#credits) above — including the authors of everything added by
  AniketosHEN — must stay with any copy (GPLv3 section 7(b)).

Everything else the GPL allows — using, studying, changing and sharing the
code and the artwork under a different name — stays allowed.

<br>

# License

AniketosHEN is free software under the
[GNU General Public License, version 3](LICENSE) or, at your option, any later
version (GPL-3.0-or-later) — the terms OnionHEN and etaHEN, from which it is
forked, are published under, as their source file headers state, with the
naming term above. Third-party components keep their own licenses and notices;
they are listed in [THIRD_PARTY_LICENSES.md](THIRD_PARTY_LICENSES.md).
[NOTICE.md](NOTICE.md) records what this fork changed, as section 5 of the
license requires, and the complete corresponding source is this repository.

> AniketosHEN is an unofficial homebrew project and is not affiliated with Sony Interactive Entertainment, OnionHEN or etaHEN.
> Use it only on hardware you own and at your own risk. No warranty is provided.
