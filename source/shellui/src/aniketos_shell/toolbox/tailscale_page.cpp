/* Network > Tailscale (tailscale.xml). The node runs in util; this page only
 * shows it and changes its settings. The web UI draws the same page, which is
 * the easy place to paste a sign-in key. */
#include "aniketos_shell/toolbox/tailscale_page.hpp"

#include "ipc.hpp"
#include "onion_cjson.hpp"
#include "onpress.hpp"
#include "ps5_settings_ui.hpp"
#include "settings_page_refresh.hpp"
#include "shellui_state.hpp"
#include "toolbox_i18n.hpp"

#include <string>

namespace {

struct Status {
  std::string state, address, login_url, error;
  bool web = false;
};

Status read_status() {
  std::string json;
  IPC_Client::getInstance(true).LumenTool("tailscale", "status", "", json);
  Status st;
  onion_cjson::Root root(json);
  if (!root)
    return st;
  st.state = onion_cjson::string_item(root.get(), "state", "");
  st.address = onion_cjson::string_item(root.get(), "address", "");
  st.login_url = onion_cjson::string_item(root.get(), "login_url", "");
  st.error = onion_cjson::string_item(root.get(), "error", "");
  st.web = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(root.get(), "web"));
  return st;
}

/* tn_state_name values to the words people read. */
const char *state_key(const std::string &state) {
  if (state == "running")
    return "tailscale.state.connected";
  if (state == "needs-login" || state == "signed-out")
    return "tailscale.state.sign_in";
  if (state == "wait-approval")
    return "tailscale.state.approval";
  if (state == "stopped")
    return "tailscale.state.off";
  return "tailscale.state.connecting";
}

bool page_model(ps5ui::Node &model) {
  ps5ui::Page page("id_tailscale_page", toolbox_i18n::tr("tailscale.title"));
  page.root_restorable(false);
  page.toggle("id_ts_enabled", toolbox_i18n::tr("tailscale.enable"),
              g_settings.tailscale_enabled, toolbox_i18n::tr("tailscale.enable.sub"));
  if (g_settings.tailscale_enabled) {
    const Status st = read_status();
    std::string line = toolbox_i18n::tr(state_key(st.state));
    if (!st.address.empty())
      line += " · " + st.address;
    page.label("id_ts_state", line);
    if (!st.login_url.empty())
      page.label("id_ts_login_url",
                 toolbox_i18n::format("tailscale.login_fmt", st.login_url.c_str()));
    if (!st.error.empty() && st.state != "running")
      page.label("id_ts_error", st.error);
    if (!st.web)
      page.label("id_ts_web_off", toolbox_i18n::tr("tailscale.web_off"));
    page.text_field("id_ts_key", toolbox_i18n::tr("tailscale.key"),
                    toolbox_i18n::tr("tailscale.key.sub"))
        .button("id_ts_link", toolbox_i18n::tr("tailscale.link"),
                toolbox_i18n::tr("tailscale.link.sub"))
        .button("id_ts_refresh", toolbox_i18n::tr("payload_center.refresh"));
  }
  page.toggle("id_ts_ftp", toolbox_i18n::tr("tailscale.ftp"),
              g_settings.tailscale_ftp, toolbox_i18n::tr("tailscale.ftp.sub"))
      .toggle("id_ts_payloads", toolbox_i18n::tr("tailscale.payloads"),
              g_settings.tailscale_payloads,
              toolbox_i18n::tr("tailscale.payloads.sub"));
  if (g_settings.tailscale_enabled)
    page.button("id_ts_logout", toolbox_i18n::tr("tailscale.logout"),
                toolbox_i18n::tr("tailscale.logout.sub"));
  page.label("id_ts_credit", toolbox_i18n::tr("tailscale.credit"));
  model = page.root();
  return true;
}

bool on(const std::string &value) { return value == "1" || value == "true"; }

OnPressResult id_ts_enabled(OnPressContext &ctx) {
  g_settings.tailscale_enabled = on(ctx.value);
  ctx.reload_util = true;
  return OnPressResult::Handled;
}

OnPressResult id_ts_ftp(OnPressContext &ctx) {
  g_settings.tailscale_ftp = on(ctx.value);
  ctx.reload_util = true;
  return OnPressResult::Handled;
}

OnPressResult id_ts_payloads(OnPressContext &ctx) {
  g_settings.tailscale_payloads = on(ctx.value);
  ctx.reload_util = true;
  return OnPressResult::Handled;
}

OnPressResult sign_in(OnPressContext &ctx, const std::string &key) {
  ctx.dirty = false;
  std::string json;
  if (!IPC_Client::getInstance(true).LumenTool("tailscale", "login", key, json))
    notify("notify.tailscale.failed");
  onion::shellui::settings::refresh(ctx.instance);
  return OnPressResult::Consumed;
}

OnPressResult id_ts_key(OnPressContext &ctx) {
  if (ctx.value.empty()) {
    ctx.dirty = false;
    return OnPressResult::Consumed;
  }
  return sign_in(ctx, ctx.value);
}

OnPressResult id_ts_link(OnPressContext &ctx) { return sign_in(ctx, ""); }

OnPressResult id_ts_refresh(OnPressContext &ctx) {
  ctx.dirty = false;
  onion::shellui::settings::refresh(ctx.instance);
  return OnPressResult::Consumed;
}

OnPressResult id_ts_logout(OnPressContext &ctx) {
  ctx.dirty = false;
  std::string json;
  IPC_Client::getInstance(true).LumenTool("tailscale", "logout", "", json);
  onion::shellui::settings::refresh(ctx.instance);
  return OnPressResult::Consumed;
}

const OnPressExactEntry kExact[] = {
    {"id_ts_enabled", id_ts_enabled},   {"id_ts_ftp", id_ts_ftp},
    {"id_ts_payloads", id_ts_payloads}, {"id_ts_key", id_ts_key},
    {"id_ts_link", id_ts_link},         {"id_ts_refresh", id_ts_refresh},
    {"id_ts_logout", id_ts_logout},
};

} // namespace

const OnPressExactEntry *onpress_tailscale_exact(size_t *count) {
  *count = sizeof(kExact) / sizeof(kExact[0]);
  return kExact;
}

namespace TailscalePage {

void GenerateXml(std::string &xml) {
  ps5ui::Node model;
  page_model(model);
  xml = onion::shellui::settings::publish(model, page_model);
}

} // namespace TailscalePage
