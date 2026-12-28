#include "platform/switch/menu.hpp"
#include <chrono>
#include <cmath>

#include "core/gui/version_dot.hpp"
#include "core/net/server_list.hpp"
#include "core/settings/sensitivity.hpp"
#include "core/texture/background.hpp"
#include "core/texture/splash_text.hpp"
#include "platform/port/about.hpp"
#include "core/texture/atlas_image.hpp"
#include "core/world/level_data.hpp"
#include "platform/switch/menu_palette.hpp"
#include "platform/switch/network.hpp"
#include "platform/switch/perf.hpp"
#include "version_slots.hpp"

#include "platform/switch/log.hpp"
#include "platform/switch/user.hpp"

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <utility>

namespace mc::nx {

using namespace gui::world_row;
using namespace gui::server_row;

namespace {

// The name on the title screen and the Info page: the Switch 2 build calls
// itself by the name of its NRO.
#ifdef __SWITCH2__
constexpr const char* kAppName = "AlphaSwitch2";
#else
constexpr const char* kAppName = "AlphaSwitch";
#endif

// Row and button geometry in GUI pixels, 3DAlpha's numbers.
constexpr int kButtonWidth = 220;
constexpr int kMenuButtonHeight = 26;
constexpr int kRowHeight = 22;
constexpr int kRowPitch = 27;
// **A part of a split screen, or a host's five rows on a small one**: the pause menu's
// headings move together there, so that all of its buttons still stand under them.
constexpr bool tightPause(int height, int rows)
{
    return height < 104 + rows * (kMenuButtonHeight + 6);
}
// A message on the pause menu, between its heading and the world's name.
constexpr int kPauseNoteY = 43;
// The game-over screen's buttons stay clear of the score above them.
constexpr int kGameOverRowsTop = 86;
constexpr int kGroupGap = 8;
constexpr int kSettingsWidth = 260;
constexpr int kRowsTop = 36;
// Under the two halves of the Local-or-Internet question, for the lines that say
// what each one reaches, and between the halves for the rule that parts them.
constexpr int kNetCaptionRoom = 34;
constexpr int kNetCaptionLines = 3;
constexpr int kNetHalfGap = 24;
// From the Transfer screen's one button to the foot.
constexpr int kTransferFoot = 48;

// Row ids. Each screen numbers from its own base so a touch or a cursor can
// carry one id without knowing which screen it came from.
enum : int {
    kTitleSingle = 100,
    kTitleMulti,
    kTitleOptions,
    kTitleQuit,

    kWorldCreate = 200,  // "+ Create New World"
    kWorldImport,        // "+ Import World..."
    kWorldFirst,         // ..., one per world on the card

    kOptDistance = 600,
    kOptSensitivity,
    kOptControls,
    kOptGuiScale,
    kOptTvBorder,
    kOptTvRenderHeight,
    kOptFpsLimit,
    kOptHandheldRenderHeight,
    kOptHandheldFpsLimit,
    kOptPack,
    kOptSkin,
    kOptAudio,
    kOptMusic,
    kOptSound,
    kOptAutosave,
    kOptProfile,
    kOptInfo,
    kOptBack,
    kOptMisc,
    kOptGraphics,
    kOptSplitLayout,
    kOptLocalProfiles,

    kMiscVersion = 1700,
    kMiscBack,

    // The Controls screen: Options' old one-row "Controls" lives here now.
    kCtlSwap = 1780,
    kCtlMouse,
    kCtlMouseSensitivity,
    kCtlBack,

    // The Graphics screen reuses kOptDistance .. kOptTvBorder for the rows that
    // moved there, so their handlers and help text are shared.
    kGfxBobbing = 1750,
    kGfxShadows,
    kGfxClouds,
    kGfxVignette,
    kGfxGamepadDistance,
    kGfxBack,

    kDebugCoords = 750,
    kDebugEntities,
    kDebugPerf,
    kDebugResume,
    kDebugSpawn,     // "Spawn Mob": the DebugSpawn screen
    kDebugTeleport,  // "Teleport": the keyboard, "x y z"
    kDebugDay,
    kDebugNight,

    kDebugMobBack = 770,
    kDebugMobFirst,  // ..., one per `entity::MobType`, in its order

    kPauseResume = 700,
    kPauseWorld,
    kPauseOptions,
    kPauseExit,

    kOverRespawn = 800,
    kOverTitle,

    kInfoBack = 950,

    kPlyBack = 960,
    kPlyFirst,  // ..., plus the player's id, so a row stays the same player's

    kPackDevArt = 1000,
    kPackImport = 1001,
    kPackBack = 1002,
    kPackFirst = 1010,  // ..., one per pack on the card

    kJarBack = 1100,
    kJarFirst = 1110,  // ..., one per .jar found

    kSkinDefault = 1200,
    kSkinBack = 1201,
    kSkinFirst = 1210,  // ..., one per skin

    kMpName = 1300,
    kMpHost,
    kMpJoin,
    kMpFriends,
    kMpAdd,
    kMpBack,

    kDiscBack = 1340,

    kPauseChat = 1350,

    // Clear of the Profile block below and of `kMpFirst`, which the server
    // list grows down from.
    kSessStatus = 1380,
    kSessCode,
    kSessPeers,
    kSessWorld,
    kSessPlayers,
    kSessStart,
    kSessLeave,

    kProfServer = 1360,
    kProfStatus,
    kProfIdentity,
    kProfAccount,
    kProfLink,
    kProfBack,
    kProfShown,  // "Online Status": who sees this player

    kImpName = 1390,  // "Name": what the imported world will be called
    kImpCode,         // "Code": what its export named it
    kImpGo,           // "Import"
    kImpBack,

    kNetLocal = 1400,
    kNetInternet,
    kNetBack,

    kLocSearch = 1410,
    kLocBack,
    kLocFirst = 1430,  // ..., one per session in the room, up to kMaxLocalRows

    kXferAction = 1420,  // "Cancel" / "Withdraw" / "Done", whichever applies

