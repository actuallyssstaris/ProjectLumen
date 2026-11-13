#pragma once
/* Themes: the pure part of ThemeLook. How a theme's native fields become our
   settings and back, with nothing of ShellUI in it, so the host tests run it
   (source/util/tests/test_theme_look.cpp). theme_look.cpp is the ShellUI side
   (the user's values kept aside, the features refreshed). */
#include "aniketos_theme/themes/theme_look.hpp"
#include "aniketos_themes/ztheme.hpp"

#include <onion/settings.hpp>

#include <array>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace ThemeLook::Map {

/* The owned settings: written by Apply, the user's values kept aside. */
void CopyOwned(const onion::Settings &from, onion::Settings *to);
/* Owned fields of `current` that differ from what Apply wrote (`applied`)
   were changed by the user meanwhile (the global theme, a bridge call): they
   become the user's values. */
void MergeUserChanges(const onion::Settings &current,
                      const onion::Settings &applied, onion::Settings *user);
bool OwnedEqual(const onion::Settings &a, const onion::Settings &b);

struct Rgb {
  int r = 255, g = 255, b = 255;
  double a = 1;
};
/* "#rrggbb" or "#rrggbbaa" (quotes around it allowed); false otherwise. */
bool ParseColor(std::string_view text, Rgb *out);
std::string HexColor(int r, int g, int b); /* "#rrggbb" */

/* particlesStyle by name: our setting (0 = none, n = built-in style n - 1),
   -1 for a name we do not have. The names are ParticleSim's keys. */
int ParticleSetting(std::string_view name);
std::string ParticleName(int setting); /* "" for 0 or out of range */

/* Our clock's date parts and Zhi's ownClockDateFormat (d dd ddd dddd M MM
   MMM MMMM yy yyyy and literal text). */
struct ClockDate {
  int order = 1;         /* 1 D-M-Y, 2 M-D-Y, 3 Y-M-D */
  int separator = 4;     /* 1 '/', 2 '.', 3 '-', 4 space, 5 ' · ' */
  int month_style = 1;   /* 0 numeric, 1 short, 2 long */
  int weekday_style = 1; /* 0 off, 1 short, 2 long */
  bool year = true;
};
ClockDate ParseDatePattern(std::string_view pattern);
std::string DatePattern(const ClockDate &date);

/* avatarCrop 'x,y,side' in the picture's pixels (Zhi's rule: x, y >= 0,
   side > 0); false for '' or anything else. */
bool ParseCrop(std::string_view text, int *x, int *y, int *side);

/* A number as a theme file writes it: no exponent, at most 6 decimals. */
std::string Num(double value);

/* The file of `style` (1 bold, 2 italic, 3 bold italic) beside `path` in the
   same family ("Manrope-Medium.ttf" -> "Manrope-Bold.ttf"), "" when there is
   none on disk. */
std::string StyleSibling(const std::string &path, int style);

/* Themes r2 (F2): a regular .ttf/.otf file that starts with an sfnt header
   (00 01 00 00, OTTO or true). Anything else must never reach the font hook. */
bool IsFontFile(const std::string &path);

/* Themes r2 (contract r2 4.3): the Home script's measure lines, pure so
   the host tests read them too (theme_state.cpp stores the result). */
using Box = std::array<double, 4>; /* x, y, w, h at 1920x1080 */
/* "app=home tabs=12,40,300,60 tiles=..." -> boxes of the element ids of
   contract r2 6.2 only; malformed or out-of-range ones are skipped. */
void ParseBoxes(std::string_view detail, std::map<std::string, Box> *boxes);
/* "game=PPSA01234,F:Shooters;media=..." -> the lists of the spaces present
   (each replaced whole); printable items of at most 64 bytes, 512 a space. */
void ParseRow(std::string_view detail, std::vector<std::string> *game,
              std::vector<std::string> *media);

/* Themes r4: the row as the Home script reported it (ANIKETOS:theme|tile,
   |focus and |home, a JSON object each), for the editor's Console look. */
struct RowTile {
  std::string id, name, kind, icon, bg; /* kind store|system|game|app|folder|web */
};
struct RowSpace {
  std::vector<RowTile> items; /* on-screen order, at most 64 */
  std::string focus, open;    /* focused tile id, open folder id */
  long long at = 0;           /* time of the last tile line */
};
struct HomeRow {
  std::map<std::string, RowSpace> spaces; /* at most 8 */
  std::string space;                      /* the row drawn last */
  std::string stock_bg;                   /* the firmware's default background */
  bool home_known = false;                /* a |home line came */
  bool home_script = false;               /* Home's own script is in */
  std::vector<std::string> home_tabs;     /* the custom tab ids it went in with */
  int tab_font = 0;                       /* the tab names' text size, 0 unknown */
  /* round 5 (r5-home API 2): the rest of the |home line, checked, as a JSON
     object for the editor (theme, themed, tab_font_stock, font_sizes,
     time_font, date_font, glyphs, pad, row_values); "" until a |home line */
  std::string home_extra;
};
/* One event's detail into `row`: "tile" {s, i, n, t: {id, name, kind,
   icon, bg}} (i == 0 starts the space's list again, n long), "focus" {s,
   focus, open, stock}, "home" {script, tabs, font, round 5: theme, themed,
   font_stock, font_sizes, time_font, date_font, glyphs, pad, row}. Paths are absolute, at most
   240 bytes, else ""; false (row unchanged) for anything malformed. */
bool NoteRowEvent(std::string_view event, std::string_view detail, long long now,
                  HomeRow *row);

/* Where the theme's files are, as ShellUI sees them. */
struct Roots {
  std::string themes; /* ".../AniketosHEN/themes" */
  std::string data;   /* ".../AniketosHEN" */
  std::string name;   /* the theme */
};
/* The theme's kNative fields onto `settings` (owned fields only) and
   `extras`. `notes` gets one plain-English line per value that could not be
   used (missing file, unknown style...). */
void ApplyTheme(const AkThemes::Theme &theme, const Roots &roots,
                onion::Settings *settings, Extras *extras,
                std::vector<std::string> *notes);

/* What BuildTheme cannot read from the settings alone. Paths are ShellUI's
   view; "" means none. */
struct BuildHints {
  std::string user_root; /* "/user/data/AniketosHEN" */
  std::string data_root; /* "/data/AniketosHEN" */
  bool twelve_hour = false;  /* the system's hour format, resolved */
  int date_order = 1;        /* the system's date order, resolved */
  int date_separator = 4;    /* the system's separator, resolved */
  std::string video, image, avatar, font; /* the files shown now */
};
/* The Aniketos theme from the user's settings: every native field set so the
   theme looks as the settings do. */
void BuildTheme(const onion::Settings &user, const BuildHints &hints,
                AkThemes::Theme *out, std::vector<std::string> *notes);

} // namespace ThemeLook::Map
