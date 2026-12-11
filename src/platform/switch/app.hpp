#pragma once

// The whole program between appletMainLoop's first and last turn: the menus,
// the world they open and the frame loop that runs whichever is up.
//
//   Menu     title, world list, options -- the dirt backdrop, no world open
//   Loading  a world is open and streaming; a1.1.2's loading screen until the
//            player is standing somewhere real (Game::ready)
//   Playing  the game; PLUS pauses, a death opens the game-over screen
//   Paused   the pause menu over the world, which does not tick
//   Dead     the game-over screen over the world, which keeps ticking
//
// A world is a session: the chunk renderer, the streamer and the game are
// built when one opens and torn down when it closes, so the title screen holds
// nothing of the last world. The renderer, the 2D layer and the sheets live for
// the whole program.
//
// **One display, and it plays the game.** The Wii U port had two -- the
// television and a GamePad that was a bottom screen with a map and an inventory
// on it -- and the Switch has the one. What this keeps is the arrangement that
// port calls "swapped": every screen shows the game, the menus are the rows
// with no second screen beside them (no explanation panel, no preview), and an
// open container screen or the Creative palette is a1.1.2's own centred window
// over the darkened world. The map, the bottom screen's tabs and its focus,
// are not here.
//
// **Docked or handheld is the window's size, not another mode.** 1920 x 1080
// docked and 1280 x 720 in the hand, re-read every frame
// (`gfx::pollSize`): the GUI scale, the icons and the world's resolution cap
// follow it. The touch screen works in the hand, and drives the menus and the
// container window exactly as the GamePad's did.

#include "core/gui/chat_log.hpp"
#include "core/gui/sign_editor.hpp"
#include "core/util/memory_plan.hpp"
#include "core/world/chunk_cache.hpp"
#include "core/io/posix_file_system.hpp"
#include "core/net/client_session.hpp"
#include "core/render/chunk_renderer.hpp"
#include "core/render/world_streamer.hpp"
#include "core/settings/settings_file.hpp"
#include "core/settings/world_settings.hpp"
#include "core/texture/compass_fx.hpp"
#include "core/texture/fluid_fx.hpp"
#include "core/texture/texture_fx.hpp"
#include "core/audio/sound_engine.hpp"
#include "platform/switch/audio.hpp"
#include "platform/switch/creative.hpp"
#include "platform/switch/debug_stats.hpp"
#include "platform/switch/container.hpp"
#include "core/play/game.hpp"
#include "platform/switch/gpu.hpp"
#include "platform/switch/gui_draw.hpp"
#include "platform/switch/gui_sheets.hpp"
#include "platform/switch/hud.hpp"
#include "platform/switch/input.hpp"
#include "platform/switch/keyboard.hpp"
#include "platform/switch/menu.hpp"
#include "core/play/guest_play.hpp"
#include "core/play/host_play.hpp"
#include "core/play/net_play.hpp"
#include "platform/switch/network.hpp"
#include "platform/switch/perf.hpp"
#include "platform/switch/renderer.hpp"

#include <memory>
#include <string>

namespace mc::nx {

class App {
public:
    // Runs until the HOME Menu (or the menu's Quit) ends the program.
    int run();

private:
    enum class Mode { Menu, Loading, Playing, Paused, Dead };

    bool init();
    void shutdown();
    bool openWorld();
    // **A world that is somewhere else.** The socket service is brought up,
    // the session thread connects and logs in, and the streamer is opened with
    // no generator and nothing to save: every column comes off the wire. The
    // loading screen then waits for the server to say where the player stands
    // rather than for terrain, because that is what a1.1.2's Downloading
    // Terrain screen waits for. See platform/switch/net_play.hpp.
    bool openServer();
    // **A world this console serves to others.** The same open as a local
    // world -- same save, same authority -- with a session beside it that was
    // already running before the world was chosen. See platform/switch/host_play.hpp.
    bool openHostedWorld();
    // **A world on another console.** The link is up and the host's Login has
    // arrived; this is `openServer` with `GuestPlay`'s channel where the TCP
    // session would be.
    bool openGuestWorld();
    // Ends the session, if there is one, and says why on the menu. Called from
    // `closeWorld`, and on its own when the server hung up.
    void closeSession();
    // Drawn from inside the save: once per phase, and once per column in the
    // phases that are counted in columns.
    static void onSaveProgress(void* context, const char* stage, u32 done, u32 total);
    void drawSaving(const char* stage, u32 done, u32 total);
    // A world conversion's frame: the same loading screen, with the converter's
    // own stage and file count. See `Menu::runConvert`.
    static void onConvertProgress(void* context, const char* stage, u32 done, u32 total);
    // Reports why a world would not open, on screen and in the log.
    void failed(const char* what);
    void applyWorldRules();
    // The effects the boot left decoding in the background, still not all in.
    // Loading waits for them, which it almost never has to.
    bool soundsLoading() const { return sound_ != nullptr && sound_->preloading(); }
    void closeWorld();
    void frame(float dt);
    void draw();
    // The window, for a world that may be drawn off-screen first.
    Renderer::Display display() const;
    // **The window's size, re-read.** Docked and handheld are different sizes;
    // when the console is moved between them the lists, the icons and the
    // renderer's aspect follow. Once a frame, before anything measures.
    void refreshDisplay();

