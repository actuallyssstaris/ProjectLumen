/* Themes: the theme runtime and the Home theme modules, page scripts that
   theme_injection.cpp evaluates before a themed app's bundle (themes
   contract, sections 4.4-4.6; round 2, 8.2). The sources are in the .inc
   files; the Home modules are one script, in this order: the Home look,
   tiles (pictures, order, every title), folders, the top bar. The order
   matters: the tiles module wraps the app list first, so the folders see
   the ordered list with the pictures in it. Each module is its own
   literal (a C++ string literal stays under 64 KiB); they are joined once. */
#include "aniketos_shell/rn_scripts/theme_scripts.hpp"

#include <string>

namespace {
const char kRuntime[] =
#include "theme_runtime_js.inc"
    ;
const char kHome[] =
#include "theme_home_js.inc"
    ;
const char kTiles[] =
#include "theme_tiles_js.inc"
    ;
const char kFolders[] =
#include "theme_folders_js.inc"
    ;
const char kBar[] =
#include "theme_bar_js.inc"
    ;
} // namespace

namespace ThemeScripts {
const char *Runtime() { return kRuntime; }
const char *Home() {
  /* built on the first call; a function-local static starts once */
  static const std::string joined =
      std::string(kHome) + "\n" + kTiles + "\n" + kFolders + "\n" + kBar;
  return joined.c_str();
}
} // namespace ThemeScripts
