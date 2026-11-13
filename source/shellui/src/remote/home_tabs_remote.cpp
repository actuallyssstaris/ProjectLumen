/* Themes r2: the layout manager's custom tabs over the bridge (contract r2,
 * 4.4): "home_tabs.get" and "home_tabs.set", both on the UI thread, through
 * HomeTabsStore. A set checks everything first, then deletes, creates,
 * changes each tab and the order, and reloads Home once. */
#include "remote_internal.hpp"

#include "aniketos_shell/home/home_tabs.hpp"
#include "aniketos_shell/home/home_tabs_store.hpp"
#include "aniketos_theme/themes/theme_state.hpp"
#include "hooked_funcs.hpp"
#include "onion_cjson.hpp"

#include <algorithm>
#include <string>
#include <vector>

namespace RemoteBridge::detail {
namespace {

bool valid_slot(const cJSON *item, int *slot) {
  if (!cJSON_IsNumber(item))
    return false;
  const double v = item->valuedouble;
  if (v != static_cast<int>(v) || v < 0 || v >= HomeTabsStore::kMaxCustomTabs)
    return false;
  *slot = static_cast<int>(v);
  return true;
}

bool slots_of(const cJSON *array, std::vector<int> *out) {
  if (!array)
    return true;
  if (!cJSON_IsArray(array))
    return false;
  const cJSON *item = nullptr;
  cJSON_ArrayForEach(item, array) {
    int slot = -1;
    if (!valid_slot(item, &slot) ||
        std::find(out->begin(), out->end(), slot) != out->end())
      return false;
    out->push_back(slot);
  }
  return true;
}

cJSON *state_json() {
  cJSON *out = cJSON_CreateObject();
  cJSON_AddBoolToObject(out, "enabled", HomeTabsStore::Enabled());
  cJSON_AddNumberToObject(out, "max", HomeTabsStore::kMaxCustomTabs);
  cJSON *tabs = cJSON_AddArrayToObject(out, "tabs");
  for (const HomeTabsStore::TabView &tab : HomeTabsStore::Tabs(false)) {
    cJSON *t = cJSON_CreateObject();
    cJSON_AddNumberToObject(t, "slot", tab.slot);
    cJSON_AddStringToObject(t, "name", tab.name.c_str());
    cJSON_AddStringToObject(t, "icon", tab.icon.c_str());
    cJSON_AddBoolToObject(t, "visible", tab.visible);
    cJSON *titles = cJSON_AddArrayToObject(t, "titles");
    for (const std::string &id : HomeTabsStore::SlotTitles(tab.slot))
      cJSON_AddItemToArray(titles, cJSON_CreateString(id.c_str()));
    cJSON_AddItemToArray(tabs, t);
  }
  cJSON *stock = cJSON_AddArrayToObject(out, "stock");
  const struct {
    const char *id;
    HomeTabs::StockTab tab;
  } kStock[] = {{"games", HomeTabs::StockTab::Games}, {"media", HomeTabs::StockTab::Media}};
  for (const auto &s : kStock) {
    cJSON *t = cJSON_CreateObject();
    cJSON_AddStringToObject(t, "id", s.id);
    cJSON_AddStringToObject(t, "name", HomeTabs::TabName(s.tab).c_str());
    cJSON_AddStringToObject(t, "icon", HomeTabs::StockIcon(s.tab).c_str());
    cJSON_AddBoolToObject(t, "visible", true); /* Games and Media are always shown */
    cJSON_AddItemToArray(stock, t);
  }
  /* Themes r3: the bar as Home draws it, in its order (the space ids Home's
     script uses; tabs_config in script_injector.cpp). A theme adds none. */
  cJSON *bar = cJSON_AddArrayToObject(out, "bar");
  const auto add_bar = [bar](const std::string &id, const std::string &name,
                             const std::string &icon, int slot) {
    cJSON *t = cJSON_CreateObject();
    cJSON_AddStringToObject(t, "id", id.c_str());
    cJSON_AddStringToObject(t, "name", name.c_str());
    cJSON_AddStringToObject(t, "icon", icon.c_str());
    cJSON_AddStringToObject(t, "kind", slot < 0 ? "stock" : "custom");
    if (slot >= 0)
      cJSON_AddNumberToObject(t, "slot", slot);
    cJSON_AddItemToArray(bar, t);
  };
  for (const auto &s : kStock)
    add_bar(s.tab == HomeTabs::StockTab::Games ? "game" : "media", HomeTabs::TabName(s.tab),
            HomeTabs::StockIcon(s.tab), -1);
  /* Themes r4 (review r3 #5): a themed Home reports which custom tabs its
     own script went in with; only those are on the bar. Without a report
     (Themes off, no report yet) the saved tabs are all there is. */
  std::vector<std::string> drawn;
  const bool reported = ThemeState::HomeTabsDrawn(&drawn);
  cJSON_AddStringToObject(out, "bar_source", reported ? "home" : "settings");
  for (const HomeTabsStore::TabView &tab : HomeTabsStore::Tabs(true))
    if (!reported || std::find(drawn.begin(), drawn.end(), tab.space) != drawn.end())
      add_bar(tab.space, tab.name, tab.icon, tab.slot);
  return out;
}

bool get_op(const std::string &, std::string &result, std::string &) {
  result = onion_cjson::print_owned(state_json());
  return true;
}

struct TabEdit {
  int slot = -1;
  bool has_name = false, has_icon = false, has_visible = false, has_titles = false;
  std::string name, icon;
  bool visible = true;
  std::vector<std::string> titles;
};

bool set_op(const std::string &args, std::string &result, std::string &error_code) {
  onion_cjson::Root root(args);
  if (!root || !cJSON_IsObject(root.get())) {
    error_code = "bad_request";
    return false;
  }
  const cJSON *body = root.get();
  std::vector<int> creates, deletes, order;
  if (!slots_of(onion_cjson::item(body, "create"), &creates) ||
      !slots_of(onion_cjson::item(body, "delete"), &deletes) ||
      !slots_of(onion_cjson::item(body, "order"), &order)) {
    error_code = "bad_request";
    return false;
  }
  /* which slots are in use once deletes and creates are done */
  std::vector<int> used;
  for (int slot = 0; slot < HomeTabsStore::kMaxCustomTabs; ++slot)
    if (HomeTabsStore::SlotUsed(slot))
      used.push_back(slot);
  for (const int slot : deletes) {
    if (std::find(used.begin(), used.end(), slot) == used.end()) {
      error_code = "not_found";
      return false;
    }
    used.erase(std::find(used.begin(), used.end(), slot));
  }
  for (const int slot : creates) {
    if (std::find(used.begin(), used.end(), slot) != used.end()) {
      error_code = "slot_taken";
      return false;
    }
    used.push_back(slot);
  }
  std::vector<TabEdit> edits;
  const cJSON *tabs = onion_cjson::item(body, "tabs");
  if (tabs && !cJSON_IsArray(tabs)) {
    error_code = "bad_request";
    return false;
  }
  const cJSON *entry = nullptr;
  cJSON_ArrayForEach(entry, tabs) {
    TabEdit edit;
    if (!cJSON_IsObject(entry) || !valid_slot(onion_cjson::item(entry, "slot"), &edit.slot) ||
        std::find(used.begin(), used.end(), edit.slot) == used.end()) {
      error_code = "bad_request";
      return false;
    }
    const cJSON *name = onion_cjson::item(entry, "name");
    if (name) {
      if (!cJSON_IsString(name) || HomeTabsStore::CleanName(name->valuestring).empty()) {
        error_code = "bad_name";
        return false;
      }
      edit.has_name = true;
      edit.name = name->valuestring;
    }
    const cJSON *icon = onion_cjson::item(entry, "icon");
    if (icon) {
      if (!cJSON_IsString(icon) ||
          HomeTabsStore::ParseIconText(icon->valuestring, nullptr) == HomeTabsStore::IconText::Invalid) {
        error_code = "bad_icon";
        return false;
      }
      edit.has_icon = true;
      edit.icon = icon->valuestring;
    }
    const cJSON *visible = onion_cjson::item(entry, "visible");
    if (visible) {
      if (!cJSON_IsBool(visible)) {
        error_code = "bad_request";
        return false;
      }
      edit.has_visible = true;
      edit.visible = cJSON_IsTrue(visible);
    }
    const cJSON *titles = onion_cjson::item(entry, "titles");
    if (titles) {
      if (!cJSON_IsArray(titles)) {
        error_code = "bad_request";
        return false;
      }
      edit.has_titles = true;
      const cJSON *id = nullptr;
      cJSON_ArrayForEach(id, titles) {
        if (!cJSON_IsString(id)) {
          error_code = "bad_request";
          return false;
        }
        edit.titles.emplace_back(id->valuestring);
      }
    }
    edits.push_back(std::move(edit));
  }
  for (const int slot : order)
    if (std::find(used.begin(), used.end(), slot) == used.end()) {
      error_code = "bad_request";
      return false;
    }

  /* checked: now the changes */
  bool ok = true;
  for (const int slot : deletes)
    ok = HomeTabsStore::DeleteSlot(slot) && ok;
  for (const int slot : creates) {
    std::string name;
    for (const TabEdit &e : edits)
      if (e.slot == slot && e.has_name)
        name = e.name;
    ok = HomeTabsStore::CreateNamed(slot, name) && ok;
  }
  for (const TabEdit &e : edits) {
    if (e.has_name)
      ok = HomeTabsStore::RenameSlot(e.slot, e.name) && ok;
    if (e.has_icon)
      ok = HomeTabsStore::SetSlotIcon(e.slot, e.icon) && ok;
    if (e.has_visible)
      ok = HomeTabsStore::SetVisible(e.slot, e.visible) && ok;
    if (e.has_titles)
      ok = HomeTabsStore::SetTitles(e.slot, e.titles) && ok;
  }
  if (!order.empty())
    ok = HomeTabsStore::SetOrder(order) && ok;
  shellui_request_home_reload(); /* once: the store's own requests join it */
  if (!ok) {
    error_code = "conflict";
    return false;
  }
  result = onion_cjson::print_owned(state_json());
  return true;
}

} // namespace

void home_tabs_register() {
  remote_register("home_tabs.get", get_op, true);
  remote_register("home_tabs.set", set_op, true);
}

} // namespace RemoteBridge::detail
