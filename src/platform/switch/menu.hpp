#pragma once

// The menus, ported from 3DAlpha's rather than from a1.1.2's.
//
// **The screens and their rows are 3DAlpha's**: a title of four buttons, a
// scrolling list of the worlds actually on the card (not a1.1.2's five fixed
// slots), a Create World screen, per-world settings with the Extra Settings
// behind them, one Options list in groups, an Info screen carrying the
// licences, and a pause menu of Resume / World Settings / Options / Exit
// World. Difficulty and gamemode live with the world, as they do there, not on
// the options screen, and the options list is the 3DS build's: distance,
// sensitivity, controls, pack, skin, audio, music, sound, autosave, profile,
// info, back.
//
// The look is 3DAlpha's too -- its palette, a name on the left of a settings row
// and the value on the right -- but for the buttons, which are cut from the
// pack's `gui/gui.png` or its stand-in (`drawMenuButton`).
// The one thing the Wii U adds is where the explanation goes: 3DAlpha writes it
// on the bottom screen, and the GamePad is that screen here.
//
// Rows that need something this port has not built yet are drawn and disabled,
// so the shape of the menu is the finished one from the start.
//
// **Multiplayer keeps 3DAlpha's shape: two ways to meet another console above
// the rule, and the saved Java servers below it.** Host Game and Join both ask
// 3DAlpha's question next, Local or Internet: Local is another Switch in the
// room over the console's own wireless (local_link.hpp), Internet goes through
// AlphaComputer and reaches a 3DS or a Wii U as well. Below the rule, the saved
// server list is unchanged, down to the port only being shown when it is not
// 25565.
//
// **The name is never typed.** It is the AlphaComputer display name once this
// console is logged in, and the Wii U account's own name before that -- see
// `username()`. A player who could type anything into it would be choosing a
// name the server has already decided, and the row that used to offer that is
// now a readout.

#include "core/audio/sound_engine.hpp"
#include "core/gui/controller_menu.hpp"
#include "core/gui/version_warning.hpp"
#include "core/entity/mob.hpp"
#include "core/io/file_system.hpp"
#include "core/net/server_list.hpp"
#include "core/play/guest_play.hpp"
#include "core/play/host_play.hpp"
#include "core/play/online.hpp"
#include "core/play/online_share.hpp"
#include "core/settings/settings_file.hpp"
#include "core/settings/world_settings.hpp"
#include "core/texture/jar_import.hpp"
#include "core/texture/pack_list.hpp"
#include "core/texture/skin_list.hpp"
#include "core/world/format/converter.hpp"
#include "core/world/size_scan.hpp"
#include "core/world/world_list.hpp"
#include "platform/switch/debug_stats.hpp"
#include "platform/switch/gui_draw.hpp"
#include "platform/switch/gui_sheets.hpp"
#include "platform/switch/local_link.hpp"
#include "core/play/debug_commands.hpp"
#include "core/play/debug_overlay.hpp"
#include "core/net/ui_stream.hpp"
#include "core/preview/panorama_share.hpp"
#include "platform/switch/menu_preview.hpp"
#include "platform/switch/players.hpp"

#include <memory>
#include <string>
#include <vector>

