#include "aniketos_shell/toolbox/welcome_page.hpp"

#include "onpress.hpp"
#include "ps5_settings_ui.hpp"
#include "settings_page_refresh.hpp"
#include "toolbox_i18n.hpp"

#include <onion/distribution.h>

#include <cstdio>
#include <string>
#include <sys/stat.h>
#include <unistd.h>

namespace {

constexpr const char *kDone = ONION_DIST_USER_DATA_ROOT "/.welcome_done";

bool exists(const char *path) { return access(path, F_OK) == 0; }

bool touch(const char *path) {
  mkdir(ONION_DIST_USER_DATA_ROOT, 0777);
  FILE *f = std::fopen(path, "wb");
  if (!f)
    return false;
  std::fclose(f);
  return true;
}

bool page_model(ps5ui::Node &model) {
  ps5ui::Page page("id_welcome_page", toolbox_i18n::tr("welcome.title"));
  page.root_restorable(false).root_focus("id_welcome_fresh");
  page.label("id_welcome_intro", toolbox_i18n::tr("welcome.intro"),
             ps5ui::Style::Center);
  if (exists("/user/data/AniketosHEN"))
    page.button("id_welcome_aniketos", toolbox_i18n::tr("welcome.aniketos"),
                toolbox_i18n::tr("welcome.import.sub"));
  if (exists(ONION_DIST_LEGACY_USER_DATA_ROOT))
    page.button("id_welcome_onionhen", toolbox_i18n::tr("welcome.onionhen"),
                toolbox_i18n::tr("welcome.import.sub"));
  page.button("id_welcome_fresh", toolbox_i18n::tr("welcome.fresh"),
              toolbox_i18n::tr("welcome.fresh.sub"));
  model = page.root();
  return true;
}

OnPressResult finish(OnPressContext &ctx, const char *marker) {
  ctx.dirty = false;
  if (marker) {
    touch(marker);
    notify("notify.welcome.restart");
  }
  if (!touch(kDone))
    notify("notify.welcome.failed");
  onion::shellui::settings::refresh(ctx.instance);
  return OnPressResult::Consumed;
}

OnPressResult id_welcome_aniketos(OnPressContext &ctx) {
  return finish(ctx, ONION_DIST_USER_DATA_ROOT "/import_aniketos");
}

OnPressResult id_welcome_onionhen(OnPressContext &ctx) {
  return finish(ctx, ONION_DIST_USER_DATA_ROOT "/import_onionhen");
}

OnPressResult id_welcome_fresh(OnPressContext &ctx) {
  return finish(ctx, nullptr);
}

const OnPressExactEntry kExact[] = {
    {"id_welcome_aniketos", id_welcome_aniketos},
    {"id_welcome_onionhen", id_welcome_onionhen},
    {"id_welcome_fresh", id_welcome_fresh},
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

void GenerateXml(std::string &xml) {
  ps5ui::Node model;
  page_model(model);
  xml = onion::shellui::settings::publish(model, page_model);
}

} // namespace WelcomePage
