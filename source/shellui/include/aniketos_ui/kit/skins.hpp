/* Kabuki kit: the painted skins (card, shadow, discs, rings, pills, veil...)
 * as straight-alpha RGBA pixels. Pure C++, host-tested; the console uploads
 * them once as a Texture2D per kind and size.
 *
 * Ported and adapted from Kabuki (https://github.com/stupiditytries/kabuki-ps5,
 * src/ui/native_layout.hpp), Copyright (C) stupiditytries, GPL-3.0-or-later.
 */
#pragma once

#include "aniketos_ui/kit/kit.hpp"

#include <cstdint>
#include <vector>

namespace AniketosUI::Kit {

/* The picture's size in pixels for a w x h unit box shown at `px_per_unit`.
   Smooth skins (veil, glow, separator) are small and stretched; large smooth
   ones (card, shadow) are painted at most one pixel per unit. */
void SkinSize(Skin kind, float w, float h, float px_per_unit, int &pw, int &ph);
/* pw * ph * 4 bytes; `radius` in units (the corner of Card, Shadow, Rounded,
   Ring; ignored by the others). */
std::vector<unsigned char> SkinPixels(Skin kind, float w, float h, float radius,
                                      int pw, int ph);
/* One picture per key: kind, pixel size and radius. */
uint64_t SkinKey(Skin kind, int pw, int ph, float radius);
/* The console's focus ring colour at `degrees` clockwise from the right. */
Rgb RingColour(float degrees);

} // namespace AniketosUI::Kit
