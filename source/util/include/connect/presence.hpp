#pragma once

/* Toolbox > Connect from PC & Phone > Discord Rich Presence: the running
   title for PC companion apps. While on, util serves the etaHEN-compatible
   port 8000 (one line per title, include/remote_presence.hpp); GET
   /api/v1/presence and the SSE `presence` event work whenever the web server
   runs. Implementation: connect/api/presence.cpp. */

#include <string>

namespace web {

/* LoadSettings() on every util reload: starts or stops the port 8000 server
   and takes the privacy settings (show: remote_presence::Show; hidden: the
   Hidden games title ids). Idempotent; returns within ~1 s. */
void presence_apply(bool enabled, int show, const std::string &hidden);

/* The setting as last applied; any thread (mDNS TXT rp=1). */
bool presence_enabled();

/* The running title as just polled ("" = none); on a change it records when it
   started, sends the SSE `presence` event and wakes the port 8000 clients. */
void presence_seen(const std::string &title_id);

} // namespace web