    // Last, because the list grows downward from here and nothing may follow.
    kMpFirst = 1450,
};

// More sessions than one room has, and as many ids as there are before kMpFirst.
constexpr int kMaxLocalRows = kMpFirst - kLocFirst;

// **Chunks, not a1.1.2's four names.** The original offers FAR down to TINY
// (16, 8, 4, 2); this console can go further in both directions, so the row is
// the number itself and steps one chunk at a time.
constexpr int kMinDistance = 2;
#ifdef __SWITCH2__
constexpr int kMaxDistance = 64;
#else
constexpr int kMaxDistance = 32;
#endif

int clampDistance(int chunks)
{
    const int value = chunks > 0 ? chunks : 8;  // 8 is what "not chosen yet" plays as
    return value < kMinDistance ? kMinDistance : (value > kMaxDistance ? kMaxDistance : value);
}

}  // namespace

int gamepadDistance(const settings::GameSettings& settings)
{
    constexpr int kDefault = 6;
    const int value = settings.gamepadDistance > 0 ? settings.gamepadDistance : kDefault;
    return std::min(std::max(value, kMinDistance),
                    std::min(kMaxDistance, net::WorldServer::kMaxViewerDistance));
}

namespace {

// A sensitivity row's percent: "not chosen yet" (-1) is the default.
int sensitivityPercent(int setting)
{
    return setting < 0 ? settings::kDefaultSensitivity : setting;
}

[[maybe_unused]] const char* mouseModeLabel(settings::MouseMode mode)
{
    switch (mode) {
    case settings::MouseMode::Left:
        return "Left";
    case settings::MouseMode::Right:
        return "Right";
    case settings::MouseMode::Off:
        break;
    }
    return "OFF";
}

}  // namespace

void drawSunkenFace(GuiDraw& gui, GuiDraw::List* list, int x, int y, int w, int h, u32 fill)
{
    gui.fill(list, x - 1, y - 1, w + 2, h + 2, kOutline);
    gui.fill(list, x, y, w, h, fill);
    // A button's bevels the other way round; the two meet at the corners.
    gui.fill(list, x, y, w - 1, 1, kBevelDark);
    gui.fill(list, x, y + 1, 1, h - 2, kBevelDark);
    gui.fill(list, x + 1, y + h - 1, w - 1, 1, kBevelLight);
    gui.fill(list, x + w - 1, y + 1, 1, h - 2, kBevelLight);
}

void Menu::init(io::FileSystem& fs, const std::string& savesDir, settings::GameSettings* settings,
                const std::string& settingsPath)
{
    fs_ = &fs;
    savesDir_ = savesDir;
    settings_ = settings;
    settingsPath_ = settingsPath;
    lobby_.init(onlinePlatform(), fs, settings, loginName);
    worldMenu_.init(fs, savesDir, world::WorldFormat::Packed, forgetEntry, this);
    serverMenu_.init(fs);
    // **The second screen's picture, if this console will have it.** A shader
    // that would not load or memory that is not there leaves `preview_` null,
    // and every call below becomes a null check -- the menu then draws its rows
    // on both screens exactly as it did before there was a preview.
    preview_ = std::make_unique<MenuPreview>();
    if (!preview_->init()) {
        logPrintf("menu: no preview; both screens will draw the rows");
        preview_.reset();
    }
    open(Screen::Title);
}

void Menu::refreshWorlds()
{
    worldMenu_.refresh();
    previewRowsDirty_ = true;
    panoramaRowsDirty_ = true;
}

void Menu::refreshPacks()
{
    packs_.clear();
    texture::listPacks(*fs_, texture::kPacksDir, &packs_);
    previewRowsDirty_ = true;
}

void Menu::refreshSkins()
{
    refreshPacks();
    skins_.clear();
    texture::listSkins(*fs_, packs_, texture::kSkinsDir, &skins_);
    previewRowsDirty_ = true;
}

void Menu::refreshJars()
{
    jars_.clear();
    // The packs folder, which is where a player drops a jar, and the root
    // beside it -- a download lands in one of the two.
    const std::string dirs[2] = {texture::kPacksDir, std::string(texture::kPacksDir).substr(
                                                        0, std::string(texture::kPacksDir).rfind('/'))};
    texture::listJars(*fs_, dirs, 2, &jars_);
}

std::string Menu::guiScaleLabel() const
{
    char text[8];
    std::snprintf(text, sizeof(text), "%d%%", settings_ != nullptr ? settings_->guiScale : 100);
    return text;
}

std::string Menu::tvBorderLabel() const
{
    if (settings_ == nullptr || settings_->tvBorder <= 0) {
        return "Off";
    }
    char text[8];
    std::snprintf(text, sizeof(text), "%d%%", settings_->tvBorder);
    return text;
}

// "Native", or the height. The Switch 2's 4K says what it costs: the dock has no 4K at 120.
std::string Menu::tvRenderHeightLabel() const
{
    if (settings_ == nullptr || settings_->tvRenderHeight <= 0) {
        return "Native";
    }
    if (settings_->tvRenderHeight >= 2160) {
        return "4K (60fps only)";
    }
    char text[8];
    std::snprintf(text, sizeof(text), "%dp", settings_->tvRenderHeight);
    return text;
}

std::string Menu::handheldRenderHeightLabel() const
{
    if (settings_ == nullptr || settings_->handheldRenderHeight <= 0) {
        return "Native";
    }
    char text[8];
    std::snprintf(text, sizeof(text), "%dp", settings_->handheldRenderHeight);
    return text;
}

std::string Menu::fpsLimitLabel() const
{
    return std::to_string(settings_ != nullptr && settings_->tvFpsLimit > 0 ? settings_->tvFpsLimit : 60);
}

std::string Menu::handheldFpsLimitLabel() const
{
    return std::to_string(settings_ != nullptr && settings_->handheldFpsLimit > 0
                              ? settings_->handheldFpsLimit
                              : 60);
}

std::string Menu::packLabel() const
{
    return settings_->texturePack.empty() ? std::string("Dev Art") : settings_->texturePack;
}

std::string Menu::skinLabel() const
{
    if (settings_->skin.empty()) {
        return "Default";
    }
    for (const texture::SkinEntry& skin : skins_) {
        if (skin.key == settings_->skin) {
            return skin.name;
        }
    }
    return settings_->skin;
}

void Menu::open(Screen screen)
{
    if (screen == Screen::Loading) {
        // Nothing is picked over a world being opened or saved. Over any other
        // screen the overlay stays: what changed is under it.
        closeControllers();
    }
    // The lobby and its list of players are one session: nothing about the
    // login or the radio changes between them.
    const bool withinSession = arrangingSession(screen_) && arrangingSession(screen);
    screen_ = screen;
    scroll_ = 0;
    infoScroll_ = 0;
    infoLines_.clear();
    previewRowsDirty_ = true;
    if (screen == Screen::Title) {
        pickSplash();
    }
    if (screen != Screen::TexturePacks && screen != Screen::PickJar) {
        message_.clear();
    }
    if (screen == Screen::Worlds) {
        refreshWorlds();
    }
    // Measured on a thread, and only while its screen is up: the next one may play,
    // convert or delete the very tree being walked.
    if (screen == Screen::WorldSettings) {
        worldMenu_.measure();
    } else {
        worldMenu_.stopMeasuring();
    }
    if (screen == Screen::TexturePacks) {
        refreshPacks();
    }
    if (screen == Screen::PickJar) {
        refreshJars();
    }
    if (screen == Screen::Skins) {
        refreshSkins();
    }
    // **The login is there for the screens that need it, and for the online status.**
    // Profile is the obvious one; Multiplayer shows the AlphaComputer display name in
    // its "Playing as" row and its top two rows are AlphaComputer's, and Session *is*
    // the login. Everywhere else `pumpOnline` decides, every frame: a console on an
    // account keeps it, and one that is not, or is in a world that does not say so,
    // sends nothing.
    //
    // A local session is the other way round: the radio has the wireless, so
    // the login goes first. The question in front of it keeps the login, which
    // is then already there for the player who answers Internet.
    if (withinSession) {
        // Not even `startOnline`, which restarts a login that has failed and
        // would take the link out from under the guests who are here.
    } else if (wantsLogin(screen) && !padsHoldRadio()) {
        if (screen == Screen::Profile && lobby_.online() != nullptr
            && lobby_.online()->ready()) {
            // The status's login may be hours old, and what the website changed since
            // is only said at a new one.
            lobby_.stopLogin();
        }
        lobby_.startLogin(screen == Screen::Session && lobby_.hosting());
    } else if (onRadio(screen)) {
        lobby_.stopLogin();
    }
    if (!arrangingSession(screen)) {
        lobby_.forgetRequest();
    }
    // The two screens an import nearby goes on to keep the radio as well, and an
    // export's has just been given one.
    const bool sharingNearby = (screen == Screen::ImportWorld && importLocal_)
                               || (screen == Screen::Transfer && transfer_ != nullptr);
    if (screen == Screen::LocalJoin) {
        searchLocal();
    } else if (!arrangingSession(screen) && !sharingNearby && !lobby_.live()) {
        transfer_.reset();
        local_.reset();
    }
    if (screen == Screen::Multiplayer && padsHoldRadio()) {
        message_ = "Switches are paired: only a Local session can be hosted.";
    }
    std::vector<Row> list;
    rows(screen, &list);
    cursor_ = 0;
    for (const Row& row : list) {
        if (row.enabled) {
            cursor_ = row.id;
            break;
        }
    }
}

void Menu::setWorld(settings::WorldSettings* world, const std::string& dir, const std::string& name)
{
    worldMenu_.setLive(world, dir, name);
}

bool Menu::wantsLogin(Screen screen) const
{
    return screen == Screen::Profile || screen == Screen::Multiplayer
           || (screen == Screen::NetMode && !sharingWorld())
           || (screen == Screen::Session && !sessionLocal_)
           || (screen == Screen::Transfer && transfer_ == nullptr);
}

bool Menu::onRadio(Screen screen) const
{
    // Pairing asks for the radio a moment before it holds it, and a gamepad has it all along.
    return padsHoldRadio() || overlay_ == Overlay::Pair || overlay_ == Overlay::Connect
           || screen == Screen::LocalJoin || (arrangingSession(screen) && sessionLocal_)
           || (screen == Screen::ImportWorld && importLocal_)
           || (screen == Screen::Transfer && transfer_ != nullptr);
}

void Menu::setLoading(const std::string& title, const std::string& stage, int percent)
{
    loadingTitle_ = title;
    loadingStage_ = stage;
    loadingPercent_ = percent;
}

void Menu::saveSettings()
{
    settings::saveSettings(*fs_, settingsPath_.c_str(), *settings_);
    userTouched();
}

// The rows of a screen, in the groups they are drawn in.
void Menu::rows(Screen screen, std::vector<Row>* out) const
{
    out->clear();
    const auto button = [&](int id, const char* name, bool enabled = true, u8 group = 0) {
        out->push_back(Row{id, name, std::string(), enabled, group, false});
    };
    const auto value = [&](int id, const char* name, std::string text, bool enabled = true,
                           u8 group = 0) {
        out->push_back(Row{id, name, std::move(text), enabled, group, !enabled});
    };

    switch (screen) {
    case Screen::Controllers:
        break;  // squares, not rows
    case Screen::ControllerUser:
        userRows(out);
        break;
    case Screen::PairConsoles:
    case Screen::ConnectGamepad:
        pairingRows(screen, out);
        break;

    case Screen::Title:
        button(kTitleSingle, "Singleplayer");
        button(kTitleMulti, "Multiplayer");
        button(kTitleOptions, "Options");
        button(kTitleQuit, "Quit");
        break;

    case Screen::Worlds:
        // **Neither while picking a world to host.** Making or getting a world is a
        // thing to do on the way into single player, and the others in a session are
        // waiting on a world that already exists. 3DAlpha's rule.
        button(kWorldCreate, "+ Create New World", !pickingHost_);
        button(kWorldImport, "+ Import World...", !pickingHost_ && !padsHoldRadio());
        worldMenu_.listRows(out, kWorldFirst, 1);
        break;

    case Screen::CreateWorld:
        worldMenu_.createRows(out);
        break;

    case Screen::WorldSettings:
        // With consoles paired a copy can still go to one in the room.
        worldMenu_.settingsRows(out, true);
        for (Row& row : *out) {
            if (row.id == kWsExport) {
                row.name = "Export World...";  // the core's names one road
            }
        }
        break;

    case Screen::ExtraSettings:
        worldMenu_.extraRows(out, lobby_.showsStatus());
        break;

    case Screen::Options:
        button(kOptGraphics, "Graphics...", true, 0);
        value(kOptPack, "Texture pack", packLabel(), true, 1);
        value(kOptSkin, "Skin", skinLabel(), true, 1);
        button(kOptControls, "Controls...", true, 2);
        value(kOptAudio, "Audio", settings_->audio == 0 ? "OFF" : "ON", true, 3);
        value(kOptMusic, "Music", gui::percentLabel(settings_->musicVolume, 100),
              settings_->audio != 0, 3);
        value(kOptSound, "Sound", gui::percentLabel(settings_->soundVolume, 100),
              settings_->audio != 0, 3);
        value(kOptAutosave, "Autosave",
              settings_->autosaveSeconds == 0
                  ? std::string("OFF")
                  : std::to_string(settings_->autosaveSeconds < 0 ? 30 : settings_->autosaveSeconds)
                        + "s",
              true, 4);
        value(kOptProfile, "Profile", lobby_.accountText(), !padsHoldRadio(), 4);
        button(kOptLocalProfiles, "Local Profiles...", players_ != nullptr, 4);
        button(kOptInfo, "Info", true, 4);
        button(kOptMisc, "Misc. Settings", true, 4);
        button(kOptBack, "Back", true, 5);
        break;

    case Screen::Graphics:
        value(kOptDistance, "Render distance",
              std::to_string(clampDistance(settings_->renderDistance)) + " chunks");
        value(kGfxGamepadDistance, "Gamepad render distance",
              std::to_string(gamepadDistance(*settings_)) + " chunks");
        value(kOptTvRenderHeight, "Docked 3D resolution", tvRenderHeightLabel());
#ifdef __SWITCH2__
        value(kOptFpsLimit, "Docked FPS limit", fpsLimitLabel());
#endif
        value(kOptHandheldRenderHeight, "Handheld 3D resolution", handheldRenderHeightLabel());
#ifdef __SWITCH2__
        value(kOptHandheldFpsLimit, "Handheld FPS limit", handheldFpsLimitLabel());
#endif
        value(kOptGuiScale, "GUI scale", guiScaleLabel());
        value(kOptTvBorder, "Screen border", tvBorderLabel());
        value(kOptSplitLayout, "Split screen",
              settings_->splitLayout == settings::SplitLayout::SideBySide ? "Side by side"
                                                                          : "Top and bottom");
        value(kGfxBobbing, "View bobbing", settings_->viewBobbing ? "ON" : "OFF", true, 1);
        value(kGfxShadows, "Entity shadows", settings_->entityShadows ? "ON" : "OFF", true, 1);
        value(kGfxClouds, "Clouds", settings_->clouds ? "ON" : "OFF", true, 1);
        value(kGfxVignette, "Vignette", settings_->vignette ? "ON" : "OFF", true, 1);
        button(kGfxBack, "Back", true, 2);
        break;

    case Screen::MiscSettings:
        value(kMiscVersion, "Version String", settings_->showVersion ? "ON" : "OFF");
        button(kMiscBack, "Back", true, 1);
        break;

    case Screen::Controls: {
        char label[24] = {};
        settings::sensitivityLabel(sensitivityPercent(settings_->lookSensitivity), label,
                                   sizeof(label));
        value(kOptSensitivity, "Stick Sensitivity", label);
        value(kCtlSwap, "Swap sticks", settings_->swapSticks ? "ON" : "OFF");
#ifdef __SWITCH2__
        // **Only where a Joy-Con has the sensor.** A Switch 1 keeps the key and
        // shows no row, as it does the FPS limits.
        value(kCtlMouse, "Joy-Con Mouse", mouseModeLabel(settings_->mouseMode), true, 1);
#endif
        // A USB mouse needs no row to turn it on, on either console.
        settings::sensitivityLabel(sensitivityPercent(settings_->mouseSensitivity), label,
                                   sizeof(label));
        value(kCtlMouseSensitivity, "Mouse Sensitivity", label, true, 1);
        button(kCtlBack, "Back", true, 2);
        break;
    }

    case Screen::TexturePacks: {
        // Dev Art first, because it is what a card with nothing on it has.
        const bool devArt = settings_->texturePack.empty();
        out->push_back(Row{kPackDevArt, "Dev Art", devArt ? "in use" : "", true, 0, true});
        for (usize i = 0; i < packs_.size(); ++i) {
            if (packs_[i].builtIn) {
                continue;
            }
            const bool inUse = packs_[i].name == settings_->texturePack;
            Row row{kPackFirst + int(i), packs_[i].name, inUse ? "in use" : "", true, 0, true};
            row.versionMark = gui::versionMark(packs_[i].gameVersion);
            out->push_back(std::move(row));
        }
        button(kPackImport, "Import from a .jar...", true, 1);
        button(kPackBack, "Back", true, 2);
        break;
    }

    case Screen::PickJar:
        for (usize i = 0; i < jars_.size(); ++i) {
            char size[24];
            std::snprintf(size, sizeof(size), "%.1f MB", double(jars_[i].bytes) / (1024.0 * 1024.0));
            out->push_back(Row{kJarFirst + int(i), jars_[i].name, size, true, 0, true});
        }
        button(kJarBack, "Back", true, 1);
        break;

    case Screen::Skins:
        // core/texture/skin_list puts the default first, so there is no row
        // of our own for it -- its key is the empty one.
        for (usize i = 0; i < skins_.size(); ++i) {
            const bool inUse = skins_[i].key == settings_->skin;
            out->push_back(Row{kSkinFirst + int(i), skins_[i].name, inUse ? "in use" : "", true, 0,
                               true});
        }
        button(kSkinBack, "Back", true, 1);
        break;

    case Screen::Info:
        button(kInfoBack, "Back");
        break;

    case Screen::Multiplayer:
        // **Above the rule: the two ways to meet another console, side by
        // side**, which is 3DAlpha's own arrangement -- they are one choice
        // with two answers, and stacking them would read as the top of a list
        // instead. Which way they meet is `Screen::NetMode`'s question.
        //
        // **There is no name row.** The name is not the player's to choose --
        // see `username()` -- so there is nothing here to show them about it.
        out->push_back(Row{kMpHost, "Host Game", std::string(), true, 0, false, true});
        button(kMpJoin, "Join", !padsHoldRadio(), 0);
        button(kMpFriends, "Friends  (incomplete)", false, 0);
        // Below it: the Java servers on the card, which have nothing to do
        // with any of the above.
        button(kMpAdd, "+ Add Server", true, 1);
        serverMenu_.listRows(out, kMpFirst, 1, !padsHoldRadio());
        button(kMpBack, "Back", true, 2);
        break;

    case Screen::EditServer:
        serverMenu_.editRows(out);
        break;

    case Screen::Disconnected:
        button(kDiscBack, "Back to server list");
        break;

    case Screen::NetMode:
        // One choice with two answers, side by side as Host Game and Join are.
        out->push_back(Row{kNetLocal, "Local", std::string(), true, 0, false, true});
        button(kNetInternet, "Internet", !padsHoldRadio(), 0);
        button(kNetBack, "Back", true, 1);
        break;

    case Screen::LocalJoin: {
        const bool busy = local_ != nullptr && local_->state() == LocalLink::State::Searching;
        if (local_ != nullptr) {
            // The world on the left, who is hosting it and how full it is on the
            // right: 3DAlpha's row.
            const std::vector<net::LocalBeacon>& found = local_->sessions();
            net::NameList hosts;
            for (const net::LocalBeacon& session : found) {
                hosts.add(session.hostName);
            }
            for (usize i = 0; i < found.size() && i < usize(kMaxLocalRows); ++i) {
                const net::LocalBeacon& session = found[i];
                const std::string hostName(hosts.shown(session.hostName));
                const std::string who =
                    session.compatible && sharingWorld()
                        ? (session.players >= session.maxPlayers ? "busy" : hostName)
                    : session.compatible
                        ? hostName + "  " + std::to_string(unsigned(session.players)) + "/"
                              + std::to_string(unsigned(session.maxPlayers))
                        : std::string("another version");
                out->push_back(Row{kLocFirst + int(i), session.worldName, who, true, 0, true});
            }
        }
        button(kLocSearch, "Search Again", !busy, 1);
        button(kLocBack, "Back", true, 1);
        break;
    }

    case Screen::Session: {
        value(kSessStatus, "Status", sessionStatusText(), false, 0);
        if (lobby_.hosting() && !sessionLocal_) {
            const std::string code = lobby_.joinCode();
            // **The code is the whole result of pressing Host.** Until the
            // server issues one there is nothing to read out and saying so is
            // better than an empty row.
            value(kSessCode, "Join code", code.empty() ? std::string("...") : code, false, 0);
        }
        value(kSessPeers, "Connection", sessionPeerText(), false, 0);
        if (lobby_.hosting()) {
            value(kSessWorld, "World", lobby_.worldName(), false, 0);
            value(kSessPlayers, "Players",
                  std::to_string(lobby_.host() != nullptr ? lobby_.host()->guests() + 1 : 1),
                  lobby_.host() != nullptr, 0);
            // **Startable before anybody arrives.** A host who waits for a
            // guest before opening the world is a host whose guest is waiting
            // for a world; the session stays open once it is up, and whoever
            // joins later is welcomed into the world that is already running.
            // A local one waits the second its network takes, because the world
            // is served over a lobby and there is none before that.
            button(kSessStart, "Start World", !sessionLocal_ || lobby_.host() != nullptr, 1);
        }
        button(kSessLeave, "Leave", true, 1);
        break;
    }

    case Screen::SessionPlayers: {
        std::vector<net::link::Player> players;
        if (lobby_.host() != nullptr) {
            lobby_.host()->players(&players);
        }
        net::NameList names;
        for (const net::link::Player& player : players) {
            names.add(player.name);
        }
        for (const net::link::Player& player : players) {
            const bool self = player.playerId == net::link::kHostPlayerId;
            const std::string_view shown = names.shown(player.name);
            const std::string_view plain = net::untagged(shown);
            Row row{kPlyFirst + int(player.playerId), std::string(plain),
                    self ? "Host" : "Kick", !self, 0, false};
            row.nameTag = std::string(shown.substr(plain.size()));
            out->push_back(std::move(row));
        }
        button(kPlyBack, "Back", true, 1);
        break;
    }

    case Screen::ImportWorld:
        value(kImpName, "Name", importName_);
        if (!importLocal_) {
            value(kImpCode, "Code", importCode_.empty() ? std::string("-") : importCode_);
        }
        button(kImpGo, "Import", !importName_.empty() && (importLocal_ || !importCode_.empty()),
               1);
        button(kImpBack, "Back", true, 1);
        break;

    case Screen::Transfer: {
        // The rest is text, which no row is wide enough for: `buildTransfer`.
        const TransferView view = transferView();
        button(kXferAction, view.action.c_str(), !view.leaving);
        break;
    }

    case Screen::Profile: {
        // The host rather than the whole URL: a scheme and a slash tell a
        // player nothing they did not already know.
        net::ac::ServerAddress parsed;
        const std::string url = settings_ != nullptr && !settings_->serverUrl.empty()
                                    ? settings_->serverUrl
                                    : std::string(net::ac::kDefaultServerUrl);
        value(kProfServer, "Server", net::ac::parseServerUrl(url, &parsed) ? parsed.host : url);
        value(kProfStatus, "Status", lobby_.statusText(), false, 1);
        value(kProfIdentity, "This console",
              lobby_.online() != nullptr && !lobby_.online()->identity().empty()
                  ? lobby_.online()->identity()
                  : std::string("-"),
              false, 1);
        value(kProfAccount, "Account", lobby_.accountText(), false, 1);
        // **The code where the button's label was.** A player who has just
        // pressed Link is looking at that row, and the eight characters are the
        // entire result of pressing it.
        const bool linked = lobby_.linked();
        // There without an account too, so that it can be found.
        value(kProfShown, "Online Status",
              linked ? settings::onlineStatusLabel(settings_->onlineStatus) : "Not linked", linked,
              2);
        if (!linked && !lobby_.linkCode().empty()) {
            value(kProfLink, "Code", lobby_.linkCode(), true, 2);
        } else {
            button(kProfLink, linked ? "Unlink this console" : "Link this console", true, 2);
        }
        button(kProfBack, "Back", true, 3);
        break;
    }

    case Screen::LocalProfiles:
    case Screen::EditProfile:
    case Screen::DeleteProfile:
        profileRows(screen, out);
        break;

    case Screen::ConfirmDelete:
        button(kConfirmYes, "Delete");
        button(kConfirmNo, "Cancel");
        break;

    case Screen::ConfirmConvert:
        // On one line: what they are about needs the height.
        out->push_back(Row{kConvertYes, "Convert", std::string(), true, 0, false, true});
        button(kConvertNo, "Cancel");
        break;

    case Screen::VersionWarning:
        break;  // its buttons are its own: menu_version.cpp

    case Screen::Pause:
        // **a1.1.2's `ie` has a different set of buttons with a server behind
        // it**, and so does this: there is a line to type, the world's rules
        // are the server's rather than this card's (unless this console is the
        // host), and leaving disconnects rather than saves.
        button(kPauseResume, "Resume");
        if (multiplayer_) {
            button(kPauseChat, "Chat...");
        }
        // A host's world is this card's as well; a server's has no folder here.
        if (!multiplayer_ || !worldMenu_.liveDir().empty()) {
            button(kPauseWorld, "World Settings");
        }
        button(kPauseOptions, "Options");
        button(kPauseExit, multiplayer_ ? "Disconnect" : "Exit World");
        break;

    case Screen::Debug:
        if (debug_ != nullptr) {
            value(kDebugCoords, "Show Coordinates", debug_->coordinates ? "ON" : "OFF");
            value(kDebugEntities, "Show Entity Count", debug_->entities ? "ON" : "OFF");
            value(kDebugPerf, "Show Performance Metrics", debug_->performance ? "ON" : "OFF");
        }
        button(kDebugSpawn, "Spawn Mob", true, 1);
        button(kDebugTeleport, "Teleport", true, 1);
        button(kDebugDay, "Set Time to Day", true, 2);
        button(kDebugNight, "Set Time to Night", true, 2);
        button(kDebugResume, "Resume", true, 3);
        break;

    case Screen::DebugSpawn:
        for (int i = 0; i < entity::kMobTypeCount; ++i) {
            button(kDebugMobFirst + i, entity::mobDef(entity::MobType(i)).saveId);
        }
        button(kDebugMobBack, "Back", true, 1);
        break;

    case Screen::GameOver:
        button(kOverRespawn, "Respawn");
        button(kOverTitle, "Title menu");
        break;

    case Screen::Loading:
        break;
    }
}

// What the selected row means, for the GamePad's panel -- 3DAlpha writes the
// same thing on its bottom screen.
std::string Menu::explainRow(int id) const
{
    // A world's row whatever its number: the list is as long as the card has worlds.
    if (shown() == Screen::Worlds && id >= kWorldFirst) {
        id = kWorldFirst;
    }
    if (profileScreen(shown())) {
        return explainProfile(id);
    }
    switch (id) {
    case kTitleSingle:
        return "Play a world on this console.";
    case kTitleMulti:
        return "Join a server.\n\xC2\xA7\x37"
               "a1.1.2's protocol 2, over the internet or the LAN.";
    case kTitleOptions:
        return "Settings for this console.";
    case kTitleQuit:
        return "Back to the home menu.";
    case kWorldCreate:
        return "Make a new world on the card.";
    case kWorldImport:
        return "Gets a copy of a world from another console, in the\n\xC2\xA7\x37"
               "same room or over the internet with a code.";
    case kWsExport:
        return "Gives a copy of this world to another console, in the\n\xC2\xA7\x37"
               "same room or over the internet. The world stays here.";
    case kImpName:
        return "What the world will be called on this card.";
    case kImpCode:
        return "The code its export gave out.";
    case kImpGo:
        return "Connects and copies it to this card.";
    case kImpBack:
        return importLocal_ ? "Back to the worlds nearby." : "Back to the question.";
    case kXferAction:
        return "Stops the transfer, or leaves once it is done.";
    case kOptDistance:
        return "How far you can see, in chunks.\n\xC2\xA7\x37"
               "2 to 32. Higher values can lower the frame rate.";
    case kGfxGamepadDistance:
        return "How far you can see while this console is a gamepad.\n\xC2\xA7\x37"
               "2 to 32, whatever the other console's own is set to.";
    case kOptSensitivity:
    case kCtlMouseSensitivity: {
        char text[112];
        const bool mouse = id == kCtlMouseSensitivity;
        const int percent = sensitivityPercent(mouse ? settings_->mouseSensitivity
                                                     : settings_->lookSensitivity);
        std::snprintf(text, sizeof(text),
                      "How fast the %s turns the view.\n\xC2\xA7\x37"
                      "100%% is a1.1.2's own default.\n\xC2\xA7\x37"
                      "Turning at \xC2\xA7\x66%d%%\xC2\xA7\x37 of that speed.",
                      mouse ? "mouse" : "look stick",
                      int(settings::sensitivityGain(percent) * 100.0f + 0.5f));
        return text;
    }
    case kOptControls:
#ifdef __SWITCH2__
        return "Sensitivity, Swap sticks and Joy-Con Mouse.";
#else
        return "Sensitivity and Swap sticks.";
#endif
    case kCtlSwap:
        return "Which stick walks and which one turns.\n\xC2\xA7\x37"
               "OFF: left walks, right looks.\n\xC2\xA7\x37"
               "ZR digs, ZL places, B jumps, L/R change slot.";
    case kCtlMouse:
        return "Turns and points with one Joy-Con 2 on a surface,\n\xC2\xA7\x37"
               "the Left or the Right. A USB mouse always works.\n\xC2\xA7\x37"
               "In menus ZR clicks and R centres the pointer\n\xC2\xA7\x37"
               "(ZL and L for the Left).";
    case kOptGuiScale:
        return "How big the menus, hotbar and text are.\n\xC2\xA7\x37"
               "100% is the original's own size for this screen.";
    case kOptTvBorder:
        return "Keeps the edges of the screen clear.\n\xC2\xA7\x37"
               "Raise it if the hotbar runs off the bottom:\n\xC2\xA7\x37"
               "some televisions crop the picture. Handheld never does.";
    case kOptSplitLayout:
        return "Which way the screen is halved when others join with +.\n\xC2\xA7\x37"
               "Of three players the first keeps a half, and the\n\xC2\xA7\x37"
               "others get a quarter each.";
    case kOptTvRenderHeight:
#ifdef __SWITCH2__
        return "How sharp the world is drawn on the television.\n\xC2\xA7\x37"
               "Native follows the console's output (4K on a 4K set).\n\xC2\xA7\x37"
               "4K and Native-on-4K are 60 fps only; the GUI is unchanged.";
#else
        return "How sharp the world is drawn on the television.\n\xC2\xA7\x37"
               "Native, 1080p, 720p, 480p or 240p; lower is faster. The\n\xC2\xA7\x37"
               "console's output mode and the GUI are unchanged.";
#endif
    case kOptHandheldRenderHeight:
        return "How sharp the world is drawn in handheld mode.\n\xC2\xA7\x37"
               "Native, 720p, 480p or 240p; lower is faster. The GUI\n\xC2\xA7\x37"
               "is unchanged.";
    case kOptFpsLimit:
        return "Frames a second on the television: 30 to 120.\n\xC2\xA7\x37"
               "The dock has no 4K at 120: 90 and 120 only apply\n\xC2\xA7\x37"
               "with a resolution under 4K, and give a 1080p picture.";
    case kOptHandheldFpsLimit:
        return "Frames a second in handheld mode: 30 to 120.\n\xC2\xA7\x37"
               "The handheld screen does 1080p at 120.";
    case kOptPack:
        return "Changes how the game looks.\n\xC2\xA7\x37"
               "Put packs, or a minecraft.jar, in alpha/packs.";
    case kOptSkin:
        return "Changes your player skin.\n\xC2\xA7\x37"
               "Put .png skins in alpha/skins.\n\xC2\xA7\x37"
               "Seen on other players and in the hand (step 6).";
    case kPackDevArt:
        return "The built-in art. Always there, nothing to supply.";
    case kPackImport:
        return "Copies the textures out of a Minecraft jar into a\npack of their own. "
               "Nothing else of the jar is kept.";
    case kOptAudio:
        return "Whether the console makes any sound at all.\n\xC2\xA7\x37"
               "Takes effect the next time the game starts.";
    case kOptMusic:
        return "How loud the music is.\n\xC2\xA7\x37"
               "From your own resources folder; OFF stops the track.";
    case kOptSound:
        return "How loud blocks, footsteps and menus are.\n\xC2\xA7\x37"
               "From your own resources folder (see docs/assets.md).";
    case kOptAutosave:
        return "Seconds between autosaves.\n\xC2\xA7\x37"
               "OFF still saves when you leave the world.";
    case kOptProfile:
        return "Your account on an AlphaComputer server.\n\xC2\xA7\x37" "Comes with multiplayer.";
    case kOptLocalProfiles:
        return "Who can play beside you in a split screen\n\xC2\xA7\x37"
               "without a user of their own on this console.";
    case kMpName:
        return "The name other players see.\n\xC2\xA7\x37"
               "Your AlphaComputer name once linked, this\n\xC2\xA7\x37"
               "console's account name before that. Not typed.";
    case kMpHost:
        return "Opens one of your worlds to other consoles.\n\xC2\xA7\x37"
               "In the same room, or over the internet with a code.";
    case kMpJoin:
        return "Joins a game another console is hosting.\n\xC2\xA7\x37"
               "In the same room, or over the internet with a code.";
    case kNetLocal:
        return "The Switch's own wireless: the other console has to be\n\xC2\xA7\x37"
               "in the same room. Neither needs the internet.";
    case kNetInternet:
        if (sharingWorld()) {
            return "Goes through AlphaComputer, with a code to pass on.\n\xC2\xA7\x37"
                   "Works across consoles: a 3DS or a Wii U counts.";
        }
        return "Goes through AlphaComputer, with a join code.\n\xC2\xA7\x37"
               "Works across consoles: a 3DS or a Wii U counts.";
    case kLocSearch:
        if (sharingWorld()) {
            return "Looks for worlds on offer in the room again.\n\xC2\xA7\x37"
                   "There: World Settings, Export World, then Local.";
        }
        return "Looks for sessions in the room again.\n\xC2\xA7\x37"
               "The other console has to press Host Game, then Local.";
    case kMpFriends:
        return "Games your friends have open.\n\xC2\xA7\x37"
               "Not built yet; use a code in the meantime.";
    case kSessStatus:
        return "Where the session has got to.";
    case kSessCode:
        return "Give this to whoever is joining you.\n\xC2\xA7\x37"
               "It lasts a few minutes.";
    case kSessPeers:
        return "Whether the two consoles found each other.\n\xC2\xA7\x37"
               "Relayed means the direct route was blocked.";
    case kSessLeave:
        return "Closes the session and goes back.";
    case kSessWorld:
        return "The world the others will be playing in.";
    case kSessPlayers:
        return "Who is in the session, you included.\n\xC2\xA7\x37"
               "Press it to see them, or to send one away.";
    case kSessStart:
        return "Opens the world. Anyone with the code can still\n\xC2\xA7\x37"
               "join once it is running.";
    case kMpAdd:
        return "Saves an address so you need type it once.\n\xC2\xA7\x37"
               "The list is alpha/servers.txt on the card.";
    case kDiscBack:
        return "Back to the server list.";
    case kPauseChat:
        return "Types a line for everybody on the server.\n\xC2\xA7\x37"
               "a1.1.2 has no chat key; this is the row for it.";
    case kProfServer:
        return "The AlphaComputer server this console logs in to.\n\xC2\xA7\x37"
               "A opens the keyboard; empty puts the default back.";
    case kProfStatus:
        return "Where the login has got to.\n\xC2\xA7\x37"
               "Without an account, nothing connects until you\n\xC2\xA7\x37"
               "open an online screen.";
    case kProfShown:
        return settings_->onlineStatus == settings::OnlineStatus::PlayingOnline
                   ? "Your friends see you while you host or join over\n\xC2\xA7\x37"
                     "the internet, and not otherwise."
               : settings_->onlineStatus == settings::OnlineStatus::Hidden
                   ? "Your friends never see you online. A world you\n\xC2\xA7\x37"
                     "host is not in the public list either."
                   : "Your friends see you while the game is open. In\n\xC2\xA7\x37"
                     "singleplayer only in worlds with Show Online\n\xC2\xA7\x37"
                     "Status on, under Extra Settings.";
    case kProfIdentity:
        return "The name this console plays under online.\n\xC2\xA7\x37"
               "Its key is alpha/identity.key. Delete it and this\n\xC2\xA7\x37"
               "console is a stranger again; copy it and that\n\xC2\xA7\x37"
               "console is you.";
    case kProfAccount:
        return "The account this console is linked to, if any.";
    case kProfLink:
        return "Asks the server for a code to type on the website,\n\xC2\xA7\x37"
               "which ties this console to your account.";
    case kMiscVersion:
        return std::string("Shows \"") + mcver::kDisplay
               + "\" in the top left of the screen\n\xC2\xA7\x37"
                 "while playing, as the real game does.";
    case kOptMisc:
        return "Settings that fit nowhere else.";
    case kOptGraphics:
        return "Render distance, resolution, frame rate, GUI scale,\n\xC2\xA7\x37"
               "screen border, view bobbing, shadows, clouds\n\xC2\xA7\x37"
               "and the vignette.";
    case kGfxBobbing:
        return "Sways the view and the held item as you walk.";
    case kGfxShadows:
        return "Draws a soft shadow on the ground under mobs\n\xC2\xA7\x37"
               "and other entities.";
    case kGfxClouds:
        return "Draws the cloud layer in the sky.";
    case kGfxVignette:
        return "Darkens the screen's edges in dim light,\n\xC2\xA7\x37"
               "as the real game does on fancy graphics.";
    case kOptInfo:
        return "Version, licence and the notices this build owes.";
    case kDebugCoords:
        return "Your position, in blocks.";
    case kDebugEntities:
        return "How many animals, monsters, drops and vehicles are alive.";
    case kDebugPerf:
        return "Per-core CPU, RAM and GPU load. Costs nothing while off.";
    case kDebugSpawn:
        return "Pick a mob to spawn where you stand.";
    case kDebugTeleport:
        return "Type x y z, like 10 50 1000. Y is where your feet go.";
    case kDebugDay:
        return "Moves the clock forward to the next morning.";
    case kDebugNight:
        return "Moves the clock forward to the next nightfall.";
    case kPauseResume:
        return "Back to the world.";
    case kPauseWorld:
        return "Gamemode and difficulty for this world.";
    case kPauseExit:
        return "Saves the world and returns to the title.";
    default: {
        const std::string text = gui::WorldMenu::explain(id);
        return text.empty() ? gui::ServerMenu::explain(id) : text;
    }
    }
}

// **3DAlpha's explanations**, as its bottom screen has them, for a gamepad's
// second screen (menu_second.cpp): longer than `explainRow`'s, with what a row is
// set to. Its words, but for what is another thing on this console. A row with no
// text of its own has `explainRow`'s.
std::string Menu::explainLong(int id) const
{
    const std::string grey = "\xC2\xA7\x37", white = "\xC2\xA7\x66", red = "\xC2\xA7\x63";
    const auto state = [](bool on) { return std::string(on ? "On.\n" : "Off.\n"); };
    const settings::WorldSettings* world = worldMenu_.target();

    const auto gamemode = [&](settings::Gamemode mode) {
        switch (mode) {
        case settings::Gamemode::Spectator:
            return "Fly through the world freely.\n" + grey + "No collision, no building.";
        case settings::Gamemode::Creative:
            return "Build with every block.\n" + grey
                   + "Y opens the palette, and B pressed twice flies.";
        case settings::Gamemode::Survival:
            break;
        }
        return "Mine, craft and stay alive.\n" + grey
               + "Blocks take time to break and drop items.";
    };
    const auto difficulty = [&](settings::Difficulty level) {
        return level == settings::Difficulty::Peaceful
                   ? std::string("No monsters.")
                   : "Monsters spawn in the dark.\n" + grey
                         + "Harder settings make their hits hurt more.";
    };
    const auto generation = [&] {
        return worldMenu_.creating()
                   ? grey + "Nothing is generated yet, so this is the whole world either way."
                         : grey + "Generation only: chunks already on the card are not changed.";
    };

    switch (id) {
    // ---- Options -------------------------------------------------------------
    case kOptDistance:
        return "How far you can see.\n" + grey + "Higher values can lower the frame rate.\n" + grey
               + "Up to " + std::to_string(kMaxDistance) + " on this console.";
    case kOptPack:
        return "Changes how the game looks.\n" + grey + "Current: " + white + packLabel() + "\n"
               + grey + "Add packs, or a minecraft.jar, to alpha/packs.";
    case kOptSkin:
        return "Changes your player skin.\n" + grey + "Current: " + white + skinLabel() + "\n"
               + grey + "Add skins to alpha/skins.";
    case kOptControls:
    case kCtlSwap: {
        // **The whole table, not a description of the row**: what a player wants
        // to know when they change this is where everything else went.
        const bool swap = settings_->swapSticks;
        const auto line = [&](const char* button, const char* what) {
            return "\n" + grey + button + ": " + white + what;
        };
        std::string text = "Which stick walks and which one turns.";
        text += line(swap ? "Right Stick" : "Left Stick", "Move");
        text += line(swap ? "Left Stick" : "Right Stick", "Look");
        text += line("B", "Jump (flying: up)");
        text += line("Press Right Stick", "Sneak (flying: down)");
        text += line("ZR / ZL", "Break / Place");
        text += line("L / R", "Change slot");
        text += line("X", "Inventory, or the second screen");
        text += line("A", "Drop");
        text += line("Press Left Stick", "Change view");
        text += line("+", "Pause");
        return text;
    }
    case kOptAudio:
        return "Turns all game audio on or off.\n" + grey + "Takes effect after a restart.";
    case kOptMusic:
        return "Music volume.\n" + grey + "From your own resources folder on the SD card.";
    case kOptSound:
        return "Volume of blocks, footsteps and menus.\n" + grey
               + "From your own resources folder on the SD card.";
    case kOptAutosave:
        return "How often your world is saved.\n" + grey
               + "It is always saved when you leave it.";
    case kGfxBobbing:
        return state(settings_->viewBobbing) + grey
               + "The view sways as you walk and dips as you fall, as a1.1.2's does. Never in "
                 "third person.";
    case kGfxShadows:
        return state(settings_->entityShadows) + grey
               + "A soft round shadow under mobs, items, carts and players, on the blocks below "
                 "them. Off saves a little drawing time in a crowd.";
    case kGfxClouds:
        return state(settings_->clouds) + grey
               + "a1.1.2's fancy clouds from the pack's clouds.png, drifting west at "
                 "the height of the sky.";
    case kGfxVignette:
        return state(settings_->vignette) + grey
               + "The screen's edges darken with the light around you, from the pack's "
                 "misc/vignette.png. A pack without one draws none.";
    case kMiscVersion:
        return state(settings_->showVersion) + grey
               + "The game's version in the top left of the screen while you play, the way a1.1.2 "
                 "draws it.";
    case kOptInfo:
        return white + kAppName + " " + about::kVersion + "\n" + grey + "Minecraft " + white
               + mcver::kDisplay + "\n\n" + grey + about::kDisclaimer + "\n\n" + grey
               + "Press A for the credits and the notices.";
    case kOptProfile:
        return "Who you are on other consoles.\n" + grey
               + "The server that introduces this console to others, and the account it plays "
                 "under.";
    case kOptLocalProfiles:
        return "Who can play beside you in a split screen without a user of their own on this "
               "console.\n"
               + grey + "They play under your identity, as guests. Each has a place and a pack "
                        "of their own in every world.";

    // ---- Profile -------------------------------------------------------------
    case kProfServer:
        return "Which server introduces this console to other consoles.\n" + grey
               + "It never holds your world.\n" + grey
               + "Empty puts the default one back.";
    case kProfLink:
        return lobby_.linked()
                   ? "Takes this console off the account.\n" + grey
                         + "It keeps playing under its own name. You can link it again."
               : !lobby_.linkCode().empty()
                   ? "Type this code into the website:\n" + white
                         + "Settings -> Link a console\n" + grey
                         + "It lasts some minutes and works once."
                   : "Asks the server for a code to type into the website, which puts this "
                     "console on your account.\n"
                         + grey + "Register there first.";

    // ---- Create World --------------------------------------------------------
    case kNewName:
        return white + worldMenu_.newWorld().name + "\n" + grey
               + "The folder this world gets on the card, and what the world list shows.\n" + grey
               + "Press A to type one.";
    case kNewSeed:
        return (worldMenu_.newWorld().seedChosen
                    ? white + std::to_string(worldMenu_.newWorld().seed) + "\n" + grey
                          + "The same seed makes the same world.\n"
                    : "Random.\n" + grey
                          + "One is drawn from the clock when the world is made, which is what "
                            "a1.1.2 does every time -- it never asks.\n")
               + grey + "Press A to type one; left and right roll one.";
    case kNewGamemode:
        return gamemode(worldMenu_.newWorld().gamemode);
    case kNewDifficulty:
        return difficulty(worldMenu_.newWorld().difficulty);
    case kNewFormat:
        return (worldMenu_.newWorld().format == world::WorldFormat::Packed
                    ? "Packed for this console.\n" + grey
                          + "One file per region instead of one per chunk, which is what suits an "
                            "SD card.\n"
                          + grey + "A PC cannot open it.\n"
                    : "Standard Minecraft save.\n" + grey
                          + "A level.dat and the base36 chunk folders, so it opens on a PC.\n"
                          + grey + "Slower on this hardware.\n")
               + grey + "Either can be converted afterwards.";
    case kNewSnow:
        return worldMenu_.newWorld().snow == gui::NewWorld::Snow::Roll
                   ? "Roll for it -- one chance in four.\n" + grey
                         + "Which is what a1.1.2 does: it flips this once when a world is made and "
                           "never again."
               : worldMenu_.newWorld().snow == gui::NewWorld::Snow::Yes
                   ? "A winter world.\n" + grey
                         + "Every sea is frozen at the waterline and snow lies on the ground."
                   : "Never.\n" + grey + "No ice, no snow.";
    case kNewExtra:
        return "Choices a1.1.2 never had.\n" + grey
               + "The two generation bugs, where fences and slabs may go, and the snow.\n" + grey
               + "They are offered here because this is the moment the generation ones cost "
                 "nothing: no chunk exists yet to be generated the other way.";
    case kNewCreate:
        return "Makes the world and opens it.\n" + grey
               + "Nothing above is written to the card until this is pressed.\n" + grey
               + "More options are on World Settings once the world exists.";
    case kNewBack:
        return "Return to the world list.\n" + grey + "Nothing is made.";

    // ---- World Settings ------------------------------------------------------
    case kWsInfo:
        return "Gives this world another name.\n" + grey
               + "Its folder on the card is renamed with it.";
    case kWsGamemode:
        return world != nullptr ? gamemode(world->gamemode) : std::string();
    case kWsDifficulty:
        return world != nullptr ? difficulty(world->difficulty) : std::string();
    case kWsConvert:
        return worldMenu_.chosenFormat() == world::WorldFormat::Packed
                   ? "Packed for this console.\n" + grey + "A PC cannot open it.\n" + grey
                         + "Press A to unpack it."
                   : "Standard Minecraft save.\n" + grey + "Opens on a PC.\n" + grey
                         + "Press A to pack it for this console.";
    case kWsExtra:
        return "Some extra options that might not be fully vanilla or increase/decrease parity "
               "with \"vanilla\".\n"
               + grey + "Applies only to this world.";
    case kWsExport:
        return "Sends a copy of this world to another console, in the same room or over the "
               "internet.\n"
               + grey + "This world is only read: the copy is the one that moves.";
    case kWsDelete:
        return "Deletes this world.\n" + red + "This cannot be undone.";
    case kWsBack:
        return worldMenu_.editingLive() ? "Return to the game menu." : "Return to the world list.";

    // ---- Extra Settings ------------------------------------------------------
    case kExOre:
        return state(world != nullptr && world->fixOreGeneration) + grey
               + "a1.1.2 rounds an ore vein's bounds towards zero instead of downwards, so a vein "
                 "at negative X or Z loses a slice of itself and those quadrants come out with "
                 "less ore than the positive one.\n"
               + grey + "On rounds downwards everywhere.\n" + generation();
    case kExBedrock:
        return state(world != nullptr && world->fixBedrockHole) + grey
               + "a1.1.2 rolls for bedrock at every height of every column, and one column in six "
                 "comes back with nothing at all at the bottom -- a hole out of the world.\n"
               + grey + "On lays bedrock at the lowest level whatever the roll said.\n"
               + generation();
    case kExFence:
        return state(world != nullptr && world->improvedFencePlacement) + grey
               + "a1.1.2 only lets a fence be placed on solid ground: never on another fence and "
                 "never in the air.\n"
               + grey + "On lets a fence go anywhere a block can.\n" + grey
               + "Fences already built are not changed.";
    case kExSlab:
        return state(world != nullptr && world->improvedSlabPlacement) + grey
               + "a1.1.2 always places a bottom half and stacks a slab only from on top.\n" + grey
               + "On places the half you aim at: the top under something or high on a side. A "
                 "single slab fills to a double from either side.";
    case kExBridge:
        return state(world != nullptr && world->bedrockBridging) + grey
               + "With a block in hand and the crosshair on nothing, ZL places beside the block "
                 "you stand on, toward where you look, so you can build out over a gap.\n"
               + grey + "The outline shows where it will land.";
    case kExOnline:
        return state(world != nullptr && world->showOnlineStatus) + grey
               + "Your friends on AlphaComputer see that you are playing singleplayer. Only for "
                 "this world, whose name is not sent.";
    case kExBack:
        return worldMenu_.creating() ? "Return to Create World." : "Return to World Settings.";

    // ---- Multiplayer ---------------------------------------------------------
    case kNetLocal:
        return "The Switch's own wireless.\n" + grey
               + "Both consoles have to be in the same room. No access point or internet is "
                 "needed.\n\n"
               + (netPurpose_ == NetPurpose::Host
                      ? "Pick one of your worlds next. Others find it by pressing Join."
                  : netPurpose_ == NetPurpose::Join
                      ? "Looks for consoles that are hosting and lists them."
                  : netPurpose_ == NetPurpose::Export
                      ? "The other console finds this world with Import World, then Local."
                      : "Lists the worlds other consoles are exporting.");
    case kNetInternet:
        return "Through the server in your Profile.\n" + grey
               + "Both consoles need a working internet connection.\n\n"
               + (netPurpose_ == NetPurpose::Host
                      ? "You get a join code to give to the others. The world stays on this "
                        "console."
                  : netPurpose_ == NetPurpose::Join
                      ? "Type the join code shown on the host's console."
                  : netPurpose_ == NetPurpose::Export
                      ? "The world is uploaded and you get a code to pass on. It can be "
                        "downloaded while you keep the screen open."
                      : "Type the code the other console was given.");
    case kSrvName:
        return "What the server is called in your list.\n" + grey
               + "Only you see it. Left empty, it is the address.";
    case kSrvAddress:
        return "The server's host name or IP address.\n" + grey
               + "Typing host:port fills in the port as well.\n\n" + grey
               + "It has to be an Alpha server, 0.2.1, with online-mode=false. You join as " + white
               + username() + grey + ".";
    case kSrvPort:
        return white + std::to_string(unsigned(serverMenu_.edited().port)) + "\n" + grey
               + std::to_string(unsigned(net::kDefaultPort))
               + " is the usual one. Change it only if the server uses another.";
    case kSrvDone:
        return "Keeps these settings and goes back to the list.\n" + grey
               + "The list is kept on the SD card in alpha/servers.txt.";
    case kSrvBack:
        return "Back to the list without saving.";

    // ---- The ways back -------------------------------------------------------
    case kOptBack:
        return optionsBack_ == Screen::Pause ? "Return to the game menu."
                                             : "Return to the title screen.";
    case kGfxBack:
    case kMiscBack:
    case kCtlBack:
    case kSkinBack:
    case kPackBack:
    case kProfBack:
        return "Return to Options.";
    case kMpBack:
        return "Return to the title screen.";
    default:
        return explainRow(id);
    }
}

// Whether left and right change this row's value. On any other row they do nothing.
bool Menu::stepsValue(int id)
{
    switch (id) {
    case kOptDistance:
    case kGfxGamepadDistance:
    case kOptSensitivity:
    case kCtlSwap:
    case kCtlMouse:
    case kCtlMouseSensitivity:
    case kOptGuiScale:
    case kOptTvBorder:
    case kOptSplitLayout:
    case kOptTvRenderHeight:
    case kOptFpsLimit:
    case kOptHandheldRenderHeight:
    case kOptHandheldFpsLimit:
    case kOptAudio:
    case kOptMusic:
    case kOptSound:
    case kOptAutosave:
    case kGfxBobbing:
    case kGfxShadows:
    case kGfxClouds:
    case kGfxVignette:
    case kMiscVersion:
    case kDebugCoords:
    case kDebugEntities:
    case kDebugPerf:
    case kSrvPort:
    case kProfShown:
        return true;
    default:
        return gui::WorldMenu::steps(id);
    }
}

std::string Menu::editInitial() const
{
    switch (edit_) {
    case Edit::Name:
        return worldMenu_.newWorld().name;
    case Edit::RenameWorld:
        return worldMenu_.editedName();
    case Edit::ServerName:
        return serverMenu_.edited().name;
    case Edit::ServerAddress:
        return serverMenu_.edited().address;
    case Edit::ServerPort:
        return std::to_string(unsigned(serverMenu_.edited().port));
    case Edit::ServerUrl:
        return settings_ != nullptr && !settings_->serverUrl.empty()
                   ? settings_->serverUrl
                   : std::string(net::ac::kDefaultServerUrl);
    case Edit::JoinCode:
        // Empty: a code is typed fresh every time, and the last one is stale
        // within minutes.
        return std::string();
    case Edit::ImportWorldName:
        return importName_;
    case Edit::TransferCode:
        return importCode_;
    case Edit::Chat:
        // The box opens empty: a chat line is never an edit of the last one.
        return std::string();
    case Edit::Teleport:
        return teleportText_;
    case Edit::ProfileName:
        return editingProfile_ == 0 ? players_->profiles().freeName() : profileName();
    case Edit::Seed:
    case Edit::None:
        break;
    }
    return worldMenu_.seedText();
}

int Menu::editMaxLength() const
{
    switch (edit_) {
    case Edit::RenameWorld:
    case Edit::Name:
        // A world is a folder on a FAT card, so its name is kept short.
        return 24;
    case Edit::ServerName:
        return 24;
    case Edit::ServerAddress:
        // A host name with a port on the end of it, which is how an address is
        // usually written down -- `parseAddress` takes it apart again.
        return 64;
    case Edit::ServerPort:
        return 5;
    case Edit::ServerUrl:
        return 96;
    case Edit::JoinCode:
        // The server issues eight characters; a little room over that so a
        // mistyped one is corrected rather than silently cut.
        return 12;
    case Edit::ImportWorldName:
        // A world is a folder on a FAT card, same as Create World's Name row.
        return 24;
    case Edit::TransferCode:
        return int(net::share::kMaxCode);
    case Edit::Chat:
        // `Material`'s own cap on a chat line, which the server enforces too.
        return 100;
    case Edit::Teleport:
        // Three signed numbers with room for decimals.
        return 48;
    case Edit::ProfileName:
        return play::LocalProfiles::kMaxNameChars;
    case Edit::Seed:
    case Edit::None:
        break;
    }
    // A seed is a 64-bit number, or a word that is hashed into one.
    return 20;
}

// a1.1.2's rule for a typed seed, through core: a number is itself, and
// anything else is its Java string hash. An empty box means "random again".
void Menu::applyEdit(const std::string& text)
{
    if (edit_ == Edit::Name) {
        worldMenu_.setNewName(text);
    } else if (edit_ == Edit::RenameWorld) {
        worldMenu_.rename(text, &message_);
        previewRowsDirty_ = true;
        panoramaRowsDirty_ = true;
    } else if (edit_ == Edit::ImportWorldName) {
        const std::string name = gui::worldFolderName(text);
        if (!name.empty()) {
            importName_ = name;
        }
    } else if (edit_ == Edit::TransferCode) {
        // Cleaned up (folded, checked against the alphabet the server issues)
        // at the moment Import is pressed, the same as a typed seed is parsed
        // at the moment it is used -- this row is reviewed and can be edited
        // again before then.
        importCode_ = text;
    } else if (edit_ == Edit::Seed) {
        worldMenu_.setSeed(text);
    } else if (edit_ == Edit::ServerName) {
        serverMenu_.setName(text);
    } else if (edit_ == Edit::ServerAddress) {
        serverMenu_.setAddress(text);
    } else if (edit_ == Edit::ServerPort) {
        serverMenu_.setPort(text);
    } else if (edit_ == Edit::Chat) {
        chat_ = text;
    } else if (edit_ == Edit::Teleport) {
        teleportText_ = text;
        play::debug::Command command;
        command.kind = play::debug::Command::Kind::Teleport;
        if (play::debug::parseTeleport(text, &command.target)) {
            debugCommand_ = command;
        } else if (!text.empty()) {
            message_ = "Type three numbers: x y z, like 10 50 1000.";
        }
    } else if (edit_ == Edit::ProfileName) {
        applyProfileName(text);
    } else if (edit_ == Edit::JoinCode) {
        if (lobby_.wantJoin(text)) {
            open(Screen::Session);
        }
    } else if (edit_ == Edit::ServerUrl) {
        if (lobby_.setServerUrl(text)) {
            saveSettings();
        }
    }
    edit_ = Edit::None;
}

// ---------------------------------------------------------------------------
// Multiplayer.

void Menu::showMultiplayer()
{
    multiplayer_ = false;
    serverMenu_.refresh();
    open(Screen::Multiplayer);
}

void Menu::showDisconnected(const std::string& title, const std::string& detail)
{
    disconnectTitle_ = title;
    disconnectDetail_ = detail;
    multiplayer_ = false;
    open(Screen::Disconnected);
}

std::string Menu::sessionStatusText() const
{
    return sessionLocal_ ? localStatusText() : lobby_.sessionText();
}

std::string Menu::sessionPeerText() const
{
    return sessionLocal_ ? std::string("Local wireless") : lobby_.peerText();
}

// ---------------------------------------------------------------------------
// Import and Export over the internet.
//
// **One screen, one object, and the login under both.** The world goes
// through AlphaComputer's world-sharing port (core/net/world_share.hpp) on a
// worker (core/play/online_share.hpp); `OnlineLobby::transferText` is what the
// `Transfer` screen's Status row reads off it. The login is the lobby's, pumped
// by `pumpOnline` every frame, because the server keeps a shared world
// exactly as long as its owner's login.
// ---------------------------------------------------------------------------

void Menu::handleTransferAction()
{
    if (transfer_ != nullptr) {
        endLocalTransfer();
        return;
    }
    if (lobby_.pressTransfer()) {
        endOnlineShare();
    }
}

std::string Menu::takeChat()
{
    std::string text;
    text.swap(chat_);
    return text;
}

// ---------------------------------------------------------------------------
// AlphaComputer.

void Menu::leaveSession()
{
    lobby_.leaveSession();
    // Last, because the session above says goodbye over it.
    local_.reset();
    sessionLocal_ = false;
}

void Menu::endSession()
{
    leaveSession();
    lobby_.stopLogin();
}

// ---------------------------------------------------------------------------
// A session over local wireless. See local_link.hpp.

void Menu::searchLocal()
{
    if (local_ == nullptr) {
        local_ = std::make_unique<LocalLink>(*radio_);
    }
    localAnswered_ = false;
    local_->search(sharingWorld() ? net::LocalKind::WorldOffer : net::LocalKind::Session);
}

void Menu::joinLocal(int index)
{
    const std::vector<net::LocalBeacon>& found = local_->sessions();
    if (index < 0 || usize(index) >= found.size()) {
        return;
    }
    const net::LocalBeacon& session = found[usize(index)];
    if (!session.compatible) {
        message_ = "That console is running a different version.";
        return;
    }
    if (session.maxPlayers != 0 && session.players >= session.maxPlayers) {
        message_ = "That session is full.";
        return;
    }
    lobby_.wantDirectJoin();
    sessionLocal_ = true;
    local_->join(index, username());
    open(Screen::Session);
}

std::string Menu::localStatusText() const
{
    if (local_ == nullptr || local_->state() == LocalLink::State::Failed) {
        return "Not connected";
    }
    if (lobby_.hosting()) {
        if (lobby_.host() == nullptr) {
            return "Opening the session...";
        }
        return lobby_.host()->guests() == 0 ? "Waiting for a player" : "Ready to start";
    }
    if (lobby_.guest() == nullptr
        || lobby_.guest()->state() != net::link::GuestSession::State::Playing) {
        return "Joining...";
    }
    return "Waiting for the host to start";
}

void Menu::pumpLocal(u32 nowMs)
{
    if (local_ == nullptr) {
        return;
    }
    local_->service(nowMs);

    if (screen_ == Screen::LocalJoin) {
        if (!localAnswered_ && local_->state() != LocalLink::State::Searching) {
            localAnswered_ = true;
            // 3DAlpha's: onto the first session, or back on the button that
            // looks again.
            cursor_ = local_->sessions().empty() ? int(kLocSearch) : int(kLocFirst);
        }
        return;
    }
    if (transfer_ != nullptr) {
        pumpLocalTransfer(nowMs);
        return;
    }
    if (!arrangingSession(screen_) || !sessionLocal_) {
        return;
    }

    if (local_->state() == LocalLink::State::Failed) {
        // Said where the next try is: the list for a joiner, and the
        // question for a host, whose world is one more press away.
        const std::string why = local_->message();
        const Screen back = lobby_.hosting() ? Screen::NetMode : Screen::LocalJoin;
        leaveSession();
        open(back);
        message_ = why;
        return;
    }
    if (!local_->active()) {
        return;
    }

    // The same two sessions the internet road opens, over this link instead.
    // See `pumpOnline` for why a host's begins before its world does.
    if (lobby_.hosting() && lobby_.host() == nullptr) {
        lobby_.openHost(*local_);
    }
    if (!lobby_.hosting() && lobby_.guest() == nullptr) {
        lobby_.joinGuest(*local_);
    }
    if (lobby_.pumpDirect(&message_) == play::OnlineLobby::Event::SessionEnded) {
        const std::string why = lobby_.endedReason();
        leaveSession();
        showDisconnected("Session ended", why);
    }
}

void Menu::pumpOnline(u32 nowMs)
{
    pumpLocal(nowMs);
    // **The last paired console has gone and the Wi-Fi is on its way back**, and
    // the screen that is up would have had a login.
    if (radioWasHeld_ && !padsHoldRadio() && wantsLogin(screen_) && lobby_.online() == nullptr) {
        message_.clear();
        lobby_.startLogin(screen_ == Screen::Session && lobby_.hosting());
    }
    radioWasHeld_ = padsHoldRadio();
    const bool arranging = arrangingSession(screen_) && !sessionLocal_;
    switch (lobby_.pump(nowMs, arranging)) {
    case play::OnlineLobby::Event::SessionEnded: {
        // Turned away, kicked, or the host left: said on its own screen.
        const std::string why = lobby_.endedReason();
        leaveSession();
        showDisconnected("Session ended", why);
        break;
    }
    case play::OnlineLobby::Event::ShareOver:
        endOnlineShare();
        break;
    case play::OnlineLobby::Event::None:
        break;
    }
    if (lobby_.takeAccountChanged()) {
        saveSettings();
    }

    // **A world shows the status only if its own setting says so**, and a server's or a
    // session's never does. The menus always do, unless the player's *Online Status*
    // says otherwise: `keepStatus` asks that itself.
    const settings::WorldSettings* world = worldMenu_.live();
    const bool shown = world == nullptr
                       || (world->showOnlineStatus && !multiplayer_
                           && !worldMenu_.liveDir().empty());
    if (world != nullptr && shown) {
        lobby_.notePlayingAlone(nowMs);
    }
    if (!wantsLogin(screen_) && !arrangingSession(screen_)) {
        lobby_.keepStatus(shown && local_ == nullptr && !onRadio(screen_), nowMs);
    }
}

void Menu::startOnlineExport()
{
    if (worldMenu_.editedDir().empty()) {
        return;
    }
    // **Stopped for the reason a delete would stop it.** The card serves one
    // reader faster than three, and the upload is the one that matters.
    quiescePreview(worldMenu_.editedDir());

    lobby_.exportWorld(worldMenu_.editedDir(), worldMenu_.editedName());
    // `open` starts the login: `Screen::Transfer` is one of the screens the
    // gate at the top of it covers. See `feedback-singleplayer-never-waits`.
    open(Screen::Transfer);
}

void Menu::startOnlineImport()
{
    if (!importNameFree()) {
        return;
    }
    std::string code;
    if (!net::share::cleanCode(importCode_, &code)) {
        message_ = "That is not a world code: six letters and numbers.";
        return;
    }
    importCode_ = code;

    lobby_.importWorld(savesDir_, importName_, code);
    open(Screen::Transfer);
}

// A failed import goes back to the question, with the name and code still typed, so a
// mistyped code is one press away from a second try.
void Menu::endOnlineShare()
{
    switch (lobby_.endShare()) {
    case play::OnlineLobby::ShareEnd::Imported:
        worldMenu_.imported(importName_);
        open(Screen::Worlds);
        break;
    case play::OnlineLobby::ShareEnd::NotImported:
        open(Screen::ImportWorld);
        break;
    case play::OnlineLobby::ShareEnd::Exported:
        open(Screen::WorldSettings);
        break;
    }
}

// `random.click`, the one sound a1.1.2's menus make. 3DAlpha plays it at full
// volume on a press and quieter and lower on a move; both are its own, since
// the original has no move sound at all -- a cursor is a console idea.
void Menu::playClick()
{
    if (sound_ != nullptr) {
        sound_->playSoundFX("random.click", 1.0f, 1.0f);
    }
}

void Menu::playMoveClick()
{
    if (sound_ != nullptr) {
        sound_->playSoundFX("random.click", 0.3f, 0.5f);
    }
}

// The lever coming off: `random.click` at 0.3, pitched 0.5, as redstone.cpp
// plays it. Leaving a screen with B is the press undone.
void Menu::playLeverOff()
{
    if (sound_ != nullptr) {
        sound_->playSoundFX("random.click", 0.3f, 0.5f);
    }
}

MenuResult Menu::activate(int id, int step)
{
    playClick();
    if (shown() == Screen::PairConsoles || shown() == Screen::ConnectGamepad) {
        activatePairing(id);
        return MenuResult::None;
    }
    if (shown() == Screen::ControllerUser) {
        chooseUserRow(id);
        return MenuResult::None;
    }
    if (profileScreen(shown())) {
        return activateProfile(id);
    }
    // `shown`, not `screen_`: the Controllers page can be up over the world list.
    if (shown() == Screen::Worlds && id >= kWorldFirst) {
        return playWorldRow(usize(id - kWorldFirst));
    }
    MenuResult answer = MenuResult::None;
    if (pressWorld(id, step, &answer) || pressServer(id, step, &answer)) {
        return answer;
    }
    const int forward = step == 0 ? 1 : step;
    switch (id) {
    case kTitleSingle:
        pickingHost_ = false;
        open(Screen::Worlds);
        return MenuResult::None;
    case kTitleMulti:
        showMultiplayer();
        return MenuResult::None;
    case kTitleOptions:
        optionsBack_ = Screen::Title;
        open(Screen::Options);
        return MenuResult::None;
    case kTitleQuit:
        return MenuResult::Quit;

    case kWorldCreate:
        worldMenu_.beginCreate();
        open(Screen::CreateWorld);
        return MenuResult::None;

    case kWorldImport:
        askRoad(NetPurpose::Import);
        return MenuResult::None;

    case kOptDistance:
        settings_->renderDistance = clampDistance(clampDistance(settings_->renderDistance) + forward);
        saveSettings();
        return MenuResult::SettingsChanged;
    case kGfxGamepadDistance: {
        // Asked for when this console connects, so nothing here changes now.
        settings::GameSettings wanted = *settings_;
        wanted.gamepadDistance = gamepadDistance(*settings_) + forward;
        settings_->gamepadDistance = gamepadDistance(wanted);
        saveSettings();
        return MenuResult::None;
    }
    case kOptAudio:
        // **The next launch, not this frame.** AX comes up once at boot, and a
        // player turning audio back on mid-session would be asking for the
        // resources walk and every decode on the frame they pressed it.
        settings_->audio = settings_->audio == 0 ? 1 : 0;
        saveSettings();
        return MenuResult::SettingsChanged;
    case kOptMusic:
        settings_->musicVolume = gui::clampPercent(
            (settings_->musicVolume < 0 ? 100 : settings_->musicVolume) + forward * 10);
        saveSettings();
        return MenuResult::SettingsChanged;
    case kOptSound:
        settings_->soundVolume = gui::clampPercent(
            (settings_->soundVolume < 0 ? 100 : settings_->soundVolume) + forward * 10);
        saveSettings();
        return MenuResult::SettingsChanged;
    case kOptSensitivity:
    case kCtlMouseSensitivity: {
        int& setting = id == kCtlMouseSensitivity ? settings_->mouseSensitivity
                                                  : settings_->lookSensitivity;
        setting = settings::clampSensitivity(sensitivityPercent(setting)
                                             + forward * settings::kSensitivityStep);
        saveSettings();
        return MenuResult::SettingsChanged;
    }
    case kOptControls:
        open(Screen::Controls);
        return MenuResult::None;
    case kCtlSwap:
        settings_->swapSticks = !settings_->swapSticks;
        saveSettings();
        return MenuResult::SettingsChanged;
    case kCtlMouse: {
        // Off, Left, Right, round; left steps back.
        const int next = (int(settings_->mouseMode) + (step < 0 ? 2 : 1)) % 3;
        settings_->mouseMode = settings::MouseMode(next);
        saveSettings();
        return MenuResult::SettingsChanged;
    }
    case kCtlBack:
        open(Screen::Options);
        return MenuResult::None;
    case kOptGuiScale: {
        int percent = settings_->guiScale + forward * settings::kGuiScaleStep;
        percent = percent < settings::kMinGuiScale
                      ? settings::kMinGuiScale
                      : (percent > settings::kMaxGuiScale ? settings::kMaxGuiScale : percent);
        settings_->guiScale = percent;
        saveSettings();
        return MenuResult::SettingsChanged;
    }
    case kOptSplitLayout:
        settings_->splitLayout = settings_->splitLayout == settings::SplitLayout::TopBottom
                                     ? settings::SplitLayout::SideBySide
                                     : settings::SplitLayout::TopBottom;
        saveSettings();
        return MenuResult::SettingsChanged;
    case kOptTvBorder: {
        // Two percent a step, and it stops at both ends rather than wrapping:
        // a player who has just found the edge of their picture is adjusting
        // it, and a wrap would throw the border away on the press after the
        // last one.
        int percent = settings_->tvBorder + forward * 2;
        percent = percent < 0 ? 0
                              : (percent > settings::kMaxTvBorder ? settings::kMaxTvBorder
                                                                  : percent);
        settings_->tvBorder = percent;
        saveSettings();
        return MenuResult::SettingsChanged;
    }
    case kOptTvRenderHeight: {
        // Native, then the heights in settings_file.hpp, wrapping like
        // Controls and Audio do rather than stopping at either end. 4K is the
        // Switch 2's, where the console's output can be 4K.
#ifdef __SWITCH2__
        constexpr int kLevels[] = {0, 2160, 1440, 1080, 720, 480, 240};
#else
        constexpr int kLevels[] = {0, 1080, 720, 480, 240};
#endif
        constexpr int kCount = int(sizeof(kLevels) / sizeof(kLevels[0]));
        int index = 0;
        for (int i = 0; i < kCount; ++i) {
            index = kLevels[i] == settings_->tvRenderHeight ? i : index;
        }
        settings_->tvRenderHeight = kLevels[(index + forward + kCount) % kCount];
        saveSettings();
        return MenuResult::SettingsChanged;
    }
    case kOptHandheldRenderHeight: {
        constexpr int kLevels[] = {0, 720, 480, 240};
        constexpr int kCount = 4;
        int index = 0;
        for (int i = 0; i < kCount; ++i) {
            index = kLevels[i] == settings_->handheldRenderHeight ? i : index;
        }
        settings_->handheldRenderHeight = kLevels[(index + forward + kCount) % kCount];
        saveSettings();
        return MenuResult::SettingsChanged;
    }
    case kOptFpsLimit:
    case kOptHandheldFpsLimit: {
        constexpr int kLimits[] = {30, 60, 90, 120};
        int& limit = id == kOptFpsLimit ? settings_->tvFpsLimit : settings_->handheldFpsLimit;
        int index = 1;
        for (int i = 0; i < 4; ++i) {
            index = kLimits[i] == limit ? i : index;
        }
        limit = kLimits[(index + forward + 4) % 4];
        saveSettings();
        return MenuResult::SettingsChanged;
    }
    case kOptAutosave: {
        // 3DAlpha's row steps through the same handful of periods.
        constexpr int kPeriods[] = {0, 30, 60, 120, 300};
        const int current = settings_->autosaveSeconds < 0 ? 30 : settings_->autosaveSeconds;
        int index = 1;
        for (int i = 0; i < 5; ++i) {
            index = kPeriods[i] == current ? i : index;
        }
        settings_->autosaveSeconds = kPeriods[(index + forward + 5) % 5];
        saveSettings();
        return MenuResult::SettingsChanged;
    }
    case kOptPack:
        open(Screen::TexturePacks);
        return MenuResult::None;
    case kOptSkin:
        open(Screen::Skins);
        return MenuResult::None;
    case kOptProfile:
        open(Screen::Profile);
        return MenuResult::None;
    case kOptLocalProfiles:
        open(Screen::LocalProfiles);
        return MenuResult::None;
    case kOptInfo:
        open(Screen::Info);
        return MenuResult::None;
    case kOptMisc:
        open(Screen::MiscSettings);
        return MenuResult::None;
    case kMiscVersion:
        settings_->showVersion = !settings_->showVersion;
        saveSettings();
        return MenuResult::SettingsChanged;
    case kMiscBack:
        open(Screen::Options);
        return MenuResult::None;
    case kOptGraphics:
        open(Screen::Graphics);
        return MenuResult::None;
    case kGfxBobbing:
        settings_->viewBobbing = !settings_->viewBobbing;
        saveSettings();
        return MenuResult::SettingsChanged;
    case kGfxShadows:
        settings_->entityShadows = !settings_->entityShadows;
        saveSettings();
        return MenuResult::SettingsChanged;
    case kGfxClouds:
        settings_->clouds = !settings_->clouds;
        saveSettings();
        return MenuResult::SettingsChanged;
    case kGfxVignette:
        settings_->vignette = !settings_->vignette;
        saveSettings();
        return MenuResult::SettingsChanged;
    case kGfxBack:
        open(Screen::Options);
        return MenuResult::None;

    case kPackDevArt:
        settings_->texturePack.clear();
        saveSettings();
        return MenuResult::SettingsChanged;
    case kPackImport:
        open(Screen::PickJar);
        return MenuResult::None;
    case kPackBack:
        open(Screen::Options);
        return MenuResult::None;
    case kJarBack:
        open(Screen::TexturePacks);
        return MenuResult::None;
    case kSkinBack:
        open(Screen::Options);
        return MenuResult::None;
    case kOptBack:
        open(optionsBack_);
        return MenuResult::None;

    case kInfoBack:
        open(Screen::Options);
        return MenuResult::None;

    case kMpHost:
    case kMpJoin:
        askRoad(id == kMpHost ? NetPurpose::Host : NetPurpose::Join);
        return MenuResult::None;
    case kNetLocal:
    case kNetInternet:
        if (sharingWorld()) {
            return pickSharingRoad(id == kNetLocal);
        }
        sessionLocal_ = id == kNetLocal;
        if (netPurpose_ == NetPurpose::Host) {
            // **A world before a session.** The code the lobby hands out names
            // the world it is for, and so does a local session's beacon, so the
            // world has to be chosen first -- and it cannot be opened straight
            // from the pick, because by then there is nowhere left to show the
            // player that code. 3DAlpha's `pickingHost_`.
            pickingHost_ = true;
            open(Screen::Worlds);
            if (worldMenu_.worlds().empty()) {
                message_ = "Make a world in Singleplayer first, then host it.";
            }
            return MenuResult::None;
        }
        if (sessionLocal_) {
            open(Screen::LocalJoin);
            return MenuResult::None;
        }
        message_.clear();
        lobby_.startLogin(false);
        edit_ = Edit::JoinCode;
        return MenuResult::EditText;
    case kNetBack:
        leaveRoadQuestion();
        return MenuResult::None;

    case kLocSearch:
        message_.clear();
        searchLocal();
        cursor_ = kLocBack;  // the button is off until the answer is in
        return MenuResult::None;
    case kLocBack:
        open(Screen::NetMode);
        return MenuResult::None;
    case kMpAdd:
        serverMenu_.add();
        open(Screen::EditServer);
        return MenuResult::None;
    case kMpBack:
        open(Screen::Title);
        return MenuResult::None;

    case kDiscBack:
        showMultiplayer();
        return MenuResult::None;

    case kSessPlayers:
        open(Screen::SessionPlayers);
        // Not on the first guest, where a second press would kick them.
        cursor_ = kPlyBack;
        return MenuResult::None;
    case kPlyBack:
        open(Screen::Session);
        cursor_ = kSessPlayers;
        return MenuResult::None;

    case kSessStart:
        return MenuResult::HostWorld;

    case kSessLeave:
        leaveSession();
        open(Screen::Multiplayer);
        return MenuResult::None;

    case kImpName:
        edit_ = Edit::ImportWorldName;
        return MenuResult::EditText;
    case kImpCode:
        edit_ = Edit::TransferCode;
        return MenuResult::EditText;
    case kImpGo:
        if (importLocal_) {
            startLocalImport();
        } else {
            startOnlineImport();
        }
        return MenuResult::None;
    case kImpBack:
        leaveImport();
        return MenuResult::None;

    case kXferAction:
        handleTransferAction();
        return MenuResult::None;

    case kProfServer:
        edit_ = Edit::ServerUrl;
        return MenuResult::EditText;
    case kProfShown:
        // `pumpOnline` acts on it.
        settings_->onlineStatus = settings::OnlineStatus(
            (int(settings_->onlineStatus) + forward + settings::kOnlineStatusCount)
            % settings::kOnlineStatusCount);
        saveSettings();
        return MenuResult::None;
    case kProfLink:
        lobby_.toggleLink();
        break;
    case kProfBack:
        open(Screen::Options);
        return MenuResult::None;

    case kPauseChat:
        edit_ = Edit::Chat;
        return MenuResult::EditText;

    case kDebugCoords:
    case kDebugEntities:
    case kDebugPerf:
        if (debug_ != nullptr) {
            bool& flag = id == kDebugCoords     ? debug_->coordinates
                         : id == kDebugEntities ? debug_->entities
                                                : debug_->performance;
            flag = !flag;
        }
        return MenuResult::SettingsChanged;
    case kDebugResume:
        return MenuResult::Resume;
    case kDebugSpawn:
        open(Screen::DebugSpawn);
        return MenuResult::None;
    case kDebugTeleport:
        message_.clear();
        edit_ = Edit::Teleport;
        return MenuResult::EditText;
    case kDebugDay:
    case kDebugNight:
        debugCommand_ = play::debug::Command{};
        debugCommand_.kind = play::debug::Command::Kind::SetTime;
        debugCommand_.timeOfDay = id == kDebugDay ? play::debug::kDayTime
                                                  : play::debug::kNightTime;
        return MenuResult::DebugCommand;
    case kDebugMobBack:
        open(Screen::Debug);
        cursor_ = kDebugSpawn;
        return MenuResult::None;

    case kPauseResume:
        return MenuResult::Resume;
    case kPauseWorld:
        worldMenu_.editLive();
        open(Screen::WorldSettings);
        return MenuResult::None;
    case kPauseOptions:
        optionsBack_ = Screen::Pause;
        open(Screen::Options);
        return MenuResult::None;
    case kPauseExit:
        return MenuResult::ExitWorld;

    case kOverRespawn:
        return MenuResult::Respawn;
    case kOverTitle:
        return MenuResult::TitleMenu;

    default:
        break;
    }

    if (id >= kDebugMobFirst && id < kDebugMobFirst + entity::kMobTypeCount) {
        debugCommand_ = play::debug::Command{};
        debugCommand_.kind = play::debug::Command::Kind::SpawnMob;
        debugCommand_.mob = entity::MobType(id - kDebugMobFirst);
        return MenuResult::DebugCommand;
    }
    if (screen_ == Screen::SessionPlayers) {
        if (lobby_.host() != nullptr) {
            lobby_.host()->kick(u8(id - kPlyFirst));
            cursor_ = kPlyBack;  // the row is about to go
        }
        return MenuResult::None;
    }
    if (screen_ == Screen::LocalJoin) {
        if (id >= kLocFirst && id < kLocFirst + kMaxLocalRows && local_ != nullptr) {
            if (sharingWorld()) {
                pickOffer(id - kLocFirst);
            } else {
                joinLocal(id - kLocFirst);
            }
        }
        return MenuResult::None;
    }
    if (id >= kMpFirst) {
        const usize index = usize(id - kMpFirst);
        if (index < serverMenu_.servers().size()) {
            const net::ServerEntry& server = serverMenu_.servers()[index];
            joinName_ = server.name;
            joinHost_ = server.address;
            joinPort_ = server.port;
            return MenuResult::JoinServer;
        }
        return MenuResult::None;
    }
    if (id >= kSkinFirst && id < kMpName) {
        const usize index = usize(id - kSkinFirst);
        if (index < skins_.size()) {
            settings_->skin = skins_[index].key;
            saveSettings();
            return MenuResult::SettingsChanged;
        }
        return MenuResult::None;
    }
    if (id >= kJarFirst && id < kSkinDefault) {
        const usize index = usize(id - kJarFirst);
        if (index < jars_.size()) {
            // The importer copies the png entries out of the jar into a pack
            // of their own; nothing of the jar itself is kept.
            const texture::ImportResult result =
                texture::importJar(*fs_, jars_[index].path, texture::kPacksDir);
            if (result.ok()) {
                message_ = "Imported " + std::to_string(result.copied) + " textures";
                open(Screen::TexturePacks);
            } else if (result.error == texture::PackError::WriteFailed) {
                // The card refused it; say what it said. Everything else the
                // importer reports is about the jar, and its own text is
                // better than an errno would be.
                message_ = std::string(texture::packErrorText(result.error)) + ": " +
                           std::strerror(errno);
            } else {
                message_ = texture::packErrorText(result.error);
            }
        }
        return MenuResult::None;
    }
    if (id >= kPackFirst && id < kJarBack) {
        const usize index = usize(id - kPackFirst);
        if (index < packs_.size()) {
            settings_->texturePack = packs_[index].name;
            saveSettings();
            return MenuResult::SettingsChanged;
        }
        return MenuResult::None;
    }
    return MenuResult::None;
}

MenuResult Menu::playWorldRow(usize index)
{
    if (index >= worldMenu_.worlds().size()) {
        return MenuResult::None;
    }
    const world::WorldEntry& entry = worldMenu_.worlds()[index];
    worldMenu_.choose(entry);
    if (gui::versionChange(entry.savedIn) != gui::VersionChange::None) {
        showVersionWarning(entry);
        return MenuResult::None;
    }
    return openChosen();
}

// The rows of the world screens: core/gui/world_menu.hpp does them, and this goes where
// they lead.
bool Menu::pressWorld(int id, int step, MenuResult* out)
{
    using Press = gui::WorldMenu::Press;
    switch (worldMenu_.press(id, step)) {
    case Press::NotMine:
        return false;
    case Press::None:
        break;
    case Press::Changed:
        *out = MenuResult::SettingsChanged;
        break;
    case Press::TypeName:
        *out = askFor(Edit::Name);
        break;
    case Press::TypeSeed:
        *out = askFor(Edit::Seed);
        break;
    case Press::TypeRename:
        *out = askFor(Edit::RenameWorld);
        break;
    case Press::Create:
        *out = MenuResult::PlayWorld;
        break;
    case Press::Extra:
        extrasBack_ = worldMenu_.creating() ? Screen::CreateWorld : Screen::WorldSettings;
        open(Screen::ExtraSettings);
        break;
    case Press::ExtraBack:
        open(extrasBack_);
        break;
    case Press::Leave:
    case Press::Deleted:
        open(Screen::Worlds);
        break;
    case Press::LeaveLive:
        open(Screen::Pause);
        break;
    case Press::Export:
        askRoad(NetPurpose::Export);
        break;
    case Press::AskDelete:
        open(Screen::ConfirmDelete);
        break;
    case Press::AskConvert:
        if (worldMenu_.estimate(&message_)) {
            open(Screen::ConfirmConvert);
        }
        break;
    case Press::Convert:
        *out = MenuResult::ConvertWorld;
        break;
    case Press::Settings:
        open(Screen::WorldSettings);
        break;
    }
    return true;
}

// The same for the screen that edits a server.
bool Menu::pressServer(int id, int step, MenuResult* out)
{
    using Press = gui::ServerMenu::Press;
    std::string problem;
    switch (serverMenu_.press(id, step, &problem)) {
    case Press::NotMine:
        return false;
    case Press::None:
        break;
    case Press::TypeName:
        *out = askFor(Edit::ServerName);
        break;
    case Press::TypeAddress:
        *out = askFor(Edit::ServerAddress);
        break;
    case Press::TypePort:
        *out = askFor(Edit::ServerPort);
        break;
    case Press::Leave:
        open(Screen::Multiplayer);
        break;
    }
    if (!problem.empty()) {
        message_ = problem;  // after `open`, which clears it
    }
    return true;
}

MenuResult Menu::askFor(Edit edit)
{
    edit_ = edit;
    return MenuResult::EditText;
}

MenuResult Menu::openChosen()
{
    // **Hosting: the lobby, not the world.** See `pickingHost_`.
    if (pickingHost_) {
        pickingHost_ = false;
        hostWorldPath_ = worldMenu_.chosenPath();
        lobby_.wantHost(worldMenu_.chosenName());
        open(Screen::Session);
        if (sessionLocal_) {
            local_ = std::make_unique<LocalLink>(*radio_);
            local_->host(lobby_.worldName(), username());
        }
        return MenuResult::None;
    }
    return MenuResult::PlayWorld;
}

gui::RowGeometry Menu::rowGeometry(const std::vector<Row>& list, int height) const
{
    gui::RowGeometry at;
    const bool buttons = shown() == Screen::Title || shown() == Screen::Pause
                         || shown() == Screen::GameOver || shown() == Screen::ConfirmDelete
                         || shown() == Screen::DeleteProfile
                         || shown() == Screen::ConfirmConvert || shown() == Screen::Info
                         || shown() == Screen::Disconnected || shown() == Screen::NetMode
                         || shown() == Screen::Transfer;
    at.pitch = buttons ? kMenuButtonHeight + 6 : kRowPitch;
    at.gap = shown() == Screen::NetMode ? kNetCaptionRoom : buttons ? 0 : kGroupGap;
    // 3DAlpha's own tops: the title's buttons at 100 and the pause menu's at
    // 80, both absolute on its 240-high screen; the two small screens centre.
    // **The disconnect screen's button sits at the foot** rather than in the
    // middle, because the middle is where the server's reason is written and a
    // long one would run under it.
    at.top = shown() == Screen::Title        ? 100
           : shown() == Screen::Pause      ? (tightPause(height, int(list.size())) ? 40 : 80)
           : shown() == Screen::NetMode    ? 64
           : shown() == Screen::GameOver
               ? std::max(kGameOverRowsTop, height / 2 - int(list.size()) * at.pitch / 2)
           : shown() == Screen::Disconnected ? height - 56
           : shown() == Screen::ConfirmConvert
               ? gui::WorldMenu::convertLayout(height).buttons
           : shown() == Screen::Transfer   ? height - kTransferFoot
           : buttons                       ? height / 2 - int(list.size()) * at.pitch / 2
                                           : kRowsTop;
    at.foot = rowFoot_;
    return at;
}

int Menu::pauseRows() const
{
    std::vector<Row> buttons;
    rows(Screen::Pause, &buttons);
    return int(buttons.size());
}

int Menu::rowAt(int x, int y, const std::vector<Row>& list, int width, int height) const
{
    return gui::rowAt(list, rowGeometry(list, height), width, height, shownScroll(), x, y);
}

int Menu::cursorIndex(const std::vector<Row>& list) const
{
    return gui::rowIndex(list, shownCursor());
}

void Menu::moveCursor(int delta, const std::vector<Row>& list)
{
    playMoveClick();
    gui::moveRowCursor(list, rowGeometry(list, listHeight_), listHeight_, delta, &shownCursor(),
                       &shownScroll());
}

MenuResult Menu::update(const MenuInput& input, int scale, int w, int h, int originX,
                        int originY)
{
    // Text at the foot takes room from the rows, and the cursor may be on one of those.
    const int foot = std::exchange(drawnFoot_, gui::kRowsFoot);
    if (std::exchange(rowFoot_, foot) < foot) {
        std::vector<Row> shortened;
        rows(shown(), &shortened);
        gui::scrollToRow(shortened, rowGeometry(shortened, h), h, shownCursor(), &shownScroll());
    }
    if (input.controllers && controllersOffered()) {
        playClick();
        openControllers();
        return MenuResult::None;
    }
    if (updateControllersIcons(input, scale, h, originX, originY)) {
        return MenuResult::None;
    }
    if (shown() == Screen::Controllers) {
        updateControllers(input, scale, w, h, originX, originY);
        return MenuResult::None;
    }
    if (shown() == Screen::VersionWarning) {
        return updateVersionWarning(input, scale, w, h, originX, originY);
    }
    if (shown() == Screen::ControllerUser && !updateUserPicker()) {
        return MenuResult::None;
    }
    if (shown() == Screen::PairConsoles || shown() == Screen::ConnectGamepad) {
        updatePairing();
        // A gamepad may have closed it.
        if (shown() == Screen::Controllers || pairingShortcut(input)) {
            return MenuResult::None;
        }
    }
    std::vector<Row> list;
    rows(shown(), &list);

    // The player under the cursor left on their own.
    if (shown() == Screen::SessionPlayers && cursorIndex(list) < 0) {
        shownCursor() = kPlyBack;
    }

    if (shown() == Screen::Info) {
        // The notices scroll rather than move a cursor.
        infoScroll_ += (input.down ? 1 : 0) - (input.up ? 1 : 0);
        infoScroll_ += ((input.right ? 1 : 0) - (input.left ? 1 : 0)) * infoPage_;
        infoScroll_ = infoScroll_ > infoScrollMax_ ? infoScrollMax_ : infoScroll_;
        infoScroll_ = infoScroll_ < 0 ? 0 : infoScroll_;
        if (input.back || input.accept) {
            if (input.back) {
                playLeverOff();
            }
            open(Screen::Options);
        }
        return MenuResult::None;
    }

    // X on a world row opens that world's own screen, as the 3DS build does;
    // A plays it.
    if (input.settings && shown() == Screen::Worlds && shownCursor() >= kWorldFirst) {
        const usize index = usize(shownCursor() - kWorldFirst);
        if (index < worldMenu_.worlds().size()) {
            worldMenu_.edit(worldMenu_.worlds()[index]);
            open(Screen::WorldSettings);
            return MenuResult::None;
        }
    }

    // X on a server row opens its own screen, as it does on a world row.
    if (input.settings && shown() == Screen::Multiplayer && shownCursor() >= kMpFirst) {
        const usize index = usize(shownCursor() - kMpFirst);
        if (index < serverMenu_.servers().size()) {
            serverMenu_.edit(int(index));
            open(Screen::EditServer);
            return MenuResult::None;
        }
    }

    // **The mouse's pointer highlights the row it is over**, only when it moves,
    // so a pointer left resting on a row does not take the highlight back from
    // the d-pad. Off every row it leaves the highlight where it was.
    if (input.pointerMoved && !input.touchHeld) {
        const int id = rowAt((input.pointerX - originX) / scale,
                             (input.pointerY - originY) / scale, list, w, h);
        for (const Row& row : list) {
            if (row.id == id && row.enabled) {
                shownCursor() = id;
                break;
            }
        }
    }

    // **A row is entered when the finger lifts on it**, not when it lands: the
    // highlight follows the finger, and sliding off a row before the lift
    // enters nothing.
    if ((input.touchHeld || input.touchUp)) {
        const int id = rowAt((input.touchX - originX) / scale, (input.touchY - originY) / scale, list, w, h);
        int hit = -1;
        for (const Row& row : list) {
            if (row.id == id && row.enabled) {
                hit = id;
                break;
            }
        }
        if (input.touchHeld) {
            if (hit >= 0 && hit != pressedRow_) {
                shownCursor() = hit;
            }
            pressedRow_ = hit;
            return MenuResult::None;
        }
        const int entered = pressedRow_;
        pressedRow_ = -1;
        if (entered >= 0 && entered == hit) {
            shownCursor() = entered;
            return activate(entered, 0);
        }
        return MenuResult::None;
    }
    if (input.up || input.down) {
        moveCursor(input.down ? 1 : -1, list);
    }
    if (input.left || input.right) {
        // **On a paired line, left and right are the pair.** A half row never
        // carries a value, so this cannot take a step away from a settings row
        // that wanted one.
        const int index = cursorIndex(list);
        if (index >= 0) {
            const bool onLeftHalf = list[usize(index)].half;
            const bool onRightHalf = index > 0 && list[usize(index - 1)].half;
            if (onLeftHalf && input.right && index + 1 < int(list.size())
                && list[usize(index + 1)].enabled) {
                shownCursor() = list[usize(index + 1)].id;
                playMoveClick();
                return MenuResult::None;
            }
            if (onRightHalf && input.left && list[usize(index - 1)].enabled) {
                shownCursor() = list[usize(index - 1)].id;
                playMoveClick();
                return MenuResult::None;
            }
        }
        // Only a row whose value they change: what another one shows on its right (a
        // world's date, a server's address) is not there to be stepped, and a push to
        // the side must not open it.
        for (const Row& row : list) {
            if (row.id == shownCursor() && row.enabled && shown() != Screen::Worlds
                && stepsValue(row.id)) {
                return activate(shownCursor(), input.right ? 1 : -1);
            }
        }
    }
    if (input.accept) {
        for (const Row& row : list) {
            if (row.id == shownCursor() && row.enabled) {
                return activate(shownCursor(), 0);
            }
        }
    }
    if (input.back) {
        playLeverOff();
        switch (shown()) {
        case Screen::ControllerUser:
            overlay_ = Overlay::Controllers;
            break;
        case Screen::PairConsoles:
        case Screen::ConnectGamepad:
            leavePairingScreens();
            overlay_ = Overlay::Controllers;
            break;
        case Screen::Worlds:
            if (pickingHost_) {
                pickingHost_ = false;
                open(Screen::NetMode);
                break;
            }
            open(Screen::Title);
            break;
        case Screen::CreateWorld:
            worldMenu_.stopCreating();
            open(Screen::Worlds);
            break;
        case Screen::WorldSettings:
            open(worldMenu_.editingLive() ? Screen::Pause : Screen::Worlds);
            break;
        case Screen::ExtraSettings:
            open(extrasBack_);
            break;
        case Screen::Options:
            open(optionsBack_);
            break;
        case Screen::TexturePacks:
        case Screen::Skins:
        case Screen::MiscSettings:
        case Screen::Controls:
        case Screen::Graphics:
            open(Screen::Options);
            break;
        case Screen::PickJar:
            open(Screen::TexturePacks);
            break;
        case Screen::ConfirmDelete:
            open(Screen::WorldSettings);
            break;
        case Screen::ConfirmConvert:
            open(Screen::WorldSettings);
            break;
        case Screen::Multiplayer:
            open(Screen::Title);
            break;
        case Screen::EditServer:
            open(Screen::Multiplayer);
            break;
        case Screen::Disconnected:
            showMultiplayer();
            break;
        case Screen::Profile:
            open(Screen::Options);
            break;
        case Screen::LocalProfiles:
        case Screen::EditProfile:
        case Screen::DeleteProfile:
            backFromProfile();
            break;
        case Screen::NetMode:
            leaveRoadQuestion();
            break;
        case Screen::LocalJoin:
            open(Screen::NetMode);
            break;
        case Screen::Session:
            leaveSession();
            open(Screen::Multiplayer);
            break;
        case Screen::SessionPlayers:
            open(Screen::Session);
            shownCursor() = kSessPlayers;
            break;
        case Screen::ImportWorld:
            leaveImport();
            break;
        case Screen::Transfer:
            if (!lobby_.shareLeaving()) {
                handleTransferAction();
            }
            break;
        case Screen::Pause:
        case Screen::Debug:
            return MenuResult::Resume;
        case Screen::DebugSpawn:
            open(Screen::Debug);
            shownCursor() = kDebugSpawn;
            break;
        default:
            break;
        }
    }
    return MenuResult::None;
}

// **The dirt behind a menu, covering the border as well as the list.** See
// `List::bleedX`: a menu in a black picture frame would be the border showing
// itself off.
void Menu::drawBackdrop(GuiDraw& gui, GuiDraw::List* list, const GuiSheets& sheets) const
{
    const int bx = list->bleedX(), by = list->bleedY();
    const int tile = texture::kBackgroundTilePixels;
    for (int y = -by; y < list->height + by; y += tile) {
        for (int x = -bx; x < list->width + bx; x += tile) {
            gui.quad(list, sheets.background.get(), GuiDraw::Blend::Alpha, x, y, tile, tile, 0, 0,
                     texture::kBackgroundEdge, texture::kBackgroundEdge,
                     texture::kBackgroundEdge, texture::kBackgroundEdge);
        }
    }
}

void Menu::build(GuiDraw& gui, GuiDraw::List* list, const GuiSheets& sheets, bool inGame,
                 bool explain) const
{
    const int w = list->width, h = list->height;

    // The backdrop: the dirt tile darkened, or the world dimmed behind an
    // in-game screen. The game-over screen keeps a1.1.2's red.
    //
    // **It covers the panel and not just the list**, which is what a border
    // asks of a backdrop: a dimmed screen with a bright frame of world around
    // it, or a menu in a black picture frame, would both be the border showing
    // itself off. See `List::bleedX`.
    const int bx = list->bleedX(), by = list->bleedY();
    const int fullW = w + 2 * bx, fullH = h + 2 * by;
    if (shown() == Screen::GameOver) {
        gui.gradient(list, -bx, -by, fullW, fullH, 0x60500000u, 0xA0803030u);
    } else if (inGame) {
        gui.gradient(list, -bx, -by, fullW, fullH, 0xC0101010u, 0xD0101010u);
    } else {
        drawBackdrop(gui, list, sheets);
    }

    if (shown() == Screen::Loading) {
        gui.centredText(list, w / 2, h / 2 - 20, loadingTitle_, kInk);
        gui.centredText(list, w / 2, h / 2 + 4, loadingStage_, kInkDim);
        if (loadingPercent_ >= 0) {
            gui.fill(list, w / 2 - 50, h / 2 + 16, 100, 2, 0xFF808080u);
            gui.fill(list, w / 2 - 50, h / 2 + 16, loadingPercent_, 2, 0xFF80FF80u);
        }
        return;
    }


    if (shown() == Screen::Controllers) {
        buildControllers(gui, list, sheets);
        return;
    }
    if (shown() == Screen::VersionWarning) {
        buildVersionWarning(gui, list);
        return;
    }
    if (controllersOffered()) {
        buildControllersIcons(gui, list, sheets);
    }

    // Headings, 3DAlpha's for each screen.
    switch (shown()) {
    case Screen::ControllerUser:
        gui.centredText(list, w / 2, 16, "Who plays on this controller?", kInk);
        break;
    case Screen::PairConsoles:
    case Screen::ConnectGamepad:
        buildPairingText(gui, list);
        break;
    case Screen::Title: {
        gui.centredText(list, w / 2, 30, kAppName, kInk, true, 3);
        // **Top left, where a1.1.2 puts it**: under the logo the splash's
        // lower-left end could cover it.
        gui.text(list, 2, 2, mcver::kDisplay, kInkDim);
        if (!splash_.empty()) {
            // a1.1.2: bottom right of the logo, turned -20 degrees, pulsing once a second
            // between 1.7 and 1.8 times a size that fits the string into 100 + 32 units.
            const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                                std::chrono::steady_clock::now().time_since_epoch()).count();
            const float logoHalf = float(gui.textWidth(kAppName) * 3) * 0.5f;
            gui.transformedText(list, float(w) * 0.5f + logoHalf - 16.0f, 54.0f, splash_,
                                texture::kSplashColour,
                                texture::splashScale(ms, gui.textWidth(splash_)),
                                texture::kSplashDegrees);
        }
        // **Bottom right says DEBUG while the section timer is really running**:
        // a -DPROFILE=ON build *and* `sdmc:/alpha/debug/profile` found at
        // startup. `sectionProfiling()` is a constant false in any other build,
        // so the label can only mean both held -- which is what the missing
        // `spike sections` lines could not tell you.
        // Three states, so a run without a breakdown can be told apart on the
        // spot: red DEBUG = running; amber = the build has the timer but the
        // file was not found; nothing = the build has no timer at all.
        const char* debugLabel = nullptr;
        u32 debugColour = 0xFFFF5555u;
        if (sectionProfiling()) {
            debugLabel = "DEBUG";
        }
#ifdef MC_PROFILE
        else {
            debugLabel = "PROFILE BUILD - no sdmc:/alpha/debug/profile";
            debugColour = 0xFFFFAA00u;
        }
#endif
        if (debugLabel != nullptr) {
            gui.text(list, w - gui.textWidth(debugLabel) - 4, h - 12, debugLabel, debugColour);
        }
        break;
    }
    case Screen::Worlds:
        gui.centredText(list, w / 2, 16, "Select World", kInk);
        break;
    case Screen::CreateWorld:
        gui.centredText(list, w / 2, 16, "Create New World", kInk);
        break;
    case Screen::WorldSettings:
        gui.centredText(list, w / 2, 16, "World Settings", kInk);
        break;
    case Screen::ExtraSettings:
        gui.centredText(list, w / 2, 16, "Extra Settings", kInk);
        break;
    case Screen::Options:
        gui.centredText(list, w / 2, 16, "Options", kInk);
        break;
    case Screen::Graphics:
        gui.centredText(list, w / 2, 16, "Graphics", kInk);
        break;
    case Screen::MiscSettings:
        gui.centredText(list, w / 2, 16, "Misc. Settings", kInk);
        break;
    case Screen::Controls:
        gui.centredText(list, w / 2, 16, "Controls", kInk);
        break;
    case Screen::TexturePacks:
        gui.centredText(list, w / 2, 16, "Texture Packs", kInk);
        break;
    case Screen::PickJar:
        gui.centredText(list, w / 2, 16, "Import a .jar", kInk);
        break;
    case Screen::Skins:
        gui.centredText(list, w / 2, 16, "Skins", kInk);
        break;
    case Screen::Multiplayer:
        // `gc`'s own heading.
        gui.centredText(list, w / 2, 16, "Play Multiplayer", kInk);
        break;
    case Screen::EditServer:
        gui.centredText(list, w / 2, 16, serverMenu_.adding() ? "Add Server" : "Edit Server",
                        kInk);
        break;
    case Screen::Disconnected: {
        // a1.1.2's `GuiDisconnected`: the title, then the reason wrapped under
        // it, then one button. The reason is the server's own words and can be
        // a sentence, so it wraps rather than being cut.
        gui.centredText(list, w / 2, 40, disconnectTitle_, kInk);
        std::vector<std::string> lines;
        gui.wrap(disconnectDetail_, w - 80, &lines);
        for (usize i = 0; i < lines.size() && i < 8; ++i) {
            gui.centredText(list, w / 2, 66 + int(i) * 10, lines[i], kInkDim);
        }
        break;
    }
    case Screen::NetMode:
        gui.centredText(list, w / 2, 16, roadHeading(), kInk);
        gui.centredText(list, w / 2, 44, roadQuestion(), kInkDim);
        break;
    case Screen::LocalJoin:
        gui.centredText(list, w / 2, 16, roadHeading(), kInk);
        break;
    case Screen::Session:
        gui.centredText(list, w / 2, 16, lobby_.hosting() ? "Hosting" : "Joining", kInk);
        break;
    case Screen::SessionPlayers:
        gui.centredText(list, w / 2, 16, "Players", kInk);
        break;
    case Screen::ImportWorld:
        gui.centredText(list, w / 2, 16, "Import World", kInk);
        break;
    case Screen::Transfer:
        buildTransfer(gui, list);
        break;
    case Screen::Profile:
        gui.centredText(list, w / 2, 16, "Profile", kInk);
        break;
    case Screen::LocalProfiles:
    case Screen::EditProfile:
    case Screen::DeleteProfile:
        buildProfileText(gui, list);
        break;
    case Screen::ConfirmConvert:
        worldMenu_.drawConvertText(gui, list);
        break;
    case Screen::ConfirmDelete:
        worldMenu_.drawDeleteText(gui, list);
        break;
    case Screen::Debug:
        gui.centredText(list, w / 2, 16, "Debug Menu", kInk);
        break;
    case Screen::DebugSpawn:
        gui.centredText(list, w / 2, 16, "Spawn Mob", kInk);
        break;
    case Screen::Pause: {
        const bool tight = tightPause(h, pauseRows());
        gui.centredText(list, w / 2, tight ? 8 : 30, "Game menu", kInk);
        gui.clippedText(list, 40, tight ? 19 : 56, worldMenu_.liveName(), w - 80, kInkDim);
        if (multiplayer_) {
            // **The code that got everyone here, still on screen.** Once the
            // lobby closes it is nowhere else, and a host who forgets it has no
            // way to invite another friend without leaving the world. The host
            // reads it from the rendezvous client; a guest typed it.
            const std::string code = lobby_.joinCode();
            if (!code.empty()) {
                gui.centredText(list, w / 2, tight ? 29 : 68, "Join code: " + code, kInkDim);
            }
        }
        if (!tight) {
            gui.centredText(list, w / 2, h - 24, "Exiting saves the world.", kInkDim);
        }
        break;
    }
    case Screen::GameOver:
        gui.centredText(list, w / 2, 40, "Game over!", kInk, true, 2);
        gui.centredText(list, w / 2, 70, "Score: \xC2\xA7" "e" + std::to_string(score_), kInk);
        break;
    case Screen::Info:
    case Screen::Loading:
    case Screen::Controllers:
    case Screen::VersionWarning:
        break;
    }

