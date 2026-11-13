#pragma once
/* Themes r2: the personal Home layout (folders, game order, covers) as the
   Home theme script sees it, and the folder rows of the tile Options menu.
   Contract r2, 4.1, 4.2 and 8.3. */
#include "aniketos_themes/ztheme.hpp"
#include <string>
#include <vector>
namespace ThemeLayout {
/* Any thread. Reads layout.json and the covers folder; the ASCII object of
   contract r2 4.2. */
std::string Js(const AkThemes::Theme &theme);

/* One of our rows in a game's Options menu. */
struct Row {
  const char *id;    /* MENU_ID_ANIKETOS_FOLDER_* */
  std::string label; /* with the mark */
  const char *uri;   /* OnionHEN?ThemeFolder* */
};
/* UI thread: the folder rows for a game tile (title_id) while Themes are
   on and the theme has folderMenu (game_options_menu.cpp adds them). A
   folder tile's own rows (Rename, Delete) come from the Home theme script,
   which tells us the folder first (ThemeActions::MenuFolder). */
std::vector<Row> FolderRows(const std::string &title_id);
/* UI thread: a press on one of the rows (BootUri -> GameOptionsMenu). False:
   the uri is not ours. */
bool HandleFolderRow(const std::string &uri, const std::string &title_id);
/* UI thread, each frame: the folder dialogs and the waiting power action. */
void Tick();
}
