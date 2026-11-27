## Added

## Changed

## Fixed
- Memory Debugger: it now only reaches the game that is running; the console's own interface and other system processes can no longer be attached.
- Launcher: installing it from the Connect website now asks on the console first, like the other actions that download and start something.
- Launcher: the update card says what actually went wrong (YouTube missing, firmware not supported, setup not started) instead of "The update task failed", and no longer shows the HEN update's last-check time.
- Launcher: the installed card shows its translated line instead of a raw text key.
- HEN Update Manager: a console that has not checked yet shows "Never checked" instead of "Up to date" above a newer release.
- Modern Aniketos: the text size, menu width and font weight rows are no longer shown, since this style has its own typography; the other styles keep them.
- Themes: a theme file with "};" inside a text value no longer loses every setting after that line.
- Themes: importing a ZhiThemes theme keeps every picture, even when two fields share a file name.
- Themes: renaming a theme carries its absolute wallpaper, icon and font paths with it.
- Themes: replacing a theme keeps the files it already had in themes/.backup, and keeps the favourites and folders of an old file that can no longer be read.
- Themes: a theme can no longer point at another theme's pictures, and a new theme no longer inherits the files of a leftover folder with its name.
- Themes: the editor's picture number and the console agree at 999 pictures, so an upload can no longer overwrite the last one.
- Themes: the Home focus glow now uses the theme's glow colour, opacity and hide option.
- Themes: the Particles page stays available when the theme keeps your pictures folder.
- Connect, Themes: the Themes row is reachable even when the ShellUI pages could not be loaded.
- Connect, Trophies: opening another set before a slow reply arrives no longer shows the previous set's header.
- Connect, Cheats: a game page opened from a link shows its PS4/PS5 badge.
- Connect, Downloads: the update card shows its channel, the launcher's speed no longer mixes with an update's, and the zip job's progress reaches its total.
- Connect, Files: a zip no longer reports success while skipping deep folders, and an entry larger than it declares is reported as a bad zip.
- Bluetooth audio: switching the headphones off is no longer reported as a lost connection and does not page them, the scan offers the nearest headset first, and repeated status lines no longer push real events out.
- Cheats: the focus outline stays on the row while the list scrolls.
- Game plugins (SPRX/PRX): a plugin for a retail game (for example a PS4 game) no longer fails with `policy-denied`: AniketosHEN now gives the game the rights it needs right before it loads the plugin (it waited for a request only homebrew sends), and for a PS4 game it waits until the game has finished restarting itself at launch, so the plugin is no longer sent into a process that is about to go away. Plugins written for GoldHEN that call GoldHEN's own system call can still stop the game.