namespace mc::nx {

class GamepadMode;
class LdnRadio;
class PairedPads;

// **The menus' button**, off the pack's `gui/gui.png`, also for a screen outside
// the menus that wants one that looks the same (the sign editor's Done). The
// rectangle is its face and bevel; the outline goes a pixel around it.
void drawButtonFace(GuiDraw& gui, GuiDraw::List* list, int x, int y, int w, int h,
                    bool selected, bool enabled = true);
void drawMenuButton(GuiDraw& gui, GuiDraw::List* list, int x, int y, int w, int h,
                    std::string_view label, bool selected, bool enabled = true);
// The same shape pressed in, in the menus' own colours: an empty place.
void drawSunkenFace(GuiDraw& gui, GuiDraw::List* list, int x, int y, int w, int h, u32 fill);

// One frame of menu input, already reduced to presses (a held direction
// repeats in the caller).
struct MenuInput {
    bool up = false, down = false, left = false, right = false;
    bool accept = false;
    bool back = false;
    bool settings = false;  // X: the highlighted world's own screen
    bool controllers = false;  // -: the Controllers screen, where it is offered
    // On the Controllers screen: the two behind it, and the screen style of the
    // console under the cursor.
    bool pair = false;     // L
    bool connect = false;  // R
    bool style = false;    // Y
    bool touched = false;   // a new touch this frame, in GamePad pixels
    bool touchHeld = false; // a finger is down: the highlight follows it
    bool touchUp = false;   // the finger lifted this frame, at touchX/touchY
    int touchX = 0, touchY = 0;  // the finger now, or where it lifted
    // **The mouse's pointer moved**, to here in window pixels: the
    // highlight goes to the row under it. A click arrives as a touch.
    bool pointerMoved = false;
    int pointerX = 0, pointerY = 0;
};

// How many chunks this console wants to see while it is another one's gamepad,
// within what the row in Graphics offers.
int gamepadDistance(const settings::GameSettings& settings);

enum class MenuResult {
    None,
    PlayWorld,   // worldPath() / worldName(), created first when `creating`
    Resume,      // back to the game
    ExitWorld,   // save and leave for the title
    Respawn,
    TitleMenu,   // from the game-over screen
    SettingsChanged,
    Quit,        // the title screen's Quit: back to the HOME Menu
    EditText,    // a row wants the system keyboard -- see pendingEdit()
    JoinServer,  // serverHost() / serverPort() / username()
    // A session between consoles is ready to become a world: `takeHost` for
    // the end that owns it, `takeGuest` for the end that joined.
    HostWorld,
    JoinSession,
    SendChat,    // the pause menu's Chat row came back with takeChat()
    // The confirm screen's Convert was pressed: call `runConvert`, which blocks
    // and draws its own progress through the callback it is given.
    ConvertWorld,
    // "Copy World and Continue": call `runBackup`, which blocks and draws its
    // progress the same way, and go on with what it returns.
    BackupWorld,
    // A Debug Menu row asked the world for something: `takeDebugCommand`.
    DebugCommand,
};

// What Create World asks for, handed to the caller to make.
struct NewWorld {
    std::string name = "World";
    i64 seed = 0;
    bool seedChosen = false;  // false: a fresh random one at creation
    settings::Gamemode gamemode = settings::kNewWorldGamemode;
    settings::Difficulty difficulty = settings::Difficulty::Normal;
    // a1.1.2 rolls one world in four snow-covered; the row can force it.
    enum class Snow { Roll, Yes, No };
    Snow snow = Snow::Roll;
    settings::WorldSettings extras;  // the Extra Settings rows
    // How the chunks are stored, chosen per world: one file per chunk like the
    // original, or packed region files. Either can be converted afterwards.
    world::WorldFormat format = world::WorldFormat::Packed;
};

class Menu {
public:
    enum class Screen {
        Title,
        Worlds,
        CreateWorld,
        WorldSettings,
        ExtraSettings,
        Options,
        // Settings that fit nowhere else. See `kMiscVersion`.
        MiscSettings,
        // Sensitivities, Swap sticks, and the Switch 2's Joy-Con Mouse.
        Controls,
        // Render distance, resolution, frame rate, GUI scale, border and the
        // view bobbing / entity shadow / cloud toggles.
        Graphics,
        TexturePacks,
        PickJar,
        Skins,
        Info,
        ConfirmDelete,
        // What converting this world between its two storage shapes will cost,
        // before anything is written. See `beginConvert`.
        ConfirmConvert,
        // The world that was picked was last saved by another version of the
        // game: go on, go back, look at the fixes, or copy it first. See
        // menu_version.cpp.
        VersionWarning,
        Multiplayer,
        EditServer,
        Disconnected,
        Profile,
        // The names for the players beside the first in a split screen, one of them,
        // and the question before it goes. See menu_profiles.cpp.
        LocalProfiles,
        EditProfile,
        DeleteProfile,
        // **Local or Internet**, asked once for whichever of Host Game and Join
        // was pressed -- 3DAlpha's screen of the same name. See `netHosting_`.
        NetMode,
        // Join -> Local: the sessions in the room, from a scan that starts with
        // the screen. 3DAlpha lists them on Multiplayer itself; here that screen
        // holds the AlphaComputer login, which the radio cannot run beside.
        LocalJoin,
        // **Where a session is arranged**, from either end: the login, the
        // join code a host hands out, and the punch that follows. It is one
        // screen for both because from here the two look the same -- a state,
        // a code and a way out -- and they differ only in which of them typed
        // the code. See platform/switch/online.hpp. A local session is the same
        // screen without the login and the code (`sessionLocal_`).
        Session,
        // The host's list of who is in the lobby, off Session's Players row,
        // with a Kick on everybody else's.
        SessionPlayers,
        // **Typing what an imported world will be called and the code that
        // names it.** Reached from the Worlds list's Import row; nothing is
        // connected until both are answered and the button below them is
        // pressed. See platform/switch/online_share.hpp.
        ImportWorld,
        // **A world going through AlphaComputer, from either end.** Export
        // reads World Settings' own world and asks the server for a code;
        // Import connects with the code `ImportWorld` asked for. One screen
        // for both, because a transfer looks the same from both sides -- a
        // status line, a code where there is one, and a way out.
        Transfer,
        Pause,
        // The debug overlay's switches, opened over the world with - and Y,
        // and the commands below them.
        Debug,
        // Debug's Spawn Mob: one row per kind of mob.
        DebugSpawn,
        GameOver,
        Loading,
        // **Over any of the above, never `screen()` itself**: the controllers
        // and their players, and the list of users for one of them. See
        // `openControllers`.
        Controllers,
        ControllerUser,
        PairConsoles,
        ConnectGamepad,
    };