    if (shown() == Screen::Info) {
        // The licences, scrolled a line or a page at a time. The notices are some
        // thousand lines, so they are wrapped once and kept until the screen is
        // opened again or its width changes.
        const int wrapWidth = w - 40;
        std::vector<std::string>& lines = infoLines_;
        if (lines.empty() || infoWrapWidth_ != wrapWidth) {
            infoWrapWidth_ = wrapWidth;
            gui.wrap(std::string(kAppName) + " " + about::kVersion + "\n\n" + about::kDisclaimer
                         + "\n\n" + about::kLicence,
                     wrapWidth, &lines);
            std::vector<std::string> block;
            const auto append = [&](const std::string& text) {
                gui.wrap(text, wrapWidth, &block);
                lines.push_back("");
                for (std::string& line : block) {
                    lines.push_back(std::move(line));
                }
            };
            for (const about::Credit& credit : about::credits()) {
                append(std::string("\xC2\xA7\x66") + credit.who + "\xC2\xA7\x37 -- " + credit.what
                       + (credit.licence != nullptr ? std::string(" (") + credit.licence + ")"
                                                    : std::string()));
            }
            append("\xC2\xA7\x65Notices");
            for (const char* notice : about::notices()) {
                append(notice);
            }
        }
        // Scrolling stops with the last line at the foot of the page, not
        // once it has scrolled off the top into an empty screen.
        const int perPage = (h - 40) / 10;
        const int maxScroll = int(lines.size()) > perPage ? int(lines.size()) - perPage : 0;
        infoScrollMax_ = maxScroll;
        infoPage_ = perPage > 1 ? perPage - 1 : 1;
        const int first = infoScroll_ > maxScroll ? maxScroll : infoScroll_;
        for (int i = 0; i < perPage && first + i < int(lines.size()); ++i) {
            gui.text(list, 20, 20 + i * 10, lines[usize(first + i)], kInk);
        }
        gui.centredText(list, w / 2, h - 12, "Left and right: a page   B: back", kInkDim);
        return;
    }

