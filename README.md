<div align="center">

<img src="assets/logo.png" width="128">

# Lumen

**A light homebrew enabler for jailbroken PS5s.**

Plugins, payloads, cheats and tools in the PS5's own settings, with almost nothing running at idle.

[![release](https://img.shields.io/github/v/release/actuallyssstaris/ProjectLumen?style=flat-square&color=4f8cff)](https://github.com/actuallyssstaris/ProjectLumen/releases)
[![downloads](https://img.shields.io/github/downloads/actuallyssstaris/ProjectLumen/total?style=flat-square&color=6f6cff)](https://github.com/actuallyssstaris/ProjectLumen/releases)
[![license](https://img.shields.io/badge/license-GPL--3.0-66ccff?style=flat-square)](LICENSE)
![platform](https://img.shields.io/badge/platform-PS5-222?style=flat-square)

[Download](https://github.com/actuallyssstaris/ProjectLumen/releases) · [Plugins](#plugins) · [Building](#building) · [Credits](#credits)

</div>

---

<table>
<tr>
<td width="50%" valign="top">

**On the console**
- Toolbox in Settings, plus a HEN button menu
- payload manager with a catalog
- cheats, with the HEN cheat collection synced
- GoldHEN `.prx` plugins in PS4 games
- mods and game patches, with an engine you download only if you want it
- an Apps page with ProsperoStore's catalog
- hardware monitor, network tools, Developer Center
- Bluetooth headphones, keyboard and mouse

</td>
<td width="50%" valign="top">

**Under it**
- no open ports at idle
- plugins can list dependencies, permissions and firmware range
- a plugin that keeps crashing is stopped
- weekly update check, signed updates
- kstuff for fPKG
- 14 languages

</td>
</tr>
</table>

## Getting started

1. Jailbreak the console. Lumen is tested with the WebKit autoloader.
2. Send `lumen.elf` to elfldr on port 9021.
3. Open **Settings → Lumen Toolbox**.

Firmware 1.00 to 13.60. 13.60 is the main target. Everything lives in `/data/lumen`.

Lumen won't start next to another HEN. Restart the console first.

## Plugins

| Kind | Where |
|---|---|
| Lumen plugins | `/data/lumen/plugins/` |
| GoldHEN `.prx` | `/data/lumen/plugins.ini` or `/data/GoldHEN/plugins.ini` |
| Per-game plugins | `/data/lumen/pluginloader/<TITLEID>/` |
| etaHEN `.plugin` | `/data/etaHEN/plugins/` |
| Payloads | `/data/lumen/payloads/` |

A `<name>.auto_start` file next to a payload or `.plugin` starts it at boot.
A Lumen plugin can ship `foo.json` next to `foo.elf` for its dependencies,
permissions and firmware range.

## Building

Needs WSL or Linux with the PS5 payload SDK, Clang 18, CMake and Ninja.

```sh
export PS5_PAYLOAD_SDK=/opt/ps5-payload-sdk
./scripts/build.sh --jobs 8
make -C source/util/tests
```

The build ends up in `build/bin/lumen.elf`. Logs go to `/data/lumen/Lumen.log`.

<details>
<summary><b>What's where</b></summary>

- `source/bootstrapper` - the ELF you send. It sets up the console and starts the rest.
- `source/daemon` - plugins, game events and the `.prx` loader.
- `source/shellui` - the Toolbox and everything drawn in the PS5 UI.
- `source/util` - downloads, cheats, updates and the tools behind the Toolbox pages.
- `source/i18n` - the translations.
- `tools/mock-ps5` - a fake console for the web UI: `python tools/mock-ps5/mock_ps5.py 5056`

</details>

## Credits

- AniketosHEN by AlexZero and Andriushka.exe - the base Lumen is forked from
- [OnionHEN](https://github.com/aydencharles/onionHEN) and [etaHEN](https://github.com/LightningMods/etaHEN) - where that base comes from
- [GoldHEN](https://github.com/GoldHEN/GoldHEN) - the plugin and cheat formats
- [ps-patch-system](https://github.com/illusionyy/ps-patch-system), [PS-Game-Patch](https://github.com/illusionyy/PS-Game-Patch), [NeoEnabler](https://github.com/gasb07/NeoEnabler), [ProsperoStore](https://github.com/darkxex/ProsperoStore) - downloaded on request, not shipped
- [PS5 Payload SDK](https://github.com/ps5-payload-dev/sdk), [kstuff](https://github.com/EchoStretch/kstuff-lite), [libhijacker](https://github.com/astrelsky/libhijacker) - see [CREDITS.md](CREDITS.md) for the rest

<div align="center">

<sub>GPL-3.0-or-later, see <a href="LICENSE">LICENSE</a>. What Lumen changed is in <a href="NOTICE.md">NOTICE.md</a>.<br>
Use it only on a console you own. Homebrew used online can get a console banned.</sub>

</div>
