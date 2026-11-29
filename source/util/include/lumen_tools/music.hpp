/* Downloads the Spotify player and Kabuki from their GitHub release. */
#pragma once

#include <string>

namespace lumen::music {

/* Starts a download. Returns false if one is already running. */
bool get();
/* {"state": idle|running|ok|error, "version", "error", "installed"} */
std::string status_json();

} // namespace lumen::music
