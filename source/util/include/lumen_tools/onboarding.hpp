/* First-run setup as home-screen tiles. Until setup is done, a "Lumen Setup"
 * tile opens the setup page in the console's browser. Finishing it swaps that
 * tile for a "Lumen" tile that opens the web UI. ShadowMountPlus puts both on
 * the home screen from /data/homebrew. */
#pragma once

#include <string>

namespace lumen::onboarding {

/* At util start: writes the right tile and opens setup the first time. */
void start();
/* {"done", "onionhen", "aniketos"} */
std::string status_json();
/* import: "onionhen", "aniketos" or "". Marks setup done and swaps the tiles. */
bool finish(const std::string &import);

} // namespace lumen::onboarding
