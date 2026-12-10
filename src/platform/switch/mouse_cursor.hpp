#pragma once

// **The mouse mode's pointer over the menus and the sign editor**: a pixel-art
// arrow in GUI pixels, so it grows with the GUI scale like every other thing on
// the screen and is as blocky as they are. Black outline, white body, the
// GUI's own #C6C6C6 on the shaded edges, and a half-black drop shadow one pixel
// down and right, the way a1.1.2 shadows its text.
//
// The container window and the Creative palette keep their own pointer (the
// boxed crosshair in `ContainerScreen::drawPointer`); the mouse moves that one
// there, because it is the one that says which slot a click lands in.

#include "platform/switch/gui_draw.hpp"

namespace mc::nx {

// The arrow with its tip, the hot spot, on GUI pixel (x, y).
void drawMouseCursor(GuiDraw& gui, GuiDraw::List* list, int x, int y);

}  // namespace mc::nx
