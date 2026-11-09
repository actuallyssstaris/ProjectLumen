#pragma once

#include "ps5_settings_ui.hpp"
#include "monodef.h"

#include <functional>

namespace onion::shellui::settings {

using PageSource = std::function<bool(ps5ui::Node &)>;
// Called while serving initial XML. The source must not navigate or publish.
std::string publish(const ps5ui::Node &model, PageSource source);
void bind(MonoObject *page);
// focus: element to focus afterwards; empty keeps the focused element.
void refresh(MonoObject *page, const std::string &focus = {});
// Redraws whichever live page the TV shows now (after a change made elsewhere).
void refresh_shown();
void release(MonoObject *page);
// Writes one element's value and redraws it, on any page (also one that
// cannot be live-refreshed). UI thread, never from inside its own OnPress.
bool set_value(MonoObject *page, const std::string &id, const std::string &value);
// Id of a page (its SettingList id) and of its focused element; empty when
// unknown.
std::string page_id(MonoObject *page);
std::string focused(MonoObject *page);

} // namespace onion::shellui::settings
