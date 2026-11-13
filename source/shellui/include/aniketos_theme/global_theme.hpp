#pragma once

#include "aniketos_theme/color.hpp"

#include <cstdint>

namespace AniketosTheme::GlobalTheme {

// The global-customization page owns this source while enabled. Every
// surface consumes the same timestamp, so its animation phase stays aligned.
bool Active();
bool Animated();
RGB Color(uint64_t monotonic_ms);
// Themes: whether it colours the interface's own look (background, panels,
// focus outline, clock). Not while a theme's look is on (ThemeLook): the
// theme owns those, and the global theme keeps colouring the Shell Menu.
bool OwnsLook();
bool LookAnimated();

} // namespace AniketosTheme::GlobalTheme
