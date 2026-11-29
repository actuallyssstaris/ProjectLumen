/* Tailscale: puts the console on your tailnet with ps5upload's C node
 * (third_party/tailnet). Only Remote Play and the web UI are reachable over
 * it, plus FTP and payload sending when turned on. */
#pragma once

#include <string>

namespace lumen::tailscale {

/* From the settings: starts, restarts or stops the node. The web UI is only
   served over the tailnet while it has a PIN. */
void apply(bool enabled, bool ftp, bool payloads, int web_port, bool web_pin);
/* Signs in with a pre-auth key (empty: show a login link instead). */
bool login(const std::string &auth_key);
/* Forgets this console's node keys. */
bool logout();
/* {"enabled","state","address","name","login_url","error","web","ftp",
    "payloads","peers"} */
std::string status_json();

} // namespace lumen::tailscale
