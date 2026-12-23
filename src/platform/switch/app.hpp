#pragma once

// The whole program between appletMainLoop's first and last turn: the menus,
// the world they open and the frame loop that runs whichever is up.
//
//   Menu     title, world list, options -- the dirt backdrop, no world open
//   Loading  a world is open and streaming; a1.1.2's loading screen until the
//            player is standing somewhere real (Game::ready)
//   Playing  the game; PLUS pauses, a death opens the game-over screen
//   Paused   the pause menu over the world, which stops when everybody has paused
//   Dead     the game-over screen over the world, which keeps ticking
//   Gamepad  no game at all: this console is another one's controller
//            (gamepad_mode.hpp), and draws that one's world and its GUI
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
// over the darkened world. The map, the second screen's tabs and its focus
// exist only on a paired Switch in Dual Screen (bottom_screen.hpp).
//
// **Docked or handheld is the window's size, not another mode.** 1920 x 1080
// docked and 1280 x 720 in the hand, re-read every frame
// (`gfx::pollSize`): the GUI scale, the icons and the world's resolution cap
// follow it. The touch screen works in the hand, and drives the menus and the
// container window exactly as the GamePad's did.

#include "core/gui/hold_chord.hpp"
#include "core/util/memory_plan.hpp"
#include "core/world/chunk_cache.hpp"
#include "core/io/posix_file_system.hpp"
#include "core/net/client_session.hpp"
#include "core/settings/settings_file.hpp"
#include "core/settings/world_settings.hpp"
#include "core/texture/fluid_fx.hpp"
#include "core/texture/texture_fx.hpp"
#include "core/audio/sound_engine.hpp"
#include "platform/switch/audio.hpp"
#include "platform/switch/debug_stats.hpp"
#include "platform/switch/gamepad_mode.hpp"
#include "platform/switch/menu.hpp"
#include "core/play/debug_overlay.hpp"
#include "core/play/guest_play.hpp"
#include "core/play/host_play.hpp"
#include "core/play/watch_play.hpp"
#include "platform/switch/ldn_radio.hpp"
#include "platform/switch/map_screen.hpp"
#include "platform/switch/network.hpp"
#include "platform/switch/paired_pads.hpp"
#include "platform/switch/perf.hpp"
#include "platform/switch/player_view.hpp"
#include "platform/switch/players.hpp"
#include "platform/switch/renderer.hpp"
#include "platform/switch/seat.hpp"

#include <memory>
#include <string>

namespace mc::nx {

class App {
public:
    // Runs until the HOME Menu (or the menu's Quit) ends the program.
    int run();

private:
    enum class Mode { Menu, Loading, Playing, Paused, Dead, Gamepad };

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
    // A frame of a world being converted or copied: the same loading screen, under
    // `busyTitle_`, with the job's own stage and file count. See
    // `Menu::runConvert` and `Menu::runBackup`.
    static void onConvertProgress(void* context, const char* stage, u32 done, u32 total);
    const char* busyTitle_ = "";
    // Reports why a world would not open, on screen and in the log.
    void failed(const char* what);
    void applyWorldRules();
    // The effects the boot left decoding in the background, still not all in.
    // Loading waits for them, which it almost never has to.
    bool soundsLoading() const { return sound_ != nullptr && sound_->preloading(); }
    void closeWorld();
    void frame(float dt);
    // Opens the Controllers screen when Player 1's controller is gone.
    void watchPlayerOne(float dt);
    void draw();
    // `Mode::Gamepad`'s two halves, and the other console's world inside them.
    void gamepadFrame(const PadStatus& pad, float dt);
    void drawGamepad();
    void drawReceivedPanorama();
    void drawReceivedPicture(net::UiKind kind);
    void watchFrame(float dt);
    void openWatched(const net::pad::State& state);
    void closeWatched(u8 keep = 0);
    // The world the paired consoles draw and the extra players are in, when this one
    // has one open.
    void serveLocals();
    // The server they have it from: the session's, or one with nobody else on it.
    play::HostPlay& localServer();

    // ---- The extra players (seat.hpp) --------------------------------------
    //
    // **`+` on a controller nobody plays on** says what it is for, and again it joins:
    // into the place it has on the Controllers screen, or the first there is. Out
    // again by their own menu, when the world closes, when their place goes (a console
    // out of its dock has two) or when their controller has been gone for a while.

