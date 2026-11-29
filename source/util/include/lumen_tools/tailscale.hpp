/* Runs the Tailscale node. */
#pragma once

#include <string>

namespace lumen::tailscale {

/* Starts, restarts or stops the node to match the settings. */
void apply(bool enabled, bool ftp, bool payloads, int web_port, bool web_pin);
/* Signs in with a key, or asks for a login link when the key is empty. */
bool login(const std::string &auth_key);
/* Forgets this console's node keys. */
bool logout();
/* {"enabled","state","address","name","login_url","error","web","ftp",
    "payloads","peers"} */
std::string status_json();

} // namespace lumen::tailscale
