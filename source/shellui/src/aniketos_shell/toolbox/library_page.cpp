#include "aniketos_shell/toolbox/library_page.hpp"

#include "ipc.hpp"
#include "onion_cjson.hpp"
#include "onpress.hpp"
#include "ps5_settings_ui.hpp"
#include "settings_page_refresh.hpp"
#include "toolbox_i18n.hpp"

#include <cstdlib>
#include <cstring>
#include <mutex>
#include "external_symbols.hpp"
#include <string>
#include <vector>

extern "C" int sceUserServiceGetForegroundUser(int *uid);

namespace {

constexpr const char *kPrefix = "id_lib_app_";
std::mutex s_mutex;
std::vector<std::string> s_ids;
bool s_arcade = false;

/* Emulator apps from the store catalog, shown in the Arcade. */
const char *const kEmulators[] = {
    "PPSA99203", "PPSA99169", "PPSA50011", "PPSA99764", "PPSA98510",
    "PPSA99360", "PPSA97358", "PPSA99247", "PPSA99131", "PPSA99922",
    "PPSA99924", "PPSA99921", "PPSA97510", "PPSA99248", "PPSA98515",
    "PPSA99016", "PPSA99186", "PPSA06464",
};

bool is_emulator(const std::string &id) {
  for (const char *known : kEmulators)
    if (id == known)
      return true;
  return false;
}

bool page_model(ps5ui::Node &model) {
  std::string json;
  IPC_Client::getInstance(true).LumenTool("dev", "library", "", json);
  onion_cjson::Root root(json);
  const cJSON *apps =
      root ? cJSON_GetObjectItemCaseSensitive(root.get(), "apps") : nullptr;

  ps5ui::Page page(s_arcade ? "id_arcade_page" : "id_lib_page",
                   toolbox_i18n::tr(s_arcade ? "arcade.title" : "lib.title"));
  page.root_restorable(false);
  if (!cJSON_IsArray(apps) || cJSON_GetArraySize(apps) == 0) {
    page.label("id_lib_none", toolbox_i18n::tr("lib.empty"),
               ps5ui::Style::Center);
    model = page.root();
    return true;
  }
  if (!s_arcade)
    page.label("id_lib_count",
             toolbox_i18n::format("lib.count_fmt", cJSON_GetArraySize(apps)),
             ps5ui::Style::Center);
  int index = 0;
  std::vector<std::string> ids;
  const cJSON *app = nullptr;
  cJSON_ArrayForEach(app, apps) {
    const std::string id = onion_cjson::string_item(app, "id", "");
    if (s_arcade && !is_emulator(id))
      continue;
    std::string title = onion_cjson::string_item(app, "title", "");
    if (title.empty())
      title = id;
    const std::string version = onion_cjson::string_item(app, "version", "");
    const std::string platform = onion_cjson::string_item(app, "platform", "");
    const std::string sub = id + " · " + (platform == "ps4" ? "PS4" : "PS5") +
                            (version.empty() ? "" : " · " + version);
    ids.push_back(id);
    page.button(kPrefix + std::to_string(index++), title, sub);
  }
  {
    std::lock_guard<std::mutex> lock(s_mutex);
    s_ids = std::move(ids);
  }
  model = page.root();
  return true;
}

} // namespace

namespace LibraryPage {

void GenerateXml(std::string &xml) {
  s_arcade = false;
  ps5ui::Node model;
  page_model(model);
  xml = onion::shellui::settings::publish(model, page_model);
}

} // namespace LibraryPage

namespace {

/* Starting a game from the Library. The PS5 runs one game at a time. */
OnPressResult id_lib_app(OnPressContext &ctx) {
  ctx.dirty = false;
  std::string id;
  {
    std::lock_guard<std::mutex> lock(s_mutex);
    const size_t index =
        std::strtoul(ctx.id.c_str() + std::strlen(kPrefix), nullptr, 10);
    if (index < s_ids.size())
      id = s_ids[index];
  }
  int user = -1;
  if (id.empty() || sceUserServiceGetForegroundUser(&user) != 0 || user < 0)
    return OnPressResult::Consumed;
  LncAppParam param{sizeof(LncAppParam), static_cast<uint32_t>(user), 0, 0, Flag_None};
  if (!sceLncUtilLaunchApp_dyn ||
      static_cast<int>(sceLncUtilLaunchApp_dyn(id.c_str(), nullptr, &param)) < 0)
    notify("notify.lib.launch_failed");
  return OnPressResult::Consumed;
}

const OnPressPrefixEntry kPrefixTable[] = {{kPrefix, id_lib_app}};

} // namespace

const OnPressPrefixEntry *onpress_library_prefix(size_t *count) {
  *count = sizeof(kPrefixTable) / sizeof(kPrefixTable[0]);
  return kPrefixTable;
}

namespace LibraryPage {

void GenerateArcadeXml(std::string &xml) {
  s_arcade = true;
  ps5ui::Node model;
  page_model(model);
  xml = onion::shellui::settings::publish(model, page_model);
}

} // namespace LibraryPage