    // What their streams brought, before anything reads a world.
    void pumpSeats();
    // Their buttons, whose controller is whose, and who wants in.
    void seatFrame(float dt, u32 nowMs);
    void followControllers(float dt);
    void joinWith(int pad, int player);
    void enterSeat(Seat& seat);
    // Out of the world with them, whatever kind it is. The seat is still there.
    void leaveWorld(Seat& seat);
    void removeSeat(int index);
    void closeSeats();
    // How many are in the world beside Player 1, and the seat on a controller.
    int seatsIn() const;
    // **Nobody is playing**: everybody at this console has their menu up, and there is
    // nobody on another one. The world stands still then.
    bool everybodyPaused() const;
    bool seatOn(int pad) const;
    // `who` is in the world already, waiting for their controller to come back.
    bool seatWaits(const play::UserRef& who) const;
    // **How far each of them sees**, with `count` in the world: every one costs what a
    // whole game does.
    int seatDistance(int count) const;
    // `resized` is the one it is for, when that is in the world already.
    MemoryPlan seatPlan(int distance, const Seat* resized) const;
    void resizeSeats();
    // Signs say nothing over a stream, and these two players share a card.
    void shareSigns(Seat& seat);
    void wearSkin(const Seat& seat);
    std::vector<u8> skinPageOf(const play::UserRef& who);
    // The page of a skin by its settings key: the pack's own character for an empty one
    // or one that is not there any more.
    std::vector<u8> skinPage(const std::string& key);
    // Puts on the skin in the settings, here and for the guests of a world hosted here.
    void applySkin();
    std::string serverNameOf(const Seat& seat) const;
    // **Who has which part of the television**, and who has a screen of their own.
    void layPanes();
    // The popup, and the lines between the parts.
    void buildOver(u32 nowMs);
    void animateTiles(int ticks, double x, double z, float yaw);
    void buildSecondScreens();
    // The map's page, on the console that shows it.
    void mapInput(const PadStatus& pad, float dt);
    void layGuiOut();
    // A part of the window, for a world that may be drawn off-screen first.
    Renderer::Display display(const play::Pane& part) const;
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
    // **The player in the survival inventory's black square**, drawn over that
    // screen's window after its GUI, in the player's own skin -- a1.1.2's `lo`
    // does the same with `RenderPlayer`. As `PlayerView::describeDoll` has them.
    void drawDoll(const net::ViewState& doll, const GuiDraw::List& list, const PlayerView& of);
    // The debug rows, stacked down the left under the version line. Reads
    // nothing from the game for a row that is off.
    void buildDebugRows(GuiDraw::List* list, int top);
    // **A Debug Menu command, carried out on the open world**: the menu has no
    // `Game`, so it hands the command here. Back to the world when it worked;
    // the menu stays up and says why when it did not. Nothing when no command
    // is waiting.
    void runDebugCommand(u32 trigger);
    // An empty world for the first player, as `plan` has room for it.
    void prepareWorld(const MemoryPlan& plan);
    void applyLook();
    // Loads the named pack (empty: the built-in Dev Art) into every sheet.
    void applyPack(const std::string& name, io::FileSystem* from = nullptr,
                   const char* fromPath = nullptr);
    // The pack in use, for the gamepads that watch: read while one does, and let go after.
    void servePack();
    // A gamepad's end: the host's pack once it has come whole.
    void followHostPack();
    int meshDistance() const;
    // **How the heap is shared out for the render distance**, from what it has
    // left now. `reclaimable` is what a world already open holds that is about to
    // be given back (the old arena, twice, and the columns).
    MemoryPlan memoryPlan(usize reclaimable) const;
    int servedDistance() const;
    // The chunk cache's sizes, for a streamer about to open.
    static world::ChunkCache::Config cacheConfigFor(const MemoryPlan& plan);

    io::PosixFileSystem fs_;
    settings::GameSettings settings_;
    std::unique_ptr<AudioOutBackend> audioBackend_;
    std::unique_ptr<audio::SoundEngine> sound_;
    std::unique_ptr<Renderer> renderer_;
    std::unique_ptr<GuiDraw> gui_;
    std::unique_ptr<GuiSheets> sheets_;
    // What every player's view borrows of these, and the sheets one that comes later
    // starts with.
    PlayerView::Shared shared_;
    std::vector<u8> sheetTerrain_, sheetItems_;
    // Who is playing on what. Before the menu, which borrows it.
    Players players_;
    // **The local radio and the consoles on it**: shared by a local session and
    // the paired gamepads, so it is older than the menu that makes the one and
    // outlives the screen that lets the others in.
    LdnRadio radio_;
    PairedPads pairedPads_{radio_};
    GamepadMode gamepad_{radio_};
    // How long Player 1 has been without a controller, and whether the
    // Controllers screen has been put up for it.
    float playerOneLostFor_ = 0.0f;
    bool playerOneAsked_ = false;
    std::unique_ptr<Menu> menu_;
    std::unique_ptr<Keyboard> keyboard_;
    // **Player 1's game, world and screens**: the open world, if any, is this one's.
    PlayerView one_;
    // ...and the others', none of them in the order of the players.
    std::unique_ptr<Seat> seats_[Seat::kMax];
    play::JoinPrompt joinPrompt_;
    GuiDraw::List overList_;  // see `buildOver`
    FrameProfiler perf_;
    // The debug overlay (- + Y): which rows are on, and the performance sampler
    // that exists only while its row is. Never saved.
    play::debug::Options debugOptions_;
    DebugStats debugStats_;
    // The budgets of the last `memoryPlan`, so the debug rows can show each pool
    // against its cap.
    mutable MemoryPlan livePlan_;

