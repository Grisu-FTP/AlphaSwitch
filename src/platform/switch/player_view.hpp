#pragma once

// **Everything that is one player's**: their game, the world they see, the overlay
// and the windows over it, and what their controller means to each of them.
//
// Player 1's is `App`'s and there for the whole program; the others' come and go
// with them (seat.hpp). Both run the same code, so a chest opens the same way for
// whoever clicked it. What only the first player has -- this console's touch
// screen, a mouse -- is read by `App` and handed over in `touch*` and `mouse*`, which
// for anybody else simply say that there is none.

#include "core/gui/chat_log.hpp"
#include "core/gui/overlay_effects.hpp"
#include "core/gui/sign_editor.hpp"
#include "core/net/ui_stream.hpp"
#include "core/net/view_state.hpp"
#include "core/play/game.hpp"
#include "core/play/net_play.hpp"
#include "core/play/player_profile.hpp"
#include "core/settings/settings_file.hpp"
#include "core/settings/world_settings.hpp"
#include "core/texture/compass_fx.hpp"
#include "platform/switch/bottom_screen.hpp"
#include "platform/switch/container.hpp"
#include "platform/switch/creative.hpp"
#include "platform/switch/gui_draw.hpp"
#include "platform/switch/gui_sheets.hpp"
#include "platform/switch/hud.hpp"
#include "platform/switch/input.hpp"
#include "platform/switch/keyboard.hpp"
#include "platform/switch/renderer.hpp"
#include "platform/switch/world_view.hpp"

#include <memory>
#include <string>
#include <vector>

namespace mc::nx {

// Where the figure in the inventory stands, from the window's corner.
inline constexpr int kDollFootX = 51, kDollFootY = 75;

// What a stick says past the play in its middle.
float stickDeadzone(float v);

class PlayerView {
public:
    // The one of each that every player draws with.
    struct Shared {
        GuiDraw* gui = nullptr;
        GuiSheets* sheets = nullptr;
        Renderer* renderer = nullptr;
        Keyboard* keyboard = nullptr;
        const settings::GameSettings* settings = nullptr;
    };

    // `with` has to outlive this. The two sheets are the ones item icons are cut from.
    bool init(const Shared& with, const std::vector<u8>& terrain, const std::vector<u8>& items);
    // A texture pack changed.
    void setSheets(const std::vector<u8>& terrain, const std::vector<u8>& items);
    // The needle of this player's compass, `ticks` further on, in every place it is
    // drawn. `x`, `z` and `yaw` are where they stand and look.
    void animateCompass(int ticks, double x, double z, float yaw);

    // ---- A frame ---------------------------------------------------------------

    // **The whole of it for somebody who is playing**: the buttons go to the window
    // that is open or to the game, and whatever the game asked to have opened is.
    void play(const PadStatus& pad, float dt, i64 tickCount, float partial);
    play::GameInput gameInput(const PadStatus& pad) const;
    // A new touch on the HUD's hotbar: the slot it is on, or -1. Takes the touch.
    int hotbarTouch();

    // **What this frame looks like, as values**: everything the world is drawn with
    // that is not in the world itself. What a gamepad is sent, and what this console
    // draws from as well, so that the two cannot differ.
    void describeView(float partial, bool playing, bool paused, net::ViewState* out) const;
    // **The player in the survival inventory's black square**, in two halves, for a
    // gamepad draws it too: this is how they stand. False when the window is not
    // showing the inventory.
    bool describeDoll(net::ViewState* out) const;
    void buildHud(GuiDraw::List* out, i64 tickCount, float partial);

    // ---- Where it is drawn -----------------------------------------------------

    // **A part of a window that is `windowWidth` by `windowHeight`**: the television's,
    // or a gamepad's whole screen for a player who left the television to the others.
    // Everything is laid out for it, from the size of a heart to how wide the world
    // is looked at. Cheap when nothing changed.
    void place(const play::Pane& where, int windowWidth, int windowHeight, bool television);
    // ...and again in the same place, after a setting that is about it.
    void layOut();
    // `out`, empty, with the corner and the size the part has.
    void openList(GuiDraw::List* out) const;
    // Where a finger on the screen of a gamepad is in it: that shows the part in the
    // middle of a picture of its own shape.
    void touchFromPad(int x, int y);

    // What `buildScreens` found open.
    struct Screens {
        bool window = false;   // a container, with `cursorList` to go over the figure
        bool palette = false;
        bool sign = false;
        bool any() const { return window || palette || sign; }
    };
    // The overlay, the messages and what is open, into `list`, which is opened.
    Screens buildScreens(i64 tickCount, float partial);

