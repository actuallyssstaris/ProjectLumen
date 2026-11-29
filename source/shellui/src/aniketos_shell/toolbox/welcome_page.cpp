#include "aniketos_shell/toolbox/welcome_page.hpp"

#include "onpress.hpp"
#include "ps5_settings_ui.hpp"
#include "toolbox_i18n.hpp"
#include "toolbox_navigation.hpp"

#include <onion/distribution.h>

#include <cstdio>
#include <string>
#include <sys/stat.h>
#include <unistd.h>

namespace {

constexpr const char *kDone = ONION_DIST_USER_DATA_ROOT "/.welcome_done";
constexpr const char *kAniketos = "/user/data/AniketosHEN";
constexpr const char *kOnionHen = ONION_DIST_LEGACY_USER_DATA_ROOT;

bool exists(const char *path) { return access(path, F_OK) == 0; }

bool touch(const char *path) {
  mkdir(ONION_DIST_USER_DATA_ROOT, 0777);
  FILE *f = std::fopen(path, "wb");
  if (!f)
    return false;
  std::fclose(f);
  return true;
}

/* An import row is always shown; it says so when there is nothing to take. */
void import_button(ps5ui::Page &page, const char *id, const char *title,
                   const char *source) {
  page.button(id, toolbox_i18n::tr(title),
              toolbox_i18n::tr(exists(source) ? "welcome.import.sub"
                                              : "welcome.import.none"));
}

/* Settings builds the Toolbox root from its root list id, so the Welcome
   page keeps it (as the PIN lock page does). Any other id crashes ShellUI. */
std::string welcome_xml() {
  ps5ui::Page page("id_debug_settings", toolbox_i18n::tr("welcome.title"));
  page.root_focus("id_welcome_fresh");
  page.label("id_welcome_intro", toolbox_i18n::tr("welcome.intro"),
             ps5ui::Style::Center);
  import_button(page, "id_welcome_onionhen", "welcome.onionhen", kOnionHen);
  import_button(page, "id_welcome_aniketos", "welcome.aniketos", kAniketos);
  page.button("id_welcome_fresh", toolbox_i18n::tr("welcome.fresh"),
              toolbox_i18n::tr("welcome.fresh.sub"));
  return page.build();
}

/* Step two: each row opens the page that sets that feature up. */
std::string setup_xml() {
  ps5ui::Page page("id_setup_page", toolbox_i18n::tr("setup.title"));
  page.root_restorable(false).root_focus("id_setup_done");
  page.label("id_setup_intro", toolbox_i18n::tr("setup.intro"),
             ps5ui::Style::Center)
      .link("id_setup_cheats", toolbox_i18n::tr("cheats.link"), "cheats.xml",
            toolbox_i18n::tr("setup.cheats.sub"))
      .link("id_setup_patches", toolbox_i18n::tr("patches.title"),
            "patches.xml", toolbox_i18n::tr("patches.sub"))
      .link("id_setup_music", toolbox_i18n::tr("music.title"), "music.xml",
            toolbox_i18n::tr("music.sub"))
      .link("id_setup_remote_play", toolbox_i18n::tr("remote_play.title"),
            "remote_play.xml", toolbox_i18n::tr("setup.remote_play.sub"))
      .link("id_setup_tailscale", toolbox_i18n::tr("tailscale.title"),
            "tailscale.xml", toolbox_i18n::tr("tailscale.sub"))
      .link("id_setup_web", toolbox_i18n::tr("connect.title"), "connect.xml",
            toolbox_i18n::tr("setup.web.sub"))
      .button("id_setup_done", toolbox_i18n::tr("setup.done"),
              toolbox_i18n::tr("setup.done.sub"));
  return page.build();
}

OnPressResult finish(OnPressContext &ctx, const char *source,
                     const char *marker) {
  ctx.dirty = false;
  if (source && !exists(source)) {
    notify("notify.welcome.none");
    return OnPressResult::Consumed;
  }
  if (marker) {
    touch(marker);
    notify("notify.welcome.restart");
  }
  if (!touch(kDone)) {
    notify("notify.welcome.failed");
    return OnPressResult::Consumed;
  }
  if (!toolbox_push_resource("setup.xml"))
    notify("notify.welcome.done");
  return OnPressResult::Consumed;
}

OnPressResult id_welcome_aniketos(OnPressContext &ctx) {
  return finish(ctx, kAniketos, ONION_DIST_USER_DATA_ROOT "/import_aniketos");
}

OnPressResult id_welcome_onionhen(OnPressContext &ctx) {
  return finish(ctx, kOnionHen, ONION_DIST_USER_DATA_ROOT "/import_onionhen");
}

OnPressResult id_welcome_fresh(OnPressContext &ctx) {
  return finish(ctx, nullptr, nullptr);
}

OnPressResult id_setup_done(OnPressContext &ctx) {
  ctx.dirty = false;
  notify("notify.welcome.done");
  toolbox_pop_page();
  return OnPressResult::Consumed;
}

const OnPressExactEntry kExact[] = {
    {"id_welcome_aniketos", id_welcome_aniketos},
    {"id_welcome_onionhen", id_welcome_onionhen},
    {"id_welcome_fresh", id_welcome_fresh},
    {"id_setup_done", id_setup_done},
};

} // namespace

const OnPressExactEntry *onpress_welcome_exact(size_t *count) {
  *count = sizeof(kExact) / sizeof(kExact[0]);
  return kExact;
}

namespace WelcomePage {

/* Shown once. Picking any choice ends it. */
bool Done() {
  return exists(kDone);
}

void GenerateXml(std::string &xml) { xml = welcome_xml(); }

} // namespace WelcomePage

namespace SetupPage {

void GenerateXml(std::string &xml) { xml = setup_xml(); }

} // namespace SetupPage