    // The session behind a remote world, and the loop's side of it. Both are
    // on the heap because the parser buffers, the event queue and NetPlay's
    // scratch packets are large and neither belongs in `App`'s own storage
    // while a local world is being played.
    std::unique_ptr<net::ClientSession> session_;
    // **The player's own skin**, as `applySkin` last put it on, so a session can send it
    // to the others. Empty until there is a pack. See core/net/player_skin.hpp.
    std::vector<u8> ownSkinPage_;
    std::string skinApplied_;       // the settings key it was made from
    std::vector<u8> packSkinPage_;  // the pack's own character, for who has chosen none
    // **A session between consoles**, taken from the menu's lobby when the
    // world opens and given back when it closes. Exactly one of these is ever
    // set, and `one_.net` is set with `guest_` because a guest plays a remote
    // world exactly as it plays a Java server's.
    std::unique_ptr<play::HostPlay> host_;
    std::unique_ptr<play::GuestPlay> guest_;
    // **The server the gamepads and the extra players have a world of this console's
    // own from**, from the first of them to the end of the world. Never beside `host_`,
    // which serves them as well.
    std::unique_ptr<play::HostPlay> viewers_;
    bool viewersServed_ = false;
    // **The other console's world, while this one is its gamepad**; the first
    // player's view is then of it, and has no `game`.
    std::unique_ptr<play::WatchPlay> watch_;
    int watchedDistance_ = 0;  // 0 while none is open
    u8 watchWorld_ = 0;        // the one that is, or the one that would not
    u16 watchScreen_ = 0;
    u32 watchSkin_ = 0;        // the revision of its player's skin that is up
    bool ownPageGone_ = false; // ...where this console's own was
    bool watchReady_ = false;  // there has been ground to stand on
    bool watchShown_ = false;  // this frame has a world to draw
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
    settings::WorldSettings worldSettings_;
    std::string worldDir_;

    std::string packApplied_ = "\x01";  // nothing yet, so the first apply runs
    // Host: the pack as the gamepads are sent it, which pack that is, and its number.
    net::pad::FrameBytes packShared_;
    std::string packSharedOf_ = "\x01";
    u32 packSharedId_ = 0;
    // Gamepad: the host's pack applied, by its number; 0 for this console's own.
    u32 remotePack_ = 0;
    // Whether the current pack's snow tile is whole; see `applyPack`.
    bool snowHidesFloor_ = true;
    Mode mode_ = Mode::Menu;
    // What the television shows while its player has the game on a gamepad, and
    // what a gamepad shows behind everything while it has no world.
    GuiDraw::List noticeList_;
    // What a gamepad is sent.
    GuiDraw::List receivedList_;
    // What a Dual Screen shows whose player is not in the game yet.
    GuiDraw::List mapOnlyList_;
    // The menus' page on a Dual Screen: `Menu::buildSecondPage`.
    GuiDraw::List menuPageList_, menuPageOver_;
    u16 panoramaScreen_ = 0;    // whose worlds the preview has
    float panoramaDt_ = 0.0f;  // this frame, for the menu's pictures that turn and walk
    net::UiPreview menuPicture_;  // what the menu's page shows of the skins or a pack
    // `-` alone gives the second screen the buttons, and with Y it is the debug
    // menu: so it acts when it is let go.
    gui::HoldChord minus_;
    // The map this console draws as a gamepad, and where its finger was.
    MapScreen map_;
    GuiDraw::List mapList_;
    play::Camera mapAt_;
    bool mapTouched_ = false;
    int tvWidth_ = 1280, tvHeight_ = 720;
    // Set by the menu's Quit; ends the main loop at the top of the next turn.
    bool quit_ = false;

    // Frame and tick clocks.
    u32 frame_ = 0;
    i64 tickCount_ = 0;
    double tickDebt_ = 0.0;
    float partial_ = 0.0f;
    int loadingFrames_ = 0;
    // Frames since the server placed the player, for the ground grace on the
    // Downloading Terrain screen.
    int placedFrames_ = 0;

    // Input edges.
    bool touchedBefore_ = false;
    // See `readMouse`.
    bool mouseZ_ = false;         // that ZR, pressed while the cursor was up
    u32 mouseStdBefore_ = 0;      // a standard mouse's, last frame
    // The pointer was just put back in the middle, so the next frame's
    // movement may be the jump rather than the hand.
    bool mouseSkipDelta_ = false;
    bool mouseTouchBefore_ = false;  // the left button, as a touch, last frame
    // How many refused chunk writes the player has been told about, so the
    // chat says it when the number moves and not every frame.
    u32 toldWriteFailures_ = 0;
    int repeatDir_ = 0;
    float repeatTimer_ = 0.0f;
    PadStatus pad_;
    // The user whose options these are.
    std::string settingsPath_;
};

}  // namespace mc::nx
