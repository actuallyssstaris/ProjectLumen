#pragma once
/* Themes r2: what the theme page scripts ask ShellUI to do
   (ANIKETOS:theme|<event>|<detail>, contract r2 4.3). */
#include <string>
namespace ThemeActions {
/* Any thread (the console log hook): power and folder events are stored;
   false: not an event of ours (the caller logs it once as unknown). */
bool Handle(const std::string &tag, const std::string &event, const std::string &detail);
/* Any thread: rest | restart | off, run on the UI thread 0.4 s later.
   Log-only unless /data/AniketosHEN/themes_power_on exists. */
void Power(const std::string &what);
/* UI thread: the waiting power action (ThemeLayout::Tick calls it). */
void Tick();
/* The folder the Home theme script reports open ("" when none). Any thread. */
std::string OpenFolder();
/* The folder tile whose Options menu the script built in the last 30 s:
   its index in layout.json and its name (non-ASCII as '?'). */
bool MenuFolder(int *index, std::string *ascii_name);
/* What the script said about `title` when the Home asked for its Options
   menu in the last 30 s: its space and the open folder it is shown in
   (index, -1 when none). */
bool MenuGame(const std::string &title, std::string *space, int *folder);
}
