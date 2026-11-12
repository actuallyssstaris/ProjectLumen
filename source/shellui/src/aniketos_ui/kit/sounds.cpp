/* Kabuki kit sounds. Adapted from Kabuki
 * (https://github.com/stupiditytries/kabuki-ps5, src/shellui/native-worker.inc),
 * Copyright (C) stupiditytries, GPL-3.0-or-later.
 *
 * Kabuki found that SystemSound's filter drops most sound types asked for from
 * outside (only the edge bump and "decide" were heard, 13.20), so each sound
 * is the console's own sound file (snd_*) from the UI3 resources, played as a
 * PUI SoundAsset; then its script (psfx_*) forced past the filter; then the
 * system sound type. */
#include "aniketos_ui/kit/sounds.hpp"

#include "aniketos_ui/kit/mono_util.hpp"
#include "aniketos_ui/mono_reflect.hpp"
#include "hooked_funcs.hpp"
#include "shellui_types.hpp"

#include <onion/log.h>

namespace AniketosUI::Kit {
namespace {

constexpr int kSounds = int(Sound::Slider) + 1;
constexpr const char *kPrefix = "aniketos_kit";

struct Route {
  const char *file;   /* snd_* (the script is psfx_* with the same rest) */
  const char *system; /* SystemSoundType member */
};
constexpr Route kRoutes[kSounds] = {
    {"snd_focus_move", "OptionMenuCursorMove"},
    {"snd_enter", "ButtonDecideNormally"},
    {"snd_cancel", "CancelBackByShortcutKey"},
    {"snd_open_control_center", "MenuOpenType1"},
    {"snd_close_control_center", "CancelBackByShortcutKey"},
    {"snd_open_option_menu", "OptionMenuOpen"},
    {"snd_close_option_menu", "OptionMenuClose"},
    {"snd_switch_on", "SwitchOn"},
    {"snd_switch_off", "SwitchOff"},
    {"snd_slider_level_meter", "Slider"},
};

struct State {
  bool bound = false, registered = false;
  MonoClass *asset_class = nullptr;
  MonoMethod *asset_ctor = nullptr, *asset_play = nullptr;
  MonoMethod *register_rco = nullptr, *unregister_rco = nullptr;
  MonoMethod *app_instance = nullptr, *app_sound = nullptr;
  MonoMethod *play_script = nullptr, *play_type = nullptr;
  MonoClass *type_enum = nullptr;
  uint32_t assets[kSounds] = {};
  bool asset_tried[kSounds] = {}, script_off[kSounds] = {}, type_off[kSounds] = {};
};
State s;

void bind() {
  if (s.bound)
    return;
  s.bound = true;
  MonoImage *pui = getDLLimage("Sce.PlayStation.PUI.dll");
  if (!pui)
    return;
  s.asset_class = mono_class_from_name(pui, "Sce.PlayStation.PUI", "SoundAsset");
  s.asset_ctor = Exact(s.asset_class, ".ctor", {"System.String"});
  s.asset_play = Exact(s.asset_class, "Play", {});
  MonoClass *loader = mono_class_from_name(pui, "Sce.PlayStation.PUI", "CxmlLoader");
  s.register_rco = Exact(loader, "RegisterResourceFileFromSystemExVshAsset",
                         {"System.String", "System.String"});
  s.unregister_rco = Exact(loader, "UnregisterResourceFile", {"System.String"});
  MonoClass *app = mono_class_from_name(pui, "Sce.PlayStation.PUI", "Application");
  s.app_instance = Exact(app, "get_Instance", {});
  s.app_sound = Exact(app, "get_SystemSound", {});
  MonoClass *system = mono_class_from_name(pui, "Sce.PlayStation.PUI", "SystemSound");
  s.play_script = Exact(system, "Play", {"System.String", "System.Boolean"});
  /* the second parameter is the nested VibrationConfig (null here) */
  s.play_type = Exact(app, "PlaySystemSound",
                      {"Sce.PlayStation.PUI.SystemSoundType", nullptr});
  s.type_enum = mono_class_from_name(pui, "Sce.PlayStation.PUI", "SystemSoundType");
  LOG_INFO("[KIT] sounds asset=%d rco=%d script=%d type=%d",
           s.asset_play ? 1 : 0, s.register_rco ? 1 : 0, s.play_script ? 1 : 0,
           s.play_type ? 1 : 0);
}

/* Our own in-memory registration of the UI3 resources: under ShellUI's "ui3"
   prefix Kabuki's sound ids were not found. Nothing on disk changes. */
void register_resources() {
  if (s.registered || !s.register_rco)
    return;
  s.registered = true;
  ManagedText prefix(kPrefix), file("Sce.PlayStation.PUI_UI3.rco");
  void *args[] = {prefix.Get(), file.Get()};
  if (!prefix.Get() || !file.Get() || !Try(s.register_rco, nullptr, args)) {
    s.register_rco = nullptr; /* the "ui3" prefix is still tried */
    LOG_WARN("[KIT] sounds: own resource registration failed");
  }
}

uint32_t asset_for(int index) {
  if (s.asset_tried[index])
    return s.assets[index];
  s.asset_tried[index] = true;
  if (!s.asset_class || !s.asset_ctor || !s.asset_play)
    return 0;
  register_resources();
  for (const char *prefix : {"cxml://aniketos_kit/", "cxml://ui3/"}) {
    ManagedText uri((std::string(prefix) + kRoutes[index].file).c_str());
    MonoObject *asset = mono_object_new(mono_domain_get(), s.asset_class);
    if (!asset || !uri.Get())
      return 0;
    const uint32_t pin = mono_gchandle_new(asset, 1);
    void *args[] = {uri.Get()};
    if (Try(s.asset_ctor, asset, args)) {
      s.assets[index] = pin;
      return pin;
    }
    mono_gchandle_free(pin);
  }
  LOG_WARN("[KIT] sound %s: no asset", kRoutes[index].file);
  return 0;
}

MonoObject *application() {
  MonoObject *app = nullptr;
  return s.app_instance && Try(s.app_instance, nullptr, nullptr, &app) ? app
                                                                        : nullptr;
}

} // namespace

void PlaySound(Sound sound) {
  const int index = int(sound);
  if (index < 0 || index >= kSounds || !g_settings.vsh_menu_sounds)
    return;
  bind();
  if (const uint32_t asset = asset_for(index)) {
    if (Try(s.asset_play, mono_gchandle_get_target(asset), nullptr))
      return;
    mono_gchandle_free(asset);
    s.assets[index] = 0;
  }
  MonoObject *app = application();
  if (!app)
    return;
  if (!s.script_off[index] && s.play_script && s.app_sound) {
    MonoObject *system = nullptr;
    const std::string script =
        std::string("psfx_") + (kRoutes[index].file + 4);
    ManagedText name(script.c_str());
    int32_t force = 1;
    void *args[] = {name.Get(), &force};
    if (Try(s.app_sound, app, nullptr, &system) && system && name.Get() &&
        Try(s.play_script, system, args))
      return;
    s.script_off[index] = true;
  }
  int32_t type = -1;
  if (!s.type_off[index] && s.play_type &&
      AniketosUI::Reflect::EnumValue(s.type_enum, kRoutes[index].system, &type)) {
    void *args[] = {&type, nullptr};
    if (Try(s.play_type, app, args))
      return;
  }
  s.type_off[index] = true;
}

void ReleaseSounds() {
  for (int i = 0; i < kSounds; ++i) {
    if (s.assets[i])
      mono_gchandle_free(s.assets[i]);
    s.assets[i] = 0;
    s.asset_tried[i] = s.script_off[i] = s.type_off[i] = false;
  }
  if (s.registered && s.unregister_rco && s.register_rco) {
    ManagedText prefix(kPrefix);
    void *args[] = {prefix.Get()};
    if (prefix.Get())
      Try(s.unregister_rco, nullptr, args);
  }
  s.registered = false;
}

} // namespace AniketosUI::Kit