    void init(io::FileSystem& fs, const std::string& savesDir, settings::GameSettings* settings,
              const std::string& settingsPath);

    // The menu's own sounds: `random.click` on a press, quieter and lower on a
    // move, which is 3DAlpha's pair. Null is silence.
    void setSound(audio::SoundEngine* sound) { sound_ = sound; }

    void open(Screen screen);
    Screen screen() const { return screen_; }

    // ---------------------------------------------------------------------
    // The Controllers screen (menu_controllers.cpp).

    // The console's people, owned by the caller. Null offers no such screen.
    void setPlayers(Players* players) { players_ = players; }
    // **Put over the current screen rather than opened in its place**, because
    // it can come up by itself in the middle of anything -- Player 1's
    // controller ran out -- and leaving a lobby's screen ends the lobby. Closing
    // it shows what was there.
    void openControllers();
    void closeControllers();
    bool controllersOpen() const { return overlay_ != Overlay::None; }
    // The two screens that make controllers out of consoles (menu_pairing.cpp),
    // and the radio they share with a local session. All the caller's.
    void setPairing(LdnRadio* radio, PairedPads* paired, GamepadMode* gamepad);
    // A line under the heading, in the warning colour, until the next screen.
    // What the app says when opening a world failed: the menu never learns that
    // on its own, and a Create World that simply does nothing is a bug report
    // with nothing in it.
    void setMessage(std::string text) { message_ = std::move(text); }

    // **Converting the chosen world between Folder and Packed**, which the
    // confirm screen asks for with `MenuResult::ConvertWorld`. Runs to the end
    // where it is called -- nothing else is going on with the world closed --
    // and calls `frame` with the stage and a count so the caller can draw a
    // frame. The original is untouched until the copy is verified, so stopping
    // here at any point loses nothing. Afterwards the menu is back on Extra
    // Settings with the result said.
    using ConvertFrame = void (*)(void* context, const char* stage, u32 done, u32 total);
    void runConvert(ConvertFrame frame, void* context);
    // **Copying the chosen world and then opening it**, which the version
    // warning asks for with `MenuResult::BackupWorld`. The copy keeps the old
    // version and is never opened; the world itself goes on. Returns what
    // pressing Continue would have, or None with the reason on the screen when
    // the copy failed, and then the world is not opened.
    MenuResult runBackup(ConvertFrame frame, void* context);
    bool inGameScreen() const
    {
        return screen_ == Screen::Pause || screen_ == Screen::Debug
               || screen_ == Screen::DebugSpawn || screen_ == Screen::GameOver;
    }
    // The three debug switches the Debug screen edits; owned by the caller.
    void setDebugOptions(play::debug::Options* options) { debug_ = options; }
    // What `MenuResult::DebugCommand` -- or a Teleport line typed into the
    // keyboard -- asked for, cleared by the read. Kind::None when nothing did.
    play::debug::Command takeDebugCommand()
    {
        const play::debug::Command out = debugCommand_;
        debugCommand_ = play::debug::Command{};
        return out;
    }

    // ---------------------------------------------------------------------
    // Multiplayer.

    // The server list, freshly read from the card. The Title screen's
    // Multiplayer row goes through here.
    void showMultiplayer();
    // a1.1.2's `GuiDisconnected`: why the session ended, over the backdrop,
    // with one button back to the list. What `App` calls when a session closed
    // itself rather than being left.
    void showDisconnected(const std::string& title, const std::string& detail);
    // **The pause menu of a world with a server behind it**, which is a1.1.2's
    // `ie` with a different set of rows: there is a line to type, and the world's
    // own settings are the server's -- unless this console is the host, whose world
    // has a folder here (`setWorld`).
    void setMultiplayer(bool multiplayer) { multiplayer_ = multiplayer; }
    bool multiplayer() const { return multiplayer_; }

    // What `JoinServer` refers to.
    const std::string& serverHost() const { return joinHost_; }
    u16 serverPort() const { return joinPort_; }
    const std::string& serverName() const { return joinName_; }

