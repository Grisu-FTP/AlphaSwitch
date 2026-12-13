#pragma once

// **The second screen of a paired Switch in Dual Screen**: the tabs, and the page
// under them. This console lays it out, as it does every GUI, and sends it as
// quads; only the map is the gamepad's own work (map_screen.hpp), and all there
// is of it here is the room it goes in.
//
//     +--------------------------------------------------+
//     | [ Map ] [ Inventory ] [ Creative ]               |
//     |  the map, or the window that is open             |
//     +--------------------------------------------------+
//
// **The page and the open window are one thing**: to go to the Inventory page is
// to open the inventory, and to leave it is to close it. `App` opens and closes,
// and tells this which page that makes.
//
// **A finger works it at any time**, and the player goes on walking. The buttons
// are its only while it has the focus: `-` gives it that on whatever page it is,
// X with the inventory, and `-` or B takes it away and leaves the page as it is. In
// between L and R change the page and the player stands still. After AlphaU's
// bottom_screen.

#include "core/settings/world_settings.hpp"
#include "platform/switch/container.hpp"
#include "platform/switch/creative.hpp"
#include "platform/switch/gui_draw.hpp"

namespace mc::nx {

class BottomScreen {
public:
    enum class Page { Map, Inventory, Creative };

    // Nothing up and no focus: another world, or another player's style.
    void reset();
    // Spectator has no inventory, and only Creative has the palette.
    void setGamemode(settings::Gamemode mode);

    Page page() const { return page_; }
    void setPage(Page page);
    int pageCount() const { return hasInventory_ ? (hasPalette_ ? 3 : 2) : 1; }
    // The page `delta` further, round the ones there are.
    Page pageStep(int delta) const;
    // The tab at a place on the screen, or -1.
    int tabAt(int x, int y) const;

    void setFocused(bool focused) { focused_ = focused; }
    bool focused() const { return focused_; }
    // For a screen that is never given the buttons: it says nothing of them.
    void setTouchOnly(bool touchOnly) { touchOnly_ = touchOnly; }

    // Where a window's corner goes: in the middle of the page.
    static void origin(const GuiDraw::List& list, int width, int height, int* x, int* y);

    // The page's ground, the tabs and the focus's frame. A window goes over it.
    void build(GuiDraw& gui, GuiDraw::List* list) const;

    static constexpr int kTabHeight = 18;
    static constexpr int pageTop() { return kTabHeight + 2; }
    static constexpr int pageBottom(int height) { return height - 2; }

private:
    static constexpr int kTabWidth = 78;

    Page page_ = Page::Map;
    bool hasInventory_ = true;
    bool hasPalette_ = false;
    bool focused_ = false;
    bool touchOnly_ = false;
};

// **What the television shows of the focus**: a picture of a console with an arrow
// into it, where the window would have been.
void drawGamepadHint(GuiDraw& gui, GuiDraw::List* list);

}  // namespace mc::nx
