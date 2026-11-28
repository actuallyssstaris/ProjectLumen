# 13 · Mods

Toolbox → Game → Mods. Works like cheats, for game files and patches.

```
/data/lumen/mods/<TITLEID>/<mod>/mod.json    name, version, author, about
/data/lumen/mods/<TITLEID>/<mod>/files/...   files laid out like app0
/data/lumen/mods/<TITLEID>/<mod>/patch.xml   a PS-Game-Patch patch
/data/lumen/mods/<TITLEID>/enabled.json      mods that are on, in order
```

- Turning a mod on or off applies the game again. Later mods win.
- `files/` is hardlinked into `/data/GoldHEN/AFR/<TITLEID>/` for PS4 games, where GoldHEN's AFR plugin reads it. PS5 games are staged in `/data/lumen/mods/.active/` for a future loader.
- `patch.xml` blocks are merged into `/data/user/patches/xml_orbis|xml_prospero/<TITLEID>.xml`. The file that was there is kept in `/data/lumen/mods/.backup/` and put back when no mod needs it.

## Engine

Patches are applied by ps-patch-system. Lumen doesn't ship it. The Mods page downloads it into the payloads folder when you ask, and can start and stop it. NeoEnabler is optional and starts after it.

"Download game patches" fills `/data/user/patches` with the PS-Game-Patch bundle.
