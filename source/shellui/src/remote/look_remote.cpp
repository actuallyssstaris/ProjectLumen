/* Remote ops for the web page's console hero (util api/look.cpp): what Home
 * looks like now (the video or picture behind it, the particles) and the
 * signed-in account (name, picture, the Shell Menu's avatar choices). UI
 * thread: they read g_settings and the Home background's own state. Paths
 * are as ShellUI sees them; util maps and checks them before reading.
 * Identity (names) leaves only through "account.get", which util serves
 * behind the same approval as /console/identity. */
#include "remote_internal.hpp"

#include "account_activator.h"
#include "aniketos_shell/core/embedded_assets.hpp"
#include "aniketos_shell/hardware/telemetry.hpp"
#include "aniketos_shell/home/home_particles.hpp"
#include "aniketos_shell/home/home_video.hpp"
#include "aniketos_shell/home/particle_sim.hpp"
#include "aniketos_shell/shell_menu/shell_menu.hpp"
#include "aniketos_shell/system_ui/account_avatar.hpp"
#include "aniketos_theme/clock/shell_clock.hpp"
#include "aniketos_theme/custom_font.hpp"
#include "aniketos_theme/customization.hpp"
#include "aniketos_ui/small_file.hpp"
#include "onion_cjson.hpp"
#include "shellui_types.hpp"

#include <cstdio>
#include <ctime>
#include <string>
#include <vector>

namespace RemoteBridge::detail {
namespace {

bool look_op(const std::string &, std::string &result, std::string &) {
  cJSON *out = cJSON_CreateObject();
  bool video = false;
  const std::string file = HomeVideo::Shown(&video);
  cJSON *background = cJSON_AddObjectToObject(out, "background");
  cJSON_AddStringToObject(background, "kind",
                          file.empty() ? "none" : video ? "video" : "picture");
  cJSON_AddStringToObject(background, "path", file.c_str());

  cJSON *particles = cJSON_AddObjectToObject(out, "particles");
  const int style = HomeParticles::Style();
  cJSON_AddBoolToObject(particles, "enabled",
                        AniketosTheme::CustomizationOn() &&
                            g_settings.home_particles_enabled);
  cJSON_AddNumberToObject(particles, "style", style);
  cJSON_AddStringToObject(particles, "key",
                          style > 0 ? ParticleSim::PresetAt(style - 1).key
                                    : "pictures");
  cJSON_AddNumberToObject(particles, "count", HomeParticles::Count());
  cJSON_AddNumberToObject(particles, "hue", g_settings.home_particles_hue);
  cJSON_AddNumberToObject(particles, "speed", g_settings.home_particles_speed);
  cJSON *colors = cJSON_AddArrayToObject(particles, "colors");
  if (style > 0)
    for (const ParticleSim::Layer &layer : ParticleSim::PresetAt(style - 1).layers)
      for (uint32_t rgb : layer.colors) {
        if (layer.share <= 0 || !rgb)
          break;
        char hex[8];
        std::snprintf(hex, sizeof(hex), "#%06x",
                      ParticleSim::ShiftHue(rgb, g_settings.home_particles_hue) &
                          0xffffffu);
        cJSON_AddItemToArray(colors, cJSON_CreateString(hex));
      }
  /* the whole style, for the page's own copy of the simulation */
  if (style > 0)
    cJSON_AddRawToObject(particles, "preset",
                         ParticleSim::PresetJson(ParticleSim::PresetAt(style - 1)).c_str());
  cJSON *textures = cJSON_AddArrayToObject(particles, "textures");
  for (const std::string &path : HomeParticles::Textures(style))
    cJSON_AddItemToArray(textures, cJSON_CreateString(path.c_str()));
  /* Themes r4: the clock as the console shows it (the system's 12/24-hour
     format; our own clock's settings, drawn in the stock clock's place) and
     whether our icon is in the top bar, for the editor's Console look */
  cJSON *clock = cJSON_AddObjectToObject(out, "clock");
  cJSON_AddBoolToObject(clock, "twelve_hour", ShellClock::SystemTwelveHour());
  /* ShellUI's local time is the console's (util's libc has no zone); its
     tm_gmtoff stays 0, so the offset is the local fields read as UTC */
  const time_t now = time(nullptr);
  struct tm local {};
  if (localtime_r(&now, &local))
    cJSON_AddNumberToObject(clock, "utc_offset",
                            static_cast<double>((timegm(&local) - now) / 60));
  cJSON *hen = cJSON_Parse(ShellClock::ScriptConfig().c_str());
  cJSON_AddBoolToObject(clock, "hen_clock",
                        cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(hen, "on")));
  if (cJSON_IsObject(hen))
    cJSON_AddItemToObject(clock, "hen", hen);
  else
    cJSON_Delete(hen);
  cJSON_AddBoolToObject(out, "hen_icon", *AniketosIconPath() != '\0');
  /* round 5 (r5-home API 5): the font the console's text is drawn with now */
  const std::string font = AniketosTheme::CustomFont::InEffect();
  cJSON *font_o = cJSON_AddObjectToObject(out, "font");
  cJSON_AddBoolToObject(font_o, "custom", !font.empty());
  cJSON_AddStringToObject(font_o, "file", AniketosUI::FileName(font).c_str());
  result = onion_cjson::print_owned(out);
  return true;
}

bool account_op(const std::string &, std::string &result, std::string &) {
  cJSON *out = cJSON_CreateObject();
  int user = -1;
  char name[100] = {};
  if (sceUserServiceGetForegroundUser(&user) != 0 || user <= 0 ||
      sceUserServiceGetUserName(user, name, sizeof(name)) != 0)
    name[0] = '\0';
  cJSON_AddStringToObject(out, "name", name);
  const AniketosShell::Telemetry::Snapshot s =
      AniketosShell::Telemetry::GetSnapshot();
  cJSON_AddStringToObject(out, "system_name",
                          s.system_name_valid ? s.system_name.c_str() : "");
  const std::string chosen = AccountAvatar::ChosenFile();
  const std::string system = AccountAvatar::SystemPicture();
  cJSON_AddStringToObject(out, "avatar", chosen.empty() ? system.c_str() : chosen.c_str());
  cJSON_AddStringToObject(out, "system_avatar", system.c_str());
  cJSON_AddBoolToObject(out, "custom", !chosen.empty());
  result = onion_cjson::print_owned(out);
  return true;
}

/* The Shell Menu avatar row's choices (the avatars folder, by name) and
   the system's own picture, for "PS5 default". */
bool avatars_op(const std::string &, std::string &result, std::string &) {
  cJSON *out = cJSON_CreateObject();
  cJSON_AddStringToObject(out, "chosen", AccountAvatar::ChosenFile().c_str());
  cJSON_AddStringToObject(out, "system", AccountAvatar::SystemPicture().c_str());
  cJSON *files = cJSON_AddArrayToObject(out, "files");
  for (const std::string &path : AccountAvatar::Files(true))
    cJSON_AddItemToArray(files, cJSON_CreateString(path.c_str()));
  result = onion_cjson::print_owned(out);
  return true;
}

/* {"name": "<file name>" | "", "trusted": bool}: "" = the PS5's own picture. */
bool set_avatar_op(const std::string &args_json, std::string &result,
                   std::string &error_code) {
  onion_cjson::Root args(args_json);
  const cJSON *name = cJSON_GetObjectItemCaseSensitive(args.get(), "name");
  if (!cJSON_IsString(name)) {
    error_code = "bad_request";
    return false;
  }
  std::string file;
  if (name->valuestring[0]) {
    for (const std::string &path : AccountAvatar::Files(true))
      if (AniketosUI::FileName(path) == name->valuestring)
        file = path;
    if (file.empty()) {
      error_code = "not_found";
      return false;
    }
  }
  if (!AniketosShell::ShellMenu::RemoteAccountAvatar(
          file, cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(args.get(), "trusted")),
          error_code))
    return false;
  remote_emit("changed", "{\"domain\":\"shellmenu\",\"page\":\"home_profile\"}");
  result = "{}";
  return true; /* the `account` event follows from look_remote_tick */
}

