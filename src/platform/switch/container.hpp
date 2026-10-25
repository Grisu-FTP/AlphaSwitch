#pragma once

// **The container screen**: a1.1.2's own 176 x 166 window, drawn out of the
// texture pack's `gui/inventory.png` and its three neighbours.
//
// Everything that decides an outcome is core's: `item::ContainerSession` is
// the model of `lo`, `hx`, `id` and `ea`, `item::clickSlot` is what a click
// does, and `gui::buildContainerArt` is where every slot and every rectangle
// of the sheet is. This class is the half core cannot have -- a texture of
// rasterised icons, quads, and a GamePad.
//
// **It used to be laid out in the 3DS bottom screen's 320 x 240**, on
// `gui::buildContainerLayout`, with 24-pixel slots drawn as flat fills. That
// layout is still core's and still right for a 3DS: a 176-pixel window on a
// 320-pixel resistive screen is an 18-pixel target for a fingertip. It is not
// right here. a1.1.2's window fits twice over on either of this console's
// screens, and the pack's art is drawn for it and for nothing else -- so this
// screen is the game's own, and the pack's inventory picture is the picture
// the player sees. See docs/wiiu-port.md: port what a1.1.2 decided, not what
// the 3DS's limits forced.
//
// **A pack with no window art gets the same window drawn as fills.** The art
// is a panel with sockets punched in it and `ContainerArt` already says where
// every socket is, so the fallback is a1.1.2's own greys over the same
// rectangles rather than a second, worse copy of the picture.
//
// The window is drawn wherever the caller puts it -- centred over the darkened
// world on the television, and inside the GamePad's own page on the bottom
// screen, which is the one a finger reaches.

#include "core/gui/container_art.hpp"
#include "core/gui/paint.hpp"
#include "core/item/container_session.hpp"
#include "core/item/inventory.hpp"
#include "core/tick/tick_world.hpp"
#include "core/util/types.hpp"
#include "platform/switch/gpu.hpp"
#include "platform/switch/gui_draw.hpp"
#include "platform/switch/gui_sheets.hpp"

#include <vector>

namespace mc::nx {

// One frame of GamePad, as the screen means it.
struct ContainerInput {
    bool close = false;        // B, which backs out of every screen here
    bool click = false;        // A pressed, or a touch
    bool rightClick = false;   // Y pressed
    bool rightHeld = false;    // Y held: makes a touch the right click
    // **X is the shift-click** -- `quickMove`, the whole stack straight to the
    // other half of the screen. X opened this screen and B closes it, so while
    // it is up X has nothing else to do, and this is the one thing a container
    // screen is asked for more than any other.
    bool quickMove = false;    // X or ZR pressed
    bool quickMoveHeld = false;  // ...held: makes a touch the shift-click
    int stepX = 0;             // d-pad / left stick, -1, 0 or +1
    int stepY = 0;
    bool touched = false;      // a new touch this frame
    // Where it landed, in the window's own pixels -- so the caller, which is
    // the only thing that knows where it drew the window, does the subtraction
    // and this does not have to learn about either screen's layout.
    int touchX = 0, touchY = 0;
};

class ContainerScreen {
public:
    ~ContainerScreen() { shutdown(); }

    // `terrainRgba` and `itemsRgba` are the two 256 x 256 sheets item icons
    // are cut from, as Hud takes them; they are copied.
    bool init(const std::vector<u8>& terrainRgba, const std::vector<u8>& itemsRgba);
    void shutdown();
    void setSheets(const std::vector<u8>& terrainRgba, const std::vector<u8>& itemsRgba);

    // **One animated tile of the items sheet, patched into this screen's own
    // copy.** The compass is a `TextureFX` and not an item (see
    // core/texture/compass_fx.hpp), so the needle only moves where the face is
    // rewritten -- and these icons are rasterised by the CPU out of the copy
    // here, not sampled from the GPU's sheet, so `Renderer::setItemsTile` does
    // not reach them. The redraw is forced rather than trusted to the
    // inventory's serial: nothing about what the player is holding changed.
    void setAnimatedItemsTile(int tile, const u8* texels);

    bool isOpen() const { return session_.isOpen(); }
    // The model behind the screen, for a caller that needs to know what it is on.
    const item::ContainerSession& session() const { return session_; }
    const gui::ContainerArt& art() const { return art_; }