    // **The touch edge, taken once a frame.** The menus and the container
    // window both read the touch, and each of them asking "is this new" would
    // leave `touchedBefore_` set by whichever ran last. It is read here
    // instead, in the window's own pixels, and the readers scale it to
    // whatever space they measure in.
    void readTouch(const PadStatus& pad);
    // **The mouse, read once a frame** before the touch: hands the service the
    // Joy-Con the setting names and takes the clicks. In a screen the pointing
    // Joy-Con's R (L) puts the pointer in the middle, and once the cursor is up
    // its ZR (ZL) is the left click; both are struck off `*pad` then, so they do
    // not also page the palette or quick-move. A USB mouse alone takes nothing
    // off the pad. See `MouseStatus`.
    void readMouse(PadStatus* pad);
    // A menu, the pause screens or a window (container, palette, sign) is up:
    // somewhere the pointer points rather than turns.
    bool pointerScreenUp() const;
    // ...and the mouse is the one pointing there: it has moved since the pad
    // or a finger last did.
    bool mouseOwnsScreen() const;
    // ...on a screen that takes its click as a touch (the menus and the sign
    // editor), and draws `drawMouseCursor` for it.
    bool mouseClicksAsTouch() const;

    MenuInput menuInput(const PadStatus& pad, float dt);
    play::GameInput gameInput(const PadStatus& pad) const;
    // A new touch on the HUD's hotbar: the slot it is on, or -1. Takes the touch.
    int hotbarTouch();
    ContainerInput containerInput(const PadStatus& pad, float dt);
    // The pad as the Creative palette means it. Same shape and the same
    // once-a-frame touch edge as `containerInput`; the buttons differ because
    // the screens do -- see creative.hpp.
    CreativeInput creativeInput(const PadStatus& pad, float dt);
    // X while a world is up and no screen is open. **It no longer toggles**:
    // B closes, which is what freed X to be the shift-click inside the screen
    // -- see `containerInput`.
    void openInventory();
    void closeInventory();
    // **Y while a world is up**, in a Creative world and nowhere else. It is a
    // toggle rather than an open, unlike X: the palette is the screen a player
    // is in and out of constantly, and B is a long way from the thumb that is
    // already on Y. Closing spills nothing -- a catalogue holds no stack.
    void openCreative();
    void closeCreative();
    bool creativeOpen() const;
    // **The screen a block asked for**, taken from `Game` the moment its frame
    // returns: a workbench, a furnace or a chest that was right-clicked.
    void openBlockContainer();
    // The part of it that puts the window up, once there is something true to
    // show: at once in single player and for a workbench, and for a chest or a
    // furnace on a guest only after the host has sent what is in it.
    void openBlockScreen(const play::ContainerRequest& request);
    // **Waiting on the host's answer for a chest or a furnace**, and giving up on
    // it. See `pendingTile_`.
    void pumpPendingTile();
    // The two screens an *entity* asks for: a chest minecart's window, which has
    // no cell to be opened on, and the editor a freshly placed sign wants.
    // Both are parked by `Game` and acted on here, for the reason
    // `openBlockContainer` gives.
    void openMinecartChest();
    // The window itself, once the cart's slots are here (a guest) or at once.
    void openCartScreen(u32 cart);
    void editPlacedSign();
    // **The sign editor is core's** (core/gui/sign_editor.hpp): this is its
    // pad, its keyboard and its quads. `updateSignEditor` reads the pad into it
    // and opens swkbd for the line it picks; `finishSignLine` hands swkbd's
    // answer back (null: cancelled); `drawSignEditor` draws its picture.
    void updateSignEditor(const PadStatus& pad, float dt);
    void finishSignLine(const std::string* typed);
    void closeSignEditor();
    void drawSignEditor(GuiDraw::List* list);
    // **Whether the pad's buttons are a screen's rather than the game's**: an
    // open container window or the Creative palette, which is where this rule
    // started.
    bool uiTakesButtons() const;
    // **The player in the survival inventory's black square**, drawn over that
    // screen's window after its GUI, in the player's own skin -- a1.1.2's `lo`
    // does the same with `RenderPlayer`. Nothing when the window is not showing
    // the inventory.
    void drawInventoryPlayer();
    // The debug rows, stacked down the left under the version line. Reads
    // nothing from the game for a row that is off.
    void buildDebugRows(GuiDraw::List* list, int top);
    // **A Debug Menu command, carried out on the open world**: the menu has no
    // `Game`, so it hands the command here. Back to the world when it worked;
    // the menu stays up and says why when it did not. Nothing when no command
    // is waiting.
    void runDebugCommand(u32 trigger);
    // Where the container window goes: a1.1.2's own centring over the darkened
    // world.
    void containerOrigin(int* x, int* y) const;
    // The same for the palette, which is its own window of its own size.
    void creativeOrigin(int* x, int* y) const;
    void applyLook();
    // Loads the named pack (empty: the built-in Dev Art) into every sheet.
    void applyPack(const std::string& name);
    int meshDistance() const;
    // **How the heap is shared out for the render distance**, from what it has
    // left now. `reclaimable` is what a world already open holds that is about to
    // be given back (the old arena, twice, and the columns).
    MemoryPlan memoryPlan(usize reclaimable) const;
    // The chunk cache's sizes, for a streamer about to open.
    static world::ChunkCache::Config cacheConfigFor(const MemoryPlan& plan);

