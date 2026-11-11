/* Copyright (C) 2025 OnionHEN / LightningMods
 *
 * Legacy Settings passes the actual UI3 ListPanelItem to
 * UserCustomElementUI.Reset. Sony later stores that same Widget in
 * ElementCreatedEventArgs for OnPostCreate, where stock pages append custom
 * panels. Hooking Reset gives the dynamic page the same parent Widget without
 * replacing a global PostCreate dispatcher.
 */

#include "external_symbols.hpp"
#include "hooked_funcs.hpp"
#include "progress_dialog.hpp"
#include "plugin_progress.hpp"
#include "payload_progress.hpp"
#include "shellui_state.hpp"
#include "update_progress.hpp"
#include "update_card.hpp"
#include "connect_page.hpp"
#include "x5guard/diag.hpp"

namespace {

void call_original(MonoObject *instance, MonoObject *item) {
  if (oUserCustomElementReset)
    oUserCustomElementReset(instance, item);
}

MonoObject *get_setting_element(MonoObject *instance) {
  if (!instance || !mono_class_from_name ||
      !mono_class_get_property_from_name || !mono_property_get_get_method ||
      !mono_runtime_invoke) {
    return nullptr;
  }

  MonoImage *legacy_image = getDLLimage(legacy_dec.c_str());
  MonoClass *base_class =
      legacy_image ? mono_class_from_name(legacy_image, UI3_dec.c_str(),
                                          "ElementUIBase")
                   : nullptr;
  MonoProperty *property = base_class
                               ? mono_class_get_property_from_name(base_class,
                                                                   "Element")
                               : nullptr;
  MonoMethod *getter = property ? mono_property_get_get_method(property) : nullptr;
  if (!getter)
    return nullptr;

  MonoObject *exc = nullptr;
  MonoObject *element = mono_runtime_invoke(getter, instance, nullptr, &exc);
  return exc ? nullptr : element;
}

} // namespace

void UserCustomElementReset_Hook(MonoObject *instance, MonoObject *item) {
  call_original(instance, item);

  if (!shellui_hooks_are_ready() || !instance || !item) {
    return;
  }

  if (g_ui.active_page != toolbox::Page::CheatProgress &&
      g_ui.active_page != toolbox::Page::PluginProgress &&
      g_ui.active_page != toolbox::Page::PayloadProgress &&
      g_ui.active_page != toolbox::Page::HenUpdateProgress &&
      g_ui.active_page != toolbox::Page::HenUpdate &&
      g_ui.active_page != toolbox::Page::Connect) {
    return;
  }

  MonoObject *element = get_setting_element(instance);
  if (!element) {
    LOG_ERROR("progress_ui3: UserCustomElementUI.Element unavailable");
    X5Guard::Diag::Note(X5Guard::Diag::Kind::Field, "ElementUIBase.Element", false,
                        "getter missing or threw", "ProgressPanel");
    return;
  }
  const std::string id = GetPropertyValue(element, "Id");
  LOG_DEBUG("progress_ui3: UserCustomElementUI.Reset id=%s page=%u",
            id.c_str(), static_cast<unsigned>(g_ui.active_page));

  if (g_ui.active_page == toolbox::Page::CheatProgress) {
    cheat_progress_attach_panel(id, item);
  } else if (g_ui.active_page == toolbox::Page::PluginProgress) {
    plugin_progress_attach_panel(id, item);
  } else if (g_ui.active_page == toolbox::Page::PayloadProgress) {
    payload_progress_attach_panel(id, item);
  } else if (g_ui.active_page == toolbox::Page::HenUpdateProgress) {
    update_progress_attach_panel(id, item);
  } else if (g_ui.active_page == toolbox::Page::HenUpdate) {
    update_attach_card(id, item);
  } else if (g_ui.active_page == toolbox::Page::Connect) {
    connect_attach_card(id, item);
  }
}

