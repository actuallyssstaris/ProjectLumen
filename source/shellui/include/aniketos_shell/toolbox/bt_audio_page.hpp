/* Toolbox > System & Hardware > Bluetooth headphones (bt_audio.xml): the
 * switch for the console's sound on Bluetooth headphones, what the util
 * daemon's Bluetooth audio engine is doing, the search for new headphones
 * and the paired ones. The page asks util for its state once a second while
 * it is shown and redraws its rows when that changes.
 * Implementation: bt_audio_page.cpp; the engine: source/bt_audio. */
#pragma once

#include <string>

namespace BtAudioPage {

void GenerateXml(std::string &xml);
/* UI thread, every frame. */
void Tick();

} // namespace BtAudioPage
