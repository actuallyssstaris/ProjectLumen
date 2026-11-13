# Themes

**ZhiThemes by Zhi - modified for AniketosHEN.**
Themes for the PS5 Home screen and the system apps come from
[ZhiThemes](https://github.com/itsRealZhi/ZhiThemes) by **Zhi** (GPL-3.0-or-later).
AniketosHEN does not run ZhiThemes itself: Zhi's theme features were ported
into AniketosHEN's own code (its page scripts, its native Home features, its
Shell Menu and Connect from PC & Phone) and changed to fit them. All credit for
the theme engine, the theme format, the editor and the ideas behind them goes
to Zhi; what AniketosHEN changed is listed in [NOTICE.md](../NOTICE.md), under
*Changes made to ZhiThemes*.
Parts that are AniketosHEN's own and not in ZhiThemes are marked with **★**
(see [The ★ mark](#the--mark)).

ZhiThemes' licence adds a GPL section 7(b) term: "ZhiThemes by Zhi" must stay
in the start notification, the editor, the logs and the documentation of any
copy or modified version, and a modified version must say so. Its notice is
kept word for word in
[docs/licenses/ZhiThemes-NOTICE.txt](licenses/ZhiThemes-NOTICE.txt).
AniketosHEN shows the full line `ZhiThemes by Zhi - modified for AniketosHEN`
in all of those places and never presents itself as ZhiThemes.

The two projects credit each other: ZhiThemes in turn follows AniketosHEN's
avatar fitting, system background, panel tint, particles (the 23 built-in
styles) and extra Home tabs, as its own `CREDITS.md` says.

## Turning Themes on and off

**Shell Menu > Home Screen > Themes** (L1 + R3 on the home screen):

| Row | What it does |
|---|---|
| `ZhiThemes by Zhi - modified for AniketosHEN` | The credit line (never translated). |
| **Themes** | The master switch, **off by default**. Needs *PS5 customization* on (Shell Menu > AniketosHEN). |
| **Theme** | Left/Right picks the theme in use from the themes on the console. |
| **Theme the game hub, Library, Settings, Trophies and Media ★** | On by default. Off: only Home is themed; the game hub, Game Library, Settings, Trophies and Media keep the stock look. |
| **Rebuild the Aniketos theme from my settings ★** | Writes the *Aniketos* theme again from your current Shell Menu settings (press twice; the previous file is kept as a backup). |
| Status | Off, rescue file found, ZhiThemes running on its own, importing, a theme that could not be read, or where to edit themes. |

The first time Themes is turned on, AniketosHEN:

1. builds a theme called **Aniketos** from your current Shell Menu look
   (background, particles, avatar, font, panels, focus colour, clock) and uses
   it, so Home looks exactly as before;
2. copies (never moves) every theme of a ZhiThemes installation from
   `/data/ZhiThemes/Themes/` into its own themes folder, in the background.
   If a ZhiThemes theme has folders or per-game picture choices, they become
   your [Home layout](#your-home-layout-folders-game-order), and
   Zhi's tile and background pictures are copied into your picture library.
   `/data/ZhiThemes` itself is only read, never changed.

When a theme starts, a notification shows `Themes: <name>` with the credit
line under it, and the AniketosHEN ShellUI log gets the line
`[THEMES] ZhiThemes by Zhi - modified for AniketosHEN (...)`.

**Turning Themes off** gives back exactly the look you had before: a theme
never writes its values into `config.ini`. While a theme is in use, the Shell
Menu pages whose settings the theme now sets (Home background, clock, game
tiles, system background, focus outlines, interface panels, system icon
colour, the avatar rows of Profile and the custom font) show one line
*"Set by the theme ... Edit it in Connect or turn Themes off."* instead of
their controls. Your own values are still there and come back when Themes is
turned off. Your custom tabs, the presence dot, the global theme and the logo
colour stay yours and are never part of a theme. Folders, the game order and
your own tile pictures are shown only while a theme is in use; with Themes off
Home is exactly the stock Home with your AniketosHEN settings.

**Rescue.** An empty file `/data/AniketosHEN/no_themes` (put it there over
FTP or with Files in Connect) keeps Themes off without changing the switch and
without deleting anything. Remove it to have Themes back. The theme's page
scripts also have their own crash guard: if Home or another app restarts twice
in a row with the theme in it, that app goes on without the theme until the
console interface restarts, and Home falls back to its usual look. Each Home
part a theme adds (folders, the top-bar buttons, tile pictures) is switched
off on its own after it fails a few times, and the rest of the theme stays.

If the stand-alone ZhiThemes payload is already running inside the console
interface, AniketosHEN's Themes stay off for that session (two theme engines in
one interface crash it) and the status row and a notification say so.
AniketosHEN never stops ZhiThemes.

## What a theme changes on Home

### Games row, tabs, top bar and clock

Tile size, the selected tile's size and place, corners, row position, gaps,
speed and the edge fade; the tabs' place, spacing, text, colours and the pill
behind the selected tab, tab icons and the tab group (a theme never adds a
tab: the bar shows only your console's tabs, see
[home-tabs.md](home-tabs.md#themes-and-the-tab-bar)); the tile name; the top-bar icons' places, sizes and labels; the
clock's place; and hiding Store, All apps, Gallery, the tile name, tabs,
search, settings, profile, the clock or tiles.

- **Tab icons and the tab group.** Tabs can show an icon instead of their name
  (a system icon or a `.png` of the theme), and a *tab group* puts icons
  (L1 and R1 by default) and a background next to the tabs; it follows the
  text in every language.
- **Power, Trophies and controller.** A theme can add a **Power** button
  (Rest Mode, Restart, Turn Off), a **Trophies** button that opens your
  trophies, and your controller with its battery (icon and %, icon only, %
  only, or the controller filling up) to the top bar.
  In this version the Power menu shows its three choices but does not carry
  them out yet: it only writes the choice to the theme log while it is being
  tested.
- **Moved icons get their own focus.** When a theme moves your avatar, search
  or settings out of the top bar (or adds the buttons above), those icons get
  their own focus: the D-pad goes from the row, the tabs and the other icons
  to them by where they are on the screen. A theme can turn this off
  (`iconsNav: false`, ZhiThemes' older behaviour).

### Folders ★ rows, folder looks from ZhiThemes

Folders hold games in one tile of the Games or Media row. A folder shows its
own picture (one you uploaded, a mosaic made from its games by the editor, or
its first game's icon), and its games open in a strip under the row (or above
it) with **X** on the folder, or as soon as it is selected, as the theme says.
The theme's `folders*` fields set where folders go, the strip's size, gap,
background and highlight frame, and the folder name shown in the title's
place. Your custom tabs never show folders.

Folders are made in Connect (Layout, below) or right on the console, in a
game's **Options** menu while a theme with `folderMenu` is in use:

| Where | Entry | What it does |
|---|---|---|
| A game in the row | **★ Add to folder** | Picks a folder of that row, or **New folder** (the name comes from the system keyboard). A game is in one folder at most. |
| A game inside an open folder | **★ Remove from folder** | Puts it back in the row. |
| A folder | **★ Rename folder** | A new name from the system keyboard. |
| A folder | **★ Delete folder** | Asks first; its games go back to the row. Nothing is uninstalled. |

The ★ in front of these Options entries is AniketosHEN's usual mark for its
own entries in that menu (see [The ★ mark](#the--mark)); folders themselves
are a ZhiThemes feature.

### Game order ★

Pinned games come first in the Games (or Media) row, in the order you set in
Connect; the other games follow as Home orders them. Folders are then placed at
their own position. AniketosHEN's own tiles (web tiles, the presence dot, GIF
game icons) are never moved into folders or reordered away.

### Your own tile pictures and backgrounds

With **Custom tiles** (`customTilesOn`) a game shows your own square picture
instead of its icon, and with **Custom backgrounds** (`customBgOn`) its page
shows your own 16:9 picture. You choose them per game in Connect
(Pictures, below); they are kept in one library for all themes. Tall (2:3),
wide (92:43) pictures and logos can be stored and picked already; Home shows
the square tiles and the backgrounds this round.

### The focus frame

The frame around the selected tile is drawn by AniketosHEN's own focus frame,
found by name on every firmware. A theme sets its line and glow colours (or
hides them), the shimmer speed and rainbow, and now also its shape:
**thickness** (`focusThickness`, growing outwards), **gap** to the tile
(`focusGap`, negative = inwards), **corners** (`focusCorners`) and
**animated** (`focusAnimated: false` = a solid colour without the running
shimmer). Each shape value that the firmware does not offer does nothing, and
the ShellUI log says once which one. When Themes are turned off or the theme
no longer changes the frame, the stock frame comes back.

### Drawn by AniketosHEN's native features

The same features the Shell Menu uses, found at run time on every firmware:
wallpaper picture or video with its sound and volume, dim, vignette and edges,
particles (round dots, your picture, or one of the 23 built-in styles; at most
150), the avatar and its crop, the system font with its bold and italic files,
panel and icon tint, the system background colour with glow and rainbow, the
clock's text, date, colours and sizes, and the Home wallpaper behind system
screens.

### System apps

With *Theme the game hub, Library, Settings, Trophies and Media ★* on: the game
hub's title and buttons and which hub and Media sections are hidden; the
Settings and Trophies looks (rows, colours, corners, switches); the tiles'
Options menu place, dimming and hidden items (AniketosHEN's own ★ entries and
the cheats entries are never hidden). Text shadow and font style apply
everywhere.

### Kept for ZhiThemes, not used yet

Every ZhiThemes field is read, checked and written back unchanged, so a theme
loses nothing when it goes through AniketosHEN. These are not applied yet:

- extra elements that ZhiThemes adds to Home: user name, footer, boxes and
  decorations, top bar background, play info, game logo, the fake title,
  trophies on Home, background gradient and overlay, debug panel;
- the animations (tab change, favourites message, toasts, button bounce,
  title glow), Home music, tile shadows and reflections, row bounce and the
  extra row options, the Library page options;
- vertical tiles and the focused-tile shape (so tall covers are stored but not
  shown yet), folders in the Game Library;
- Options-menu colours and corners, button and download colours, and the
  `TOKENS` block (ZhiThemes' stock values for these were taken on one
  firmware; AniketosHEN finds everything at run time and has not done this
  part yet);
- the side panel of Settings, a separate background per system app, the clock
  language (AniketosHEN's clock speaks the console's language), hiding by
  title, the in-Home ZhiThemes menu, the USB inbox and the sounds page.

## Editing themes: Connect from PC & Phone

**Connect from PC & Phone: Console > Customize > Themes** (`#/console/themes`
on the console's web page) is the theme editor, a port of ZhiThemes' editor in
Connect's own look, for phones and computers, light and dark. A short notice is
shown when you enter the section (it can be hidden on that device), and every
Themes page carries the credit line with a link to ZhiThemes and the legend
"★ AniketosHEN addition, not in ZhiThemes".

The **list** has the on/off switch, the status, every theme with its size and
files, and *Apply*, *Edit*, *Duplicate*, *Rename*, *Export file*,
*Export pack*, *Delete*; *New*, *Import* (a `.ztheme` file or a pack),
*Import from ZhiThemes ★*, *Rebuild Aniketos theme from my settings ★*,
*Layout*, *Pictures* and *Log*.

### The editor pages

| Page | What is on it |
|---|---|
| **Screen** | A live picture of Home at 1920×1080 drawn from the theme's values: wallpaper, row, tabs, clock, top icons, buttons, folders. Tap or click an element to pick it, drag it to move it (arrow keys move 1 px, Shift 10 px; on phones a small nudge pad), its fields open beside it (a sheet on phones). Shift-click or *Move group* moves several at once; undo and redo keep 100 steps. A chip says **measured** when the boxes come from the console's own Home with this theme, or **estimated** (≈) when they are guesses. |
| **Background** | Wallpaper, video sound, dim, vignette, edges, particles, the system background. |
| **Games row** | Tile size and corners, the row, the focus frame, the tile name, custom tile switches, hidden tiles. |
| **Top bar** | Tabs, their icons and group, top icons, Power, Trophies and controller, the clock, your own clock, the avatar. |
| **Game page** | The game hub's title and buttons and the hidden hub parts. |
| **Layout** | Your Home layout (below); the same as *Layout* in the list. |
| **Pictures** | Your picture library (below); the same as *Pictures* in the list. |
| **Text & fonts** | System font with its bold and italic files, text style, shadows. |
| **Settings & Trophies** | System screens, system panels, the Options menu. |
| **Extras** | Experimental fields and the card *Kept for ZhiThemes, not used yet*. |
| **AniketosHEN ★** | The `aniketos_*` fields. |
| **Tools** | The theme log, the theme file as text, About (credit line, ZhiThemes link, licence note, the ★ legend). |

Every field has a short hint, a control of its type (switch, slider with
number, colour, choice, text, file or icon picker with upload) and *Reset to
stock*. A search box finds any field by its name; the *Advanced* switch shows
the rarely used ones. Nothing reaches the console until you press **Save**
(writes the file) or **Save & apply** (writes it, then Home reloads once):
there is no automatic live apply, because every Home reload restarts it.
A value out of range is refused with the field marked. The preview is the
console's look, so it is always dark; the editor around it follows your light
or dark setting. Text sizes are rounded to the console's own sizes on the TV.

The editor's header also has *Export file*, *Export pack* (it lists the files
that will go in first), *Import over this theme* and *Duplicate*. The **Code**
view in Tools shows the theme file; *Edit* makes it editable and *Save*
replaces the theme with it, with the same checks as an import. The **avatar
maker** turns a picture or a short video into a round animated GIF avatar and
sets it in the theme.

### Your Home layout: folders, game order

**Layout** is personal: the same for every theme, never put into a pack.

1. **Tabs ★**: Games and Media (always there, in their place), your own
   custom tabs (add up to the limit, rename, pick an icon from the console's
   glyphs, show or hide, reorder, delete, and drag games into them), and the
   open theme's icon for each of these tabs. A theme adds no tab. See
   [home-tabs.md](home-tabs.md).
2. **Games order ★**: per row (Games or Media) the pinned games in order; the
   rest follow as Home orders them.
3. **Folders**: the game list on one side, folders on the other; drag a game
   onto a folder, reorder inside, take it out; *New folder*, rename, delete,
   row, place in the row, colour, opacity and picture (first game, upload or
   mosaic, with *Remake icons*), and the theme's folder look fields under it.

Everything works by drag and drop with mouse or touch, and also without it
(pick, then tap the target; up and down buttons). Changes made on the console
at the same time (an Options-menu folder edit) are merged when you save, and
the page says so.

### Pictures: your tile and background library

Pick a game, then for each kind of picture:

| Kind | Used by | Ratio |
|---|---|---|
| Tile | `customTilesOn` (Home tile) | 1:1 |
| Background | `customBgOn` (game page) | 16:9 picture |
| Tall cover, wide cover, logo | stored for later | 2:3, 92:43, logo |

Click a picture to use it ("own icon" goes back to the game's own), upload one
(PNG or JPEG, cropped to the ratio in the browser), delete one, or find one on
the web:

- **SteamGridDB** grids, heroes and logos for the game (needs your own API
  key, below).

The console downloads the picture you choose straight into the library.
Home shows still pictures only: animated tiles and video game backgrounds
are not supported yet.

### Web search (optional)

The Files and Pictures pages can search [SteamGridDB](https://www.steamgriddb.com/)
for game grids, heroes and logos and [motionbgs.com](https://motionbgs.com/)
for live wallpapers, as ZhiThemes' editor does. Both are third-party sites:

- nothing from them is shipped with AniketosHEN; the console contacts them
  only when you search or download, over HTTPS, and only those two sites;
- SteamGridDB needs your own API key (from your SteamGridDB account
  settings); it is kept on the console in the themes folder, is sent only to
  `www.steamgriddb.com` and is never shown again or written to a log;
- a chosen file is downloaded by the console straight into the theme's
  wallpapers folder or your picture library; respect the rights of the people
  who made the pictures and videos.

## Where the files are

```text
/data/AniketosHEN/themes/
  active.txt            name of the theme in use
  favorites.txt         favourites copied from ZhiThemes (kept, not shown)
  layout.json           your Home layout: folders, game order, picture choices
  <Name>.ztheme         a theme
  <Name>/wallpapers/    its pictures and videos (.png .jpg .mp4 .m4v)
  <Name>/icons/         its icons and particle pictures (.png)
  <Name>/fonts/         its fonts (.ttf .otf)
  .backup/              the previous version of each theme and of layout.json
  .tmp/                 temporary files while saving or downloading
/data/AniketosHEN/covers/            your picture library, shared by all themes
  <TITLEID>_<kind>_<n>.png|jpg|mp4   kind: 1x1, 2x3, 92x43, 16x9, logo
  folders/<name>.png                 folder pictures (uploads and mosaics)
/data/AniketosHEN/ShellUI/avatars/   avatars, shared by all themes (personal)
/data/AniketosHEN/no_themes          rescue file (see above)
```

Theme names use letters, digits, `.`, `-` and `_`, up to 40 characters, and do
not start with `.` or `-`; the names `layout`, `covers`, `games`, `preview`,
`avatars`, `log` and the other words Connect uses are reserved (a ZhiThemes
theme with such a name is imported as `<name>_zt`). File names inside a theme
follow the same rule, up to 80 characters. Picture library names follow
ZhiThemes' own (`PPSA01234_1x1_1.png`). Everything is in memory while
AniketosHEN runs: no system file is ever changed, and unloading AniketosHEN
leaves the stock look.

## How AniketosHEN differs from ZhiThemes

| | ZhiThemes | AniketosHEN |
|---|---|---|
| How it runs | its own payload with its own theme engine and web servers (ports 4444 and 4445) | inside AniketosHEN; no extra payload, no extra server |
| Editor | `http://<PS5>:4444` | Connect from PC & Phone > Console > Customize > Themes, in Connect's look |
| Applying changes | can apply live while you edit | *Save & apply* reloads Home once; nothing is sent before |
| Background, particles, avatar, font, panels, focus frame, clock text | drawn by its theme script and native code | drawn by AniketosHEN's own native features |
| Extra tabs (Recently played, Favourites, Never played) | its own tabs | not added: the bar keeps only your console's tabs; the fields stay in the file |
| Folders and picture choices | fields of each theme | `layout.json`, shared by all themes; read once from ZhiThemes on import |
| Tile and background pictures | `/data/ZhiThemes/Assets/customtile`, `custombg` | `/data/AniketosHEN/covers` (same file names; ZhiThemes' are copied) |
| Game order | — | ★ pinned games first |
| Clock language | `ownClockLang` | the console's language |
| Choosing a theme on the console | Options > ZhiThemes on any tile | Shell Menu > Home Screen > Themes |
| Folder edits on the console | its own Options entries | ★ entries in the game's Options menu |
| Install inbox | `/data/ZhiThemes/Install/` and USB | Import in Connect; ZhiThemes' own themes are copied once |
| Safe mode | `ZhiThemes/no_theme` on a USB drive | `/data/AniketosHEN/no_themes`, plus the per-app and per-part crash guards |
| Firmware | some values were measured on 9.60 | everything is looked up at run time; 5.50, 11.40 and 13.42 are the firmwares it is built for; what is not found keeps the stock look |

On firmware 5.50 the system apps are older; every part of a theme that does
not find what it needs there leaves that part stock instead of failing, and
the log says what was missing.

## The ★ mark

**★** after a label in the Themes pages of Connect and on the Shell Menu's
Themes page means: *AniketosHEN addition, not in ZhiThemes*. It marks:

- the theme fields of the **aniketos** group (below) and the group itself;
- *Import from ZhiThemes*, *Rebuild Aniketos theme from my settings*, the
  *Theme the game hub, Library, Settings, Trophies and Media* switch;
- in the Layout page, the **Tabs** section (your custom tabs) and the **Games
  order** section.

Zhi's features are not marked, even where AniketosHEN draws them with its own
code (wallpaper video, particles, clock text, the focus frame, folders). The ★
at the start of entries in a game's Options menu (*★ Cheats*,
*★ Add to folder*...) is AniketosHEN's older
convention for "an AniketosHEN entry" there, not the Themes mark.

## For theme makers: the `.ztheme` format

AniketosHEN reads and writes ZhiThemes' format.

A `.ztheme` is text (at most 2 MB) with a `THEME` block and an optional
`TOKENS` block:

```js
/* ZhiThemes theme (format: https://github.com/itsRealZhi/ZhiThemes).
   Written by AniketosHEN. ZhiThemes by Zhi - modified for AniketosHEN. */
var THEME = {
  themeName: 'My theme',
  /* --- row --- */
  tileSize: 150,
  tileCorners: 24,
  /* --- background --- */
  wallpaperOn: true,
  wallpaper: 'city.mp4',
  /* --- aniketos --- */
  aniketos_bgHaze: 0.2,
};
var TOKENS = {
  'focus.stroke.enabled': '#2fd0e6',
};
```

- One field per line: `key: value,`. A value is `true`, `false`, a number
  (`-12`, `0.65`) or `'text'` without `'` or `\` inside. Nothing else is read:
  a line that is not of this shape is ignored, and anything outside the two
  blocks is skipped. A theme can carry values only, never code.
- A missing field keeps its stock (PS5) value. If a key appears twice, the
  first one counts. When a file is imported or read, numbers out of range are
  clamped and a value of the wrong type falls back to stock; the Log page says
  how many were ignored or clamped. The editor refuses an out-of-range number
  instead of clamping it.
- Colours are `'#rrggbb'` or `'#rrggbbaa'`; `''` means "none / stock".
- File fields name a file of the theme's own folder (`'city.mp4'` is looked
  up in `<Name>/wallpapers/`), or an absolute path under `/data/AniketosHEN/`
  inside the media folders of that kind, with a matching extension:

  | Kind | Folders under `/data/AniketosHEN/` | Extensions |
  |---|---|---|
  | Wallpapers | `themes/<Name>/wallpapers/`, `ShellUI/videos/`, `ShellUI/background/` | `.mp4 .m4v .png .jpg .jpeg` |
  | Icons | `themes/<Name>/icons/`, `ShellUI/particles/`, `ShellUI/icons/`, `covers/folders/` | `.png` |
  | Fonts | `themes/<Name>/fonts/`, `fonts/` | `.ttf .otf`, and the file must really be a font |
  | Avatars | `ShellUI/avatars/` | `.png .jpg .jpeg .gif` |

  Any other value (another folder, a link that leads elsewhere, a settings or
  key file) is treated as empty, and the log says so.
- Icon fields (`tabs*Icon`, `searchIcon`, `settingsIcon`, `powerBtnIcon`,
  `trophyBtnIcon`, `padInfoIcon`, `tabsGroupLeft/Right`) take a system icon
  name (`'trophy'`, `'controller_key_face_cross'`) or a `.png` of the theme's
  icons.
- Old ZhiThemes keys are renamed as ZhiThemes does (`homeTrophies*` become
  `fakeTrophies*`).
- Keys AniketosHEN does not know are kept and written back unchanged (up to
  1024), but never used.
- Personal fields (`favorites`, `folders`, `foldersIcon`, `customTileChoice`,
  `customBgChoice`) are kept in a theme file but AniketosHEN uses your Layout
  instead; ZhiThemes' values are read once when its themes are imported.
- When AniketosHEN saves a theme it writes every ZhiThemes field (stock where
  you did not change it), one per line with a `/* --- group --- */` line per
  group. In ZhiThemes a written stock value behaves like a missing one, so the
  file loads there too, but the 16 `aniketos_*` fields below do nothing in
  ZhiThemes, and its own editor drops them when you *Apply* there.

### Our fields (`aniketos_*`) ★

These drive AniketosHEN features that ZhiThemes does not have. ZhiThemes
ignores them; edit themes that use them in AniketosHEN.

| Key | Value, stock | What it does |
|---|---|---|
| `aniketos_bgHaze` | number 0 to 1, `0` | haze over the Home background |
| `aniketos_wallpaperPicture` | file, `''` | the picture shown when the video wallpaper does not play |
| `aniketos_particlesFolder` | `true`/`false`, `false` | Home particles from the pictures in `ShellUI/particles` |
| `aniketos_shellBgImageOn` | `true`/`false`, `false` | a picture as the system background |
| `aniketos_shellBgImage` | file, `''` | that picture |
| `aniketos_shellBgTransition` | `'ripple'`, `'slideLeft'`, `'slideRight'`, `'fade'`, `'rippleBack'`; `'fade'` | how the system background picture comes in |
| `aniketos_shellBgWaves` | `true`/`false`, `false` | the system background's waves |
| `aniketos_shellBgPs3Waves` | `true`/`false`, `false` | PS3-style waves |
| `aniketos_shellBgParticles` | `true`/`false`, `false` | hide the system background's own particles |
| `aniketos_shellBgForceHome` | `true`/`false`, `false` | the system background on Home too |
| `aniketos_panelTintRainbow` | `true`/`false`, `false` | rainbow animation of the panel tint |
| `aniketos_panelTintSpeed` | number 0.1 to 3, `1` | its speed |
| `aniketos_iconTintRainbow` | `true`/`false`, `false` | rainbow animation of the system icon colour |
| `aniketos_iconTintSpeed` | number 0.1 to 3, `1` | its speed |
| `aniketos_clockRainbow` | `true`/`false`, `false` | rainbow colour animation of the clock |
| `aniketos_focusSyncBackground` | `true`/`false`, `false` | the focus outline follows the background colour |

The full list of fields, with their types, ranges and stock values, is what
`GET /api/v1/themes/fields` returns (see [remote-api.md](remote-api.md#themes)).

### Packs

A pack is a ZIP with the theme and its files, laid out as ZhiThemes does
(ZhiThemes names its packs `.ztheme` too; Import accepts a pack under either
name, and a plain `.ztheme` text file):

```text
theme.ztheme               the settings
zhitheme.json              name and file list ({"aniketos": {...}} added by AniketosHEN)
assets/wallpapers/...      pictures and videos of switched-on fields
assets/icons/...           icons and particle pictures
assets/fonts/...           fonts
```

- *Export pack* puts in only the files of fields that are switched on, and
  only files of the right kind from the allowed folders above; the editor
  lists them before the download. Personal things are never packed: the
  avatar, favourites, your layout (folders, game order, picture choices) and
  your picture library.
- Import checks every entry: no paths outside the pack, no links, size limits
  per kind (videos 4 GB, pictures 32 MB, icons 8 MB, fonts 32 MB); anything
  but the theme, `zhitheme.json` and the three asset folders is skipped. The
  pack is unpacked into a temporary folder first, so a failed import leaves
  nothing behind. A theme with the same name is replaced only when you say so.
- Packs use ZhiThemes' layout, so they are meant to work in both; only share
  pictures, videos and fonts you are allowed to share.

## For developers

- Format, store, field catalog and the personal layout: `source/themes/`
  (shared by ShellUI and util); host tests in
  `source/util/tests/test_themes_format.cpp`, `test_themes_layout.cpp`,
  `test_themes_api.cpp` and `test_theme_look.cpp`.
- ShellUI: `source/shellui/src/aniketos_theme/themes/` (theme state, the theme
  values on the native features, the layout for the page scripts, theme
  actions such as Power),
  `source/shellui/src/aniketos_shell/rn_scripts/themes/` (the page scripts:
  runtime, Home, folders, top bar, tiles, system apps, and their injection,
  with their own crash marker `aniketos-theme.js`),
  `source/shellui/src/aniketos_theme/tiles/home_tiles.cpp` (focus frame
  shape), `source/shellui/src/aniketos_shell/games/game_options_menu.cpp`
  (folder entries) and `source/shellui/src/remote/`
  (`themes_remote.cpp`, `home_tabs_remote.cpp`).
- Connect: `source/util/source/connect/api/themes*.cpp` and
  `source/util/assets/connect_site/js/tabs/console/themes*`; routes in
  [remote-api.md](remote-api.md#themes).
- The Power button's actions are log-only (`[THEMES] power <what> (log only)`)
  unless the file `/data/AniketosHEN/themes_power_on` exists; this switch is
  for testing and is not shown anywhere.
- Every file with code ported from ZhiThemes starts with Zhi's copyright
  notice and "ZhiThemes by Zhi - modified for AniketosHEN"; NOTICE.md lists
  them.
