#include "aniketos_shell/core/shell_features.hpp"

#include "aniketos_shell/controller/controller_manager.hpp"
#include "aniketos_shell/controller/ds4_source.hpp"
#include "aniketos_shell/core/host_scene.hpp"
#include "aniketos_shell/core/menu_host.hpp"
#include "aniketos_shell/games/sprx_game_menu.hpp"
#include "aniketos_shell/games/trophy_tools.hpp"
#include "aniketos_shell/hardware/pad_speaker.hpp"
#include "aniketos_shell/hardware/telemetry.hpp"
#include "aniketos_shell/home/control_center_entry.hpp"
#include "aniketos_shell/home/hen_menu.hpp"
#include "aniketos_shell/home/home_particles.hpp"
#include "aniketos_shell/home/home_tabs.hpp"
#include "aniketos_shell/home/home_tabs_store.hpp"
#include "aniketos_shell/home/home_video.hpp"
#include "aniketos_shell/home/web_tiles.hpp"
#include "aniketos_shell/input/kbm_capture.hpp"
#include "aniketos_shell/input/mouse_control.hpp"
#include "aniketos_shell/input/osk_glyphs.hpp"
#include "aniketos_shell/input/pad_reader.hpp"
#include "aniketos_shell/rn_scripts/rn_reload.hpp"
#include "aniketos_shell/rn_scripts/script_injector.hpp"
#include "aniketos_shell/system_ui/account_avatar.hpp"
#include "aniketos_shell/system_ui/devkit_overlay.hpp"
#include "aniketos_shell/system_ui/game_icons.hpp"
#include "aniketos_shell/system_ui/migration_notice.hpp"
#include "aniketos_shell/system_ui/pin_lock.hpp"
#include "aniketos_shell/system_ui/popup_menu.hpp"
#include "aniketos_shell/toolbox/kbm_toolbox.hpp"
#include "payload_center.hpp"
#include "connect_page.hpp"
#include "aniketos_shell/toolbox/bt_audio_page.hpp"
#include "aniketos_shell/toolbox/monitor_page.hpp"
#include "aniketos_shell/toolbox/network_page.hpp"
#include "aniketos_shell/toolbox/apps_page.hpp"
#include "update_card.hpp"
#include "remote/remote_bridge.hpp"
#include "aniketos_theme/clock/shell_clock.hpp"
#include "aniketos_theme/custom_font.hpp"
#include "aniketos_theme/icon_color.hpp"
#include "aniketos_theme/panel_tint.hpp"
#include "aniketos_theme/theme_manager.hpp"
#include "aniketos_theme/themes/theme_state.hpp" /* Themes */
#include "aniketos_theme/tiles/home_tiles.hpp"
#include "aniketos_theme/toggle_styles.hpp"
#include "x5guard/diag_tick.hpp"
#include "x5guard/psn_shield.hpp"

#include <onion/log.h>


namespace ShellFeatures {

void Install(MonoImage *react_pui, MonoImage *pui) {
  /* Shell appearance features controlled from the Shell Menu. Each resolves
     its managed types by name and stays disabled on its own if they are not
     there; none of them is required for the Toolbox. */
  AniketosTheme::HomeTiles::Install(react_pui, pui);
  AniketosTheme::PanelTint::Install(pui);
  AniketosTheme::IconColor::Install(pui);
  AniketosTheme::ToggleStyles::Install(pui);
  ShellClock::Install(pui);
  SystemDialogs::Install(pui);
  ControlCenterEntry::Install(react_pui);
  HomeTabs::Install(pui);
  HomeTabsStore::Install();
  OskGlyphs::Install();
  ScriptInjector::Install(react_pui);
  AccountAvatar::Install(pui);
  DevkitOverlay::Install();
  AniketosTheme::CustomFont::Install();
  /* Themes: after the script injector, the avatar and the font it drives */
  ThemeState::Install();
}

void StartWorkers() {
  /* Workers live outside PUI.Application.Update: Home is React/RNPS and
     does not run that callback. Either one failing leaves the menu off
     or without live metrics; nothing else depends on them. */
  if (!AniketosShell::Telemetry::Start())
    LOG_WARN("Shell Menu: telemetry worker did not start");
  if (!AniketosShell::Input::Start())
    LOG_WARN("Shell Menu: controller shortcut reader did not start");
  (void)Lumen::Controller::Start();
}

void BeforeNativeFrame() {
  /* Who has the screen, once for the frame: every tick below asks. */
  AniketosShell::BeginFrame();
  {
    shellui_poll_presence_reload();
    X5Guard::PsnShield::Tick();
    X5Guard::Diag::Tick();
  }
  {
    AniketosTheme::ToggleStyles::Tick();
  }
  {
    ThemeState::Tick(); /* Themes: before the features it sets values for */
  }
  /* Shell appearance (clock, panels, background) then the Shell Menu itself:
     resolve its host, drain controller input, animate. All are no-ops until
     their Install()/Initialize() has succeeded. */
  {
    ShellClock::Tick();
  }
  {
    PinLock::Tick();
    HenMenu::Tick();
    ControlCenterEntry::Tick();
    MigrationNotice::Tick();
    HomeTabs::Tick();
    HomeTabsStore::Tick();
    WebTiles::Tick();
    onion::shellui::payload_center::Tick();
    UpdateCard::Tick();
    ConnectPage::Tick();
    BtAudioPage::Tick();
    MonitorPage::Tick();
    NetworkPage::Tick();
    AppsPage::Tick();
    RemoteBridge::Tick();
  }
  {
    OskGlyphs::Tick();
  }
  {
    HomeVideo::Tick();
    AccountAvatar::Tick();
    GameIcons::Tick();
    DevkitOverlay::Tick();
  }
  {
    HomeParticles::Tick();
  }
  {
    TrophyTools::Tick();
    SprxGameMenu::Tick();
    AniketosTheme::CustomFont::Tick();
    PadSpeaker::Tick();
    Ds4Source::Tick();
  }
  {
    AniketosTheme::PanelTint::Tick();
    AniketosTheme::IconColor::Tick();
  }
  {
    AniketosTheme::Tick();
  }
  {
    AniketosShell::Tick();
  }
  KbmCapture::Tick();
  kbm_toolbox::Tick();
  MouseControl::Tick();
}

AfterNativeFrame::~AfterNativeFrame() {
  {
    AniketosTheme::HomeTiles::Tick();
  }
}

} // namespace ShellFeatures
