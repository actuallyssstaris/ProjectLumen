#pragma once

struct MonoImage;

namespace AniketosTheme::HomeTiles {

void Install(MonoImage *react_pui, MonoImage *pui);
void Tick();
/* round 5: the system focus frame's line thickness in pixels
   (FocusRenderWidget.LineThickness, read by name at Install), 0 unknown */
float FrameLinePixels();

} // namespace AniketosTheme::HomeTiles
