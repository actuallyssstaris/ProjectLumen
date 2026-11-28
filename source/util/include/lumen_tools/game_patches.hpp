/* Game patches: downloads the PS-Game-Patch bundle into /data/user/patches,
 * where ps-patch-system applies them. */
#pragma once

#include <string>

namespace lumen::game_patches {

/* False when a download already runs. */
bool sync();
/* {"state": idle|running|ok|error, "written", "error"} */
std::string status_json();

} // namespace lumen::game_patches
