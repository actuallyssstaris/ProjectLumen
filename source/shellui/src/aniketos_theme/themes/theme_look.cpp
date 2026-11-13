/* Themes: ThemeLook, the active theme's native values on our own features
   (see theme_look.hpp and the themes contract, 4.2). The mapping itself is
   look_map.cpp; this file keeps the user's values aside and refreshes the
   features the way the Shell Menu does. All of it runs on the UI thread. */

#include "aniketos_theme/themes/theme_look.hpp"

#include "aniketos_shell/home/home_video.hpp"
#include "aniketos_shell/system_ui/account_avatar.hpp"
#include "aniketos_theme/clock/shell_clock.hpp"
#include "aniketos_theme/custom_font.hpp"
#include "aniketos_theme/icon_color.hpp"
#include "aniketos_theme/theme_config.hpp"
#include "aniketos_theme/theme_manager.hpp"
#include "aniketos_theme/themes/look_map.hpp"

#include <onion/distribution.h>
#include <onion/log.h>

#include <algorithm>
#include <unistd.h>

extern onion::Settings g_settings;

namespace ThemeLook {
namespace {

struct State {
  bool active = false;
  onion::Settings user;    /* the user's values of the owned fields */
  onion::Settings applied; /* g_settings as Apply left it */
  AkThemes::Theme theme;   /* applied last, for OnSettingsLoaded */
  std::string dir;
  Extras extras;
  int revision = 0;
};
State look;
const Extras kDefaults;

Map::Roots roots_for(const AkThemes::Theme &theme, const std::string &dir) {
  Map::Roots roots;
  const size_t slash = dir.find_last_of('/');
  roots.themes = slash == std::string::npos ? dir : dir.substr(0, slash);
  roots.name = !theme.name.empty() ? theme.name
               : slash == std::string::npos ? dir
                                            : dir.substr(slash + 1);
  roots.data = ONION_DIST_USER_DATA_ROOT;
  return roots;
}

/* What the Shell Menu calls when these rows change (option_change.inc,
   reapply_customization()). */
void refresh(const onion::Settings &before) {
  const onion::Settings &now = g_settings;
  if (AniketosTheme::ConfigFromSettings(now).enabled)
    AniketosTheme::RequestApply();
  else
    AniketosTheme::RequestRestore();
  ShellClock::RequestRefresh();
  AniketosTheme::IconColor::RequestApply();
  if (before.home_video_enabled != now.home_video_enabled ||
      before.home_video_path != now.home_video_path ||
      before.home_video_sound != now.home_video_sound ||
      before.home_video_volume != now.home_video_volume)
    HomeVideo::Restart();
  if (before.home_image_enabled != now.home_image_enabled ||
      before.home_image_path != now.home_image_path)
    HomeVideo::RestartImage();
  AccountAvatar::Refresh();
  ++look.revision;
}

/* The theme onto g_settings, from the user's values. With `quiet`, a result
   equal to what is already on screen refreshes nothing (integrate: the Shell
   Menu reloads config.ini each time it opens, and every refresh rebuilt the
   particles and avatar). */
void map_onto_settings(const AkThemes::Theme &theme, const std::string &dir,
                       bool quiet = false) {
  const onion::Settings before = g_settings;
  onion::Settings next = g_settings;
  Map::CopyOwned(look.user, &next);
  Extras extras;
  std::vector<std::string> notes;
  Map::ApplyTheme(theme, roots_for(theme, dir), &next, &extras, &notes);
  Map::CopyOwned(next, &g_settings);
  const bool unchanged = quiet && Map::OwnedEqual(g_settings, look.applied);
  look.applied = g_settings;
  look.extras = extras;
  if (unchanged)
    return;
  for (const std::string &note : notes)
    LOG_WARN("[THEMES] %s: %s", theme.name.c_str(), note.c_str());
  LOG_INFO("[THEMES] look of '%s' on: video=%d picture=%d particles=%d/%d "
           "avatar=%d font=%d background=%d panels=%d icons=%d outline=%d "
           "clock=%d",
           theme.name.c_str(), g_settings.home_video_enabled ? 1 : 0,
           g_settings.home_image_enabled ? 1 : 0,
           g_settings.home_particles_enabled ? 1 : 0,
           g_settings.home_particles_style,
           g_settings.account_avatar_enabled ? 1 : 0,
           g_settings.custom_font_enabled ? 1 : 0,
           g_settings.shell_background_enabled ? 1 : 0,
           g_settings.shell_ui_panels_enabled ? 1 : 0,
           g_settings.system_icon_color_enabled ? 1 : 0,
           g_settings.shell_tiles_outline_enabled ? 1 : 0,
           g_settings.shell_clock_enabled ? 1 : 0);
  refresh(before);
}

/* Changes the user made meanwhile become the user's values. */
void take_user_changes() {
  Map::MergeUserChanges(g_settings, look.applied, &look.user);
  look.applied = g_settings;
}

} // namespace

void Apply(const AkThemes::Theme &theme, const std::string &theme_dir) {
  if (look.active)
    take_user_changes();
  else
    look.user = g_settings;
  look.active = true;
  look.theme = theme;
  look.dir = theme_dir;
  map_onto_settings(theme, theme_dir);
}

void Clear() {
  if (!look.active)
    return;
  take_user_changes();
  const onion::Settings before = g_settings;
  Map::CopyOwned(look.user, &g_settings);
  look.active = false;
  look.extras = Extras{};
  look.theme = AkThemes::Theme{};
  LOG_INFO("[THEMES] look back to the user's settings");
  refresh(before);
}

bool Active() { return look.active; }

void FilterForSave(onion::Settings *out) {
  if (!look.active || !out)
    return;
  take_user_changes();
  Map::CopyOwned(look.user, out);
}

void OnSettingsLoaded() {
  if (!look.active)
    return;
  look.user = g_settings;
  map_onto_settings(look.theme, look.dir, true);
}

void BuildFromSettings(const onion::Settings &user, AkThemes::Theme *out) {
  if (!out)
    return;
  onion::Settings u = user;
  /* never the theme's own values as the user's */
  if (look.active && &user == &g_settings)
    FilterForSave(&u);
  const auto first_or = [](const std::string &chosen,
                           const std::vector<std::string> &found) {
    if (!chosen.empty() && access(chosen.c_str(), F_OK) == 0)
      return chosen;
    return found.empty() ? std::string() : found.front();
  };
  Map::BuildHints hints;
  hints.user_root = ONION_DIST_USER_DATA_ROOT;
  hints.data_root = ONION_DIST_DATA_ROOT;
  hints.twelve_hour = ShellClock::SystemTwelveHour();
  hints.date_order = ShellClock::SystemDateOrder();
  /* the clock's own rule for a "system" separator (clock_format.cpp
     date_separator) */
  hints.date_separator = u.shell_clock_month_style != 0 ? 4
                         : (u.shell_clock_date_order == 0 ? hints.date_order
                                                          : u.shell_clock_date_order) == 2
                             ? 1
                             : 2;
  hints.video = first_or(u.home_video_path, HomeVideo::Videos());
  hints.image = first_or(u.home_image_path, HomeVideo::Images());
  hints.avatar = first_or(u.account_avatar_path, AccountAvatar::Files());
  hints.font = first_or(u.custom_font_path,
                        AniketosTheme::CustomFont::Files(true));
  std::vector<std::string> notes;
  Map::BuildTheme(u, hints, out, &notes);
  for (const std::string &note : notes)
    LOG_WARN("[THEMES] Aniketos theme: %s", note.c_str());
  LOG_INFO("[THEMES] Aniketos theme built from the settings (%zu notes)",
           notes.size());
}

const Extras &Current() { return look.active ? look.extras : kDefaults; }

int Revision() { return look.revision; }

} // namespace ThemeLook