    // **One frame of the world this player is in**, through `seen`: the ground and the
    // meshes it wants. `playing` is whether somebody is watching already, or still a
    // loading screen; `views` is how many share the time there is.
    void stream(const net::ViewState& seen, const play::EntityScene& with, u32 frame,
                bool playing, int views, float dt, float partial);
    // **...and all the renderer has to know before it draws that**, which is said again
    // for every view of a split screen. `chunks` can be drawn after it.
    void prepareDraw();

    // ---- The windows -----------------------------------------------------------

    ContainerInput containerInput(const PadStatus& pad, float dt);
    // The pad as the Creative palette means it. Same shape and the same
    // once-a-frame touch edge as `containerInput`; the buttons differ because
    // the screens do -- see creative.hpp.
    CreativeInput creativeInput(const PadStatus& pad, float dt);
    // X while a world is up and no screen is open. **It does not toggle**: B
    // closes, which is what frees X to be the shift-click inside the screen.
    void openInventory();
    void closeInventory();
    // **Y while a world is up**, in a Creative world and nowhere else. It is a
    // toggle rather than an open, unlike X: the palette is the screen a player
    // is in and out of constantly, and B is a long way from the thumb that is
    // already on Y. Closing spills nothing -- a catalogue holds no stack.
    void openCreative();
    void closeCreative();
    bool creativeOpen() const;
    // Every one of them, and the sign editor; the buttons are the game's again.
    void closeScreens();
    // **The screen a block asked for**, taken from `Game` the moment its frame
    // returns: a workbench, a furnace or a chest that was right-clicked.
    void openBlockContainer();
    // The part of it that puts the window up, once there is something true to
    // show: at once in single player and for a workbench, and for a chest or a
    // furnace on a guest only after the host has sent what is in it.
    void openBlockScreen(const play::ContainerRequest& request);
    // **Waiting on the host's answer for a chest or a furnace**, and giving up on
    // it. See `pendingTile`.
    void pumpPendingTile();
    // The two screens an *entity* asks for: a chest minecart's window, which has
    // no cell to be opened on, and the editor a freshly placed sign wants.
    void openMinecartChest();
    // The window itself, once the cart's slots are here (a guest) or at once.
    void openCartScreen(u32 cart);
    void editPlacedSign(const PadStatus& pad);
    // **The sign editor is core's** (core/gui/sign_editor.hpp): this is its
    // pad, its keyboard and its quads. `updateSignEditor` reads the pad into it
    // and opens swkbd for the line it picks; `finishSignLine` hands swkbd's
    // answer back (null: cancelled); `drawSignEditor` draws its picture.
    void updateSignEditor(const PadStatus& pad, float dt);
    void finishSignLine(const std::string* typed);
    void closeSignEditor();
    void drawSignEditor(GuiDraw::List* out);
    // **Whether the pad's buttons are a screen's rather than the game's**: an
    // open container window, the Creative palette or the sign editor. On the second
    // screen it is the focus that takes them, whatever is open there.
    bool uiTakesButtons() const;
    // The list an open window is drawn on: the television's, or the second
    // screen's. And where on it the window goes, a1.1.2's own centring over the
    // darkened world.
    const GuiDraw::List& windowList() const { return secondUp ? secondList : list; }
    void containerOrigin(int* x, int* y) const;
    // The same for the palette, which is its own window of its own size.
    void creativeOrigin(int* x, int* y) const;
    // The mouse is what points in the window that is up: it has moved since the pad
    // or a finger last did.
    bool mouseInWindow() const
    {
        return mouse.present && mouseCursor && uiTakesButtons()
               && (!secondUp || signEditor.isOpen());
    }

    // ---- Theirs ----------------------------------------------------------------

    const Shared* shared = nullptr;
    // Which of the renderer's views this is drawn as.
    int view = 0;
    // See `place`.
    play::Pane pane{0, 0, 1280, 720};
    int windowWidth = 1280, windowHeight = 720;
    bool onTelevision = true;
    // The last frame `stream` was given.
    net::ViewState shown;
    play::EntityScene scene;
    float shownPartial = 0.0f;
    float fogChunks = 0.0f;
    // How the world is played, and how this player plays.
    const settings::WorldSettings* rules = nullptr;
    play::PlayerSettings controls;

    WorldView world;
    // Both null with no world, and `net` in one that is this console's own -- which
    // it is never for anybody but the first player.
    std::unique_ptr<play::Game> game;
    std::unique_ptr<play::NetPlay> net;
    // `GuiIngame`'s message list -- the server's chat, and this port's own notices.
    gui::ChatLog chat;