    // **The name this console plays under, which nobody types.** The
    // AlphaComputer display name while logged in -- that is the name the server
    // has decided and the one other consoles will see -- and the Wii U
    // account's own name otherwise. 3DAlpha's `onlineUsername`, and the same
    // reason: a name the player could edit would disagree with the one the
    // server shows the moment they linked an account.
    std::string username() const;

    // What the Chat row came back with, cleared by the read.
    std::string takeChat();

    // **The session, handed to whoever runs the world.** Taken on the way in
    // and given back on the way out, because leaving a world must not drop a
    // link the player may be about to rejoin through.
    // **Taking one pins the login.** `HostPlay` and `GuestPlay` borrow their
    // link from `Online`, which this menu owns and would otherwise let go the
    // moment it leaves the lobby screen -- and the world opens by leaving it.
    // See `stopOnline` and `endSession`.
    std::unique_ptr<play::HostPlay> takeHost()
    {
        sessionLive_ = host_ != nullptr;
        return std::move(host_);
    }
    std::unique_ptr<play::GuestPlay> takeGuest()
    {
        sessionLive_ = guest_ != nullptr;
        return std::move(guest_);
    }
    // The world that was running over the session has closed: the pin comes
    // off and the login goes with it.
    void endSession();
    void putHost(std::unique_ptr<play::HostPlay> host) { host_ = std::move(host); }
    void putGuest(std::unique_ptr<play::GuestPlay> guest) { guest_ = std::move(guest); }
    // `HostWorld` refers to these.
    const std::string& hostWorldPath() const { return hostWorldPath_; }
    const std::string& hostWorldName() const { return hostWorldName_; }
    // **The host's Login has arrived**, which is when a guest has a world to
    // enter. Polled by the frame loop after `pumpOnline`.
    bool guestReady() const;

    // **Once a frame, and only while there is a login to carry.** `Online`
    // costs nothing while it does not exist, which is the whole of single
    // player -- see the note at the top of online.hpp -- so this is a null
    // check, and so is the local radio's half (`pumpLocal`), which makes it two
    // check and a return until the player opens the Profile screen.
    void pumpOnline(u32 nowMs);

    // The open world: its settings (Gamemode and Difficulty edit these), its
    // folder and the name the pause menu shows. Null clears them.
    void setWorld(settings::WorldSettings* world, const std::string& dir, const std::string& name);
    void setScore(int score) { score_ = score; }
    void setLoading(const std::string& title, const std::string& stage, int percent);

    // `scale`, `w`, `h` and the origin are the GUI list's own (GuiDraw::List), so layout and touch
    // match what is drawn whatever the border and GUI scale are.
    MenuResult update(const MenuInput& input, int scale, int w, int h, int originX, int originY);

    // ---------------------------------------------------------------------
    // **The page of a gamepad in Dual Screen** (menu_second.cpp): what the row
    // under the cursor does, in 3DAlpha's words, and on the world list the world
    // itself as a turning table. The rows stay on the television, and everything
    // is still done there.

    // Whether the screen that is up has one. Not while it is the television that
    // has something to say: a question, the loading screen, the controllers.
    bool hasSecondPage() const;
    // Lays it out in `under` and `over`. `Panorama` is the world list's: the table
    // is drawn between the two, by the console that shows it. Any other is all in
    // `under`.
    net::UiKind buildSecondPage(GuiDraw& gui, GuiDraw::List* under, GuiDraw::List* over,
                                const GuiSheets& sheets) const;
    // Once a frame: reads the worlds round the cursor while `shown`, and nothing
    // otherwise.
    void updatePanorama(bool shown);
    // The one under the cursor, 0 for none, and the tiles there are of it.
    u16 panorama() const { return panorama_ != nullptr ? panorama_->id() : u16(0); }
    const preview::PackedTile* panoramaTiles() const
    {
        return panorama_ != nullptr ? panorama_->tiles() : nullptr;
    }

    // The renderer of such a table, for the console that is sent one; null where
    // it would not start.
    MenuPreview* preview() { return preview_.get(); }

    // ---------------------------------------------------------------------
    // The second screen's picture -- platform/switch/menu_preview.hpp.
    //
    // 3DAlpha draws a turning diorama of the world under the cursor, a scene in
    // the pack under it and a row of characters wearing the skins on its bottom
    // screen; here that screen is a paired Switch's page in Dual Screen, and only
    // that (menu_second.cpp).
    // All of this is inert when the preview would not initialise, in which case
    // both screens draw the rows as they did before it existed.