    // `lo`. The cursor starts on the first slot of the hand, which is where
    // the player was already looking.
    void openInventory();

    // **The three screens a block opens** -- `hx` the workbench, `id` the
    // furnace and `ea` a chest, named by `TickWorld::ContainerKind` because that
    // is the seam the click comes through. False, and nothing opened, when the
    // block is not the container it should be: broken, or out of a resident
    // column, between the click and this call.
    //
    // The cursor starts on the first slot that *takes* a stack -- a crafting
    // grid's first cell rather than its take-only result -- which is where the
    // player who clicked the block is about to put something.
    bool openBlock(tick::TickWorld& world, tick::TickWorld::ContainerKind kind, i32 x, int y,
                   i32 z);

    // **The fourth, and it is a chest with no cell.** `EntityMinecart` implements
    // `IInventory` itself, so a chest minecart opens `GuiChest` on the entity --
    // same window, same rules, addressed by the cart's stable id. False when
    // that id is not a live chest cart, which is what a cart broken between the
    // click and this call looks like. See core/item/container_session.hpp.
    bool openMinecartChest(entity::MinecartSystem& carts, u32 cartId);

    // Closes and writes what the screen was holding -- the stack on the cursor
    // and anything left in the crafting grid -- into `out`, returning how many
    // stacks that is. a1.1.2 drops both on the ground; the caller has the pool.
    int close(item::ItemStack* out, int max);

    // One frame. `world` may be null. Returns true when the screen wants to
    // close (B, or the block it was on has gone).
    bool update(const ContainerInput& input, tick::TickWorld* world,
                item::Inventory& inventory);

    // Bumped whenever a click moved anything, so the caller can redraw its own
    // views of the inventory.
    u32 serial() const { return serial_; }

    // a1.1.2's `((width - xSize) / 2, (height - ySize) / 2)`: where the window
    // goes when it is centred in a screen of this size.
    void centredOrigin(int screenWidth, int screenHeight, int* x, int* y) const;
    // The middle of the slot the cursor is on, in window pixels, for the
    // inventory's player to look at. False when it is on no drawn slot.
    bool cursorCentre(int* x, int* y) const;

    // Appends the window to `list` with its top-left corner at (originX,
    // originY). `dim` draws a1.1.2's darkened backdrop behind it first, which
    // is what a screen over the world wants and a page on the GamePad, which
    // has nothing behind it, does not.
    void build(GuiDraw& gui, GuiDraw::List* list, const GuiSheets& sheets,
               const item::Inventory& inventory, bool dim, int originX, int originY);

private:
    void rebuildArt();
    void redrawIcons(const item::Inventory& inventory);
    // The window with no pack art behind it: a1.1.2's panel and its sockets,
    // drawn as fills over the rectangles `art_` already names.
    void drawPanel(GuiDraw& gui, GuiDraw::List* list, int originX, int originY);
    void drawIcon(GuiDraw& gui, GuiDraw::List* list, int cell, int x, int y, int count);
    void drawChestScrollBar(GuiDraw& gui, GuiDraw::List* list, int originX, int originY);
    // **A chest cluster taller than the jar's own window scrolls under it.**
    // `container.png` is drawn for six rows at most -- a double chest -- and
    // `tick::chestInventoryParts` gathers up to five chests, so a row of three
    // is nine rows and the last three of them get a zero-sized rectangle:
    // drawn by nothing, hit by nothing (see core/gui/container_art.hpp). These
    // two move the window instead, so no slot is unreachable. `scrollChest`
    // moves it by `rows` and answers whether it could; `scrollAtChestEdge` is
    // it applied to a d-pad press that is about to leave the window.
    bool scrollChest(int rows);

    bool scrollAtChestEdge(int dy);

    item::ContainerSession session_;
    gui::ContainerArt art_;
    Texture icons_[2];  // alternated, so a redraw never lands under the GPU
    int current_ = 0;
    int cursor_ = 0;
    // The top chest row the window shows. Zero on every screen that fits, which
    // is every screen but a cluster of three chests or more.
    int chestScroll_ = 0;
    u32 serial_ = 1;
    u32 drawnSerial_ = 0;
    std::vector<u8> terrain_, items_;
    // The icon sheet is rasterised into this and then converted into the
    // texture; it is held so a redraw allocates nothing. See redrawIcons.
    std::vector<gui::Pixel> scratch_;
};

}  // namespace mc::nx