    std::unique_ptr<Hud> hud;
    std::unique_ptr<ContainerScreen> container;
    std::unique_ptr<CreativeScreen> creative;
    // **The sign editor**, open on the sign a placement just made. While it is
    // waiting for a line (`awaitingLine`) the keyboard's answer is the sign's.
    gui::SignEditor signEditor;
    gui::VignetteLevel vignette;
    // **The compass, which in a1.1.2 is a texture and not an item.** Item 345
    // is a plain `di` with no behaviour at all; the whole of a working compass
    // is `TextureCompassFX` rewriting one tile of `gui/items.png` every tick with a needle
    // aimed at the world's spawn. See core/texture/compass_fx.hpp.
    std::unique_ptr<texture::CompassTexture> compass;
    // Which items-sheet tile that is, or -1 for a version with no such item.
    int compassTile = -1;

    // The player's 2D list, laid out every frame and read by the touch maths.
    GuiDraw::List list;
    // The pointer and held stack, drawn after the inventory's player.
    GuiDraw::List cursorList;

    u32 containerSerial = 0;
    // The palette's own count of the edits it made, so a stack taken out of the
    // catalogue redraws the hotbar.
    u32 creativeSerial = 0;
    // **A guest's chest or furnace that has been asked for and not yet sent.**
    // The window opens when the host's contents arrive, never before: a window
    // on the empty copy a guest grows locally would let the player "take" things
    // that are not there.
    struct PendingTile {
        bool waiting = false;
        play::ContainerRequest request;
        int frames = 0;
        // **Or a chest cart**: the screen opens on `cartId` (local) once the
        // host has sent `cartEntity`'s slots. See `net::kCartTileY`.
        bool cart = false;
        u32 cartId = 0;
        i32 cartEntity = 0;
    };
    PendingTile pendingTile;
    // **B closed a screen, so B is not a jump until it is let go.** Closing is
    // a press and jumping is a hold, so without this the hold that shut the
    // inventory would still be down on the next frame and the player would
    // hop out of it. Cleared the moment the button comes up.
    bool jumpLocked = false;
    // **Buttons this frame has already spent.** A press a menu or a screen used
    // is struck off the frame so the game does not act on it as well: the pause
    // menu's A is Resume and the throw. Cleared with every read of the pad,
    // exactly as `touchTaken` is.
    u32 triggerTaken = 0;

    // ---- A finger, on whatever `list` (or `windowList`) is on ------------------

    bool touchNew = false;      // a finger landed this frame
    bool touchTaken = false;    // ...and something has already claimed it
    bool touchHeld = false;     // a finger is down this frame
    bool touchUp = false;       // ...or just lifted; touchX/Y is where it was
    int touchX = 0, touchY = 0;  // where, in the pixels that list was opened for

    // ---- The mouse. See `App::readMouse` ---------------------------------------

    MouseStatus mouse;
    // **The pointer's clicks**, MOUSE_BUTTON_* bits: the pointing hand's ZR
    // (ZL) or a standard mouse's left, and that mouse's right.
    u32 mouseHeld = 0;
    u32 mousePressed = 0;        // ...went down this frame
    u32 mouseStdPressed = 0;     // a standard mouse's, went down this frame
    int mouseX = 0, mouseY = 0;  // the pointer, in pixels as `touchX` is
    bool mouseMoved = false;     // it moved this frame
    bool mouseCursor = false;    // it has moved since the pad last pointed

    // ---- The second screen ------------------------------------------------------
    //
    // **A paired Switch's in Dual Screen**, whichever player is on it. `secondUp` says
    // whether there is one this frame.

    // Its size, and what a finger on it is measured in.
    static constexpr int kSecondWidth = 1280, kSecondHeight = 720;
    // Every frame, before its buttons are read.
    void setSecondUp(bool up);
    // Ahead of `play`, while it is up and the sign editor is not. `minus` is a press of
    // that button on its own.
    void secondInput(const PadStatus& pad, bool minus);
    void setSecondPage(BottomScreen::Page want);
    // Into `secondList` and `cursorList`. Nothing while it is not up.
    void buildSecond();
    // What the gamepad is told that picture is: whether it draws a map in it, and
    // whether its buttons move that.
    net::UiKind secondKind() const;

    BottomScreen second;
    GuiDraw::List secondList;
    bool secondUp = false;

private:
    // The pack's face of the compass, which the needle is drawn over.
    void setCompassFace(const std::vector<u8>& items);
    // The renderer, on this view of `shown`.
    void aim() const;

    int iconScale = 0;  // what the hotbar's icons are drawn for
};

}  // namespace mc::nx
