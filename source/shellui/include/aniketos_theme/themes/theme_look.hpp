#pragma once
/* Themes: ThemeLook puts the active theme's native values onto our own
   features (background, particles, avatar, font, panels, focus colour,
   clock text) as an in-memory overlay that is never saved. See the themes
   contract, section 4.2, and docs/themes.md. */
#include "aniketos_themes/ztheme.hpp"
#include <onion/settings.hpp>
#include <cstdint>
#include <string>

namespace ThemeLook {
/* UI thread. Writes the theme's kNative values onto the owned fields of
   g_settings (the user's values are kept aside first) and refreshes the
   features through the same calls the Shell Menu uses. */
void Apply(const AkThemes::Theme &theme, const std::string &theme_dir);
/* UI thread. Owned fields back to the user's values, features refreshed. */
void Clear();
bool Active();
/* SaveSettings: the user's values of the owned fields go to disk, never the theme's. */
void FilterForSave(onion::Settings *out);
/* After LoadSettings replaced g_settings: take it as the user's values, re-apply. */
void OnSettingsLoaded();
/* The Aniketos theme from the user's settings (themeName 'Aniketos'). */
void BuildFromSettings(const onion::Settings &user, AkThemes::Theme *out);
/* Values our settings cannot hold. */
struct Extras {
  std::string avatar_crop;       /* "x,y,side" or "" */
  std::string font_bold, font_italic, font_bold_italic; /* full ShellUI paths or "" */
  std::string font_missing;      /* "same" | ... (Zhi's choices) */
  std::string particles_image;   /* full path or "" */
  double particles_scale = 1, particles_size = 6, particles_opacity = 0.7;
  uint32_t particles_color = 0xffffff;
  bool hide_focus = false, hide_glow = false;
  bool glow_on = false; uint8_t glow_r = 0, glow_g = 0, glow_b = 0; double glow_alpha = 0.5;
  double focus_line_alpha = 1;
  /* additions to the contract's list (ws-native): */
  bool clock_rainbow = false;     /* aniketos_clockRainbow */
  bool particles_folder = false;  /* aniketos_particlesFolder: our pictures folder */
  /* Themes r2 (contract r2 8.1): the focus frame's shape; 0 = stock */
  double focus_thickness = 0, focus_gap = 0, focus_corners = 0, focus_intensity = 1;
  bool focus_animated = true;
};
const Extras &Current(); /* defaults when not Active() */
/* Changes at every Apply and Clear: features that build from Extras
   (particles, font styles) rebuild when it moves. */
int Revision();
} // namespace ThemeLook
