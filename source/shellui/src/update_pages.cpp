#include "update_pages.hpp"

#include "ps5_settings_ui.hpp"
#include "settings_page_refresh.hpp"
#include "shellui_state.hpp"
#include "toolbox_i18n.hpp"
#include "update_card.hpp"

#include <onion/distribution.h>
#include <onion/ipc_client.hpp>
#include <onion/payload_catalog_policy.hpp>
#include <onion/update_manifest.hpp>
#include <onion/update_store.hpp>

#include <onion_cjson.hpp>

#include <cstdio>
#include <ctime>
#include <string>
#include <string_view>
#include <sys/stat.h>

namespace {

constexpr const char *kIconDownload =
    ONION_DIST_USER_DATA_ROOT "/assets/icon_xml_download.png";
constexpr const char *kIconLauncher =
    ONION_DIST_USER_DATA_ROOT "/assets/icon_xml_social_youtube.png";

std::string alias_data(std::string_view path) {
  constexpr std::string_view kData = "/data/";
  constexpr std::string_view kUser = "/user/data/";
  if (path.starts_with(kData))
    return std::string(kUser) + std::string(path.substr(kData.size()));
  return std::string(path);
}

bool read_update_text(const std::string &path, std::string *out,
                      std::size_t maximum) {
  if (onion::update::read_text_limited(path, out, maximum))
    return true;
  return onion::update::read_text_limited(alias_data(path), out, maximum);
}

std::string selected_channel() {
  return std::string(onion::update::kStableChannel);
}

bool load_cached_manifest(std::string_view channel,
                          onion::update::Manifest *manifest) {
  std::string body;
  if (!read_update_text(onion::update::manifest_cache_path(channel), &body,
                        onion::update::kMaxManifestBytes))
    return false;
  const onion::update::ParseResult parsed = onion::update::parse_manifest(body);
  if (!parsed.ok || parsed.manifest.channel != channel)
    return false;
  *manifest = parsed.manifest;
  return true;
}

bool read_ready(onion::update::ReadyInfo *info) {
  std::string body;
  if (read_update_text(onion::update::kUpdateReadyPath, &body,
                       static_cast<std::size_t>(64 * 1024))) {
    onion_cjson::Root root(body);
    if (!root || !cJSON_IsObject(root.get()))
      return false;
    const char *version = onion_cjson::string_item(root.get(), "version", "");
    const char *sha256 = onion_cjson::string_item(root.get(), "sha256", "");
    const char *summary = onion_cjson::string_item(root.get(), "summary", "");
    const int size = onion_cjson::int_item(root.get(), "size", 0);
    if (!version || !version[0] || !sha256 || !sha256[0] || size <= 0)
      return false;
    info->version = version;
    info->sha256 = sha256;
    info->summary = summary ? summary : "";
    info->size = static_cast<std::uint64_t>(size);
    info->downloaded_at = static_cast<long long>(
        onion_cjson::int_item(root.get(), "downloaded_at", 0));
    return true;
  }
  const std::string elf = onion::update::kUpdateElfPath;
  struct stat st {};
  return stat(elf.c_str(), &st) == 0 && S_ISREG(st.st_mode) && st.st_size > 0;
}

// The version the unpacker set aside after it did not start or verify.
std::string read_rejected_version() {
  std::string body;
  if (!read_update_text(onion::update::kUpdateRejectedPath, &body,
                        static_cast<std::size_t>(64 * 1024)))
    return {};
  onion_cjson::Root root(body);
  const char *version =
      root && cJSON_IsObject(root.get())
          ? onion_cjson::string_item(root.get(), "version", "")
          : "";
  return version ? version : "";
}

std::string format_size(std::uint64_t size) {
  char text[32] = {};
  const double megabytes = static_cast<double>(size) / (1024.0 * 1024.0);
  std::snprintf(text, sizeof(text), "%.1f MB", megabytes);
  return text;
}

// util knows the firmware range, YouTube and the installed launcher: ask it for
// the row's state. Without an answer the row is still offered; util refuses it.
struct LauncherInfo {
  bool supported = true;
  bool youtube = true;
  std::string installed;
};

LauncherInfo read_launcher_info() {
  LauncherInfo info;
  std::string reply;
  if (!IPC_Client::getInstance(true).LauncherStatus(reply))
    return info;
  onion_cjson::Root root(reply);
  if (!root || !cJSON_IsObject(root.get()))
    return info;
  info.supported = onion_cjson::bool_item(root.get(), "supported", true);
  info.youtube = onion_cjson::bool_item(root.get(), "youtube", true);
  info.installed = onion_cjson::string_item(root.get(), "installed", "");
  return info;
}

bool hen_update_model(ps5ui::Node &model) {
  ps5ui::Page page("id_hen_update", toolbox_i18n::tr("hen_update.entry"));
  const std::string channel = selected_channel();
  const std::string installed = onion::update::installed_version();
  const bool development = onion::update::development_version(installed);
  onion::update::Manifest manifest;
  const bool have_manifest = load_cached_manifest(channel, &manifest);
  const bool newer =
      have_manifest && !development &&
      onion::update::manifest_newer(installed, manifest);
  onion::update::ReadyInfo ready;
  bool have_ready = read_ready(&ready);
  // util deletes a staged build older than this one at load: hide it till then.
  if (have_ready && !development && !ready.version.empty() &&
      onion::payload_catalog::compare_versions(ready.version, "", installed,
                                               "") < 0)
    have_ready = false;
  // The loader still sends an older build; the unpacker started this one.
  const bool ready_running =
      have_ready && !development && ready.version == installed;
  const bool ready_pending = have_ready && !ready_running;
  const std::string rejected = have_ready ? std::string{} : read_rejected_version();

  /* Card one: HEN update. Its actions sit directly under it. */
  page.user_custom(kUpdateCardId, "440");
  if (!rejected.empty()) {
    page.label("id_update_rejected",
               toolbox_i18n::format("hen_update.rejected_fmt",
                                    rejected.c_str()),
               ps5ui::Style::Center);
  }
  page.label("id_update_download_section",
             toolbox_i18n::tr("hen_update.section.download"),
             ps5ui::Style::None, kIconDownload);
  if (ready_pending) {
    page.button("id_update_reboot",
                toolbox_i18n::tr("hen_update.reboot"),
                toolbox_i18n::tr("hen_update.reboot.sub"), std::nullopt,
                std::nullopt, ps5ui::Style::None,
                toolbox_i18n::tr("hen_update.reboot.confirm"),
                toolbox_i18n::confirm_phrase())
        .button("id_update_delete",
                toolbox_i18n::tr("hen_update.delete"),
                toolbox_i18n::tr("hen_update.delete.sub"), std::nullopt,
                std::nullopt, ps5ui::Style::None,
                toolbox_i18n::tr("hen_update.delete.confirm"),
                toolbox_i18n::confirm_phrase());
  } else if (newer && manifest.version == rejected) {
    page.button("id_update_download", toolbox_i18n::tr("hen_update.try_again"),
                toolbox_i18n::format("hen_update.try_again.sub",
                                     manifest.version.c_str()));
  } else if (newer) {
    page.button("id_update_download",
                toolbox_i18n::format("hen_update.download_fmt",
                                     manifest.version.c_str()),
                toolbox_i18n::tr("hen_update.download_action.sub"));
  } else {
    page.button("id_update_check", toolbox_i18n::tr("hen_update.check"),
                toolbox_i18n::tr("hen_update.check.sub"));
  }
  if (ready_running)
    page.button("id_update_delete",
                toolbox_i18n::tr("hen_update.delete_running"),
                toolbox_i18n::tr("hen_update.delete_running.sub"),
                std::nullopt, std::nullopt, ps5ui::Style::None,
                toolbox_i18n::tr("hen_update.delete_running.confirm"),
                toolbox_i18n::confirm_phrase());
  page.link("id_update_download_page",
            toolbox_i18n::tr("hen_update.download"),
            "hen_update_releases.xml",
            toolbox_i18n::tr("hen_update.download.sub"))
      .link("id_update_options", toolbox_i18n::tr("hen_update.options"),
            "hen_update_options.xml",
            toolbox_i18n::tr("hen_update.options.sub"));

  /* Card two: the Y2JB launcher, with its own action under it. It needs
     YouTube and a firmware in Y2JB's range, which util checks; the card and
     the row say why it cannot run instead of hiding it. */
  page.user_custom(kLauncherCardId, "290");
  const LauncherInfo launcher = read_launcher_info();
  page.label("id_launcher_section",
             toolbox_i18n::tr("launcher.section.short"), ps5ui::Style::None,
             kIconLauncher);
  const bool launcher_installed = !launcher.installed.empty();
  if (launcher_installed) {
    page.button("id_launcher_install",
                toolbox_i18n::tr("launcher.run_again"),
                toolbox_i18n::tr("launcher.run_again.sub"), std::nullopt,
                std::nullopt, ps5ui::Style::None,
                toolbox_i18n::tr("launcher.confirm"),
                toolbox_i18n::confirm_phrase());
  } else if (!launcher.supported) {
    page.label("id_launcher_unsupported",
               toolbox_i18n::tr("launcher.unsupported"),
               ps5ui::Style::Center);
  } else if (!launcher.youtube) {
    page.label("id_launcher_no_youtube",
               toolbox_i18n::tr("launcher.no_youtube"), ps5ui::Style::Center);
  } else {
    page.button("id_launcher_install",
                toolbox_i18n::tr("launcher.install"),
                toolbox_i18n::tr("launcher.install.sub"), std::nullopt,
                std::nullopt, ps5ui::Style::None,
                toolbox_i18n::tr("launcher.confirm"),
                toolbox_i18n::confirm_phrase());
  }
  model = page.root();
  return true;
}

bool hen_update_options_model(ps5ui::Node &model) {
  ps5ui::Page page("id_hen_update_options",
                   toolbox_i18n::tr("hen_update.options"));
  page.toggle("id_update_auto_check",
              toolbox_i18n::tr("hen_update.auto_check"),
              g_settings.update_auto_check,
              toolbox_i18n::tr("hen_update.auto_check.sub"));
  model = page.root();
  return true;
}

bool hen_update_releases_model(ps5ui::Node &model) {
  ps5ui::Page page("id_hen_update_releases",
                   toolbox_i18n::tr("hen_update.releases.title"));
  const std::string channel = selected_channel();
  onion::update::Manifest manifest;
  const bool have_manifest = load_cached_manifest(channel, &manifest);
  if (have_manifest) {
    page.label("id_update_release_version",
               toolbox_i18n::format("hen_update.releases.version_fmt",
                                    manifest.version.c_str()),
               ps5ui::Style::Center)
        .label("id_update_release_date",
               toolbox_i18n::format("hen_update.releases.date_fmt",
                                    manifest.published_at.c_str()),
               ps5ui::Style::Center)
        .label("id_update_release_size",
               toolbox_i18n::format("hen_update.releases.size_fmt",
                                    format_size(manifest.size).c_str()),
               ps5ui::Style::Center)
        .label("id_update_release_summary", manifest.summary,
               ps5ui::Style::Center)
        .button("id_update_download",
                toolbox_i18n::tr("hen_update.releases.download"),
                toolbox_i18n::tr("hen_update.download_action.sub"))
        .button("id_update_check", toolbox_i18n::tr("hen_update.check"),
                toolbox_i18n::tr("hen_update.check.sub"));
  } else {
    page.label("id_update_release_none",
               toolbox_i18n::tr("hen_update.releases.no_cache"),
               ps5ui::Style::Center)
        .button("id_update_check", toolbox_i18n::tr("hen_update.check"),
                toolbox_i18n::tr("hen_update.check.sub"));
  }
  model = page.root();
  return true;
}

} // namespace

void generate_hen_update_xml(std::string &xml_buffer) {
  ps5ui::Node model;
  hen_update_model(model);
  xml_buffer = onion::shellui::settings::publish(model, hen_update_model);
}

void generate_hen_update_options_xml(std::string &xml_buffer) {
  ps5ui::Node model;
  hen_update_options_model(model);
  xml_buffer =
      onion::shellui::settings::publish(model, hen_update_options_model);
}

void generate_hen_update_releases_xml(std::string &xml_buffer) {
  ps5ui::Node model;
  hen_update_releases_model(model);
  xml_buffer =
      onion::shellui::settings::publish(model, hen_update_releases_model);
}
