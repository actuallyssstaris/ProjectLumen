## Added

## Changed
- Error reports: a start that did not finish now names the last step it reached.
- HEN Update Manager and Payload Manager: updates and the built-in payload catalog now come from git.etawen.dev/Alex0/AniketosHEN instead of GitHub.
- Coming from 0.04s or older: load 0.04t by hand once. Older builds still look for updates on GitHub; from 0.04t on, the HEN Update Manager finds new versions on git.etawen.dev by itself.

## Fixed
- Start-up: the Toolbox is no longer loaded into the system interface while a game or app is running; it loads once the game is closed (this fixes starts that froze or crashed with a game open, mostly on 13.60).
- Start-up: autostart payloads and ShadowMountPlus now wait until the Toolbox has loaded instead of starting at the same time.
- Start-up: the Toolbox can no longer be loaded twice into the same system interface, which turned features such as scripts off.
- Toolbox: an answer that came too late is no longer taken as the answer to the next request.
- Firmware 5.50: Home no longer restarts in a loop with AniketosHEN's scripts in it; if the HEN button cannot be drawn in the top bar, only the button is left out.
- Custom Font: now applies on firmware 13.60, where the previous method to redirect the system font could not be installed.
- x5Guard™ Diagnostics: a sent report is no longer cut off when many lookups are missing.
- Account avatar: when your picture fails to load, the still picture and then the system one are shown instead of an empty frame.
- Shell Menu: a drop-down option in the console-style menu now shows its current choice instead of always the first one.
- Firmware 5.50: Home tabs, the HEN button, Control Center extras, web tiles, the Trophies and Information menus and the x5Guard™ PSN Blocker now work; their scripts never loaded on 5.50.
- Firmware 5.50: PS button glyphs are kept when you confirm text, the x5Guard™ warning sound plays, custom tabs and hidden games work, switching the custom font refreshes the text and animated avatars play.
- Firmware 5.50: the Home tile outline colour, button icon colours, panel tint and the Home menu's internet switch work; System background keeps particles, custom image and forced Home background (the firmware has no background colour options, so they are hidden there).
