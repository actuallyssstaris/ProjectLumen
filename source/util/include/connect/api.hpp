/* Remote control API (/api/v1, docs/remote-api.md): one register function
   per domain, each adds its routes with web::route. The server calls
   web::register_api_routes() (connect/http.hpp), which calls them all. */
#pragma once

namespace web::api {

void register_health();
void register_auth();      /* /session */
void register_devices();
void register_console();   /* /console, identity + TV approval */
void register_payloads();  /* /payloads incl. upload */
void register_catalog();   /* /catalog */
void register_update();    /* /update (HEN update check/download) */
void register_launcher();  /* /launcher (Y2JB launcher setup) */
void register_cheats();    /* /cheats/sync */
void register_plugins();   /* /plugins, /sprx */
void register_toolbox();   /* /toolbox */
void register_shellmenu(); /* /shellmenu */
void register_logs();      /* /logs */
void register_system();    /* /system/power */
void register_apps();      /* /apps: installed titles, launch, close */
void register_packages();  /* /packages: .pkg list, upload, install, download */
void register_images();    /* /images: ShadowMountPlus game images */
void register_trophies();  /* /trophies: trophy sets, icons, unlock, lock */
void register_sysicons();  /* /system/font, /system/icons: the console's own icons */
void register_look();      /* /console/look, /console/account: the console hero */
void register_consoles();  /* /consoles: this console and the others on the LAN (mDNS) */
void register_presence();  /* /presence: the running game for Discord Rich Presence */
void register_saves();     /* /saves: save games, backups as zips, restore */
void register_files();     /* /files: the web file manager */
void register_memdbg();    /* /memdbg: the Memory Debugger (source/memdbg) */
/* Themes: /themes, ZhiThemes by Zhi - modified for AniketosHEN (themes*.cpp) */
void register_themes();

} // namespace web::api
