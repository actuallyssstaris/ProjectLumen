/* Themes: the apps page script (game hub, Media hub, Library, Settings,
   Trophies and the Options menu), evaluated as aniketos-theme-apps.js in
   every themed app after the theme runtime (see the themes contract, 4.4).
   The source and its licence header are in theme_apps_js.inc. */
#include "aniketos_shell/rn_scripts/theme_scripts.hpp"

namespace ThemeScripts {
namespace {
const char kAppsScript[] =
#include "theme_apps_js.inc"
    ;
} // namespace

const char *Apps() { return kAppsScript; }
} // namespace ThemeScripts
