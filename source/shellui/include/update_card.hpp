/* Toolbox > HEN Update Manager & Launcher: two cards (HEN update and Y2JB
 * launcher), drawn with UI3 widgets like Connect from PC & Phone. They poll
 * util while the page is open; the native rows under each card start the
 * jobs. Implementation: update_card.cpp. */
#pragma once

#include "monodef.h"

#include <string>

inline constexpr const char *kUpdateCardId = "id_update_card";
inline constexpr const char *kLauncherCardId = "id_launcher_card";

void update_bind_page(MonoObject *page);
/* True when `outgoing` is the HEN Update page; the card is let go then. */
bool update_handle_popping(MonoObject *outgoing);
/* UserCustomElementUI.Reset: `item` is the row the card hangs in. */
void update_attach_card(const std::string &id, MonoObject *item);

namespace UpdateCard {
void Tick();
} // namespace UpdateCard