    // Which picture this screen wants, or None: Skins and Packs, only while a
    // gamepad shows the menu's page and no world is open.
    PreviewScreen previewScreen() const;
    // What that page is sent of it, and the texture it is in; null for nothing yet.
    // After `updatePreview`.
    const Texture* previewPicture(net::UiPreview* out);
    // Once a frame while a menu is up: hands the list and the cursor over and
    // picks up whatever the worker finished.
    void updatePreview(float seconds);
    // The 3D half, on the screen `view` names. Between the backdrop and the
    // labels, which are the two calls below.
    void drawPreview(const PreviewView& view);
    // One player into a rectangle of a screen, for the inventory window. See
    // `MenuPreview::drawPlayer`; nothing when there is no preview.
    void drawPlayer(const PreviewView& view, const Texture& sheet, const Texture& armourSheet,
                    int pageX, int pageY,
                    float footX, float footY, float pixelsPerBlock, int clipX, int clipY,
                    int clipW, int clipH, const MenuPreview::PlayerPose& pose);
    void buildPreviewBackdrop(GuiDraw& gui, GuiDraw::List* list, const GuiSheets& sheets) const;
    void buildPreviewLabels(GuiDraw& gui, GuiDraw::List* list) const;

    // A pack was applied: the diorama's colours, the table's slab and the
    // Default skin all come out of it.
    void setActivePack(const texture::AtlasImage& atlas);

    // The title screen's splash candidates (pack's own, else the platform's);
    // one is picked at random each time the title opens.
    void setSplashes(std::vector<std::string> splashes);

    // Stops every preview read of this world and waits for one in flight to
    // notice -- before it is opened, deleted or copied.
    void quiescePreview(const std::string& worldPath);
    void forgetPreview(const std::string& worldPath);
    // The dirt behind a menu, covering the border as well as the list.
    void drawBackdrop(GuiDraw& gui, GuiDraw::List* list, const GuiSheets& sheets) const;
    // `inGame` darkens the world behind instead of drawing the backdrop;
    // `explain` adds the selected row's explanation (the GamePad's panel).
    void build(GuiDraw& gui, GuiDraw::List* list, const GuiSheets& sheets, bool inGame,
               bool explain) const;

    // Which row asked for the keyboard, what it starts with, and what to do
    // with what was typed.
    enum class Edit {
        None, Name, Seed, ServerName, ServerAddress, ServerPort, Chat, ServerUrl, JoinCode,
        ImportWorldName, TransferCode, RenameWorld, Teleport, ProfileName
    };
    Edit pendingEdit() const { return edit_; }
    std::string editInitial() const;
    int editMaxLength() const;
    void applyEdit(const std::string& text);
    // The keyboard was dismissed: the row keeps what it had.
    void cancelEdit() { edit_ = Edit::None; }

    // What PlayWorld refers to.
    const std::string& worldPath() const { return chosenPath_; }
    const std::string& worldName() const { return chosenName_; }
    bool creating() const { return creating_; }
    const NewWorld& newWorld() const { return newWorld_; }

private:
    enum class Overlay : u8 { None, Controllers, User, Pair, Connect };

    // What is on the screen: the overlay, or the screen under it. The second is
    // `screen_`, which is what a session being arranged goes by.
    Screen shown() const
    {
        switch (overlay_) {
        case Overlay::None:        return screen_;
        case Overlay::Controllers: return Screen::Controllers;
        case Overlay::User:        return Screen::ControllerUser;
        case Overlay::Pair:        return Screen::PairConsoles;
        case Overlay::Connect:     return Screen::ConnectGamepad;
        }
        return screen_;
    }
    // The list of users has a cursor of its own, so that the screen underneath
    // can go on moving its.
    int& shownCursor() { return overlay_ == Overlay::None ? cursor_ : overlayCursor_; }
    int shownCursor() const { return overlay_ == Overlay::None ? cursor_ : overlayCursor_; }
    int& shownScroll() { return overlay_ == Overlay::None ? scroll_ : overlayScroll_; }
    int shownScroll() const { return overlay_ == Overlay::None ? scroll_ : overlayScroll_; }

    void pickSplash();
    void renameSelected(const std::string& name);
    struct Row {
        int id = 0;
        std::string name;
        std::string value;  // empty: a plain button
        bool enabled = true;
        u8 group = 0;
        bool dimValue = false;
        // **This row shares its line with the next one**, left half and right
        // half -- 3DAlpha's Host Game / Join Game pair. Two buttons that are
        // one choice read as one choice; stacked, they read as the top of a
        // list. The d-pad moves between the halves with left and right and
        // steps over the pair with up and down, and a touch picks by which
        // side of the line it landed on.
        bool half = false;
        // A world or pack from another version of the game: -1 older than this
        // build (red dot), 1 newer (green dot), 0 none -- the same version, or
        // nothing recorded. Drawn inside the right end of the button.
        i8 versionMark = 0;
    };