    // The Profile screen's own line -- the server's words for a refusal, or
    // this build's for a failure that never reached it -- where every other
    // screen's message goes.
    const bool onlineScreen = shown() == Screen::Profile || shown() == Screen::Multiplayer
                              || (shown() == Screen::NetMode && !sharingWorld())
                              || (arrangingSession(shown()) && !sessionLocal_);
    std::string note = onlineScreen && message_.empty() ? lobby_.message() : message_;
    if (overlay_ != Overlay::None) {
        note.clear();  // said to the screen underneath
    }
    if (shown() == Screen::LocalJoin && note.empty() && local_ != nullptr) {
        // What the scan is doing, or what it came back with.
        if (local_->state() == LocalLink::State::Searching) {
            note = sharingWorld() ? "Searching for worlds nearby..."
                                  : "Searching for sessions nearby...";
        } else if (local_->state() == LocalLink::State::Failed) {
            note = local_->message();
        } else if (local_->sessions().empty()) {
            note = sharingWorld() ? "No world nearby. Ask them to press Export, then Local."
                                  : "No sessions nearby. Ask them to press Host.";
        }
    }
    if (!note.empty()) {
        // **A line under the heading, unless it will not fit on one.** Every
        // message this menu writes itself is short and belongs there, between
        // the heading and the first row. A server's own words are not: an
        // AlphaComputer refusal is a sentence with a recovery instruction in
        // it, and drawn as one centred line it ran off both edges of the
        // screen with its ends unreadable.
        //
        // So a long one wraps and goes to the foot, which is the only place
        // with room for three lines -- 3DAlpha puts its message there for the
        // same reason. The rows end above it (`rowFoot_`).
        //
        // The pause menu's heading is where that line would be: under it where
        // there is a gap, and at the foot where the headings are close together.
        const bool paused = shown() == Screen::Pause;
        const bool lineFree = !paused || !tightPause(h, pauseRows());
        if (lineFree && gui.textWidth(note) <= w - 40) {
            gui.centredText(list, w / 2, paused ? kPauseNoteY : 26, note, kInkWarn);
        } else {
            // Four lines is what the foot holds; a refusal longer than that
            // has said its piece by then, and the whole of it is in the log.
            drawFootNote(gui, list, note, w, 4, kInkWarn);
        }
    }

