#include "aniketos_shell/toolbox/dev_center_page.hpp"

#include "ipc.hpp"
#include "onion_cjson.hpp"
#include "ps5_settings_ui.hpp"
#include "settings_page_refresh.hpp"
#include "toolbox_i18n.hpp"

#include <string>

namespace {

constexpr int kMaxProcs = 40;

std::string ask_util(const char *command, const char *argument) {
  std::string json;
  IPC_Client::getInstance(true).LumenTool("dev", command, argument, json);
  return json;
}

void add_processes(ps5ui::Group &g) {
  onion_cjson::Root root(ask_util("procs", ""));
  const cJSON *list =
      root ? cJSON_GetObjectItemCaseSensitive(root.get(), "procs") : nullptr;
  if (!cJSON_IsArray(list) || cJSON_GetArraySize(list) == 0) {
    g.label("id_dev_procs_none", toolbox_i18n::tr("dev.empty"));
    return;
  }
  int index = 0;
  const cJSON *item = nullptr;
  cJSON_ArrayForEach(item, list) {
    if (index >= kMaxProcs)
      break;
    const std::string name = onion_cjson::string_item(item, "name", "?");
    const int pid = onion_cjson::int_item(item, "pid", -1);
    const int rss_kb = onion_cjson::int_item(item, "rss_kb", 0);
    g.label("id_dev_proc_" + std::to_string(index++),
            toolbox_i18n::format("dev.proc_fmt", name.c_str(), pid,
                                 rss_kb / 1024));
  }
}

void add_log(ps5ui::Group &g, const char *which) {
  onion_cjson::Root root(ask_util("log", which));
  const cJSON *lines =
      root ? cJSON_GetObjectItemCaseSensitive(root.get(), "lines") : nullptr;
  const std::string prefix = std::string("id_dev_log_") + which + "_";
  if (!cJSON_IsArray(lines) || cJSON_GetArraySize(lines) == 0) {
    g.label(prefix + "none", toolbox_i18n::tr("dev.empty"));
    return;
  }
  int index = 0;
  const cJSON *line = nullptr;
  cJSON_ArrayForEach(line, lines) {
    if (cJSON_IsString(line) && line->valuestring[0] != '\0')
      g.label(prefix + std::to_string(index++), line->valuestring);
  }
}

bool page_model(ps5ui::Node &model) {
  ps5ui::Page page("id_dev_page", toolbox_i18n::tr("dev.title"));
  page.root_restorable(false);
  page.group(
          "id_dev_procs", toolbox_i18n::tr("dev.procs"),
          [](ps5ui::Group &g) { add_processes(g); },
          toolbox_i18n::tr("dev.procs.sub"))
      .group(
          "id_dev_log_lumen", toolbox_i18n::tr("dev.log.lumen"),
          [](ps5ui::Group &g) { add_log(g, "lumen"); },
          toolbox_i18n::tr("dev.log.sub"))
      .group(
          "id_dev_log_util", toolbox_i18n::tr("dev.log.util"),
          [](ps5ui::Group &g) { add_log(g, "util"); },
          toolbox_i18n::tr("dev.log.sub"))
      .group(
          "id_dev_log_shellui", toolbox_i18n::tr("dev.log.shellui"),
          [](ps5ui::Group &g) { add_log(g, "shellui"); },
          toolbox_i18n::tr("dev.log.sub"))
      .group(
          "id_dev_log_crash", toolbox_i18n::tr("dev.log.crash"),
          [](ps5ui::Group &g) { add_log(g, "crash"); },
          toolbox_i18n::tr("dev.log.sub"));
  model = page.root();
  return true;
}

} // namespace

namespace DevCenterPage {

void GenerateXml(std::string &xml) {
  ps5ui::Node model;
  page_model(model);
  xml = onion::shellui::settings::publish(model, page_model);
}

} // namespace DevCenterPage