    void rows(Screen screen, std::vector<Row>* out) const;

    // The version warning (menu_version.cpp). `openChosen` is what the world
    // list does with a world nobody has to be asked about: play it, or host it.
    MenuResult openChosen();
    void showVersionWarning(const world::WorldEntry& entry);
    MenuResult updateVersionWarning(const MenuInput& input, int scale, int w, int h, int originX,
                                    int originY);
    MenuResult activateVersion(gui::VersionAction action);
    void buildVersionWarning(GuiDraw& gui, GuiDraw::List* list) const;

    // Whether this screen has the two icons, and - opens the Controllers one.
    bool controllersOffered() const;
    void buildControllersIcons(GuiDraw& gui, GuiDraw::List* list, const GuiSheets& sheets) const;
    // True when a finger or a click is on the icons, or just was.
    bool updateControllersIcons(const MenuInput& input, int scale, int h, int originX,
                                int originY);
    void updateControllers(const MenuInput& input, int scale, int w, int h, int originX,
                           int originY);
    void buildControllers(GuiDraw& gui, GuiDraw::List* list, const GuiSheets& sheets) const;
    std::string controllersHint(bool sideButtons) const;
    void userRows(std::vector<Row>* out) const;
    // False when the controller the list is for is no longer one to choose for.
    bool updateUserPicker();
    void chooseUserRow(int id);
    // The Local Profiles screens (menu_profiles.cpp).
    static bool profileScreen(Screen screen)
    {
        return screen == Screen::LocalProfiles || screen == Screen::EditProfile
               || screen == Screen::DeleteProfile;
    }
    void profileRows(Screen screen, std::vector<Row>* out) const;
    MenuResult activateProfile(int id);
    void backFromProfile();
    void showProfileRow(int number);
    void applyProfileName(const std::string& text);
    // The one being edited; empty for a new one.
    std::string profileName() const;
    std::string explainProfile(int id) const;
    void buildProfileText(GuiDraw& gui, GuiDraw::List* list) const;
    // The pairing screens. What the Controllers screen offers, why pairing is not
    // possible now (or empty), and which paired console a controller is (or -1).
    gui::ControllerMenuOffer controllerOffer() const;
    std::string pairRefusal() const;
    int pairedIndexOf(int pad) const;
    void openPairing();
    void openConnecting();
    // Whichever of the two is up is about to go.
    void leavePairingScreens();
    void pairingRows(Screen screen, std::vector<Row>* out) const;
    // Once a frame while one is up: keeps the cursor on a row that is there.
    void updatePairing();
    void activatePairing(int id);
    bool pairingShortcut(const MenuInput& input);
    void buildPairingText(GuiDraw& gui, GuiDraw::List* list) const;
    // False when it was too long for the line under the heading and took the foot.
    bool drawNote(GuiDraw& gui, GuiDraw::List* list, const std::string& text, u32 colour) const;
    // **Consoles are paired, so there is no internet**: the rows that need it
    // are off.
    bool padsHoldRadio() const;
    // Whether a screen keeps the login up.
    bool wantsLogin(Screen screen) const;
    // The preview's list for this screen, and where the cursor is in it (-1 for
    // a row that has nothing to show, which leaves the picture where it was).
    std::vector<PreviewRow> previewRows() const;
    int previewCursor() const;
    void syncPreview();
    settings::WorldSettings* target() const;
    const std::string& targetDir() const;
    std::string explainRow(int id) const;
    std::string explainLong(int id) const;
    static bool stepsValue(int id);
    MenuResult activate(int id, int step);
    void refreshWorlds();
    // The screens a session is arranged on, which keep its link alive.
    static bool arrangingSession(Screen screen)
    {
        return screen == Screen::Session || screen == Screen::SessionPlayers;
    }
    void startOnline(bool hosting);
    void stopOnline();
    void leaveSession();
    // The local session's half of `pumpOnline`: the scan, the network and the
    // lobby that runs over it.
    void pumpLocal(u32 nowMs);
    // Looks for sessions in the room, for `Screen::LocalJoin`.
    void searchLocal();
    void joinLocal(int index);
    std::string localStatusText() const;
    // **The internet answer to Import and Export**: World Settings' Export row
    // and `ImportWorld`'s Go button both land here. Export logs in and uploads
    // the world under `selectedDir_`/`selectedName_`; import logs in and
    // downloads whatever `importCode_` names, saving it as `importName_`. See
    // platform/switch/online_share.hpp.
    void startOnlineExport();
    void startOnlineImport();
    // Once a frame, from `pumpOnline`: starts the job when the login lands,
    // collects a worker that finished, and leaves once a cancel or a
    // withdrawal has gone through.
    void pumpOnlineShare();
    // Down, and back to World Settings (export) or the world list (a
    // finished import), or to `ImportWorld` (a failed one, so a mistyped code
    // is one press and one field away from a second try).
    void endOnlineShare();
    // What `kXferAction` and B both do on `Screen::Transfer`: withdraw a share
    // that is live, cancel one still running, or close a finished one.
    void handleTransferAction();
    std::string profileStatusText() const;
    std::string profileAccountText() const;
    std::string sessionStatusText() const;
    std::string sessionPeerText() const;
    std::string transferStatusText() const;
    std::string transferActionLabel() const;
    // Whether `kXferAction` closes the screen outright rather than asking the
    // worker to stop something first.
    bool transferClosable() const;
    void refreshServers();
    // The working copy in `editing_` written back to the list and the card.
    void commitServer();
    void refreshPacks();
    void refreshSkins();
    void refreshJars();
    std::string packLabel() const;
    // "Off", or the percentage of each television edge being kept clear.
    std::string guiScaleLabel() const;
    std::string tvBorderLabel() const;
    // "Off", "2x" or "4x".
    std::string tvRenderHeightLabel() const;
    std::string fpsLimitLabel() const;
    std::string handheldRenderHeightLabel() const;
    std::string handheldFpsLimitLabel() const;
    std::string skinLabel() const;
    void saveSettings();
    // The settings of the world its two screens edit (`target`), and only from them: at
    // any other time that is a copy of a file somebody else may have written since.
    void saveWorld();
    void moveCursor(int delta, const std::vector<Row>& list);
    int rowAt(int x, int y, const std::vector<Row>& list, int width, int height) const;
    // The index of `cursor_` in `list`, or -1.
    int cursorIndex(const std::vector<Row>& list) const;
    void layoutRows(const std::vector<Row>& list, int width, int height, int* top, int* pitch,
                    int* gap, int* first, int* visible) const;

