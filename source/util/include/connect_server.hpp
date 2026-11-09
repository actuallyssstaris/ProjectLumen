#pragma once

#include <string>

/* Toolbox > Connect from PC & Phone: the console's own web server in the util
   daemon; LoadSettings() calls apply on every reload. It serves the site
   embedded from util/assets/connect_site and the /api/v1 remote-control API.
   Facade: connect_server.cpp; the server itself: util/source/connect/. */

/* Starts, stops or moves the server to `port`. `pin` "" = no PIN, else the
   digits the page asks for; a new PIN logs every browser out. `trust_all`:
   every browser counts as approved on the TV. `hostname`: the .local name
   setting ("" = automatic); the mDNS responder runs while the server does.
   `device_days`: how long new paired browsers keep identity reads (0 = never).
   Idempotent; returns within ~2 s. */
void connect_server_apply(bool enabled, int port, const std::string &pin,
                          bool trust_all, const std::string &hostname,
                          int device_days);
/* {"state":"off|running|port_busy|failed","port":N,"ip":"a.b.c.d",
   "requests":N,"uptime":S,"pin":bool,"host":"ps5-x"}; ip is "" without a
   network; host (without ".local") is "" until the name is announced. */
std::string connect_server_status_json();
std::string connect_server_devices_json();
bool connect_server_device_revoke(const std::string &id);
bool connect_server_devices_revoke_all();
