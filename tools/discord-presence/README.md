# AniketosHEN Discord presence

Shows the game you are playing on your PS5 in your Discord status
("Playing PlayStation 5 · Astro's Playroom · PS5 · 12:34 elapsed"). It runs
on your PC or Mac next to the Discord desktop app.

- **No Discord login, no token.** It talks only to the Discord desktop app on
  the same computer, through Discord's local Rich Presence socket. The Discord
  app has to be running (the browser version of Discord cannot show it).
- **Finds the console by itself** on your network (the console's network name,
  `_aniketos._tcp`), or use `--host`. With several consoles it follows the one
  that has a game running.
- **One file, nothing to install** but Python 3.9 or newer
  (`aniketos_presence.py`, standard library only).

What Discord shows:

| | In a game | Hidden game or *Just "Playing on PS5"* | No game running |
|---|---|---|---|
| Title | game name (Discord shows it instead of the application's name) | `PlayStation®5` | nothing (or `--idle-text`, e.g. "In the menu") |
| Line under it | `PlayStation®5`, `PlayStation®4` or `Homebrew · PlayStation®5` | `Playing` | `PS5` |
| Next line | trophy progress, `🏆 34/78 · 45%` (`· Platinum` once earned); for 20 s after a trophy unlocks `🏆 Unlocked: <trophy>` | | |
| Time | since the game started | same | |
| Big picture | the icon the PS5 shows for the title (see *Game icon* below), else the `ps5` picture; hover: `<game> · v<version>` | `ps5` (no icon is uploaded) | `ps5` |
| Small picture | the AniketosHEN logo (`ANIKETOS_LOGO`, on the image host); hover: `AniketosHEN <version> · <PS5 / PS5 Slim / PS5 Pro>` | same | same |
| Buttons (others see them, you do not) | "View on PlayStation Store" for retail games, "Get AniketosHEN" (the project page) | none | |

What the console sends is up to the player: on the PS5, **Show on Discord**
(Toolbox → Connect from PC & Phone) picks *Game and trophies*, *Game only*
(no trophy line) or *Just "Playing on PS5"*, and **Hidden games** keeps chosen
games at "Playing on PS5". The console leaves the game's name, icon, store
link and trophies out itself, so the companion never learns them. Trophies
show a few seconds after the game starts and within about 15 s of an unlock.
An older AniketosHEN without these fields still works (no trophy line, no
store button).

Turning **Discord Rich Presence** off on the PS5 (Toolbox → Connect from PC &
Phone) clears the status at once. When the console is switched off or leaves
the network, the status is cleared too;
it comes back by itself when the console does. The same happens when Discord
is closed and opened again.

## On the PS5

Turn on **Toolbox → Connect from PC & Phone**. If you set a PIN there, start
the companion with `--pin <PIN>`.

## Setup (once)

Discord shows the name of a Discord *application* as "Playing ...". When your
copy has the AniketosHEN application built in, skip this. If it says it needs
an Application ID, make your own (free, two minutes):

1. Open <https://discord.com/developers/applications> and click
   **New Application**. Its name is what Discord shows after "Playing", e.g.
   `PlayStation 5`.
2. In **General Information**, copy the **Application ID** (a long number;
   public, not a secret).
3. In **Rich Presence → Art Assets**, upload two pictures (at least
   512 x 512 px, PNG or JPG) with exactly these names:
   - `ps5`: the big picture when the game has no icon (a PS5 console or
     logo). The small AniketosHEN badge needs no asset: its link is
     built in (`ANIKETOS_LOGO`).

   New assets can take a few minutes to show up in Discord.
4. Run it once with the ID; it is remembered:

   ```sh
   python3 aniketos_presence.py --app-id 123456789012345678
   ```

## Running

```sh
python3 aniketos_presence.py               # find the console, follow the game
python3 aniketos_presence.py --scan        # list consoles on the network
python3 aniketos_presence.py --host 192.168.0.104          # no discovery
python3 aniketos_presence.py --host ps5-alex.local:5055 --pin 1234
python3 aniketos_presence.py --idle-text "In the menu"     # status while idle
```

On Windows use `py aniketos_presence.py ...`. Stop it with Ctrl+C; the status
is cleared. `-v` shows debug messages.

Settings are kept in `config.json` in `%APPDATA%\AniketosPresence\`
(Windows), `~/Library/Application Support/AniketosPresence/` (macOS) or
`~/.config/AniketosPresence/` (Linux): `app_id`, `host` (the last console
used, tried when none answers on the network), and, if you add them by hand,
`pin` and `idle_text`.

## How it works

- **Finding consoles:** one multicast DNS question for `_aniketos._tcp.local`
  from a random UDP port; consoles answer directly with their address, port and
  name (TXT `rp=1` when the console's presence is on).
- **Following the game:** `GET /api/v1/presence` and the `presence` event of
  `GET /api/v1/events` (see [docs/remote-api.md](../../docs/remote-api.md)),
  reconnecting with a growing wait (2 s up to 60 s). A console without the
  presence API is read from TCP port 8000 instead (one title ID per line, like
  etaHEN's Discord RPC), with names from `GET /api/v1/apps/{id}`.
- **Discord:** the local IPC socket `discord-ipc-0..9` (named pipe
  `\\?\pipe\discord-ipc-N` on Windows; in `$XDG_RUNTIME_DIR`, `$TMPDIR` or
  `/tmp` on macOS/Linux, also Flatpak and Snap): handshake with the
  Application ID, then `SET_ACTIVITY`.
- **Game icon:** the picture the PS5 itself shows for the title
  (`GET /api/v1/apps/{id}/icon`), so homebrew gets its own icon too. Discord
  fetches images from the internet and cannot reach the PS5, so the companion
  uploads that picture once to the public image host catbox.moe and remembers
  the link by the picture's hash in its config (`icons`). Only the title's icon
  is uploaded, nothing else. If that fails, the public cover of a retail title
  (prosperopatches / orbispatches) is used, else the `ps5` asset.

## Tests

```sh
cd tools/discord-presence && python3 -I -m unittest
```

Covers the mDNS packet parser, the Discord frames, the event stream parser and
the activity (trophy line, unlock banner, buttons, hover texts, privacy), plus full runs against a fake console (events, PIN, port 8000)
and a fake Discord socket, so no PS5 or Discord is needed (the Discord flow
tests need a unix socket: macOS or Linux).