/* What the page shows changed: the ops' answers, cheaply compared. */
std::string look_signature() {
  bool video = false;
  const std::string file = HomeVideo::Shown(&video);
  char numbers[96];
  std::snprintf(numbers, sizeof(numbers), "|%d|%d|%d|%d|%d|%d|%d", video ? 1 : 0,
                AniketosTheme::CustomizationOn() && g_settings.home_particles_enabled,
                HomeParticles::Style(), HomeParticles::Count(),
                g_settings.home_particles_hue, g_settings.home_particles_speed,
                AniketosTheme::CustomizationOn() ? 1 : 0);
  return file + numbers + "|" + AniketosTheme::CustomFont::InEffect();
}

std::string account_signature() {
  int user = -1;
  (void)sceUserServiceGetForegroundUser(&user);
  return std::to_string(user) + "|" + AccountAvatar::ChosenFile();
}

struct Watch {
  int frames = 0;
  std::string look, account;
};
Watch watch;

} // namespace

void look_register() {
  remote_register("look.get", look_op, true);
  remote_register("account.get", account_op, true);
  remote_register("account.avatars", avatars_op, true);
  remote_register("account.set_avatar", set_avatar_op, true);
}

void look_remote_tick() {
  if (++watch.frames % 30 != 0) /* twice a second, like the Home background */
    return;
  std::string look = look_signature(), account = account_signature();
  if (watch.frames > 30 && look != watch.look)
    remote_emit("look", "{}");
  if (watch.frames > 30 && account != watch.account)
    remote_emit("account", "{}");
  watch.look = std::move(look);
  watch.account = std::move(account);
}

} // namespace RemoteBridge::detail