    io::PosixFileSystem fs_;
    settings::GameSettings settings_;
    std::unique_ptr<AudioOutBackend> audioBackend_;
    std::unique_ptr<audio::SoundEngine> sound_;
    std::unique_ptr<Renderer> renderer_;
    std::unique_ptr<GuiDraw> gui_;
    std::unique_ptr<GuiSheets> sheets_;
    std::unique_ptr<Hud> hud_;
    std::unique_ptr<ContainerScreen> container_;
    std::unique_ptr<CreativeScreen> creative_;
    std::unique_ptr<Menu> menu_;
    std::unique_ptr<Keyboard> keyboard_;
    // **The sign editor**, open on the sign a placement just made. While it is
    // waiting for a line (`awaitingLine`) the keyboard's answer is the sign's,
    // and the menu's rows' otherwise.
    gui::SignEditor signEditor_;
    GlVboAllocator allocator_{0};
    FrameProfiler perf_;
    // The debug overlay (- + Y): which rows are on, and the performance sampler
    // that exists only while its row is. Never saved.
    DebugOptions debugOptions_;
    DebugStats debugStats_;
    // The budgets of the last `memoryPlan`, so the debug rows can show each pool
    // against its cap.
    mutable MemoryPlan livePlan_;

    // The open world, if any.
    std::unique_ptr<render::ChunkRenderer> chunks_;
    std::unique_ptr<render::WorldStreamer> streamer_;
    std::unique_ptr<play::Game> game_;
    // The session behind a remote world, and the loop's side of it. Both are
    // on the heap because the parser buffers, the event queue and NetPlay's
    // scratch packets are large and neither belongs in `App`'s own storage
    // while a local world is being played.
    std::unique_ptr<net::ClientSession> session_;
    std::unique_ptr<play::NetPlay> net_;
    // **The page of the entity sheet the player's own skin is on**, as the last
    // `ensureAtlas` left it, so a session can send it to the others. Empty until
    // there is a sheet. See core/net/player_skin.hpp.
    std::vector<u8> ownSkinPage_;
    // **A session between consoles**, taken from the menu's lobby when the
    // world opens and given back when it closes. Exactly one of these is ever
    // set, and `net_` is set with `guest_` because a guest plays a remote
    // world exactly as it plays a Java server's.
    std::unique_ptr<play::HostPlay> host_;
    std::unique_ptr<play::GuestPlay> guest_;
    // `GuiIngame`'s message list -- the server's chat, and this port's own notices.
    gui::ChatLog chat_;
    // **The two fire tiles, still running.** `applyAnimatedTiles` bakes a
    // settled flame into every atlas this loads, which is what a software
    // reader of it gets; this is the same two simulations kept going at 20 Hz
    // for the one reader that can show them moving. See
    // core/texture/texture_fx.hpp and `Renderer::setAtlasTile`.
    std::unique_ptr<texture::FlameAnimation> flames_;
    // **And the four fluid tiles, for the same reason.** A build that draws
    // what a pack holds at water's and lava's tiles draws lava in a red the
    // client never shows: `TextureLavaFX` pulls green up as the square of the
    // heat and the static tile has none of it. See core/texture/fluid_fx.hpp.
    std::unique_ptr<texture::FluidAnimation> fluids_;
    // **The compass, which in a1.1.2 is a texture and not an item.** Item 345
    // is a plain `di` with no behaviour at all; the whole of a working compass
    // is `TextureCompassFX` rewriting one tile of `gui/items.png` every tick with a needle
    // aimed at the world's spawn. See core/texture/compass_fx.hpp.
    std::unique_ptr<texture::CompassTexture> compass_;
    // Which items-sheet tile that is, or -1 for a version with no such item.
    // Asked of the item table once; it cannot change while this runs.
    int compassTile_ = -1;
    settings::WorldSettings worldSettings_;
    std::string worldDir_;

