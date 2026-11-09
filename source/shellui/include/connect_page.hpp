/* Toolbox > Connect from PC & Phone: the page (a card with the address and
 * its QR code, the web server switch, the port) and its state. The server
 * itself runs in the util daemon; this side only shows it and changes the
 * two settings. Implementation: connect_page.cpp. */
#pragma once

#include "monodef.h"

#include <string>

void generate_connect_xml(std::string &xml);
/* Registers the web remote's op presence.hidden (Discord Rich Presence's
   per-game hide list). Once, from RemoteBridge::Tick. */
void connect_presence_register();
/* OnPreCreate of the page: remembered so its pop is recognised. */
void connect_bind_page(MonoObject *page);
/* True when `outgoing` is the Connect page; the card is let go then. */
bool connect_handle_popping(MonoObject *outgoing);
/* UserCustomElementUI.Reset of a row on the page: builds the card into the
   row's ListPanelItem (once per item). */
void connect_attach_card(const std::string &id, MonoObject *item);

namespace ConnectPage {
/* Every frame (UI thread): refreshes the card while it is shown. */
void Tick();
} // namespace ConnectPage