    std::vector<Row> rowList;
    rows(shown(), &rowList);
    listWidth_ = w;
    listHeight_ = h;
    const gui::RowGeometry geometry = rowGeometry(rowList, h);
    const bool buttons = shown() == Screen::Title || shown() == Screen::Pause
                         || shown() == Screen::GameOver || shown() == Screen::ConfirmDelete
                         || shown() == Screen::DeleteProfile
                         || shown() == Screen::ConfirmConvert || shown() == Screen::NetMode
                         || shown() == Screen::Transfer;
    // The question's two halves carry a caption each, so they get the wider row.
    const bool question = shown() == Screen::NetMode;
    gui::RowStyle style;
    style.width = buttons && !question ? kButtonWidth : kSettingsWidth;
    style.height = buttons ? kMenuButtonHeight : kRowHeight;
    style.halfGap = question ? kNetHalfGap : style.halfGap;
    // **The rule 3DAlpha draws between a session and a server list**, and only there:
    // above it two consoles meet, below it is an address to go to.
    style.ruledGroup = shown() == Screen::Multiplayer ? 1 : -1;
    gui::drawMenuRows(gui, list, rowList, geometry, style, shownScroll(), shownCursor());
    if (question) {
        // That rule stood on end between the two answers, and what each one reaches.
        const int halfWidth = (style.width - style.halfGap) / 2;
        const int left = (w - style.width) / 2;
        const int ruleHeight = geometry.pitch + geometry.gap - 8;
        gui.fill(list, w / 2 - 1, geometry.top - 2, 1, ruleHeight, kBevelDark);
        gui.fill(list, w / 2, geometry.top - 2, 1, ruleHeight, kBevelLight);
        const auto caption = [&](int x, const char* text) {
            std::vector<std::string> lines;
            gui.wrap(text, halfWidth, &lines);
            for (int n = 0; n < int(lines.size()) && n < kNetCaptionLines; ++n) {
                gui.centredText(list, x + halfWidth / 2,
                                geometry.top + style.height + 7 + n * 10, lines[usize(n)],
                                kInkDim);
            }
        };
        caption(left, "another Switch in the same room");
        caption(left + style.width - halfWidth, "another console anywhere, through AlphaComputer");
    }

