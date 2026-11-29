/* Game patches: the PS-Game-Patch bundle is kept in /data/lumen/patches.
 * activate() links it into /data/user/patches, where ps-patch-system reads. */
#pragma once

#include <string>

namespace lumen::game_patches {

/* False when a download already runs. */
bool sync();
/* {"state": idle|running|ok|error, "written", "error"} */
std::string status_json();
/* Links the patches in for the engine. Returns how many files. */
int activate();

} // namespace lumen::game_patches
