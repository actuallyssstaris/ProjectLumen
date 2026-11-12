/* Kabuki kit: the console's own UI sounds by name. UI thread only.
 *
 * Adapted from Kabuki (https://github.com/stupiditytries/kabuki-ps5,
 * src/shellui/native-worker.inc), Copyright (C) stupiditytries,
 * GPL-3.0-or-later.
 */
#pragma once

#include "aniketos_ui/kit/kit.hpp"

namespace AniketosUI::Kit {

/* Silent when the Shell Menu's sounds setting is off. Each route that fails
   (a missing class, a throw) is dropped alone and the next one is tried. */
void PlaySound(Sound sound);
/* Frees the sound assets and the private resource registration. */
void ReleaseSounds();

} // namespace AniketosUI::Kit
