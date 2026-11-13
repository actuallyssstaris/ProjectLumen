#pragma once
/* Themes: ShellUI's theme runtime state (master switches, the active theme,
   the snapshot the page scripts read). See the themes contract, 4.1 and 4.3. */
#include "aniketos_themes/ztheme.hpp"
#include <memory>
#include <string>
#include <vector>
struct cJSON;
namespace ThemeState {
struct Snapshot {
  std::string name;          /* theme name */
  std::string values_js;     /* AkThemes::JsValues() */
  bool system_apps = true;   /* themes_system_apps */
  /* Themes r2 (contract r2 4.1) */
  bool folder_menu = false;  /* folderMenu: the folder Options rows */
  bool theme_tabs = false;   /* tabsIconsOn || tabsGroup: the theme draws the tabs */
  std::string layout_js;     /* ThemeLayout::Js(): "null" or the object of 4.2 */
  long long theme_mtime = 0; /* the active .ztheme's mtime at Reload (D34) */
};
void Install();
void Tick();
bool Active();                                   /* any thread */
std::shared_ptr<const Snapshot> Current();       /* null when not active; any thread */
const AkThemes::Theme *Loaded();                 /* UI thread only; null when not active */
bool HomeThemed();                               /* the theme went into the Home start now running */
void SetEnabled(bool on);                        /* UI thread */
void Use(const std::string &name);               /* UI thread */
void RequestReload();                            /* any thread */
void RequestRebuild();                           /* any thread: rebuild Aniketos, backup first */
void RequestImport();                            /* any thread: ZhiThemes import again */
cJSON *StatusJson();                             /* UI thread, for the bridge */
std::string ThemesRoot();                        /* "/user/data/AniketosHEN/themes" */

/* Themes r2 (contract r2 4.3, 4.4): what the theme scripts measured. Any
   thread (the console log hook). `detail` as the event sends it; a new app
   start drops the boxes measured before. */
void NoteLayout(const std::string &app, const std::string &detail, bool new_start);
void NoteRow(const std::string &detail);
/* {measured, theme, theme_mtime, at, boxes: {id: [x,y,w,h]}, row: {game, media},
   tiles: {space, stock_bg, spaces: {...}}} (round 4: tiles); any thread */
cJSON *LayoutJson();
/* Themes r4: the Home script's |tile, |focus and |home lines (any thread). */
void NoteRowEvent(const std::string &event, const std::string &detail);
/* The custom tab ids Home's own script went in with, as the themed Home
   running now reported them; false when none reported (Themes off, or no
   report yet), then the saved tabs are all there is. Any thread. */
bool HomeTabsDrawn(std::vector<std::string> *ids);

/* Additions for the Shell Menu (UI thread). */
const std::vector<std::string> &Names();         /* the themes in the folder, cached */
std::string ActiveName();                        /* the theme in use, "" when none */
std::string StatusText();                        /* the status row: off, rescue, ... */
}