    play::debug::Options* debug_ = nullptr;
    play::debug::Command debugCommand_;
    // The last line the Teleport row was given, offered again when it reopens
    // so a mistyped coordinate is one correction away.
    std::string teleportText_;
    io::FileSystem* fs_ = nullptr;
    std::string savesDir_;
    settings::GameSettings* settings_ = nullptr;
    std::string settingsPath_;
    // The world being played, owned by the caller...
    settings::WorldSettings* live_ = nullptr;
    std::string liveDir_, liveName_;
    // ...and a world picked out of the list with X, read from its own file.
    settings::WorldSettings selected_;
    std::string selectedDir_, selectedName_;
    // Which of the two the World Settings screen is editing.
    bool editingLive_ = false;

    Players* players_ = nullptr;
    int editingProfile_ = 0;  // its number; 0 is a new one
    Overlay overlay_ = Overlay::None;
    LdnRadio* radio_ = nullptr;
    PairedPads* paired_ = nullptr;
    GamepadMode* gamepad_ = nullptr;
    bool connectAnswered_ = false;  // the search's answer has moved the cursor
    bool radioWasHeld_ = false;     // `padsHoldRadio`, a frame ago
    std::string controllerNote_;    // said on the Controllers screen, until the next press
    gui::ControllerMenu controllerMenu_;
    int overlayCursor_ = 0;
    int overlayScroll_ = 0;
    bool iconsPressed_ = false;  // the finger went down on the icons

