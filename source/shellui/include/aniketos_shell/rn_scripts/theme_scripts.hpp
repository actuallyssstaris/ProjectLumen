#pragma once
/* The theme page scripts, each a plain ASCII ES5 source (see themes contract). */
namespace ThemeScripts {
const char *Runtime(); /* ws-home: rn_scripts/themes/theme_home_scripts.cpp */
const char *Home();    /* ws-home */
const char *Apps();    /* ws-apps: rn_scripts/themes/theme_apps_scripts.cpp */
}
