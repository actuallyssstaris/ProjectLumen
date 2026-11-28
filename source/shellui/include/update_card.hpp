/* Toolbox > Lumen Update: one card drawn with UI3 widgets. It polls util
 * while the page is open. Implementation: update_card.cpp. */
#pragma once

#include "monodef.h"

#include <string>

inline constexpr const char *kUpdateCardId = "id_update_card";

void update_bind_page(MonoObject *page);
/* True when `outgoing` is the HEN Update page; the card is let go then. */
bool update_handle_popping(MonoObject *outgoing);
/* UserCustomElementUI.Reset: `item` is the row the card hangs in. */
void update_attach_card(const std::string &id, MonoObject *item);

namespace UpdateCard {
void Tick();
} // namespace UpdateCard