    Screen screen_ = Screen::Title;
    Screen optionsBack_ = Screen::Title;
    Screen extrasBack_ = Screen::WorldSettings;
    int cursor_ = 0;
    int scroll_ = 0;
    // The list size `build` last drew into, which is what the cursor must scroll against.
    mutable int listWidth_ = 427, listHeight_ = 240;
    int infoScroll_ = 0;
    // The last line the Info screen can scroll to, which only `build` can count (it needs the
    // font to wrap the notices); `update` clamps against the value from the frame before.
    mutable int infoScrollMax_ = 0;
    int score_ = 0;
    bool creating_ = false;
    NewWorld newWorld_;
    Edit edit_ = Edit::None;
    std::string chosenPath_, chosenName_;
    // The shape the chosen world is in, read off the card when its screen was
    // opened; Unknown when it was not (a new world, a world being played).
    world::WorldFormat chosenFormat_ = world::WorldFormat::Unknown;
    world::WorldFormat convertTarget_ = world::WorldFormat::Unknown;
    world::format::ConvertEstimate convertEstimate_;
    // The version warning: which way, from what, the row to go back to, and the
    // button under the finger or the pointer.
    gui::VersionChange versionChange_ = gui::VersionChange::None;
    std::string versionFrom_;
    int versionRow_ = 0, versionScroll_ = 0;
    gui::VersionAction versionHot_ = gui::VersionAction::None;
    gui::VersionAction versionPressed_ = gui::VersionAction::None;
    void beginConvert();
    // Measures the chosen world off the frame, for the World Settings row.
    world::SizeScan sizeScan_;
    std::vector<world::WorldEntry> worlds_;
    std::vector<net::ServerEntry> servers_;
    // The row `EditServer` is changing, -1 for one being added, and its
    // working copy -- so Cancel really does cancel.
    int editingServer_ = -1;
    net::ServerEntry editing_;
    std::string joinHost_, joinName_;
    u16 joinPort_ = net::kDefaultPort;
    // The Session screen: which end of it this console is, the code that was
    // typed to get here, and whether the request has been made yet.
    bool hostWanted_ = false;
    std::string joinCode_;
    // Which of Host Game and Join opened the Local-or-Internet question.
    bool netHosting_ = false;
    // **The session is over local wireless**: the answer was Local, so the
    // Session screen has no login and no code and runs over `local_`.
    bool sessionLocal_ = false;
    // **Null until the player answers Local.** It takes the console off its
    // access point while it exists, so it goes as soon as no screen and no
    // world needs it. Declared before the two below, which borrow it.
    std::unique_ptr<LocalLink> local_;
    // The scan `LocalJoin` started has been answered and the cursor moved to it.
    bool localAnswered_ = false;
    bool sessionAsked_ = false;
    // **The world list, opened to choose what to host.** A world hosted between
    // consoles cannot open straight from the pick: it has to be registered with
    // the rendezvous server and the player shown the join code first, and none
    // of that can happen once a world is loading. So the pick lands in the
    // lobby instead. 3DAlpha's `pickingHost_`.
    bool pickingHost_ = false;
    std::string hostWorldPath_, hostWorldName_;
    std::unique_ptr<play::HostPlay> host_;
    std::unique_ptr<play::GuestPlay> guest_;
    // The guest's handshake has been started over the punched link.
    bool guestJoined_ = false;
    // Somebody outside this menu is holding a session over `online_`, so the
    // login must not be let go however the screens move. See `takeHost`.
    bool sessionLive_ = false;
    // Empty until first asked for; see `username()`.
    mutable std::string username_;
    std::string chat_;
    // **Null until the player asks for it.** Nothing in a single-player
    // session constructs this, opens a socket or resolves a name.
    std::unique_ptr<play::Online> online_;
    std::string onlineMessage_;
    // The last account the Profile screen saw, so the row still says who this
    // console is after the socket has been let go.
    std::string accountHandle_, accountLabel_;
    std::string disconnectTitle_, disconnectDetail_;
    bool multiplayer_ = false;
    // **A world on its way through AlphaComputer**, and everything the
    // `Transfer` screen needs to draw it. Null except while one is running.
    // `shareLeaving_` is the screen waiting for the worker to finish a cancel
    // or a withdrawal before it goes; `shareError_` is a job that could not
    // start at all. See platform/switch/online_share.hpp.
    std::unique_ptr<play::OnlineShare> share_;
    bool shareLeaving_ = false;
    std::string shareError_;
    // What an incoming world will be called on this card, and the code that
    // names it -- both asked on `ImportWorld` before anything is connected.
    std::string importName_;
    std::string importCode_;
    std::vector<texture::PackEntry> packs_;
    std::vector<texture::JarEntry> jars_;
    std::vector<texture::SkinEntry> skins_;
    // What the last import said, drawn under the list that caused it.
    void playClick();
    void playMoveClick();
    void playLeverOff();
    int pressedRow_ = -1;  // the row under the finger, entered on the lift

    std::string message_;
    std::vector<std::string> splashes_;
    std::string splash_;
    audio::SoundEngine* sound_ = nullptr;
    std::string loadingTitle_, loadingStage_;
    int loadingPercent_ = -1;

    // Null when the preview would not initialise; see the note above.
    std::unique_ptr<MenuPreview> preview_;
    // Null until a gamepad first shows the world list; `panoramaFs_` is its
    // worker's alone.
    io::PosixFileSystem panoramaFs_;
    std::unique_ptr<preview::PanoramaSource> panorama_;
    bool panoramaRowsDirty_ = true;
    bool secondShown_ = false;  // a gamepad has the menu's page up: `updatePanorama`
    PreviewScreen previewScreen_ = PreviewScreen::None;
    bool previewRowsDirty_ = true;
    // What `MenuPreview::setActivePack` compares against: a pack applied twice
    // costs nothing, and a pack changed from the Texture Packs screen has to
    // repaint the diorama.
    u32 packRevision_ = 0;
};

}  // namespace mc::nx
