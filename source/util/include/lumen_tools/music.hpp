/* Music during games: librespot-ps5 (a Spotify Connect receiver) and Kabuki
 * (its control centre), both by stupiditytries, GPL-3.0. They are downloaded
 * only when asked for, from their own GitHub release, into the payloads. */
#pragma once

#include <string>

namespace lumen::music {

/* Downloads the latest release in the background. False when one runs. */
bool get();
/* {"state": idle|running|ok|error, "version", "error", "installed"} */
std::string status_json();

} // namespace lumen::music