    std::string packApplied_ = "\x01";  // nothing yet, so the first apply runs
    // Whether the current pack's snow tile is whole; see `applyPack`.
    bool snowHidesFloor_ = true;
    Mode mode_ = Mode::Menu;
    // The one display's 2D list, laid out every frame and read by the touch maths.
    GuiDraw::List list_;
    // The pointer and held stack, drawn after the inventory's player.
    GuiDraw::List cursorList_;
    int tvWidth_ = 1280, tvHeight_ = 720;
    // Set by the menu's Quit; ends the main loop at the top of the next turn.
    bool quit_ = false;
    float tvAspect_ = 16.0f / 9.0f;

    // Frame and tick clocks.
    u32 frame_ = 0;
    i64 tickCount_ = 0;
    double tickDebt_ = 0.0;
    // The fog end a guest is easing towards, in chunks; 0 outside a remote
    // world. See `App::frame`'s use of `WorldStreamer::completeRadius`.
    float fogChunks_ = 0.0f;
    float partial_ = 0.0f;
    float vignetteLevel_ = 0.0f;  // `GuiIngame.c`, eased 0.01 of the way per frame
    int loadingFrames_ = 0;
    // Frames since the server placed the player, for the ground grace on the
    // Downloading Terrain screen.
    int placedFrames_ = 0;

    // Input edges.
    bool touchedBefore_ = false;
    bool touchNew_ = false;      // a finger landed this frame
    bool touchTaken_ = false;    // ...and something has already claimed it
    bool touchHeld_ = false;     // a finger is down this frame
    bool touchUp_ = false;       // ...or just lifted; touchX_/Y_ is where it was
    int touchX_ = 0, touchY_ = 0;  // where, in window pixels
    // The mouse. See `readMouse`.
    MouseStatus mouse_;
    // **The pointer's clicks**, MOUSE_BUTTON_* bits: the pointing hand's ZR
    // (ZL) or a standard mouse's left, and that mouse's right.
    u32 mouseHeld_ = 0;
    u32 mousePressed_ = 0;        // ...went down this frame
    bool mouseZ_ = false;         // that ZR, pressed while the cursor was up
    u32 mouseStdBefore_ = 0;      // a standard mouse's, last frame
    u32 mouseStdPressed_ = 0;     // ...went down this frame
    int mouseX_ = 0, mouseY_ = 0; // the pointer, in window pixels
    bool mouseMoved_ = false;     // it moved this frame
    bool mouseCursor_ = false;    // it has moved since the pad last pointed
    // The pointer was just put back in the middle, so the next frame's
    // movement may be the jump rather than the hand.
    bool mouseSkipDelta_ = false;
    bool mouseTouchBefore_ = false;  // the left button, as a touch, last frame
    u32 containerSerial_ = 0;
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
    PendingTile pendingTile_;
    // How many refused chunk writes the player has been told about, so the
    // chat says it when the number moves and not every frame.
    u32 toldWriteFailures_ = 0;
    // The palette's own count of the edits it made, so a stack taken out of the
    // catalogue redraws the hotbar.
    u32 creativeSerial_ = 0;
    int repeatDir_ = 0;
    float repeatTimer_ = 0.0f;
    // **B closed a screen, so B is not a jump until it is let go.** Closing is
    // a press and jumping is a hold, so without this the hold that shut the
    // inventory would still be down on the next frame and the player would
    // hop out of it. Cleared the moment the button comes up.
    bool jumpLocked_ = false;
    // **Buttons this frame has already spent.** A press a menu or a screen used
    // is struck off the frame so the game does not act on it as well: the pause
    // menu's A is Resume and the throw. Cleared with every read of the pad,
    // exactly as `touchTaken_` is.
    u32 triggerTaken_ = 0;
    PadStatus pad_;
    // The user whose options these are.
    std::string settingsPath_;
};

}  // namespace mc::nx
