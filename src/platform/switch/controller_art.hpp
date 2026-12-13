#pragma once

// **The controllers as small pictures**, for the Controllers screen and for the
// two icons that say how to get there: ours, written in the code in the menus'
// palette, and painted once onto a sheet `GuiSheets` keeps.
//
// A Joy-Con carries a small dot in its own colour; the first and the second kind look different, as they do in the hand.

#include "core/play/player_slots.hpp"
#include "platform/switch/gui_draw.hpp"

namespace mc::nx {

// The sheet the rest are cut from.
bool buildControllerArt(Texture* sheet);

// A controller, in the `gui::kPadArtWidth` x `gui::kPadArtHeight` box at (x, y).
void drawPadArt(GuiDraw& gui, GuiDraw::List* list, const Texture& sheet, int x, int y,
                const play::PadInfo& pad);

// The controller and the - button beside it, and the room the two take.
inline constexpr int kControllersIconsGap = 4;
inline constexpr int kControllersIconsWidth = 18 + kControllersIconsGap + 12;
inline constexpr int kControllersIconsHeight = 12;
void drawControllersIcons(GuiDraw& gui, GuiDraw::List* list, const Texture& sheet, int x, int y);

// Out of the other console's menu, and away from that console altogether: each
// `gui::kPadPanelIconEdge` square.
void drawExitIcon(GuiDraw& gui, GuiDraw::List* list, const Texture& sheet, int x, int y);
void drawDisconnectIcon(GuiDraw& gui, GuiDraw::List* list, const Texture& sheet, int x, int y);

// **The four lights of a controller**, as they are lit on the real one, so that
// a glance at the hand finds the square: one for the console's No. 1, two for
// No. 2, and above four its own patterns. `gui::kPadLightsWidth` wide; `pad` is
// `play::PadInfo::id`.
void drawPadLights(GuiDraw& gui, GuiDraw::List* list, int x, int y, int pad);

// The round picture of somebody who has none: a grey head and shoulders, or
// nothing in it where there is no room for them.
void drawNobody(GuiDraw& gui, GuiDraw::List* list, const Texture& sheet, int x, int y, int edge);

}  // namespace mc::nx