    // The GamePad's panel: what the selected row does. 3DAlpha writes this on
    // the bottom screen, which is what the GamePad is here.
    if (explain) {
        const std::string text = explainRow(shownCursor());
        if (!text.empty()) {
            std::vector<std::string> lines;
            gui.wrap(text, w - 24, &lines);
            const int panelTop = h - 12 - int(lines.size()) * 10;
            gui.fill(list, 0, panelTop - 6, w, h - panelTop + 6, 0x90101010u);
            for (usize i = 0; i < lines.size(); ++i) {
                gui.text(list, 12, panelTop + int(i) * 10, lines[i], kInk);
            }
        }
    }

}


// ---------------------------------------------------------------------------
// The second screen's picture. See menu_preview.hpp.
// ---------------------------------------------------------------------------

PreviewScreen Menu::previewScreen() const
{
    // **Only for a gamepad's page.** The Wii U draws a pack scene and a row of
    // skins on its second screen, and this console has one only when a paired
    // Switch is in Dual Screen: this console reads the skins and packs, and the
    // gamepad draws them (`MenuPreview::describe`). Its own display keeps the rows.
    // The world list's table goes another way (`updatePanorama`).
    //
    // **Not while a world is open**, as on the Wii U: Options -> Texture Packs is
    // reachable from the pause menu, and the card belongs to the world then. The
    // page says what the row does instead.
    if (preview_ == nullptr || !secondShown_ || overlay_ != Overlay::None
        || worldMenu_.live() != nullptr || inGameScreen()) {
        return PreviewScreen::None;
    }
    switch (screen_) {
    case Screen::Skins:
        return PreviewScreen::Skins;
    case Screen::TexturePacks:
        return PreviewScreen::Packs;
    default:
        return PreviewScreen::None;
    }
}

