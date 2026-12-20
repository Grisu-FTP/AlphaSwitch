// What one player sees and has open. See player_view.hpp.

#include "platform/switch/player_view.hpp"

#include "core/block/collision.hpp"
#include "core/diag/section_timer.hpp"
#include "core/entity/player_vitals.hpp"
#include "core/gui/player_doll.hpp"
#include "core/item/use.hpp"
#include "core/net/world_server.hpp"
#include "core/play/watch_play.hpp"
#include "core/render/player_model.hpp"
#include "core/texture/atlas_image.hpp"
#include "core/texture/entity_skins.hpp"
#include "core/texture/tile_alpha.hpp"
#include "core/util/math_helper.hpp"
#include "core/tick/tick_world.hpp"
#include "platform/switch/clock.hpp"
#include "platform/switch/log.hpp"
#include "platform/switch/menu.hpp"

#include <algorithm>
#include <cmath>
#include <string>

namespace mc::nx {

namespace {

constexpr float kFovDegrees = 70.0f;  // a1.1.2's

}  // namespace

float stickDeadzone(float v)
{
    constexpr float kDead = 0.12f;
    if (std::fabs(v) < kDead) {
        return 0.0f;
    }
    return (v - std::copysign(kDead, v)) / (1.0f - kDead);
}

bool PlayerView::init(const Shared& with, const std::vector<u8>& terrain,
                      const std::vector<u8>& items)
{
    shared = &with;
    hud = std::make_unique<Hud>();
    container = std::make_unique<ContainerScreen>();
    creative = std::make_unique<CreativeScreen>();
    compass = std::make_unique<texture::CompassTexture>();
    compassTile = texture::compassTile();
    setCompassFace(items);
    return hud->init(*shared->sheets, terrain, items) && container->init(terrain, items)
           && creative->init(terrain, items);
}

void PlayerView::setSheets(const std::vector<u8>& terrain, const std::vector<u8>& items)
{
    hud->setSheets(terrain, items);
    container->setSheets(terrain, items);
    creative->setSheets(terrain, items);
    setCompassFace(items);
}

void PlayerView::setCompassFace(const std::vector<u8>& items)
{
    // **The pack's own compass face**, which the needle is drawn over every
    // tick -- so a pack that drew a compass keeps its face and gets a working
    // needle on it. `setBase` also forces the next tick to report a change, so
    // every consumer is handed the new pack's face rather than the old one's.
    if (compassTile >= 0 && items.size() == texture::kAtlasBytes) {
        u8 face[texture::kAtlasTilePixels * texture::kAtlasTilePixels * 4];
        texture::readTile(items.data(), compassTile, face);
        compass->setBase(face);
    }
}

void PlayerView::animateCompass(int ticks, double x, double z, float yaw)
{
    // Stepped once per tick rather than once per frame, which is a stated
    // deviation and not an oversight: the original's spring is driven from the
    // render loop, so its needle settles three times faster on a 60 fps client
    // than on a 20 fps one. core/texture/compass_fx.hpp has the reasoning; the
    // visible effect is a needle that takes about half a second to settle.
    // The loop runs every step even so -- the spring is a per-step thing, and
    // skipping steps would make a console dropping frames lag one that is not.
    //
    // **And only when a texel moved**, which `tick` answers. The spring keeps
    // converging long after the needle has stopped moving on a 16 x 16 tile,
    // and pushing anyway would repaint the whole hotbar band twenty times a
    // second for a picture already on the screen. The `|| moved` is after the
    // call on purpose: every tick due has to be stepped, whatever the last
    // one said.
    if (ticks > 0 && compassTile >= 0 && world.streamer != nullptr) {
        MC_SECTION("app.fxCompass");
        const world::LevelData& level = world.streamer->level();
        bool moved = false;
        for (int i = 0; i < ticks; ++i) {
            moved = compass->tick(level.spawnX, level.spawnZ, x, z, yaw) || moved;
        }
        if (moved) {
            // **Four consumers, because the tile is read four ways**: a compass
            // lying on the ground or held in the hand is a sprite the GPU
            // samples out of the uploaded sheet, and the hotbar, the inventory
            // and the palette rasterise their icons on the CPU out of their own
            // copies. None of them reads another's.
            shared->renderer->setView(view);
            shared->renderer->setItemsTile(compassTile, compass->texels());
            hud->setAnimatedItemsTile(compassTile, compass->texels());
            container->setAnimatedItemsTile(compassTile, compass->texels());
            creative->setAnimatedItemsTile(compassTile, compass->texels());
        }
    }
}

play::GameInput PlayerView::gameInput(const PadStatus& pad) const
{
    // **Not a press the menu already used.** The pause menu's A is Resume, and the
    // game frame that follows in the same pass sees the same A -- which is also
    // the throw. Whatever a menu took this frame is in `triggerTaken`.
    const u32 trigger = pad.trigger & ~triggerTaken;
    play::GameInput input;
    // The Controls row: which stick walks and which one turns.
    const PadVec2& move = controls.swapSticks ? pad.rightStick : pad.leftStick;
    const PadVec2& look = controls.swapSticks ? pad.leftStick : pad.rightStick;
    input.moveX = stickDeadzone(move.x);
    input.moveY = stickDeadzone(move.y);
    input.lookX = stickDeadzone(look.x);
    input.lookY = stickDeadzone(look.y);
    // **A mouse turns by the pointer's movement**, in its counts, +Y up as the
    // stick's is (the service's +Y is down the screen).
    if (mouse.present) {
        input.mouseTurnX = mouse.dx;
        input.mouseTurnY = -mouse.dy;
    }
    // **A container window takes both sticks**: the left is its pointer (see
    // `containerInput`) and the right would turn the player behind a screen
    // that is not looking at the world.
    // **So does the sign editor**: the left stick picks its line, and the
    // world behind it is the board's backdrop, not somewhere to walk or look.
    // **And so does the second screen while it has the buttons**: its player looks
    // down at it. A window open there without them is worked with a finger, and the
    // player walks on.
    if (uiTakesButtons()) {
        input.moveX = input.moveY = 0.0f;
        input.lookX = input.lookY = 0.0f;
        input.mouseTurnX = input.mouseTurnY = 0.0f;
    }
    // **B jumps and A throws**, which is Minecraft: Wii U Edition's own
    // arrangement and the one asked for here. A was jump through step 3
    // because nothing else wanted it; the drop is what wants it now, and a
    // drop on the button that is also jump would throw the hand away every
    // time the player cleared a fence.
    input.jump = (pad.hold & PAD_BUTTON_B) != 0;
    // The edge of the same button, for Creative's double-tap. See GameInput.
    input.jumpPressed = (trigger & PAD_BUTTON_B) != 0;
    input.dropPressed = (trigger & PAD_BUTTON_A) != 0;
    // Spectator has no jump and nothing to throw, so the same two buttons are
    // the flight's climb and dive -- B up, matching the jump it replaces.
    //
    // **Creative's flight dives on the sneak button instead**, and for two
    // reasons that agree. Y is the palette here and cannot also be the dive;
    // and jump-up, sneak-down is what the game Creative was taken from does, so
    // it is the pair a player arriving from one already has in their thumbs.
    // Both flights still *rise* on B, which is the thing the two movers must
    // not disagree about.
    //
    // **And while flying the sneak button is only the dive.** Sneaking is a
    // toggle here, and `applySneakSlowdown` scales the stick -- so a dive that
    // also latched the crouch would fly at a third of its speed for as long as
    // it took the player to notice and press it again.
    const bool creativeFlight = game != nullptr && game->flying();
    input.ascend = (pad.hold & PAD_BUTTON_B) != 0;
    // **Spectator dives on the sneak button too**, so every flight in the game
    // goes down on the same stick click, and Y is left free to be its speed-up.
    const bool spectating = game != nullptr && game->spectating();
    input.descend = (creativeFlight || spectating) && (pad.hold & PAD_BUTTON_STICK_R) != 0;
    input.fast = spectating && (pad.hold & PAD_BUTTON_Y) != 0;
    input.sneakPressed = !creativeFlight && !spectating && (trigger & PAD_BUTTON_STICK_R) != 0;
    input.viewPressed = (trigger & PAD_BUTTON_STICK_L) != 0;
    input.attackHeld = (pad.hold & PAD_BUTTON_ZR) != 0;
    input.attackPressed = (trigger & PAD_BUTTON_ZR) != 0;
    input.useHeld = (pad.hold & PAD_BUTTON_ZL) != 0;
    input.usePressed = (trigger & PAD_BUTTON_ZL) != 0;
    input.hotbarStep = ((trigger & PAD_BUTTON_R) != 0 ? 1 : 0)
                       - ((trigger & PAD_BUTTON_L) != 0 ? 1 : 0);
    // **A standard mouse's own buttons dig and place, and its wheel walks the
    // hotbar** -- up to the slot before, as a1.1.2's `changeCurrentItem` does.
    // A Joy-Con's are not read here: its shoulders are still the pad's, so ZR
    // digs whether or not the Joy-Con is on a table.
    if (mouse.present) {
        input.attackHeld = input.attackHeld || (mouse.mouseButtons & MOUSE_BUTTON_LEFT) != 0;
        input.attackPressed =
            input.attackPressed || (mouseStdPressed & MOUSE_BUTTON_LEFT) != 0;
        input.useHeld = input.useHeld || (mouse.mouseButtons & MOUSE_BUTTON_RIGHT) != 0;
        input.usePressed = input.usePressed || (mouseStdPressed & MOUSE_BUTTON_RIGHT) != 0;
        if (input.hotbarStep == 0 && mouse.wheel != 0) {
            input.hotbarStep = mouse.wheel > 0 ? -1 : 1;
        }
    }
    // **A screen with the buttons takes the hands, not the legs.** a1.1.2 keeps
    // its world running behind a container screen and so does this; what the
    // screen takes is the buttons that would otherwise dig, place, throw or
    // change the held slot, because those are the ones it is using. The right
    // stick still walks or looks (the left is the container's pointer, above).
    //
    // **Jump is the exception, and B is why.** B backs out of every screen in
    // this game, including this one, and it is also the jump; the two cannot
    // both have it. So while the screen is up the screen has it -- the sticks
    // still walk and look, and the player stands on the ground until they come
    // back. (a1.1.2 takes the whole keyboard here, so this is still less than
    // the original does.)
    if (uiTakesButtons()) {
        input.attackHeld = false;
        input.attackPressed = false;
        input.useHeld = false;
        input.usePressed = false;
        input.dropPressed = false;
        input.hotbarStep = 0;
        input.jump = false;
        input.jumpPressed = false;
        input.ascend = false;
        input.descend = false;
        input.fast = false;
        // The sneak toggle too: the stick click is not the screen's, and a
        // crouch latched behind a window is not one the player chose.
        input.sneakPressed = false;
        input.viewPressed = input.viewPressed && !secondUp;
    }
    // ...and for as long as the B that closed one is still down. See
    // `jumpLocked`.
    if (jumpLocked) {
        input.jump = false;
        // **And the gesture with it.** B is what closes a screen, so without
        // this the press that shut the palette would be the first half of a
        // double tap -- and the next ordinary jump would take off.
        input.jumpPressed = false;
        input.ascend = false;
    }
    return input;
}

// **A tap on the HUD's hotbar picks that slot**, on the handheld's touch screen.
// The bar is `Hud::build`'s: 182 x 22 GUI pixels centred on the bottom edge, a
// slot every 20. Only with no window up -- inside one, the touch is the window's.
int PlayerView::hotbarTouch()
{
    if (!touchNew || touchTaken || secondUp || uiTakesButtons() || game == nullptr
        || rules->gamemode == settings::Gamemode::Spectator || game->dead()) {
        return -1;
    }
    const int x = (touchX - list.originX) / list.scale;
    const int y = (touchY - list.originY) / list.scale;
    const int left = list.width / 2 - 91;
    if (y < list.height - 22 || y >= list.height || x < left || x >= left + 182) {
        return -1;
    }
    touchTaken = true;
    const int slot = (x - left - 1) / 20;
    return slot < 0 ? 0 : (slot >= item::kHotbarSlots ? item::kHotbarSlots - 1 : slot);
}

// The pad as the container screen means it. A touch is taken once, on the frame
// the finger lands -- the same edge `menuInput` takes.
ContainerInput PlayerView::containerInput(const PadStatus& pad, float dt)
{
    ContainerInput in;
    // **B backs out of this screen as it backs out of every other one.** B is
    // also jump, so the screen takes the button while it is up -- see
    // `gameInput`; a back button that jumped on the way out would be worse
    // than either of them alone.
    //
    // **And that is what frees X to be the shift-click.** X opened the screen
    // and used to close it too; with B doing the closing, the button that acts
    // *inside* a screen is no longer the one that throws the player out of it,
    // which is the same conclusion 3DAlpha reached. ZR keeps doing it as well:
    // it is the dig, which this screen has taken anyway, and it is where a
    // hand already is.
    const bool buttons = uiTakesButtons();
    in.fingerOnly = !buttons;
    // Less whatever has already been spent this frame -- see `triggerTaken`.
    const u32 trigger = buttons ? (pad.trigger & ~triggerTaken) : 0u;
    in.close = (trigger & PAD_BUTTON_B) != 0;
    in.click = (trigger & PAD_BUTTON_A) != 0;
    in.rightClick = (trigger & PAD_BUTTON_Y) != 0;
    in.clickHeld = buttons && (pad.hold & PAD_BUTTON_A) != 0;
    in.rightHeld = buttons && (pad.hold & PAD_BUTTON_Y) != 0;
    in.quickMove = (trigger & (PAD_BUTTON_X | PAD_BUTTON_ZR)) != 0;
    in.quickMoveHeld = buttons && (pad.hold & (PAD_BUTTON_X | PAD_BUTTON_ZR)) != 0;
    in.stepX = ((trigger & PAD_BUTTON_RIGHT) != 0 ? 1 : 0)
               - ((trigger & PAD_BUTTON_LEFT) != 0 ? 1 : 0);
    in.stepY = ((trigger & PAD_BUTTON_DOWN) != 0 ? 1 : 0)
               - ((trigger & PAD_BUTTON_UP) != 0 ? 1 : 0);
    // **The left stick is the pointer**, whichever stick the Controls row has
    // walking: the window takes it from the player (see `gameInput`).
    if (buttons) {
        in.pointerX = stickDeadzone(pad.leftStick.x);
        in.pointerY = -stickDeadzone(pad.leftStick.y);
        in.scrollY = -stickDeadzone(pad.rightStick.y);
    }
    if (in.pointerX != 0.0f || in.pointerY != 0.0f || in.stepX != 0 || in.stepY != 0) {
        mouseCursor = false;
    }
    // **The mouse is the pointer, and its buttons the clicks**: left is A,
    // right is Y, held as well as pressed, so a drag with a stack spreads it
    // as a1.1.2's does.
    if (buttons && mouseInWindow()) {
        int originX = 0, originY = 0;
        containerOrigin(&originX, &originY);
        in.mouseMoved = mouseMoved;
        in.mouseX = (mouseX - list.originX) / list.scale - originX;
        in.mouseY = (mouseY - list.originY) / list.scale - originY;
        in.click = in.click || (mousePressed & MOUSE_BUTTON_LEFT) != 0;
        in.rightClick = in.rightClick || (mousePressed & MOUSE_BUTTON_RIGHT) != 0;
        in.clickHeld = in.clickHeld || (mouseHeld & MOUSE_BUTTON_LEFT) != 0;
        in.rightHeld = in.rightHeld || (mouseHeld & MOUSE_BUTTON_RIGHT) != 0;
    }
    if (touchHeld) {
        int originX = 0, originY = 0;
        containerOrigin(&originX, &originY);
        in.touchHeld = true;
        const GuiDraw::List& list = windowList();
        in.heldX = (touchX - list.originX) / list.scale - originX;
        in.heldY = (touchY - list.originY) / list.scale - originY;
    }
    in.dt = dt;
    if (touchNew && !touchTaken) {
        touchTaken = true;
        // **Into the window's own pixels**, through the scaled GUI and then the
        // origin the window was drawn at.
        int originX = 0, originY = 0;
        containerOrigin(&originX, &originY);
        const GuiDraw::List& list = windowList();
        in.touched = true;
        in.touchX = (touchX - list.originX) / list.scale - originX;
        in.touchY = (touchY - list.originY) / list.scale - originY;
    }
    return in;
}

// The pad as the palette means it. The shape is `containerInput`'s and the
// once-a-frame touch edge is the same one; what differs is which button does
// what, because the two screens do different things -- see creative.hpp.
CreativeInput PlayerView::creativeInput(const PadStatus& pad, float dt)
{
    CreativeInput in;
    const bool buttons = uiTakesButtons();
    in.fingerOnly = !buttons;
    const u32 trigger = buttons ? (pad.trigger & ~triggerTaken) : 0u;
    // **B backs out, and Y does too**, which the container window does not
    // offer: Y is what opened this one, so the thumb that wants it shut is
    // already on it. B stays as well -- it is the way out of every screen in
    // this game and a player should not have to remember which they used.
    in.close = (trigger & PAD_BUTTON_Y) != 0 || (trigger & PAD_BUTTON_B) != 0;
    in.take = (trigger & PAD_BUTTON_A) != 0;
    in.give = (trigger & PAD_BUTTON_X) != 0;
    // ZL and ZR page.
    in.pageStep = ((trigger & PAD_BUTTON_ZR) != 0 ? 1 : 0)
                  - ((trigger & PAD_BUTTON_ZL) != 0 ? 1 : 0);
    // L and R pick the hand slot, as they walk the hotbar in the world. On the
    // second screen they are the tabs', and the right stick does it, as it does here.
    if (!secondUp) {
        in.handStep = ((trigger & PAD_BUTTON_R) != 0 ? 1 : 0)
                      - ((trigger & PAD_BUTTON_L) != 0 ? 1 : 0);
    }
    if (buttons) {
        in.pointerX = stickDeadzone(pad.leftStick.x);
        in.pointerY = -stickDeadzone(pad.leftStick.y);
        in.turnX = stickDeadzone(pad.rightStick.x);
        in.turnY = stickDeadzone(pad.rightStick.y);
    }
    in.dt = dt;
    in.stepX = ((trigger & PAD_BUTTON_RIGHT) != 0 ? 1 : 0)
               - ((trigger & PAD_BUTTON_LEFT) != 0 ? 1 : 0);
    in.stepY = ((trigger & PAD_BUTTON_DOWN) != 0 ? 1 : 0)
               - ((trigger & PAD_BUTTON_UP) != 0 ? 1 : 0);
    if (in.pointerX != 0.0f || in.pointerY != 0.0f || in.stepX != 0 || in.stepY != 0) {
        mouseCursor = false;
    }
    // The mouse points, left takes (A) and right gives the stack (X).
    if (buttons && mouseInWindow()) {
        int originX = 0, originY = 0;
        creativeOrigin(&originX, &originY);
        in.mouseMoved = mouseMoved;
        in.mouseX = (mouseX - list.originX) / list.scale - originX;
        in.mouseY = (mouseY - list.originY) / list.scale - originY;
        in.take = in.take || (mousePressed & MOUSE_BUTTON_LEFT) != 0;
        in.give = in.give || (mousePressed & MOUSE_BUTTON_RIGHT) != 0;
    }
    if (touchNew && !touchTaken) {
        touchTaken = true;
        int originX = 0, originY = 0;
        creativeOrigin(&originX, &originY);
        const GuiDraw::List& list = windowList();
        in.touched = true;
        in.touchX = (touchX - list.originX) / list.scale - originX;
        in.touchY = (touchY - list.originY) / list.scale - originY;
    }
    return in;
}

// Where the container window's top-left corner goes: a1.1.2's own centring over
// the darkened world.
void PlayerView::containerOrigin(int* x, int* y) const
{
    *x = 0;
    *y = 0;
    if (container == nullptr) {
        return;
    }
    if (secondUp) {
        const gui::ContainerArt& art = container->art();
        BottomScreen::origin(secondList, art.width, art.height, x, y);
        return;
    }
    // **Centred in the list rather than in the window**, because with a
    // television border those are different sizes and the window belongs to the
    // part the player can see. The list is opened at init and again every frame
    // in `draw`, and what it carries only changes when the display or the border
    // does -- so reading it a frame before the draw, which is when a touch is
    // read, is reading the same numbers.
    container->centredOrigin(list.width, list.height, x, y);
}

// The same for the palette. It is a different size, so it cannot share the
// container's answer.
void PlayerView::creativeOrigin(int* x, int* y) const
{
    *x = 0;
    *y = 0;
    if (creative == nullptr) {
        return;
    }
    if (secondUp) {
        BottomScreen::origin(secondList, creative->width(), creative->height(), x, y);
        return;
    }
    creative->centredOrigin(list.width, list.height, x, y);
}

// **Whether the pad's buttons are a screen's**: an open container window, the
// Creative palette or the sign editor. On the second screen it is the focus that
// takes them, whatever is open there.
bool PlayerView::uiTakesButtons() const
{
    if (secondUp && !signEditor.isOpen()) {
        return second.focused();
    }
    return (container != nullptr && container->isOpen())
           || (creative != nullptr && creative->isOpen()) || signEditor.isOpen();
}

void PlayerView::openInventory()
{
    if (game == nullptr || container == nullptr || container->isOpen()) {
        return;
    }
    // Nothing to open with: a spectator has no inventory and a dead player's
    // is already on the ground.
    if (rules->gamemode == settings::Gamemode::Spectator || game->dead()) {
        return;
    }
    // **One screen at a time.** The palette is the other window a Creative
    // player can have up, and two of them on one display would be two views of
    // one hotbar with nothing saying which the buttons belong to.
    closeCreative();
    container->openInventory(game->inventory());
    second.setPage(BottomScreen::Page::Inventory);
}

bool PlayerView::creativeOpen() const
{
    return creative != nullptr && creative->isOpen();
}

// **Y, in a Creative world.** See app.hpp on why it is a toggle where X is not.
void PlayerView::openCreative()
{
    if (game == nullptr || creative == nullptr || creative->isOpen()) {
        return;
    }
    // Nothing to open: the palette is Creative's alone, and a dead player has
    // no hand for a stack to go into. (A Creative player is invulnerable, so
    // the second of those is a world switched out of Creative and back.)
    if (rules->gamemode != settings::Gamemode::Creative || game->dead()) {
        return;
    }
    closeInventory();
    creative->open();
    second.setPage(BottomScreen::Page::Creative);
    creativeSerial = creative->serial();
}

void PlayerView::closeCreative()
{
    if (creative == nullptr || !creative->isOpen()) {
        return;
    }
    second.setPage(BottomScreen::Page::Map);
    // **Nothing to spill.** The catalogue holds no stack and there is no cursor
    // carrying one, which is the whole difference between this screen and
    // `ContainerScreen::close`.
    creative->close();
}

// **The workbench, the furnace and the chest.** The click that opens one lands
// inside `Game::editBlocks` -- `blockActivated` reaching
// `TickWorld::openContainer` -- which is halfway through a frame and in a class
// that has no screen to open; `Game` parks the request and this acts on it. See
// `Game::takeContainerRequest`.
void PlayerView::openBlockContainer()
{
    if (game == nullptr || container == nullptr) {
        return;
    }
    const play::ContainerRequest request = game->takeContainerRequest();
    if (!request.open) {
        return;
    }
    if (net != nullptr && request.kind != tick::TickWorld::ContainerKind::Workbench) {
        // **Protocol 2 has no window packets at all**, so a chest's or a furnace's
        // contents never reach this console by themselves. A host that is this
        // port sends them on request (`packet::TileOpen`); anything else cannot
        // open one, and says so rather than ignoring the click -- a right click
        // that does nothing with no explanation is the worst kind of failure to
        // report.
        if (!net->extensionsAllowed()) {
            chat.post(shared->gui->fontWidths(),
                       "\xC2\xA7\x37" "Chests and furnaces need a newer protocol than this "
                       "server speaks.");
            return;
        }
        pendingTile = PendingTile{};
        pendingTile.waiting = true;
        pendingTile.request = request;
        net->openTile(request.x, request.y, request.z);
        return;
    }
    openBlockScreen(request);
}

// A guest's chest or furnace, once the host has answered -- or given up on it.
void PlayerView::pumpPendingTile()
{
    if (!pendingTile.waiting || net == nullptr || game == nullptr) {
        pendingTile.waiting = false;
        return;
    }
    const play::ContainerRequest& request = pendingTile.request;
    if (pendingTile.cart ? net->tileArrived(pendingTile.cartEntity, net::kCartTileY, 0)
                          : net->tileArrived(request.x, request.y, request.z)) {
        pendingTile.waiting = false;
        if (pendingTile.cart) {
            openCartScreen(pendingTile.cartId);
        } else {
            openBlockScreen(request);
        }
        return;
    }
    // Five seconds at sixty frames: a host that is not answering is not going to,
    // and a click that silently did nothing is worse than a sentence.
    if (++pendingTile.frames > 300 || net->takeTileClosed()) {
        pendingTile.waiting = false;
        net->closeTile();
        chat.post(shared->gui->fontWidths(), "\xC2\xA7\x37" "The host did not open that.");
    }
}

void PlayerView::openBlockScreen(const play::ContainerRequest& request)
{
    tick::TickWorld* world = game->screenWorld();
    if (world == nullptr) {
        return;
    }
    // **One screen at a time.** A workbench clicked with another window up
    // shuts it first and drops what it was holding, which is a1.1.2's
    // `onGuiClosed` and 3DAlpha's `Overlay::openContainer`.
    closeInventory();
    closeCreative();
    if (!container->openBlock(*world, request.kind, request.x, request.y, request.z)) {
        // The block was not the container it should be: broken, or out of a
        // resident column, since the click. Nothing opened.
        logPrintf("app: no container at %d %d %d", int(request.x), request.y,
                  int(request.z));
        return;
    }
    containerSerial = container->serial();
    second.setPage(BottomScreen::Page::Inventory);
    second.setFocused(secondUp);
}

// **A chest minecart's 27 slots.** The same window a chest opens, on an entity
// rather than a cell: `EntityMinecart` implements `IInventory` itself and
// `player.displayGUIChest(minecart)` opens `GuiChest` on the cart. The click
// lands in `Game::editBlocks`, which parks the cart's id for the same reason a
// block's cell is parked -- see `Game::takeMinecartChestRequest`.
void PlayerView::openMinecartChest()
{
    if (game == nullptr || container == nullptr) {
        return;
    }
    const u32 cart = game->takeMinecartChestRequest();
    if (cart == 0) {
        return;
    }
    if (net != nullptr) {
        // **The host's cart is asked for, as a chest is**, and opens once its
        // slots have arrived -- see `net::kCartTileY`. Protocol 2 has no window
        // packets at all, so against anything else the cart's contents never
        // reach this console: the same limit a chest hits, said the same way.
        const int index = game->minecarts().indexOfId(cart);
        const i32 entity = index >= 0 ? game->minecarts()[index].entityId : 0;
        if (!net->vehiclesShared() || entity == 0) {
            chat.post(shared->gui->fontWidths(),
                       "\xC2\xA7\x37" "Chest minecarts need a newer protocol than this "
                       "server speaks.");
            return;
        }
        pendingTile = PendingTile{};
        pendingTile.waiting = true;
        pendingTile.cart = true;
        pendingTile.cartId = cart;
        pendingTile.cartEntity = entity;
        net->openTile(entity, net::kCartTileY, 0);
        return;
    }
    openCartScreen(cart);
}

void PlayerView::openCartScreen(u32 cart)
{
    closeInventory();
    closeCreative();
    if (!container->openMinecartChest(game->minecarts(), cart)) {
        // Run over, broken, or streamed out since the click.
        logPrintf("app: no chest cart %u", unsigned(cart));
        return;
    }
    containerSerial = container->serial();
    second.setPage(BottomScreen::Page::Inventory);
    second.setFocused(secondUp);
}

// **A sign was just placed and wants to be written on.** `ItemSign.onItemUse`
// ends with `displayGUIEditSign`, so a placement and the editor are one action
// in the original; a sign with no way to type into it can never say anything.
// The store hands the index back once and clears it, so this fires on the
// placement and not on every click afterwards.
void PlayerView::editPlacedSign(const PadStatus& pad)
{
    if (game == nullptr || shared->keyboard == nullptr || shared->keyboard->visible()) {
        return;
    }
    const int sign = game->takeJustPlacedSign();
    if (sign < 0) {
        return;
    }
    const world::SignText& placed = game->signs()[sign];
    // One screen at a time, as every other opener here does.
    closeInventory();
    closeCreative();
    // The stick as it is now, so one still held from walking up is not a pick.
    signEditor.open(placed.x, placed.y, placed.z, pad.leftStick.x, pad.leftStick.y);
}

// The editor's frame. B and A are its while it is up -- see `uiTakesButtons` --
// and so are both sticks (`gameInput`): the left one picks the line, as the
// d-pad does. A touch is taken on the frame it lands, as the other screens take
// it.
void PlayerView::updateSignEditor(const PadStatus& pad, float dt)
{
    if (game == nullptr || !signEditor.isOpen()) {
        return;
    }
    const u32 trigger = pad.trigger & ~triggerTaken;
    gui::SignEditorInput in;
    in.back = (trigger & PAD_BUTTON_B) != 0;
    in.accept = (trigger & PAD_BUTTON_A) != 0;
    in.padY = (pad.hold & PAD_BUTTON_UP) != 0 ? 1 : ((pad.hold & PAD_BUTTON_DOWN) != 0 ? -1 : 0);
    in.stickX = pad.leftStick.x;
    in.stickY = pad.leftStick.y;
    in.dt = dt;
    if (in.padY != 0 || stickDeadzone(in.stickX) != 0.0f || stickDeadzone(in.stickY) != 0.0f) {
        mouseCursor = false;
    }
    // The mouse's left button is a touch (see `readTouch`); its right backs out.
    if (mouseInWindow() && (mousePressed & MOUSE_BUTTON_RIGHT) != 0) {
        in.back = true;
    }
    if (touchNew && !touchTaken && !secondUp) {
        touchTaken = true;
        in.touched = true;
        in.touchX = (touchX - list.originX) / list.scale;
        in.touchY = (touchY - list.originY) / list.scale;
    }
    const gui::SignEditorLayout layout = gui::signEditorLayout(list.width, list.height);
    switch (signEditor.update(in, game->signs(), layout)) {
    case gui::SignEditor::Action::EditLine: {
        const int at = signEditor.find(game->signs());
        const std::string current =
            at >= 0 ? game->signs()[at].lines[signEditor.cursor()] : "";
        // **Over what the line already says**, so a line is rewritten rather
        // than retyped, and capped at the editor's fifteen.
        if (shared->keyboard == nullptr || !shared->keyboard->open(current, world::kSignLineLength)) {
            // A button that silently does nothing is the worst kind of
            // failure, so the player is told why.
            finishSignLine(nullptr);
            chat.post(shared->gui->fontWidths(),
                       "\xC2\xA7\x37" "The system keyboard would not open.");
        }
        break;
    }
    case gui::SignEditor::Action::Closed:
        if ((pad.hold & PAD_BUTTON_B) != 0) {
            // ...and B is the jump, still held. See `jumpLocked`.
            jumpLocked = true;
        }
        break;
    case gui::SignEditor::Action::None:
        break;
    }
}

void PlayerView::finishSignLine(const std::string* typed)
{
    if (game == nullptr) {
        return;
    }
    const std::string_view view = typed != nullptr ? std::string_view(*typed) : std::string_view();
    if (signEditor.finishLine(game->signs(), typed != nullptr ? &view : nullptr)) {
        // `nv` closing calls setChunkModified. Text is not a block, so nothing
        // else marks the column, and without this a line typed onto a sign
        // would never reach the card.
        world.streamer->markColumnModified(signEditor.x(), signEditor.z());
    }
}

void PlayerView::closeSignEditor()
{
    // A keyboard asked for and not yet shown is the sign's; withdrawn, so its
    // answer cannot land on the menu's rows instead.
    if (signEditor.awaitingLine() && shared->keyboard != nullptr) {
        shared->keyboard->close();
    }
    signEditor.close();
}

// The editor's picture, in this port's GUI calls: the text in the pack's font,
// the board off the entity sheet, Done as the menus' button.
void PlayerView::drawSignEditor(GuiDraw::List* out)
{
    const int at = signEditor.find(game->signs());
    if (at < 0) {
        return;
    }
    const bool sheet = shared->renderer != nullptr && shared->renderer->hasEntitySheet();
    gui::SignEditorPicture picture;
    gui::buildSignEditor(gui::signEditorLayout(out->width, out->height), game->signs()[at],
                         signEditor.cursor(), sheet, shared->gui->fontWidths(), &picture);
    for (int i = 0; i < picture.count; ++i) {
        const gui::SignEditorItem& item = picture.items[i];
        switch (item.kind) {
        case gui::SignEditorItem::Kind::Text:
            shared->gui->text(out, item.x, item.y, item.text, item.argb, item.shadow, item.scale);
            break;
        case gui::SignEditorItem::Kind::Board:
            shared->gui->quad(out, &shared->renderer->entityTexture(), GuiDraw::Blend::Alpha, item.x, item.y,
                       item.w, item.h, item.u, item.v, item.uw, item.vh,
                       texture::kEntitySheetWidth, texture::kEntitySheetHeight);
            break;
        case gui::SignEditorItem::Kind::Fill:
            shared->gui->fill(out, item.x, item.y, item.w, item.h, item.argb);
            break;
        case gui::SignEditorItem::Kind::Button:
            drawMenuButton(*shared->gui, out, item.x, item.y, item.w, item.h, item.text, item.selected);
            break;
        }
    }
}

void PlayerView::closeInventory()
{
    if (container == nullptr || !container->isOpen()) {
        return;
    }
    second.setPage(BottomScreen::Page::Map);
    // The host stops watching what this screen was on.
    if (net != nullptr
        && (container->session().kind() == item::ScreenKind::Chest
            || container->session().kind() == item::ScreenKind::Furnace
            || container->session().kind() == item::ScreenKind::MinecartChest)) {
        net->closeTile();
    }
    // At most ten: the cursor and a workbench's 3 x 3 grid. The inventory's own 2 x 2
    // keeps its items, as a1.1.2's does. See ContainerSession::close.
    item::ItemStack spilled[16];
    const int count = container->close(spilled, 16);
    if (game != nullptr) {
        game->spill(spilled, count);
        game->noteInventoryEdited();
    }
}

// **What this frame looks like, as values**: everything `showView` draws the world
// with that is not in the world itself. What a gamepad is sent, and what this
// console draws from as well, so that the two cannot differ.
void PlayerView::describeView(float partial, bool playing, bool paused,
                              net::ViewState* out) const
{
    net::ViewState& v = *out;
    const tick::TickWorld* tick = world.streamer->worldTick();
    const bool body = !game->spectating();
    v.stampUs = u32(monotonicNanos() / 1000);
    v.camera = game->viewCamera(partial);
    v.self = net != nullptr ? net->selfEntityId() : 1;
    v.thirdPerson = game->thirdPerson();
    v.paused = paused;
    v.worldTime = tick != nullptr ? tick->time() : world.streamer->level().time;
    v.partial = partial;
    v.fogMedium = u8(game->fogMedium());
    v.fogBrightness = game->fogBrightness(partial);
    game->feet(&v.feetX, &v.feetY, &v.feetZ);
    if (body) {
        // Between the ticks, where the body is drawn.
        const entity::PlayerBody& b = game->body();
        const double prevY = b.prevEyeY - (b.posY - b.y);
        v.feetX = b.prevX + (b.x - b.prevX) * double(partial);
        v.feetY = prevY + (b.y - prevY) * double(partial);
        v.feetZ = b.prevZ + (b.z - b.prevZ) * double(partial);
    }
    if (v.thirdPerson && game->scene().self != nullptr) {
        play::describeBody(*game->scene().self, partial, out);
    }
    // **What is in the hand.** Not an empty hand for a camera with no body, but no
    // hand: an empty one draws the player's own arm.
    v.handShown = body && !v.thirdPerson;
    const render::HeldItemState& hand = game->hand();
    v.handItem = i32(hand.item());
    v.handEquipped = hand.equippedProgress(partial);
    v.handSwing = hand.swingProgress(partial);
    // What the hands are on: the box around the aimed block and the cracks of
    // the one being dug, both from the tick world.
    const entity::RayHit& aim = game->outlineAim();
    // **An entity under the crosshair takes the block's place**, so there is no
    // box: `objectMouseOver` is the entity, and `RenderGlobal.drawSelectionBox`
    // only ever runs for a `TILE`. See `Game::entityAimed`.
    v.selected = tick != nullptr && aim.hit && !game->entityAimed() && playing;
    if (v.selected) {
        v.selection = block::selectionBox(tick->blockAt(aim.x, aim.y, aim.z),
                                          tick->dataAt(aim.x, aim.y, aim.z))
                          .offset(double(aim.x), double(aim.y), double(aim.z));
    }
    const item::BlockBreaker& breaker = game->breaker();
    v.crack = breaker.crackStage(partial);
    v.crackX = breaker.x();
    v.crackY = breaker.y();
    v.crackZ = breaker.z();
    // **The flames over the view** while the fire counter runs -- `ItemRenderer`'s method
    // asks nothing else. Spectator has no body to be alight, and no head to put
    // inside a block or under water.
    v.burning = body && game->vitals().fire > 0;
    v.insideTile = body ? game->insideBlockTile() : -1;
    v.underwater = body && game->eyeInWater();
    v.waterLight = v.underwater ? game->waterOverlayLight() : u8(0xFF);
}

// **a1.1.2's `lo`**: `RenderPlayer` at (51, 75) of the window, thirty pixels to
// the block, inside the 52 x 70 black square `inventory.png` leaves for it --
// (26, 8) of the window, read off the art. This is the pose and the place; false
// when the window is not showing the inventory.
bool PlayerView::describeDoll(net::ViewState* out) const
{
    if (container == nullptr || !container->isOpen()
        || container->session().kind() != item::ScreenKind::Inventory) {
        return false;
    }
    int originX = 0, originY = 0;
    containerOrigin(&originX, &originY);
    out->doll = true;
    out->dollX = i16(originX);
    out->dollY = i16(originY);
    // **`lo`'s mouse-follow**, with the pointer, the last touch or the selected
    // slot as the mouse, measured from (51, 25) -- the head. See `gui::poseTowards`.
    int slotX = 0, slotY = 0;
    if (container->lookTarget(&slotX, &slotY)) {
        const gui::DollPose towards =
            gui::poseTowards(float(slotX - kDollFootX), float(slotY - (kDollFootY - 50)));
        out->dollBodyYaw = towards.bodyYaw;
        out->dollHeadYaw = towards.headYaw;
        out->dollHeadPitch = towards.headPitch;
        out->dollTilt = towards.tilt;
    }
    // **What the player is wearing**, helmet first: `armorInventory[3 - slot]`.
    if (game != nullptr) {
        const item::Inventory& worn = game->inventory();
        for (int slot = 0; slot < 4; ++slot) {
            const item::ItemStack& piece = worn.armour[3 - slot];
            out->dollArmour[slot] =
                piece.empty() ? i8(-1) : i8(render::armourMaterialOf(piece.id));
        }
    }
    return true;
}

void PlayerView::play(const PadStatus& pad, float dt, i64 tickCount, float partial)
{
    if (rules->gamemode == settings::Gamemode::Creative
        && !uiTakesButtons()
        && (pad.trigger & ~triggerTaken & PAD_BUTTON_Y) != 0) {
        if (creativeOpen()) {
            closeCreative();
        } else {
            openCreative();
            second.setFocused(secondUp && creativeOpen());
            // The press that opened it is not also the first press
            // *in* it: the window has the buttons from this point on,
            // and Y inside it is the way out.
            triggerTaken |= PAD_BUTTON_Y;
        }
        creativeSerial = creative->serial();
    }
    if (signEditor.isOpen()) {
        // **The sign editor first**: it is opened by a placement rather
        // than a button, and every other screen is shut when it opens.
        updateSignEditor(pad, dt);
    } else if (creative->isOpen()) {
        // **The palette is checked before the container window**, and
        // the two cannot both be open -- every opener here shuts the
        // other first. The order is only so that one `else if` chain
        // ends at X, which is still the inventory's.
        if (creative->update(creativeInput(pad, dt), game->editableInventory())) {
            const bool closedWithB = (pad.hold & PAD_BUTTON_B) != 0;
            closeCreative();
            second.setFocused(false);
            if (closedWithB) {
                // ...and B is the jump, still held. See `jumpLocked`.
                jumpLocked = true;
            }
        }
        if (creative->serial() != creativeSerial) {
            // A press moved something, so the hotbar the television is
            // drawing is out of date. The screen and the HUD read one
            // inventory.
            creativeSerial = creative->serial();
            game->noteInventoryEdited();
        }
    } else if (container->isOpen()) {
        const bool wantsClose = container->update(
            containerInput(pad, dt), game->screenWorld(), game->editableInventory());
        item::ItemStack thrown;
        if (container->takeThrown(&thrown)) {
            game->spill(&thrown, 1);
        }
        if (wantsClose) {
            closeInventory();
            second.setFocused(false);
            // The B that closed it is still held, and B is the jump.
            jumpLocked = true;
        } else if (container->serial() != containerSerial) {
            // A click moved something, so the hotbar the TV draws is
            // out of date. The screen and the HUD read one inventory.
            containerSerial = container->serial();
            game->noteInventoryEdited();
            // **And the host is told what the chest or furnace now holds**,
            // because on a guest its contents are the host's and this
            // console only mirrors them. Only a difference is sent.
            const item::ContainerSession& session = container->session();
            if (net != nullptr && game->screenWorld() != nullptr
                && (session.kind() == item::ScreenKind::Chest
                    || session.kind() == item::ScreenKind::Furnace)) {
                net->sendTileEdits(*game->screenWorld(), session.x(), session.y(),
                                    session.z());
            } else if (net != nullptr
                       && session.kind() == item::ScreenKind::MinecartChest) {
                net->sendCartEdits(game->minecarts(), session.minecartChest());
            }
        }
    } else if (!secondUp && (pad.trigger & PAD_BUTTON_X) != 0) {
        openInventory();
        containerSerial = container->serial();
    }
    play::GameInput frameInput = gameInput(pad);
    frameInput.hotbarSelect = hotbarTouch();
    game->frame(frameInput, dt, tickCount, partial);
    // ...and the screen a block clicked inside it asked for. After the
    // frame rather than inside it, so the press that opened the window
    // is not also the first press *in* it.
    openBlockContainer();
    pumpPendingTile();
    // The same, for a chest minecart -- which has no cell to open on --
    // and for a sign, which wants a keyboard rather than a window. Both
    // for the same reason and in the same place.
    openMinecartChest();
    editPlacedSign(pad);
}

void PlayerView::closeScreens()
{
    closeInventory();
    closeCreative();
    closeSignEditor();
    second.setFocused(false);
}

// ---- the second screen ---------------------------------------------------------

void PlayerView::setSecondUp(bool up)
{
    if (up != secondUp) {
        // **What is open belongs to the screen it was opened on.** With a menu up it
        // has been closed already.
        closeInventory();
        closeCreative();
        second.reset();
        secondUp = up;
        if (up) {
            // Measured in before it is drawn.
            shared->gui->open(&secondList, kSecondWidth, kSecondHeight);
        }
    }
    if (up) {
        second.setGamemode(rules->gamemode);
    }
}

// **X takes the buttons and B gives them back**, and what is open stays open: a
// player who wants their hands for a moment comes back to the same window. A tab is
// touched at any time, and walked to with L and R while the buttons are here.
//
// **`-` does both and opens nothing**: whatever page is up has the buttons, the map
// too.
void PlayerView::secondInput(const PadStatus& pad, bool minus)
{
    const u32 trigger = pad.trigger & ~triggerTaken;
    if (minus) {
        second.setFocused(!second.focused());
    } else if (second.focused() && (trigger & PAD_BUTTON_B) != 0) {
        second.setFocused(false);
        jumpLocked = true;  // B is still held, and is the jump
        triggerTaken |= PAD_BUTTON_B;
    } else if (!second.focused() && (trigger & PAD_BUTTON_X) != 0) {
        // Only with something to use them on: a spectator has no inventory.
        if (!container->isOpen() && !creativeOpen()) {
            openInventory();
            containerSerial = container->serial();
        }
        second.setFocused(container->isOpen() || creativeOpen());
        triggerTaken |= PAD_BUTTON_X;  // in the window it moves a stack
    }
    if (touchNew && !touchTaken) {
        const int tab = second.tabAt((touchX - secondList.originX) / secondList.scale,
                                     (touchY - secondList.originY) / secondList.scale);
        if (tab >= 0) {
            touchTaken = true;  // not a click in the page as well
            setSecondPage(BottomScreen::Page(tab));
        }
    }
    const int step =
        ((trigger & PAD_BUTTON_R) != 0 ? 1 : 0) - ((trigger & PAD_BUTTON_L) != 0 ? 1 : 0);
    if (second.focused() && step != 0) {
        setSecondPage(second.pageStep(step));
    }
}

void PlayerView::setSecondPage(BottomScreen::Page want)
{
    if (want == second.page()) {
        return;
    }
    // Each opener shuts the other window, and a dead player's opens nothing: the
    // page is then still the map.
    switch (want) {
    case BottomScreen::Page::Inventory:
        openInventory();
        break;
    case BottomScreen::Page::Creative:
        openCreative();
        break;
    case BottomScreen::Page::Map:
        closeInventory();
        closeCreative();
        break;
    }
    containerSerial = container->serial();
    creativeSerial = creative->serial();
}

void PlayerView::buildSecond()
{
    if (!secondUp || game == nullptr) {
        return;
    }
    GuiDraw& gui = *shared->gui;
    gui.open(&secondList, kSecondWidth, kSecondHeight);
    second.build(gui, &secondList);
    int originX = 0, originY = 0;
    if (container->isOpen()) {
        containerOrigin(&originX, &originY);
        container->build(gui, &secondList, *shared->sheets, game->inventory(),
                         game->inventorySerial(), false, originX, originY);
        gui.open(&cursorList, kSecondWidth, kSecondHeight);
        container->buildCursor(gui, &cursorList, originX, originY);
    } else if (creativeOpen()) {
        creativeOrigin(&originX, &originY);
        creative->build(gui, &secondList, *shared->sheets, game->inventory(),
                        game->inventorySerial(), false, originX, originY);
    }
}

net::UiKind PlayerView::secondKind() const
{
    return container->isOpen() || creativeOpen() ? net::UiKind::Page
           : second.focused()                    ? net::UiKind::MapFocused
                                                 : net::UiKind::Map;
}

// Which layout the overlay has, from the game as it stands.
void PlayerView::buildHud(GuiDraw::List* out, i64 tickCount, float partial)
{
    HudState state;
    // Survival's rows, and Survival's alone -- see `HudState::showVitals`.
    // The three fields below are still filled in, because a mode switched
    // from the pause menu must not have to wait a frame for them.
    state.showVitals = rules->gamemode == settings::Gamemode::Survival;
    const entity::PlayerVitals& vitals = game->vitals();
    state.health = vitals.health;
    state.prevHealth = vitals.prevHealth;
    state.hurtResistant = vitals.hurtResistant;
    state.armour = entity::armourValue(game->inventory());
    state.air = vitals.air;
    state.eyeInWater = game->eyeInWater();
    state.ticks = u32(tickCount);
    state.partial = partial;
    state.record = &game->recordMessage();
    state.showCrosshair = !game->thirdPerson();
    if (shared->settings->vignette) {
        state.vignette = vignette.step(game->eyeBrightness());
    }
    state.inventory = &game->inventory();
    state.inventorySerial = game->inventorySerial();
    hud->update(state);
    hud->build(*shared->gui, out, state);
}

void PlayerView::place(const play::Pane& where, int width, int height, bool television)
{
    const bool same = pane == where && windowWidth == width && windowHeight == height
                      && onTelevision == television && list.width > 0;
    if (same) {
        return;
    }
    pane = where;
    windowWidth = width;
    windowHeight = height;
    onTelevision = television;
    layOut();
}

void PlayerView::layOut()
{
    openList(&list);  // which everything measures in before it is next drawn
    if (iconScale != list.scale) {
        iconScale = list.scale;
        hud->setIconScale(iconScale);
    }
}

// **The border is the player's call**: a television crops, and a screen in the hand
// does not -- the row defaults to off.
void PlayerView::openList(GuiDraw::List* out) const
{
    const int border = onTelevision ? shared->settings->tvBorder : 0;
    if (pane.width == windowWidth && pane.height == windowHeight) {
        shared->gui->open(out, pane.width, pane.height, border, shared->settings->guiScale);
    } else {
        shared->gui->openPane(out, pane, windowWidth, windowHeight, border,
                              shared->settings->guiScale);
    }
}

void PlayerView::touchFromPad(int x, int y)
{
    const play::Pane box =
        play::boxAround(pane.width, pane.height, kTouchWidth, kTouchHeight);
    touchX = x * box.width / kTouchWidth - box.x;
    touchY = y * box.height / kTouchHeight - box.y;
}

PlayerView::Screens PlayerView::buildScreens(i64 tickCount, float partial)
{
    // **A container window is a1.1.2's own centred window over the darkened world**,
    // and so is the palette; the two are never up together -- every opener shuts the
    // other. With a second screen they are there, and the television shows the game.
    Screens up;
    up.window = !secondUp && container->isOpen();
    up.palette = !secondUp && creative->isOpen();
    // The sign editor: over the world, undarkened, as the console editions draw it.
    up.sign = signEditor.isOpen();
    // **The window replaces the overlay rather than sitting over it**: its last nine
    // slots are the hand, so drawing both would be two views of one hotbar, one of
    // them stale as soon as a stack moved.
    if (!up.any() && rules->gamemode != settings::Gamemode::Spectator) {
        buildHud(&list, tickCount, partial);
    }
    // **The chat is drawn wherever the overlay is**, and while a container screen is up
    // too: a message that arrives while the player is in their inventory is the one
    // they most need to see.
    drawChat(*shared->gui, &list, chat);
    int originX = 0, originY = 0;
    if (up.window) {
        containerOrigin(&originX, &originY);
        container->build(*shared->gui, &list, *shared->sheets, game->inventory(),
                         game->inventorySerial(), true, originX, originY);
        openList(&cursorList);
        container->buildCursor(*shared->gui, &cursorList, originX, originY);
    }
    if (up.palette) {
        creativeOrigin(&originX, &originY);
        creative->build(*shared->gui, &list, *shared->sheets, game->inventory(),
                        game->inventorySerial(), true, originX, originY);
    }
    if (up.sign) {
        drawSignEditor(&list);
    }
    return up;
}

void PlayerView::aim() const
{
    Renderer& to = *shared->renderer;
    to.setView(view);
    to.setPoolAllocator(&world.allocator);
    to.setViewDistance(world.chunks->config().meshDistance);
    to.setViewportHeight(pane.height);
    to.setFogChunks(fogChunks);
    to.setWorldTime(shown.worldTime, shown.partial, world::FogMedium(shown.fogMedium),
                    shown.fogBrightness);
    play::Camera camera = shown.camera;
    const float fov = camera.fovDegrees > 0.0f ? camera.fovDegrees : kFovDegrees;
    camera.fovDegrees = play::paneFov(fov, pane.width, pane.height);
    to.setCamera(camera, float(pane.width) / float(pane.height));
}

void PlayerView::stream(const net::ViewState& seen, const play::EntityScene& with, u32 frame,
                        bool playing, int views, float dt, float partial)
{
    shown = seen;
    scene = with;
    shownPartial = partial;
    aim();
    const play::Camera& camera = shown.camera;
    const i32 cx = i32(std::floor(camera.x / 16.0)), cz = i32(std::floor(camera.z / 16.0));
    // Not clamped here: `buildVisibleSet` clamps for its start and, when the
    // camera is outside the world's height, uses the raw value to seed every
    // column instead of dying in the one section nearest the eye.
    const int sectionY = int(std::floor(camera.y / 16.0));
    // **The eye is what turns the horizon culler on.** Without it
    // `buildVisibleSet` falls back to the frustum and the air-connectivity
    // masks, and over open ground the masks reach every section behind a hill
    // through the sky above it. Measured from the camera chunk's corner on x
    // and z and in absolute blocks on y, which is the frustum's own space.
    const Vec3 eye{float(camera.x - double(cx) * 16.0), float(camera.y),
                   float(camera.z - double(cz) * 16.0)};
    world.chunks->beginFrame(frame, shared->renderer->frustum(), cx, sectionY, cz, &eye);
    render::WorldStreamer::Budget budget;
    budget.columnsPerFrame = 4;
    budget.generatedPerFrame = 2;
    budget.meshesPerFrame = 16;
    // **While playing, meshing also stops after 4 ms**, for all the views of this
    // console together, so a burst of new ground is spread over frames instead of
    // making one of them long. Loading still takes the whole count: nobody is watching
    // a frame there.
    if (playing) {
        budget.meshNanos = 4000000 / (views > 0 ? views : 1);
        budget.clockNanos = &monotonicNanos;
    }
    world.streamer->update(*world.chunks, cx, cz, budget);
    // A guest's fog ends where the ground it has been sent does:
    // core/render/guest_fog.hpp.
    if (world.streamer->remote()) {
        const int limit = std::min(world.chunks->config().meshDistance,
                                   world.streamer->serverViewRadius());
        fogChunks = world.fog.step(limit, world.streamer->completeRadius(limit), dt);
    } else {
        world.fog.reset();
        fogChunks = 0.0f;
    }
}

void PlayerView::prepareDraw()
{
    aim();
    Renderer& to = *shared->renderer;
    const play::Camera& camera = shown.camera;
    const tick::TickWorld* tick = world.streamer->worldTick();
    to.setSelection(shown.selected ? &shown.selection : nullptr);
    if (tick != nullptr && shown.crack >= 0) {
        to.setBreak(tick->blockAt(shown.crackX, shown.crackY, shown.crackZ),
                    tick->dataAt(shown.crackX, shown.crackY, shown.crackZ), shown.crack,
                    shown.crackX, shown.crackY, shown.crackZ);
    } else {
        to.setBreak(block::BlockId(0), 0, -1, 0, 0, 0);
    }
    // **Everything alive in the world**, relative to the eye the camera is at
    // this frame: the animals, the pictures, the boats, the flames and the
    // dropped items, plus the other people when a session is up. See
    // `EntityScene` and Renderer::prepareEntities.
    to.setScene(scene, camera.x, camera.y, camera.z, camera.yaw, shownPartial, camera.pitch);
    if (shown.handShown) {
        // Lit at the cell the player is standing in -- `glColor4f(brightness,
        // brightness, brightness, 1)`, which this pass expresses as a lightmap
        // coordinate like everything else in the world. A hair above the feet,
        // which between two ticks can be one below the floor they stand on.
        u8 light = 0;
        if (tick != nullptr) {
            const i32 bx = MathHelper::floorDouble(shown.feetX);
            const int by = int(MathHelper::floorDouble(shown.feetY + 0.01));
            const i32 bz = MathHelper::floorDouble(shown.feetZ);
            light = u8((tick->skyLightAt(bx, by, bz) << 4) | tick->blockLightAt(bx, by, bz));
        }
        to.setHeldItem(item::ItemId(shown.handItem), shown.handEquipped, shown.handSwing, light);
    } else {
        to.clearHeldItem();
    }
    to.setBurning(shown.burning && !shown.thirdPerson);
    // **The block over the view** while the eye is inside an opaque one, and the
    // water over it while the head is under.
    to.setInsideBlock(shown.insideTile);
    to.setUnderwater(shown.underwater, camera.yaw, camera.pitch, shown.waterLight);
    to.prepareFrame();
}

}  // namespace mc::nx
