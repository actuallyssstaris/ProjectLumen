<p align="center"><img src="assets/logo.png" alt="Lumen" width="128" height="128"></p>

# Lumen

A small PS5 homebrew environment that lives inside ShellUI: plugins, payloads, cheats, patches, themes and a web companion, with as little running at idle as possible.

Firmware 4.03 to 13.60. fPKG on 12.00 to 13.60. 13.60 is the main target.

## Run

Send `lumen.elf` to the elfldr on port 9021. Lumen keeps its data in `/data/lumen/`.

It refuses to start next to another HEN. Restart the console first.

Settings and files from `/data/AniketosHEN/` are copied over on the first run.

The control port 9048 only answers on the console. To shut Lumen down from a PC, create `/data/lumen/remote_control` and restart Lumen.

## Plugins

| Kind | Where | Notes |
|---|---|---|
| Lumen / OnionHEN plugins | `/data/lumen/plugins/` | ELFs with a plugin descriptor |
| GoldHEN `.prx` | `/data/lumen/plugins.ini`, `/data/GoldHEN/plugins.ini` | per title, `[TITLEID]` sections |
| Game plugin folders | `/data/lumen/pluginloader/<TITLEID>/` | `.prx` and `.elf` |
| etaHEN `.plugin` | `/data/etaHEN/plugins/` | autostart with a `<name>.auto_start` file |
| Payloads | `/data/lumen/payloads/` | `.elf`, same `.auto_start` marker |

A Lumen plugin can ship `foo.json` next to `foo.elf` to list dependencies, permissions and firmware range. A plugin that crashes 3 times in a minute is not restarted again until you start it.

Homebrew built for etaHEN can reach Lumen on etaHEN's socket. Create `/data/lumen/etahen_ipc` to turn that on.

## Build

Needs the PS5 payload SDK with its pacbrew packages, Clang/LLD 18, CMake, Ninja and `rsvg-convert`.

```sh
export PS5_PAYLOAD_SDK=/opt/ps5-payload-sdk
./scripts/build.sh --jobs 8          # build/bin/lumen.elf
make -C source/util/tests            # host tests
```

Pinned inputs are in `BUILD-INPUTS.json`. `LUMEN_REPO` sets where updates come from.

## Credits and license

Lumen is a fork of AniketosHEN by AlexZero, Andriushka.exe and contributors, which comes from OnionHEN and etaHEN. Full credits are in [CREDITS.md](CREDITS.md), and what Lumen changed is in [NOTICE.md](NOTICE.md).

GPL-3.0-or-later. Use it only on a console you own. Homebrew, cheats and patches used online can get a console banned.