const Texture* Menu::previewPicture(net::UiPreview* out)
{
    if (preview_ == nullptr || previewScreen_ == PreviewScreen::None) {
        *out = net::UiPreview();
        return nullptr;
    }
    return preview_->describe(out);
}

// The rows the picture is drawn for, which are the rows of this screen that
// have something behind them plus the pinned ones that do not. The cursor below
// indexes into this, not into the button list.
std::vector<PreviewRow> Menu::previewRows() const
{
    std::vector<PreviewRow> out;
    switch (screen_) {
    case Screen::Skins:
        return preview::skinRows(skins_);
    case Screen::TexturePacks: {
        // Dev Art first, as the button list has it.
        texture::PackEntry devArt;
        devArt.builtIn = true;
        out.push_back(preview::packRow(devArt));
        for (const texture::PackEntry& pack : packs_) {
            if (!pack.builtIn) {
                out.push_back(preview::packRow(pack));
            }
        }
        break;
    }
    case Screen::Worlds:
        return preview::worldRows(worldMenu_.worlds(), 1);  // "+ Create New World"
    default:
        break;
    }
    return out;
}

int Menu::previewCursor() const
{
    switch (screen_) {
    case Screen::Skins:
        if (cursor_ >= kSkinFirst && usize(cursor_ - kSkinFirst) < skins_.size()) {
            return cursor_ - kSkinFirst;
        }
        break;
    case Screen::TexturePacks: {
        if (cursor_ == kPackDevArt) {
            return 0;
        }
        if (cursor_ >= kPackFirst && usize(cursor_ - kPackFirst) < packs_.size()) {
            // The button list skips the built-in pack, so the row and the
            // preview's index only agree once the skipped ones are counted out.
            const usize index = usize(cursor_ - kPackFirst);
            int at = 1;
            for (usize i = 0; i < index; ++i) {
                if (!packs_[i].builtIn) {
                    ++at;
                }
            }
            return at;
        }
        break;
    }
    case Screen::Worlds:
        if (cursor_ == kWorldCreate) {
            return 0;
        }
        if (cursor_ >= kWorldFirst
            && usize(cursor_ - kWorldFirst) < worldMenu_.worlds().size()) {
            return 1 + cursor_ - kWorldFirst;
        }
        break;
    default:
        break;
    }
    // Back, Import, and anything else with nothing behind it: the picture stays
    // on whatever it was last showing rather than jumping to a row that has no
    // world, pack or skin in it.
    return -1;
}

void Menu::syncPreview()
{
    if (preview_ == nullptr) {
        return;
    }
    const PreviewScreen want = previewScreen();
    if (want != previewScreen_) {
        previewScreen_ = want;
        preview_->setScreen(want);
        previewRowsDirty_ = true;
    }
    if (want == PreviewScreen::None) {
        return;
    }
    if (previewRowsDirty_) {
        previewRowsDirty_ = false;
        preview_->setRows(previewRows());
    }
    const int row = previewCursor();
    if (row >= 0) {
        preview_->setCursor(row);
    }
}

void Menu::updatePreview(float seconds)
{
    syncPreview();
    if (preview_ != nullptr) {
        preview_->update(seconds);
    }
}

void Menu::drawPreview(const PreviewView& view)
{
    if (preview_ != nullptr) {
        preview_->draw(view);
    }
}

void Menu::drawPlayer(const PreviewView& view, const Texture& sheet, const Texture& armourSheet,
                      int pageX, int pageY,
                      float footX, float footY, float pixelsPerBlock, int clipX, int clipY,
                      int clipW, int clipH, const MenuPreview::PlayerPose& pose)
{
    if (preview_ != nullptr) {
        preview_->drawPlayer(view, sheet, armourSheet, pageX, pageY, footX, footY, pixelsPerBlock, clipX,
                             clipY, clipW, clipH, pose);
    }
}

void Menu::runConvert(ConvertFrame frame, void* context)
{
    const std::string said = worldMenu_.convert(frame, context);
    open(Screen::WorldSettings);
    message_ = said;
    previewRowsDirty_ = true;
    panoramaRowsDirty_ = true;
}

void Menu::pickSplash()
{
    const std::string* splash = texture::pickSplash(
        splashes_, i64(std::chrono::steady_clock::now().time_since_epoch().count()));
    splash_ = splash != nullptr ? *splash : std::string();
}

void Menu::setSplashes(std::vector<std::string> splashes)
{
    splashes_ = std::move(splashes);
    pickSplash();
}

void Menu::setActivePack(const texture::AtlasImage& atlas)
{
    if (preview_ != nullptr) {
        preview_->setActivePack(atlas, ++packRevision_);
    }
}

void Menu::forgetEntry(void* self, const std::string& worldPath)
{
    static_cast<Menu*>(self)->forgetPreview(worldPath);
}

// The same, and what is known of it goes: it is about to be another world.
void Menu::forgetPreview(const std::string& worldPath)
{
    if (preview_ != nullptr) {
        preview_->forgetWorld(worldPath);
    }
    if (panorama_ != nullptr) {
        panorama_->forget(worldPath);
    }
}

void Menu::quiescePreview(const std::string& worldPath)
{
    if (preview_ != nullptr) {
        preview_->quiesce(worldPath);
    }
    if (panorama_ != nullptr) {
        panorama_->quiesce(worldPath);
    }
}

void Menu::buildPreviewBackdrop(GuiDraw& gui, GuiDraw::List* list, const GuiSheets& sheets) const
{
    drawBackdrop(gui, list, sheets);
}

// **What the picture is of, and what the buttons do to it.** 3DAlpha's
// `drawPreviewLabels`: the name along the top, whether it is the one in use
// under it, and the controls along the foot -- which is the whole of the text
// on this screen, because the rows themselves are on the other one.
void Menu::buildPreviewLabels(GuiDraw& gui, GuiDraw::List* list) const
{
    const int w = list->width, h = list->height;
    std::string name;
    std::string note;
    const char* hint = "A: Select   B: Back";

    switch (screen_) {
    case Screen::Skins: {
        const int row = previewCursor();
        if (row >= 0 && usize(row) < skins_.size()) {
            name = skins_[usize(row)].name;
            note = skins_[usize(row)].key == settings_->skin ? "In use" : "";
        }
        hint = "A: Use   B: Back";
        break;
    }
    case Screen::TexturePacks: {
        if (cursor_ == kPackDevArt) {
            name = "Dev Art";
            note = settings_->texturePack.empty() ? "In use" : "";
        } else if (cursor_ == kPackImport) {
            name = "Import from a .jar";
        } else if (cursor_ >= kPackFirst && usize(cursor_ - kPackFirst) < packs_.size()) {
            const texture::PackEntry& pack = packs_[usize(cursor_ - kPackFirst)];
            name = pack.name;
            note = pack.name == settings_->texturePack ? "In use" : "";
        }
        hint = "A: Use   B: Back";
        break;
    }
    case Screen::Worlds:
        if (cursor_ == kWorldCreate) {
            name = "New World";
            hint = "A: Create   B: Back";
        } else if (cursor_ == kWorldImport) {
            name = "Import World";
        } else if (cursor_ >= kWorldFirst
                   && usize(cursor_ - kWorldFirst) < worldMenu_.worlds().size()) {
            name = worldMenu_.worlds()[usize(cursor_ - kWorldFirst)].name;
            hint = pickingHost_ ? "A: Host   B: Back" : "A: Play   X: Settings   B: Back";
        }
        break;
    default:
        return;
    }

    if (!name.empty()) {
        // Between the gamepad's own buttons in the corners.
        const int room = w - 2 * 100;
        gui.clippedText(list, (w - std::min(gui.textWidth(name), room)) / 2, 8, name, room, kInk);
    }
    if (!note.empty()) {
        gui.centredText(list, w / 2, 22, note, kInkDim);
    }
    if (!message_.empty()) {
        gui.centredText(list, w / 2, h - 30, message_, kInkWarn);
    }
    gui.centredText(list, w / 2, h - 14, hint, kInkDim);
}

}  // namespace mc::nx
