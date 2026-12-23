#include "platform/switch/menu.hpp"
#include <chrono>
#include <cmath>

#include "core/gui/version_dot.hpp"
#include "core/net/server_list.hpp"
#include "core/settings/sensitivity.hpp"
#include "core/texture/background.hpp"
#include "core/texture/splash_text.hpp"
#include "platform/port/about.hpp"
#include "core/util/java_random.hpp"
#include "core/texture/atlas_image.hpp"
#include "core/util/seed_text.hpp"
#include "core/world/level_data.hpp"
#include "platform/switch/menu_palette.hpp"
#include "platform/switch/network.hpp"
#include "platform/switch/perf.hpp"
#include "version_slots.hpp"

#include "platform/switch/log.hpp"

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <ctime>

namespace mc::nx {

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
// The game-over screen's buttons stay clear of the score above them.
constexpr int kGameOverRowsTop = 86;
constexpr int kGroupGap = 8;
constexpr int kSettingsWidth = 260;
constexpr int kSettingsValueX = 130;
constexpr int kRowsTop = 36;
// Under the two halves of the Local-or-Internet question, for the lines that say
// what each one reaches, and between the halves for the rule that parts them.
constexpr int kNetCaptionRoom = 34;
constexpr int kNetCaptionLines = 3;
constexpr int kNetHalfGap = 24;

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

    kNewName = 300,
    kNewSeed,
    kNewGamemode,
    kNewDifficulty,
    kNewFormat,
    kNewSnow,
    kNewExtra,
    kNewCreate,
    kNewBack,

    kWsInfo = 400,
    kWsGamemode,
    kWsDifficulty,
    kWsSize,
    kWsStorage,
    kWsConvert,
    kWsDelete,
    kWsExtra,
    kWsExport,
    kWsBack,

    kExOre = 500,
    kExBedrock,
    kExFence,
    kExSlab,
    kExBridge,
    kExFormat,
    kExConvert,
    kExPack,
    kExPanorama,
    kExBack,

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

    kConfirmYes = 900,
    kConfirmNo,
    kConvertYes,
    kConvertNo,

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

    kSrvName = 1320,
    kSrvAddress,
    kSrvPort,
    kSrvDone,
    kSrvDelete,
    kSrvBack,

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

    kXferStatus = 1420,
    kXferWorld,
    kXferCode,     // export only, once the server has issued one
    kXferProgress, // once there is a total to measure against
    kXferAction,   // "Cancel" / "Withdraw" / "Done", whichever applies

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

int clampPercent(int value)
{
    return value < 0 ? 0 : (value > 100 ? 100 : value);
}

std::string percentLabel(int value, int fallback)
{
    const int shown = value < 0 ? fallback : value;
    if (shown <= 0) {
        return "OFF";
    }
    char text[16];
    std::snprintf(text, sizeof(text), "%d%%", shown);
    return text;
}

std::string onOff(bool on)
{
    return on ? "ON" : "OFF";
}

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

// Only what a FAT name may hold, so the folder can be made -- shared by
// Create World's Name row and Import World's.
std::string sanitizeWorldName(const std::string& text)
{
    std::string name;
    for (const char c : text) {
        const bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9')
                        || c == ' ' || c == '-' || c == '_';
        if (ok) {
            name.push_back(c);
        }
    }
    while (!name.empty() && name.back() == ' ') {
        name.pop_back();
    }
    return name;
}

// Bytes as something a player can read at a glance, for the Transfer screen's
// progress row. Deliberately coarse: "1.4 MB" answers "will this fit" better
// than eight digits do. 3DAlpha's own `formatBytes`.
void formatBytes(u64 bytes, char* out, usize size)
{
    if (bytes < 1024ull) {
        std::snprintf(out, size, "%llu B", (unsigned long long)bytes);
    } else if (bytes < 1024ull * 1024ull) {
        std::snprintf(out, size, "%.1f KB", double(bytes) / 1024.0);
    } else {
        std::snprintf(out, size, "%.1f MB", double(bytes) / (1024.0 * 1024.0));
    }
}

constexpr int kDotGap = 6;  // between the dot and whatever is left of it

// A version dot in the menu's own pixel scale: `gui::versionDotPixel`'s picture.
void drawVersionDot(GuiDraw& gui, GuiDraw::List* list, int x, int y, int mark)
{
    for (int row = 0; row < gui::kVersionDotSize; ++row) {
        for (int col = 0; col < gui::kVersionDotSize; ++col) {
            const u32 colour = gui::versionDotPixel(mark, col, row);
            if (colour != 0) {
                gui.fill(list, x + col, y + row, 1, 1, colour);
            }
        }
    }
}

// "12 Sep 2010", or "never" for a world that has none.
std::string whenLabel(i64 millis)
{
    if (millis <= 0) {
        return "never";
    }
    const std::time_t seconds = std::time_t(millis / 1000);
    std::tm parts = {};
    if (gmtime_r(&seconds, &parts) == nullptr) {
        return "";
    }
    char text[32];
    std::strftime(text, sizeof(text), "%d %b %Y", &parts);
    return text;
}

}  // namespace

void drawButtonFace(GuiDraw& gui, GuiDraw::List* list, int x, int y, int w, int h,
                    bool selected, bool enabled)
{
    gui.button(list, x - 1, y - 1, w + 2, h + 2,
               !enabled   ? GuiDraw::ButtonState::Disabled
               : selected ? GuiDraw::ButtonState::Hovered
                          : GuiDraw::ButtonState::Normal);
}

void drawMenuButton(GuiDraw& gui, GuiDraw::List* list, int x, int y, int w, int h,
                    std::string_view label, bool selected, bool enabled)
{
    drawButtonFace(gui, list, x, y, w, h, selected, enabled);
    gui.centredText(list, x + w / 2, y + (h - 8) / 2, label,
                    buttonInk(selected, enabled));
}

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
    worlds_.clear();
    world::listWorlds(*fs_, savesDir_, &worlds_);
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
    if (screen == Screen::WorldSettings && !editingLive_ && !selectedDir_.empty()) {
        sizeScan_.start(*fs_, selectedDir_);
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
    // **The login lives exactly as long as the screen that wants it.** Nothing
    // else in the menu has any use for a socket, and a console holding one open
    // behind a single-player game sends a keep-alive every ten seconds for
    // nobody. See `feedback-singleplayer-never-waits`.
    // **The login lives as long as a screen that needs it.** Profile is the
    // obvious one; Multiplayer shows the AlphaComputer display name in its
    // "Playing as" row and its top two rows are AlphaComputer's, and Session
    // *is* the login. Everywhere else it goes: a console holding one open
    // behind a single-player game sends a keep-alive every ten seconds for
    // nobody. See `feedback-singleplayer-never-waits` -- opening this menu is
    // the player choosing an online feature, which is what that rule asks for.
    //
    // A local session is the other way round: the radio has the wireless, so
    // the login goes first. The question in front of it keeps the login, which
    // is then already there for the player who answers Internet.
    if (withinSession) {
        // Not even `startOnline`, which restarts a login that has failed and
        // would take the link out from under the guests who are here.
    } else if (wantsLogin(screen) && !padsHoldRadio()) {
        startOnline(screen == Screen::Session && hostWanted_);
    } else {
        stopOnline();
    }
    if (!arrangingSession(screen)) {
        sessionAsked_ = false;
    }
    if (screen == Screen::LocalJoin) {
        searchLocal();
    } else if (!arrangingSession(screen) && !sessionLive_) {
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
    live_ = world;
    liveDir_ = dir;
    liveName_ = name;
    // **Made, so no longer being made.** Left on, `target` would hand the pause menu's World
    // Settings the Create World screen's draft: rows that change and neither apply nor save.
    creating_ = false;
}

bool Menu::wantsLogin(Screen screen) const
{
    return screen == Screen::Profile || screen == Screen::Multiplayer
           || screen == Screen::NetMode || (screen == Screen::Session && !sessionLocal_)
           || screen == Screen::Transfer;
}

// Which world the World Settings and Extra Settings screens are editing: the
// one being played, or the one picked out of the list with X.
settings::WorldSettings* Menu::target() const
{
    if (creating_) {
        return const_cast<settings::WorldSettings*>(&newWorld_.extras);
    }
    return editingLive_ ? live_ : const_cast<settings::WorldSettings*>(&selected_);
}

const std::string& Menu::targetDir() const
{
    return editingLive_ ? liveDir_ : selectedDir_;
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
}

void Menu::saveWorld()
{
    settings::WorldSettings* world = target();
    if (!creating_ && world != nullptr && !targetDir().empty()) {
        settings::saveWorldSettings(*fs_, targetDir(), *world);
    }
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
        for (usize i = 0; i < worlds_.size(); ++i) {
            Row row{kWorldFirst + int(i), worlds_[i].name, whenLabel(worlds_[i].lastPlayed), true,
                    1, true};
            row.versionMark = i8(gui::versionMark(worlds_[i].savedIn));
            out->push_back(std::move(row));
        }
        break;

    case Screen::CreateWorld:
        value(kNewName, "Name", newWorld_.name);
        value(kNewSeed, "Seed",
              newWorld_.seedChosen ? std::to_string(newWorld_.seed) : std::string("(random)"));
        value(kNewGamemode, "Gamemode", settings::gamemodeLabel(newWorld_.gamemode), true, 1);
        value(kNewDifficulty, "Difficulty", settings::difficultyLabel(newWorld_.difficulty), true,
              1);
        value(kNewFormat, "Format",
              newWorld_.format == world::WorldFormat::Packed ? "Packed" : "Folder", true, 2);
        button(kNewExtra, "Extra Settings...", true, 3);
        button(kNewCreate, "Create World", true, 4);
        button(kNewBack, "Back", true, 5);
        break;

    case Screen::WorldSettings: {
        const settings::WorldSettings* world = target();
        const bool have = world != nullptr;
        value(kWsInfo, "World Name", editingLive_ ? liveName_ : selectedName_, !editingLive_, 0);
        value(kWsDifficulty, "Difficulty",
              have ? settings::difficultyLabel(world->difficulty) : std::string("-"), have, 0);
        value(kWsGamemode, "Gamemode",
              have ? settings::gamemodeLabel(world->gamemode) : std::string("-"), have, 0);
        {
            // **Measured on a thread** (see size_scan.hpp); the row says so
            // until the walk answers.
            std::string size = "-";
            world::WorldSize measured;
            if (!editingLive_ && sizeScan_.result(&measured)) {
                char text[32];
                formatBytes(measured.onDiskBytes, text, sizeof(text));
                size = text;
            } else if (!editingLive_ && sizeScan_.running()) {
                size = "loading...";
            }
            value(kWsSize, "Storage Size", size, false, 1);
        }
        const bool known = !editingLive_
            && (chosenFormat_ == world::WorldFormat::Folder
                || chosenFormat_ == world::WorldFormat::Packed);
        const bool packed = chosenFormat_ == world::WorldFormat::Packed;
        value(kWsStorage, "Storage Type", known ? (packed ? "Packed" : "Folder") : "-", false, 1);
        button(kWsConvert, packed ? "Convert to Folder..." : "Convert to Packed...", known, 1);
        button(kWsExtra, "Extra Settings...", have, 2);
        button(kWsExport, "Export over the Internet...",
               have && !editingLive_ && !padsHoldRadio(), 2);
        // **Not the world that is streaming.** A world being played cannot be
        // deleted from under itself, which is 3DAlpha's rule as well, and the
        // same reason Export reads this world off the card on a worker rather
        // than while it is open.
        button(kWsDelete, "Delete World...", !editingLive_, 3);
        button(kWsBack, "Back", true, 4);
        break;
    }

    case Screen::ExtraSettings: {
        const settings::WorldSettings* w = target();
        const bool have = w != nullptr;
        value(kExOre, "Fix ore generation", have ? onOff(w->fixOreGeneration) : "-", have, 0);
        value(kExBedrock, "Fix bedrock holes", have ? onOff(w->fixBedrockHole) : "-", have, 0);
        value(kExFence, "Improved fences", have ? onOff(w->improvedFencePlacement) : "-", have, 0);
        value(kExSlab, "Improved slabs", have ? onOff(w->improvedSlabPlacement) : "-", have, 0);
        value(kExBridge, "Bedrock-Style Bridging", have ? onOff(w->bedrockBridging) : "-", have, 0);
        if (creating_) {
            // a1.1.2 rolls one world in four snow-covered. It belongs to the
            // world and is written into level.dat when it is made, so the row
            // is only here while one is being created.
            value(kNewSnow, "Snow",
                  newWorld_.snow == NewWorld::Snow::Roll   ? "Roll"
                  : newWorld_.snow == NewWorld::Snow::Yes ? "Yes"
                                                          : "No",
                  true, 0);
        }
        value(kExPack, "Texture pack", "Default", false, 1);
        value(kExPanorama, "Panorama", "Spawn", false, 1);
        button(kExBack, "Back", true, 2);
        break;
    }

    case Screen::Options:
        button(kOptGraphics, "Graphics...", true, 0);
        value(kOptPack, "Texture pack", packLabel(), true, 1);
        value(kOptSkin, "Skin", skinLabel(), true, 1);
        button(kOptControls, "Controls...", true, 2);
        value(kOptAudio, "Audio", settings_->audio == 0 ? "OFF" : "ON", true, 3);
        value(kOptMusic, "Music", percentLabel(settings_->musicVolume, 100),
              settings_->audio != 0, 3);
        value(kOptSound, "Sound", percentLabel(settings_->soundVolume, 100),
              settings_->audio != 0, 3);
        value(kOptAutosave, "Autosave",
              settings_->autosaveSeconds == 0
                  ? std::string("OFF")
                  : std::to_string(settings_->autosaveSeconds < 0 ? 30 : settings_->autosaveSeconds)
                        + "s",
              true, 4);
        value(kOptProfile, "Profile", profileAccountText(), !padsHoldRadio(), 4);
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
            row.versionMark = i8(gui::versionMark(packs_[i].gameVersion));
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
        for (usize i = 0; i < servers_.size(); ++i) {
            // **The port only when it is not 25565.** A row reading ":25565"
            // on every line says nothing and costs the host name the width it
            // needs -- 3DAlpha's own rule for this list.
            const net::ServerEntry& entry = servers_[i];
            std::string address = entry.address;
            if (entry.port != net::kDefaultPort) {
                address += ":" + std::to_string(unsigned(entry.port));
            }
            out->push_back(
                Row{kMpFirst + int(i), entry.name, address, !padsHoldRadio(), 1, true});
        }
        button(kMpBack, "Back", true, 2);
        break;

    case Screen::EditServer:
        value(kSrvName, "Name", editing_.name);
        value(kSrvAddress, "Address", editing_.address.empty() ? std::string("(none)")
                                                               : editing_.address);
        value(kSrvPort, "Port", std::to_string(unsigned(editing_.port)));
        button(kSrvDone, "Done", !editing_.address.empty(), 1);
        button(kSrvDelete, "Delete Server", editingServer_ >= 0, 1);
        button(kSrvBack, "Cancel", true, 2);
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
            for (usize i = 0; i < found.size() && i < usize(kMaxLocalRows); ++i) {
                const net::LocalBeacon& session = found[i];
                const std::string who =
                    session.compatible
                        ? session.hostName + "  " + std::to_string(unsigned(session.players)) + "/"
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
        if (hostWanted_ && !sessionLocal_) {
            const std::string code = online_ != nullptr ? online_->client().joinCode()
                                                        : std::string();
            // **The code is the whole result of pressing Host.** Until the
            // server issues one there is nothing to read out and saying so is
            // better than an empty row.
            value(kSessCode, "Join code", code.empty() ? std::string("...") : code, false, 0);
        }
        value(kSessPeers, "Connection", sessionPeerText(), false, 0);
        if (hostWanted_) {
            value(kSessWorld, "World", hostWorldName_, false, 0);
            value(kSessPlayers, "Players",
                  std::to_string(host_ != nullptr ? host_->guests() + 1 : 1), host_ != nullptr, 0);
            // **Startable before anybody arrives.** A host who waits for a
            // guest before opening the world is a host whose guest is waiting
            // for a world; the session stays open once it is up, and whoever
            // joins later is welcomed into the world that is already running.
            // A local one waits the second its network takes, because the world
            // is served over a lobby and there is none before that.
            button(kSessStart, "Start World", !sessionLocal_ || host_ != nullptr, 1);
        }
        button(kSessLeave, "Leave", true, 1);
        break;
    }

    case Screen::SessionPlayers: {
        std::vector<net::link::Player> players;
        if (host_ != nullptr) {
            host_->players(&players);
        }
        for (const net::link::Player& player : players) {
            const bool self = player.playerId == net::link::kHostPlayerId;
            out->push_back(Row{kPlyFirst + int(player.playerId), player.name,
                               self ? "Host" : "Kick", !self, 0, false});
        }
        button(kPlyBack, "Back", true, 1);
        break;
    }

    case Screen::ImportWorld:
        value(kImpName, "Name", importName_);
        value(kImpCode, "Code", importCode_);
        button(kImpGo, "Import", !importName_.empty() && !importCode_.empty(), 1);
        button(kImpBack, "Cancel", true, 1);
        break;

    case Screen::Transfer: {
        const bool exporting = share_ != nullptr && share_->exporting();
        value(kXferStatus, "Status", transferStatusText(), false, 0);
        value(kXferWorld, "World",
              exporting ? selectedName_ : ("saved here as \"" + importName_ + "\""), false, 0);
        if (share_ != nullptr && exporting && !share_->code().empty()) {
            const net::share::Stage stage = share_->stage();
            if (stage == net::share::Stage::Sending || stage == net::share::Stage::Finishing
                || stage == net::share::Stage::Shared) {
                value(kXferCode, "Code", share_->code(), false, 0);
            }
        }
        if (share_ != nullptr) {
            const net::share::Progress progress = share_->progress();
            if (progress.bytesTotal > 0) {
                char done[24], total[24], text[96];
                formatBytes(progress.bytesDone, done, sizeof(done));
                formatBytes(progress.bytesTotal, total, sizeof(total));
                std::snprintf(text, sizeof(text), "%s of %s, %u/%u files", done, total,
                              unsigned(progress.filesDone), unsigned(progress.filesTotal));
                value(kXferProgress, "Progress", text, false, 0);
            }
        }
        button(kXferAction, transferActionLabel().c_str(), !shareLeaving_, 1);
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
        value(kProfStatus, "Status", profileStatusText(), false, 1);
        value(kProfIdentity, "This console",
              online_ != nullptr && !online_->identity().empty() ? online_->identity()
                                                                 : std::string("-"),
              false, 1);
        value(kProfAccount, "Account", profileAccountText(), false, 1);
        // **The code where the button's label was.** A player who has just
        // pressed Link is looking at that row, and the eight characters are the
        // entire result of pressing it.
        const bool linked = !accountHandle_.empty();
        const bool waiting = online_ != nullptr && !online_->client().linkCode().empty()
                             && !linked;
        if (waiting) {
            value(kProfLink, "Code", online_->client().linkCode(), true, 2);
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
        button(kConvertYes, "Convert");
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
        if (!multiplayer_ || !liveDir_.empty()) {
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
        return "Downloads a world someone else exported, with the code\n\xC2\xA7\x37"
               "they gave you. Goes through AlphaComputer.";
    case kWsExport:
        return "Uploads this world to AlphaComputer and gives you a\n\xC2\xA7\x37"
               "code to pass on. The world stays here, untouched.";
    case kImpName:
        return "What the world will be called on this card.";
    case kImpCode:
        return "The code its export gave out.";
    case kImpGo:
        return "Connects and downloads it.";
    case kImpBack:
        return "Back to the world list.";
    case kXferStatus:
        return "Where the transfer has got to.";
    case kXferWorld:
        return "The world going through AlphaComputer.";
    case kXferCode:
        return "Give this to whoever is downloading.\n\xC2\xA7\x37"
               "It lasts as long as this screen stays open.";
    case kXferProgress:
        return "How much has crossed so far.";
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
        return "Goes through AlphaComputer, with a join code.\n\xC2\xA7\x37"
               "Works across consoles: a 3DS or a Wii U counts.";
    case kLocSearch:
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
    case kSrvName:
        return "What this server is called in the list.";
    case kSrvAddress:
        return "The host name or IP of the server.\n\xC2\xA7\x37"
               "A :port on the end is split off into the row below.";
    case kSrvPort:
        return "25565 unless the server was started on another.\n\xC2\xA7\x37"
               "A types one; left and right step by one.";
    case kSrvDone:
        return "Writes the row to alpha/servers.txt.";
    case kSrvDelete:
        return "Takes this server out of the list.";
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
               "Nothing connects until you open this screen.";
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
    case kWsInfo:
        return "Renames the world's folder.\n\xC2\xA7\x37" "A opens the keyboard.";
    case kNewName:
        return "The folder the world is written to.\n\xC2\xA7\x37" "A opens the keyboard.";
    case kNewSeed:
        return "The number the world is generated from.\n\xC2\xA7\x37"
               "A types one; left and right roll one.\n\xC2\xA7\x37"
               "A word is hashed, as a1.1.2 hashes it.";
    case kNewGamemode:
        return "Survival is a1.1.2's own way to play.\n\xC2\xA7\x37"
               "Creative: Y opens the palette, double-tap B to fly.\n\xC2\xA7\x37"
               "Spectator flies through the world and cannot be hurt.";
    case kNewDifficulty:
    case kWsDifficulty:
        return "How hard the world is.\n\xC2\xA7\x37"
               "Peaceful removes monsters; it also scales damage.";
    case kNewSnow:
        return "a1.1.2 rolls one world in four snow-covered.\n\xC2\xA7\x37"
               "Roll leaves it to the seed.";
    case kNewFormat:
        return "How chunks are stored.\n\xC2\xA7\x37"
               "Folder: one file per chunk, like the original.\n\xC2\xA7\x37"
               "Packed: region files, far fewer files on the card.\n\xC2\xA7\x37"
               "Either can be converted later in Extra Settings.";
    case kWsConvert:
        return "Rewrites the world in the other shape,\nlosing nothing. The original is kept until\n"
               "the copy is checked.";
    case kWsGamemode:
        return "How this world is played.\n\xC2\xA7\x37"
               "In Creative, Y opens the palette and a\n\xC2\xA7\x37"
               "double-tapped B takes off.";
    case kWsDelete:
        return "Removes the world and everything in it.";
    case kWsExtra:
    case kNewExtra:
        return "Fixes and choices a1.1.2 never offered.";
    case kExOre:
        return "Ore veins generate as often in the negative\nquadrants as in the positive one.";
    case kExBedrock:
        return "Lays bedrock at y = 0 whatever the roll said,\nso the world has no holes to fall "
               "through.";
    case kExFence:
        return "Fences connect the way later versions make them.";
    case kExBridge:
        return "Place blocks in the air at your feet to bridge\nlike Bedrock Edition, without sneaking to the edge.";
    case kExSlab:
        return "Slabs can go on the top half of a block and\nmerge into a double slab like later versions.";
    case kExPack:
    case kExPanorama:
        return "Comes with texture packs.";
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
    default:
        return "";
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
    const settings::WorldSettings* world = target();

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
        return creating_ ? grey + "Nothing is generated yet, so this is the whole world either way."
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
        return !accountHandle_.empty()
                   ? "Takes this console off the account.\n" + grey
                         + "It keeps playing under its own name. You can link it again."
               : online_ != nullptr && !online_->client().linkCode().empty()
                   ? "Type this code into the website:\n" + white
                         + "Settings -> Link a console\n" + grey
                         + "It lasts some minutes and works once."
                   : "Asks the server for a code to type into the website, which puts this "
                     "console on your account.\n"
                         + grey + "Register there first.";

    // ---- Create World --------------------------------------------------------
    case kNewName:
        return white + newWorld_.name + "\n" + grey
               + "The folder this world gets on the card, and what the world list shows.\n" + grey
               + "Press A to type one.";
    case kNewSeed:
        return (newWorld_.seedChosen
                    ? white + std::to_string(newWorld_.seed) + "\n" + grey
                          + "The same seed makes the same world.\n"
                    : "Random.\n" + grey
                          + "One is drawn from the clock when the world is made, which is what "
                            "a1.1.2 does every time -- it never asks.\n")
               + grey + "Press A to type one; left and right roll one.";
    case kNewGamemode:
        return gamemode(newWorld_.gamemode);
    case kNewDifficulty:
        return difficulty(newWorld_.difficulty);
    case kNewFormat:
        return (newWorld_.format == world::WorldFormat::Packed
                    ? "Packed for this console.\n" + grey
                          + "One file per region instead of one per chunk, which is what suits an "
                            "SD card.\n"
                          + grey + "A PC cannot open it.\n"
                    : "Standard Minecraft save.\n" + grey
                          + "A level.dat and the base36 chunk folders, so it opens on a PC.\n"
                          + grey + "Slower on this hardware.\n")
               + grey + "Either can be converted afterwards.";
    case kNewSnow:
        return newWorld_.snow == NewWorld::Snow::Roll
                   ? "Roll for it -- one chance in four.\n" + grey
                         + "Which is what a1.1.2 does: it flips this once when a world is made and "
                           "never again."
               : newWorld_.snow == NewWorld::Snow::Yes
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
        return chosenFormat_ == world::WorldFormat::Packed
                   ? "Packed for this console.\n" + grey + "A PC cannot open it.\n" + grey
                         + "Press A to unpack it."
                   : "Standard Minecraft save.\n" + grey + "Opens on a PC.\n" + grey
                         + "Press A to pack it for this console.";
    case kWsExtra:
        return "Some extra options that might not be fully vanilla or increase/decrease parity "
               "with \"vanilla\".\n"
               + grey + "Applies only to this world.";
    case kWsExport:
        return "Sends a copy of this world to another console, through AlphaComputer, with a code "
               "to pass on.\n"
               + grey + "This world is only read: the copy is the one that moves.";
    case kWsDelete:
        return "Deletes this world.\n" + red + "This cannot be undone.";
    case kWsBack:
        return editingLive_ ? "Return to the game menu." : "Return to the world list.";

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
    case kExBack:
        return creating_ ? "Return to Create World." : "Return to World Settings.";

    // ---- Multiplayer ---------------------------------------------------------
    case kNetLocal:
        return "The Switch's own wireless.\n" + grey
               + "Both consoles have to be in the same room. No access point or internet is "
                 "needed.\n\n"
               + (netHosting_ ? "Pick one of your worlds next. Others find it by pressing Join."
                              : "Looks for consoles that are hosting and lists them.");
    case kNetInternet:
        return "Through the server in your Profile.\n" + grey
               + "Both consoles need a working internet connection.\n\n"
               + (netHosting_ ? "You get a join code to give to the others. The world stays on this "
                                "console."
                              : "Type the join code shown on the host's console.");
    case kSrvName:
        return "What the server is called in your list.\n" + grey
               + "Only you see it. Left empty, it is the address.";
    case kSrvAddress:
        return "The server's host name or IP address.\n" + grey
               + "Typing host:port fills in the port as well.\n\n" + grey
               + "It has to be an Alpha server, 0.2.1, with online-mode=false. You join as " + white
               + username() + grey + ".";
    case kSrvPort:
        return white + std::to_string(unsigned(editing_.port)) + "\n" + grey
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
    case kNewSeed:
    case kNewGamemode:
    case kNewDifficulty:
    case kNewFormat:
    case kNewSnow:
    case kWsDifficulty:
    case kWsGamemode:
    case kExOre:
    case kExBedrock:
    case kExFence:
    case kExSlab:
    case kExBridge:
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
        return true;
    default:
        return false;
    }
}

std::string Menu::editInitial() const
{
    switch (edit_) {
    case Edit::Name:
        return newWorld_.name;
    case Edit::RenameWorld:
        return selectedName_;
    case Edit::ServerName:
        return editing_.name;
    case Edit::ServerAddress:
        return editing_.address;
    case Edit::ServerPort:
        return std::to_string(unsigned(editing_.port));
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
    return newWorld_.seedChosen ? std::to_string(newWorld_.seed) : std::string();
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
        const std::string name = sanitizeWorldName(text);
        if (!name.empty()) {
            newWorld_.name = name;
        }
    } else if (edit_ == Edit::RenameWorld) {
        const std::string name = sanitizeWorldName(text);
        if (!name.empty() && name != selectedName_) {
            renameSelected(name);
        }
    } else if (edit_ == Edit::ImportWorldName) {
        const std::string name = sanitizeWorldName(text);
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
        i64 seed = 0;
        if (text.empty()) {
            newWorld_.seedChosen = false;
        } else if (seedFromText(text, &seed)) {
            newWorld_.seed = seed;
            newWorld_.seedChosen = true;
        }
    } else if (edit_ == Edit::ServerName) {
        if (!text.empty()) {
            editing_.name = text;
        }
    } else if (edit_ == Edit::ServerAddress) {
        // **An address pasted with its port still on it is taken apart here**,
        // because that is how one is written down -- a forum post says
        // `play.example.com:25566`, not two fields. The entry's own port is
        // the fallback, so typing a bare host does not reset a port the player
        // set on the row below.
        std::string host;
        u16 port = editing_.port;
        if (net::parseAddress(text, &host, &port, editing_.port)) {
            editing_.address = host;
            editing_.port = port;
        }
    } else if (edit_ == Edit::ServerPort) {
        net::parsePort(text, &editing_.port);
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
        std::string code;
        for (const char c : text) {
            // The alphabet the server issues, folded up: a player reading a
            // code off a screen types it however it looks to them.
            if ((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9')) {
                code.push_back(c);
            } else if (c >= 'a' && c <= 'z') {
                code.push_back(char(c - 'a' + 'A'));
            }
        }
        if (code.empty()) {
            onlineMessage_ = "That is not a join code.";
        } else {
            joinCode_ = code;
            hostWanted_ = false;
            open(Screen::Session);
        }
    } else if (edit_ == Edit::ServerUrl) {
        // Empty puts the row back on the server this build is built around
        // rather than leaving it pointing nowhere.
        const std::string url = text.empty() ? std::string(net::ac::kDefaultServerUrl) : text;
        net::ac::ServerAddress parsed;
        if (!net::ac::parseServerUrl(url, &parsed)) {
            onlineMessage_ = "That is not an address.";
        } else if (settings_ != nullptr) {
            settings_->serverUrl = url;
            saveSettings();
            // A different server is a different account and a different
            // identity binding, so what was cached about the last one goes.
            accountHandle_.clear();
            accountLabel_.clear();
            stopOnline();
            startOnline(false);
        }
    }
    edit_ = Edit::None;
}

// ---------------------------------------------------------------------------
// Multiplayer.

void Menu::refreshServers()
{
    servers_.clear();
    // An absent list is the ordinary first-run case, not an error.
    net::loadServerList(*fs_, net::kServerListPath, &servers_);
}

void Menu::commitServer()
{
    if (editing_.address.empty()) {
        return;
    }
    if (editing_.name.empty()) {
        editing_.name = editing_.address;
    }
    if (editingServer_ >= 0 && usize(editingServer_) < servers_.size()) {
        servers_[usize(editingServer_)] = editing_;
    } else {
        servers_.push_back(editing_);
    }
    editingServer_ = -1;
    if (!net::saveServerList(*fs_, net::kServerListPath, servers_)) {
        message_ = "The server list could not be written to the card.";
    }
}

void Menu::showMultiplayer()
{
    multiplayer_ = false;
    refreshServers();
    open(Screen::Multiplayer);
}

void Menu::showDisconnected(const std::string& title, const std::string& detail)
{
    disconnectTitle_ = title;
    disconnectDetail_ = detail;
    multiplayer_ = false;
    open(Screen::Disconnected);
}

// **Whose name this console plays under, and it is never typed.**
//
// The AlphaComputer display name wins whenever there is one: that is the name
// the server has decided, the name other consoles are shown, and the name a
// 3DS sees when the two play together. Before a login -- and for a Java server,
// which knows nothing about any of that -- it is the Wii U account's own name
// through `usernameFrom`, which is `cafe::loginName`.
//
// `loginName` opens the account service, which is an IPC round trip, so its
// answer is kept; it cannot change while the title runs, because there is no
// account switch inside a game.
std::string Menu::username() const
{
    if (online_ != nullptr && online_->ready() && !online_->client().displayName().empty()) {
        return net::usernameFrom(online_->client().displayName(), net::kMaxDisplayNameChars);
    }
    if (username_.empty()) {
        username_ = loginName();
    }
    return username_;
}

// What the lobby says it is doing. The login's own stages first -- there is no
// session to talk about until this console has one -- and then the session's.
std::string Menu::sessionStatusText() const
{
    if (sessionLocal_) {
        return localStatusText();
    }
    if (online_ == nullptr) {
        return "Not connected";
    }
    if (!online_->ready()) {
        return profileStatusText();
    }
    if (hostWanted_) {
        return online_->client().joinCode().empty() ? "Opening the session..."
                                                    : "Waiting for a player";
    }
    return sessionAsked_ ? "Joining..." : "Asking to join...";
}

// The punch, which is the part that either works or does not. `Connection`
// counts the peers it got through to and whether any of them needed the relay.
std::string Menu::sessionPeerText() const
{
    if (sessionLocal_) {
        return "Local wireless";
    }
    if (online_ == nullptr || !online_->ready()) {
        return "-";
    }
    if (online_->connection().connected()) {
        return online_->connection().relayed(1) ? "Connected (relayed)" : "Connected";
    }
    return online_->connection().punching() ? "Connecting..." : "Waiting";
}

// ---------------------------------------------------------------------------
// Import and Export over the internet.
//
// **One screen, one object, and the login under both.** The world goes
// through AlphaComputer's world-sharing port (core/net/world_share.hpp) on a
// worker (platform/switch/online_share.hpp); `transferStatusText` is what the
// `Transfer` screen's Status row reads off it. The login is `online_`, pumped
// by `pumpOnline` every frame, because the server keeps a shared world
// exactly as long as its owner's login.
// ---------------------------------------------------------------------------

std::string Menu::transferStatusText() const
{
    if (share_ == nullptr) {
        return "-";
    }
    if (shareLeaving_) {
        return share_->stage() == net::share::Stage::Shared ? "Withdrawing the world..."
                                                             : "Stopping...";
    }
    if (!shareError_.empty()) {
        return shareError_;
    }
    if (!share_->started()) {
        // **The server's own words when the login is what failed**, not the
        // bare "Failed" `profileStatusText` gives the Profile screen -- there
        // the reason is a line under the heading; here the Status row is the
        // only place for it to go.
        if (online_ != nullptr && online_->stage() == play::Online::Stage::Failed
            && !online_->message().empty()) {
            return online_->message();
        }
        return profileStatusText();
    }
    switch (share_->stage()) {
    case net::share::Stage::Connecting:
    case net::share::Stage::Asking:
        return share_->exporting() ? "Asking the server for a code..."
                                   : "Looking for that code...";
    case net::share::Stage::Sending:
        return "Uploading. They can start downloading now.";
    case net::share::Stage::Receiving:
        return "Downloading...";
    case net::share::Stage::Finishing:
        return share_->exporting() ? "Waiting for the server to confirm..."
                                   : "Checking the world...";
    case net::share::Stage::Shared:
        if (online_ != nullptr && share_->loginChanged(*online_)) {
            return "No longer shared: the connection to the server was lost.";
        }
        return "Shared. Keep this screen open while they download.";
    case net::share::Stage::Done:
        return "Imported.";
    case net::share::Stage::Stopped:
        return "No longer shared.";
    case net::share::Stage::Failed:
        return share_->error();
    }
    return std::string();
}

bool Menu::transferClosable() const
{
    return share_ == nullptr || share_->finished() || !shareError_.empty()
           || (online_ != nullptr && online_->stage() == play::Online::Stage::Failed);
}

std::string Menu::transferActionLabel() const
{
    if (share_ != nullptr && share_->stage() == net::share::Stage::Shared) {
        return "Withdraw";
    }
    return transferClosable() ? "Done" : "Cancel";
}

// **A live share ends on this and nothing presses it by accident**: it is one
// deliberate button, not the A a player presses without thinking, which would
// take the world away from whoever is half way through downloading it.
void Menu::handleTransferAction()
{
    if (share_ == nullptr) {
        open(Screen::Worlds);
        return;
    }
    if (share_->stage() == net::share::Stage::Shared) {
        if (online_ != nullptr) {
            share_->withdraw(*online_);
        }
        shareLeaving_ = true;
        return;
    }
    if (transferClosable()) {
        endOnlineShare();
        return;
    }
    share_->cancel();
    shareLeaving_ = true;
}

std::string Menu::takeChat()
{
    std::string text;
    text.swap(chat_);
    return text;
}

// ---------------------------------------------------------------------------
// AlphaComputer.

// **Built on the press that opens the Profile screen, and never before it.**
// A player who never touches this never constructs one, never opens a socket,
// never resolves a name and never waits for anything -- see the note at the top
// of online.hpp, and `feedback-singleplayer-never-waits`.
void Menu::startOnline(bool hosting)
{
    if (online_ == nullptr) {
        online_ = std::make_unique<play::Online>(onlinePlatform());
    }
    const std::string url = settings_ != nullptr && !settings_->serverUrl.empty()
                                ? settings_->serverUrl
                                : std::string(net::ac::kDefaultServerUrl);
    // **`hosting` decides how peers are numbered**, so it is given at `start`
    // rather than after: a host hands out node 2 upwards and a guest only ever
    // talks to node 1. `setHosting` covers the case where the login is already
    // up from the Multiplayer screen and Host is only now pressed.
    online_->start(url, hosting);
    online_->setHosting(hosting);
    onlineMessage_.clear();
}

// **The session ends with the screen that arranged it.** A host that walked
// away still has a directory entry to withdraw, so this is said even when
// nobody ever joined.
void Menu::leaveSession()
{
    // **The session above the link first.** Both of these put a Bye on the
    // wire for whoever is still there, and they have to do it while the link
    // is still up -- `closeSession` only withdraws the directory entry.
    if (host_ != nullptr) {
        host_->close("the host left the session");
        host_.reset();
    }
    if (guest_ != nullptr) {
        guest_->leave("left the session");
        guest_.reset();
    }
    if (online_ != nullptr && online_->ready() && sessionAsked_) {
        online_->client().closeSession();
    }
    sessionAsked_ = false;
    hostWanted_ = false;
    guestJoined_ = false;
    joinCode_.clear();
    // Last, because the two sessions above say goodbye over it.
    local_.reset();
    sessionLocal_ = false;
    sessionLive_ = false;
}

void Menu::endSession()
{
    sessionLive_ = false;
    leaveSession();
    stopOnline();
}

// **The host's Login has arrived, so there is a world to be in.** Until then a
// guest is connected and has nothing to draw. See `GuestPlay::ready`.
bool Menu::guestReady() const
{
    return guest_ != nullptr && guest_->ready();
}

void Menu::stopOnline()
{
    // **Not while a world is being played over it.** `HostPlay` and
    // `GuestPlay` borrow this link, and the world opens by leaving the lobby
    // screen -- so the screen change that starts the game would otherwise
    // destroy the socket the game is running on, which is a dangling pointer
    // in the first frame of `HostPlay::pump`.
    if (online_ == nullptr || sessionLive_) {
        return;
    }
    online_->stop();
    online_.reset();
    onlineMessage_.clear();
}

// ---------------------------------------------------------------------------
// A session over local wireless. See local_link.hpp.

void Menu::searchLocal()
{
    if (local_ == nullptr) {
        local_ = std::make_unique<LocalLink>(*radio_);
    }
    localAnswered_ = false;
    local_->search();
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
    hostWanted_ = false;
    sessionLocal_ = true;
    local_->join(index, username());
    open(Screen::Session);
}

std::string Menu::localStatusText() const
{
    if (local_ == nullptr || local_->state() == LocalLink::State::Failed) {
        return "Not connected";
    }
    if (hostWanted_) {
        if (host_ == nullptr) {
            return "Opening the session...";
        }
        return host_->guests() == 0 ? "Waiting for a player" : "Ready to start";
    }
    if (guest_ == nullptr || guest_->state() != net::link::GuestSession::State::Playing) {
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
    if (!arrangingSession(screen_) || !sessionLocal_) {
        return;
    }

    if (local_->state() == LocalLink::State::Failed) {
        // Said where the next try is: the list for a joiner, and the
        // question for a host, whose world is one more press away.
        const std::string why = local_->message();
        const Screen back = hostWanted_ ? Screen::NetMode : Screen::LocalJoin;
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
    if (hostWanted_ && host_ == nullptr) {
        net::link::GeneratorId world;
        world.version = net::link::generatorVersion();
        host_ = std::make_unique<play::HostPlay>();
        host_->openLobby(*local_, hostWorldName_, username(), world);
    }
    if (!hostWanted_ && guest_ == nullptr) {
        guest_ = std::make_unique<play::GuestPlay>();
        guest_->joinOnline(*local_, username());
        guestJoined_ = true;
    }
    if (host_ != nullptr) {
        host_->pumpLobby();
    }
    if (guest_ != nullptr) {
        guest_->pumpLobby();
        for (const std::string& line : guest_->lines()) {
            message_ = line;
        }
        guest_->clearLines();
        if (guest_->finished()) {
            const std::string why = guest_->reason();
            leaveSession();
            showDisconnected("Session ended", why);
        }
    }
}

void Menu::pumpOnline(u32 nowMs)
{
    pumpLocal(nowMs);
    // **The last paired console has gone and the Wi-Fi is on its way back**, and
    // the screen that is up would have had a login.
    if (radioWasHeld_ && !padsHoldRadio() && wantsLogin(screen_) && online_ == nullptr) {
        message_.clear();
        startOnline(screen_ == Screen::Session && hostWanted_);
    }
    radioWasHeld_ = padsHoldRadio();
    if (online_ == nullptr) {
        return;
    }
    online_->pump(nowMs);
    for (net::ac::Event event = online_->takeEvent(); event != net::ac::Event::None;
         event = online_->takeEvent()) {
        switch (event) {
        case net::ac::Event::LinkCodeIssued:
            onlineMessage_ = "Type this code on the website.";
            break;
        case net::ac::Event::LoggedIn:
        case net::ac::Event::Unlinked:
            onlineMessage_.clear();
            break;
        case net::ac::Event::Refused:
            onlineMessage_ = online_->message();
            break;
        default:
            break;
        }
    }
    // **The session is asked for once, and only once the server has said
    // hello.** Neither a host's code nor a guest's introduction can be
    // requested before the login is `Ready`, so the press parks the intent and
    // this is where it is acted on.
    const bool arranging = arrangingSession(screen_) && !sessionLocal_;
    if (arranging && online_->ready() && !sessionAsked_) {
        if (hostWanted_) {
            online_->client().hostSession(hostWorldName_, u8(net::link::kMaxGuests + 1),
                                          false);
        } else if (!joinCode_.empty()) {
            online_->client().joinByCode(joinCode_);
        }
        sessionAsked_ = true;
    }

    // **A host opens its lobby as soon as it is logged in, not when somebody
    // arrives.** The session has to exist before a guest can be welcomed into
    // it, and the world has to be startable while nobody is there yet -- a host
    // who had to wait for a guest would be waiting on a guest who is waiting
    // for a world. Whoever punches through later is welcomed into whatever is
    // running by then.
    if (arranging && hostWanted_ && online_->ready() && host_ == nullptr) {
        host_ = std::make_unique<play::HostPlay>();
        net::link::GeneratorId world;
        world.version = net::link::generatorVersion();
        // **A lobby, not a world.** The seed is not known until level.dat has
        // been read, so guests are welcomed and listed now and the Login that
        // carries the world follows when `Start World` opens it. See
        // `HostPlay::openLobby`.
        host_->openLobby(online_->link(), hostWorldName_, username(), world);
    }

    // **A guest waits for the punch**, because its Hello has to go to a peer
    // and there is no peer until the two consoles have found each other.
    // Above that line sits the session every 3DAlpha console speaks, which is
    // what makes this crossplay rather than a second protocol.
    if (arranging && !hostWanted_ && guest_ == nullptr && online_->connection().connected()) {
        guest_ = std::make_unique<play::GuestPlay>();
        guest_->joinOnline(online_->link(), username());
        guestJoined_ = true;
    }
    if (host_ != nullptr && !sessionLocal_) {
        host_->pumpLobby();
    }
    if (guest_ != nullptr && !sessionLocal_) {
        guest_->pumpLobby();
        for (const std::string& line : guest_->lines()) {
            onlineMessage_ = line;
        }
        guest_->clearLines();
        // Turned away, kicked, or the host left: said on its own screen, as a
        // local session's end is. That lets the login go, so nothing below
        // may run.
        if (guest_->finished()) {
            const std::string why = guest_->reason();
            leaveSession();
            showDisconnected("Session ended", why);
            return;
        }
    }

    // **Remembered here rather than read from the client every frame**, so the
    // Options row still says who this console is once the socket has been let
    // go. A `Linked` or an `Unlinked` changes it; nothing else does.
    if (online_->ready()) {
        accountHandle_ = online_->client().accountHandle();
        accountLabel_ = online_->client().displayName();
    }

    pumpOnlineShare();
}

void Menu::startOnlineExport()
{
    if (selectedDir_.empty()) {
        return;
    }
    // **Stopped for the reason a delete would stop it.** The card serves one
    // reader faster than three, and the upload is the one that matters.
    quiescePreview(selectedDir_);

    share_ = std::make_unique<play::OnlineShare>(*fs_);
    share_->exportWorld(selectedDir_, selectedName_);
    shareLeaving_ = false;
    shareError_.clear();
    // `open` starts the login: `Screen::Transfer` is one of the screens the
    // gate at the top of it covers. See `feedback-singleplayer-never-waits`.
    open(Screen::Transfer);
}

void Menu::startOnlineImport()
{
    for (const world::WorldEntry& entry : worlds_) {
        if (entry.name == importName_) {
            message_ = "A world called \"" + importName_ + "\" is already on the card.";
            return;
        }
    }
    std::string code;
    if (!net::share::cleanCode(importCode_, &code)) {
        message_ = "That is not a world code: six letters and numbers.";
        return;
    }
    importCode_ = code;

    share_ = std::make_unique<play::OnlineShare>(*fs_);
    share_->importWorld(savesDir_, importName_, code);
    shareLeaving_ = false;
    shareError_.clear();
    open(Screen::Transfer);
}

void Menu::pumpOnlineShare()
{
    if (share_ == nullptr) {
        return;
    }
    share_->pump();

    // The job starts on the frame the login lands, and not before: the token
    // it proves itself with is the login's.
    if (!share_->started() && !shareLeaving_ && shareError_.empty() && online_ != nullptr
        && online_->ready()) {
        share_->start(*online_, &shareError_);
    }

    // **Leaving waits for the worker**, a tenth of a second for a cancel and a
    // round trip for a withdrawal, with "Stopping" on screen meanwhile.
    if (shareLeaving_ && !share_->busy()) {
        endOnlineShare();
    }
}

void Menu::endOnlineShare()
{
    const bool exporting = share_ != nullptr && share_->exporting();
    const bool imported =
        share_ != nullptr && !exporting && share_->stage() == net::share::Stage::Done;
    // Nothing is running by now -- `pumpOnlineShare` waited -- so this does
    // not block. The login goes with it: nothing else on the way back uses it.
    share_.reset();
    shareLeaving_ = false;
    shareError_.clear();
    stopOnline();

    if (imported) {
        open(Screen::Worlds);
        return;
    }
    // A failed import goes back to the question, with the name and code still
    // typed, so a mistyped code is one press away from a second try.
    open(exporting ? Screen::WorldSettings : Screen::ImportWorld);
}

std::string Menu::profileStatusText() const
{
    if (online_ == nullptr) {
        return "Not connected";
    }
    switch (online_->stage()) {
    case play::Online::Stage::Off:
        return "Not connected";
    case play::Online::Stage::Resolving:
        return "Looking up...";
    case play::Online::Stage::WaitingForAddress:
        return "Waiting for the network...";
    case play::Online::Stage::Connecting:
        return "Connecting...";
    case play::Online::Stage::Ready:
        return "Connected";
    case play::Online::Stage::Failed:
        return "Failed";
    }
    return "Not connected";
}

std::string Menu::profileAccountText() const
{
    if (accountHandle_.empty()) {
        return "Not linked";
    }
    return accountLabel_.empty() ? accountHandle_ : accountLabel_;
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

    case kWorldCreate: {
        creating_ = true;
        newWorld_ = NewWorld{};
        // The first World<n> the card does not have, which is what a1.1.2's
        // fixed slots amount to and what 3DAlpha's Create World starts from.
        for (int n = 1;; ++n) {
            std::string name = "World" + std::to_string(n);
            bool taken = false;
            for (const world::WorldEntry& entry : worlds_) {
                taken = taken || entry.name == name;
            }
            if (!taken) {
                newWorld_.name = name;
                break;
            }
        }
        open(Screen::CreateWorld);
        return MenuResult::None;
    }

    case kWorldImport: {
        // The first World<n> the card does not have, the same as Create
        // World: the name the other console used is one this card may well
        // already have.
        for (int n = 1;; ++n) {
            std::string name = "World" + std::to_string(n);
            bool taken = false;
            for (const world::WorldEntry& entry : worlds_) {
                taken = taken || entry.name == name;
            }
            if (!taken) {
                importName_ = name;
                break;
            }
        }
        importCode_.clear();
        open(Screen::ImportWorld);
        return MenuResult::None;
    }

    case kWsInfo:
        edit_ = Edit::RenameWorld;
        return MenuResult::EditText;
    case kNewName:
        edit_ = Edit::Name;
        return MenuResult::EditText;
    case kNewSeed:
        if (step != 0) {
            // Left and right roll one rather than asking for it, which is the
            // quick way to get a world that is not the last one.
            JavaRandom random(i64(worlds_.size()) * 2654435761LL + newWorld_.seed + 1);
            newWorld_.seed = random.nextLong();
            newWorld_.seedChosen = true;
            return MenuResult::None;
        }
        edit_ = Edit::Seed;
        return MenuResult::EditText;
    case kNewGamemode:
        // **All three, in the enum's own order**, which is also the order they
        // take things away in: Spectator has no body, Survival is a1.1.2's, and
        // Creative is Survival with the costs off. `settings::Gamemode` has
        // three values and this row now offers exactly those, so a fourth would
        // arrive here without this line needing to know its name.
        newWorld_.gamemode = settings::Gamemode((int(newWorld_.gamemode) + forward + 3) % 3);
        return MenuResult::None;
    case kNewDifficulty:
        newWorld_.difficulty = settings::Difficulty((int(newWorld_.difficulty) + forward + 4) % 4);
        return MenuResult::None;
    case kNewFormat:
        newWorld_.format = newWorld_.format == world::WorldFormat::Packed
                               ? world::WorldFormat::Folder
                               : world::WorldFormat::Packed;
        return MenuResult::None;
    case kNewSnow:
        newWorld_.snow = NewWorld::Snow((int(newWorld_.snow) + forward + 3) % 3);
        return MenuResult::None;
    case kNewExtra:
        extrasBack_ = Screen::CreateWorld;
        open(Screen::ExtraSettings);
        return MenuResult::None;
    case kNewCreate:
        chosenName_ = newWorld_.name;
        chosenPath_ = world::worldPath(savesDir_, newWorld_.name);
        return MenuResult::PlayWorld;
    case kNewBack:
        creating_ = false;
        open(Screen::Worlds);
        return MenuResult::None;

    case kWsGamemode:
        if (settings::WorldSettings* world = target()) {
            // The same three, and changeable from inside the world: this row is
            // on the pause menu too, and `App::applyWorldRules` is what carries
            // the answer into the game without leaving it.
            world->gamemode = settings::Gamemode((int(world->gamemode) + forward + 3) % 3);
            saveWorld();
            return MenuResult::SettingsChanged;
        }
        return MenuResult::None;
    case kWsDifficulty:
        if (settings::WorldSettings* world = target()) {
            world->difficulty = settings::Difficulty((int(world->difficulty) + forward + 4) % 4);
            saveWorld();
            return MenuResult::SettingsChanged;
        }
        return MenuResult::None;
    case kWsDelete:
        open(Screen::ConfirmDelete);
        return MenuResult::None;
    case kWsExtra:
        extrasBack_ = Screen::WorldSettings;
        open(Screen::ExtraSettings);
        return MenuResult::None;
    case kWsExport:
        startOnlineExport();
        return MenuResult::None;
    case kWsBack:
        open(editingLive_ ? Screen::Pause : Screen::Worlds);
        return MenuResult::None;

    case kExOre:
    case kExBedrock:
    case kExFence:
    case kExSlab:
    case kExBridge: {
        settings::WorldSettings* w = target();
        if (w == nullptr) {
            return MenuResult::None;
        }
        bool* flag = id == kExOre       ? &w->fixOreGeneration
                     : id == kExBedrock ? &w->fixBedrockHole
                     : id == kExFence   ? &w->improvedFencePlacement
                     : id == kExSlab    ? &w->improvedSlabPlacement
                                        : &w->bedrockBridging;
        *flag = !*flag;
        if (!creating_) {
            saveWorld();
            return MenuResult::SettingsChanged;
        }
        return MenuResult::None;
    }
    case kExBack:
        open(extrasBack_);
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
        settings_->musicVolume = clampPercent(
            (settings_->musicVolume < 0 ? 100 : settings_->musicVolume) + forward * 10);
        saveSettings();
        return MenuResult::SettingsChanged;
    case kOptSound:
        settings_->soundVolume = clampPercent(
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

    case kConfirmYes:
        // **Nothing may be reading it while it goes.** The preview worker holds
        // a world open for as long as it takes to read 576 chunks, and this is
        // a button press that is about to block on the card anyway.
        forgetPreview(chosenPath_);
        sizeScan_.cancel();
        world::deleteWorld(*fs_, chosenPath_);
        open(Screen::Worlds);
        return MenuResult::None;
    case kConfirmNo:
        open(Screen::WorldSettings);
        return MenuResult::None;

    case kWsConvert:
        beginConvert();
        return MenuResult::None;
    case kConvertYes:
        return MenuResult::ConvertWorld;
    case kConvertNo:
        open(Screen::WorldSettings);
        return MenuResult::None;

    case kMpHost:
    case kMpJoin:
        netHosting_ = id == kMpHost;
        open(Screen::NetMode);
        return MenuResult::None;
    case kNetLocal:
    case kNetInternet:
        sessionLocal_ = id == kNetLocal;
        if (netHosting_) {
            // **A world before a session.** The code the lobby hands out names
            // the world it is for, and so does a local session's beacon, so the
            // world has to be chosen first -- and it cannot be opened straight
            // from the pick, because by then there is nowhere left to show the
            // player that code. 3DAlpha's `pickingHost_`.
            pickingHost_ = true;
            open(Screen::Worlds);
            if (worlds_.empty()) {
                message_ = "Make a world in Singleplayer first, then host it.";
            }
            return MenuResult::None;
        }
        if (sessionLocal_) {
            open(Screen::LocalJoin);
            return MenuResult::None;
        }
        message_.clear();
        startOnline(false);
        edit_ = Edit::JoinCode;
        return MenuResult::EditText;
    case kNetBack:
        open(Screen::Multiplayer);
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
        editingServer_ = -1;
        editing_ = net::ServerEntry{};
        editing_.name = "Server";
        open(Screen::EditServer);
        return MenuResult::None;
    case kMpBack:
        open(Screen::Title);
        return MenuResult::None;

    case kSrvName:
        edit_ = Edit::ServerName;
        return MenuResult::EditText;
    case kSrvAddress:
        edit_ = Edit::ServerAddress;
        return MenuResult::EditText;
    case kSrvPort:
        if (step != 0) {
            const int next = int(editing_.port) + forward;
            editing_.port = u16(next < 1 ? 1 : (next > 65535 ? 65535 : next));
            return MenuResult::None;
        }
        edit_ = Edit::ServerPort;
        return MenuResult::EditText;
    case kSrvDone:
        commitServer();
        open(Screen::Multiplayer);
        return MenuResult::None;
    case kSrvDelete:
        if (editingServer_ >= 0 && usize(editingServer_) < servers_.size()) {
            servers_.erase(servers_.begin() + editingServer_);
            net::saveServerList(*fs_, net::kServerListPath, servers_);
        }
        editingServer_ = -1;
        open(Screen::Multiplayer);
        return MenuResult::None;
    case kSrvBack:
        open(Screen::Multiplayer);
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
        startOnlineImport();
        return MenuResult::None;
    case kImpBack:
        open(Screen::Worlds);
        return MenuResult::None;

    case kXferAction:
        handleTransferAction();
        return MenuResult::None;

    case kProfServer:
        edit_ = Edit::ServerUrl;
        return MenuResult::EditText;
    case kProfLink:
        if (online_ == nullptr || !online_->ready()) {
            onlineMessage_ = online_ != nullptr && !online_->message().empty()
                                 ? online_->message()
                                 : std::string("Not connected to the server yet.");
            break;
        }
        if (accountHandle_.empty()) {
            online_->client().requestLinkCode();
            onlineMessage_ = "Asking for a code...";
        } else {
            online_->client().unlink();
            onlineMessage_ = "Unlinking...";
        }
        break;
    case kProfBack:
        // **The socket closes with the screen.** Nothing else in the menu wants
        // it, and a console holding a login open behind a single-player game is
        // sending a keep-alive every ten seconds for nobody.
        stopOnline();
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
        editingLive_ = true;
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
        if (host_ != nullptr) {
            host_->kick(u8(id - kPlyFirst));
            cursor_ = kPlyBack;  // the row is about to go
        }
        return MenuResult::None;
    }
    if (screen_ == Screen::LocalJoin) {
        if (id >= kLocFirst && id < kLocFirst + kMaxLocalRows && local_ != nullptr) {
            joinLocal(id - kLocFirst);
        }
        return MenuResult::None;
    }
    if (id >= kMpFirst) {
        const usize index = usize(id - kMpFirst);
        if (index < servers_.size()) {
            joinName_ = servers_[index].name;
            joinHost_ = servers_[index].address;
            joinPort_ = servers_[index].port;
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
    if (id >= kWorldFirst && id < kPackDevArt) {
        const usize index = usize(id - kWorldFirst);
        if (index < worlds_.size()) {
            creating_ = false;
            chosenName_ = worlds_[index].name;
            chosenPath_ = worlds_[index].path;
            if (gui::versionChange(worlds_[index].savedIn) != gui::VersionChange::None) {
                showVersionWarning(worlds_[index]);
                return MenuResult::None;
            }
            return openChosen();
        }
    }
    return MenuResult::None;
}

MenuResult Menu::openChosen()
{
    // **Hosting: the lobby, not the world.** See `pickingHost_`.
    if (pickingHost_) {
        pickingHost_ = false;
        hostWorldPath_ = chosenPath_;
        hostWorldName_ = chosenName_;
        hostWanted_ = true;
        open(Screen::Session);
        if (sessionLocal_) {
            local_ = std::make_unique<LocalLink>(*radio_);
            local_->host(hostWorldName_, username());
        }
        return MenuResult::None;
    }
    return MenuResult::PlayWorld;
}

void Menu::layoutRows(const std::vector<Row>& list, int width, int height, int* top, int* pitch,
                      int* gap, int* first, int* visible) const
{
    const bool buttons = shown() == Screen::Title || shown() == Screen::Pause
                         || shown() == Screen::GameOver || shown() == Screen::ConfirmDelete
                         || shown() == Screen::DeleteProfile
                         || shown() == Screen::ConfirmConvert || shown() == Screen::Info
                         || shown() == Screen::Disconnected || shown() == Screen::NetMode;
    *pitch = buttons ? kMenuButtonHeight + 6 : kRowPitch;
    *gap = shown() == Screen::NetMode ? kNetCaptionRoom : buttons ? 0 : kGroupGap;
    // 3DAlpha's own tops: the title's buttons at 100 and the pause menu's at
    // 80, both absolute on its 240-high screen; the two small screens centre.
    // **The disconnect screen's button sits at the foot** rather than in the
    // middle, because the middle is where the server's reason is written and a
    // long one would run under it.
    *top = shown() == Screen::Title        ? 100
           : shown() == Screen::Pause      ? (tightPause(height, int(list.size())) ? 40 : 80)
           : shown() == Screen::NetMode    ? 64
           : shown() == Screen::GameOver
               ? std::max(kGameOverRowsTop, height / 2 - int(list.size()) * *pitch / 2)
           : shown() == Screen::Disconnected ? height - 56
           : buttons                       ? height / 2 - int(list.size()) * *pitch / 2
                                           : kRowsTop;
    (void)width;
    // How many rows fit under the heading, and where the window starts.
    const int room = height - *top - 12;
    // **Counted from the row the window starts at**, not from the top of the
    // list: the groups' gaps and the paired lines differ from one stretch of
    // the list to the next, so the number of rows that fit does too. Counting
    // from the top let a scrolled window believe in rows that were drawn off
    // the bottom of the screen.
    const int total = int(list.size());
    const auto fitsFrom = [&](int from) {
        int fits = 0, used = 0;
        for (int i = from; i < total; ++i) {
            // **A right half costs no line of its own**: it sits beside the
            // left half that has already been counted. It still counts as a
            // row here, so that `first` and `visible` stay indices into `list`.
            const bool rightHalf = i > 0 && list[usize(i - 1)].half;
            if (!rightHalf) {
                used += *pitch + (i > from && list[usize(i)].group != list[usize(i - 1)].group
                                      ? *gap : 0);
            }
            if (used > room) {
                break;
            }
            ++fits;
        }
        return fits < 1 ? 1 : fits;
    };
    int start = shownScroll() < 0 ? 0 : (shownScroll() > total - 1 ? total - 1 : shownScroll());
    if (start < 0) {
        start = 0;
    }
    // Never leave blank room under the last row while rows are hidden above.
    if (start + fitsFrom(start) >= total) {
        while (start > 0 && start - 1 + fitsFrom(start - 1) >= total) {
            --start;
        }
    }
    // A window does not open on the right half of a pair.
    if (start > 0 && list[usize(start - 1)].half) {
        --start;
    }
    *visible = fitsFrom(start);
    *first = start;
}

int Menu::rowAt(int x, int y, const std::vector<Row>& list, int width, int height) const
{
    int top = 0, pitch = 0, gap = 0, first = 0, visible = 0;
    layoutRows(list, width, height, &top, &pitch, &gap, &first, &visible);
    int cursorY = top;
    for (int k = 0; k < visible && first + k < int(list.size()); ++k) {
        const int i = first + k;
        if (i > 0 && list[usize(i - 1)].half) {
            continue;  // drawn beside the row before it, which owns the line
        }
        if (k > 0 && list[i].group != list[i - 1].group) {
            cursorY += gap;
        }
        if (y >= cursorY && y < cursorY + pitch - 4) {
            // A paired line is split down the middle of the screen, which is
            // also the gap between the two buttons.
            if (list[usize(i)].half && i + 1 < int(list.size())) {
                return x < width / 2 ? list[usize(i)].id : list[usize(i + 1)].id;
            }
            return list[i].id;
        }
        cursorY += pitch;
    }
    return -1;
}

int Menu::cursorIndex(const std::vector<Row>& list) const
{
    for (usize i = 0; i < list.size(); ++i) {
        if (list[i].id == shownCursor()) {
            return int(i);
        }
    }
    return -1;
}

void Menu::moveCursor(int delta, const std::vector<Row>& list)
{
    playMoveClick();
    int index = 0;
    for (usize i = 0; i < list.size(); ++i) {
        index = list[i].id == shownCursor() ? int(i) : index;
    }
    for (int step = 0; step < int(list.size()); ++step) {
        index += delta;
        if (index < 0 || index >= int(list.size())) {
            return;  // no wrap, as the 3DS build does not wrap
        }
        // **Up and down move by line, not by row.** Landing on a right half
        // from above or below would make the pair behave like two list rows,
        // which is the arrangement it exists to avoid; left and right are what
        // move between the halves. So a right half is stepped past to the row
        // that owns the next line -- or, going up, to its own left half.
        if (index > 0 && list[usize(index - 1)].half) {
            index += delta < 0 ? -1 : 1;
            if (index < 0 || index >= int(list.size())) {
                return;
            }
        }
        if (list[usize(index)].enabled) {
            shownCursor() = list[usize(index)].id;
            // Keep the cursor in the window.
            int top = 0, pitch = 0, gap = 0, first = 0, visible = 0;
            layoutRows(list, listWidth_, listHeight_, &top, &pitch, &gap, &first, &visible);
            if (index < first) {
                shownScroll() = index;
            } else if (index >= first + visible) {
                shownScroll() = index - visible + 1;
                // The window's size depends on where it starts, so step on
                // until the row really is inside it.
                for (int guard = 0; guard < int(list.size()); ++guard) {
                    layoutRows(list, listWidth_, listHeight_, &top, &pitch, &gap, &first,
                               &visible);
                    if (index < first + visible) {
                        break;
                    }
                    ++shownScroll();
                }
            }
            return;
        }
    }
}

MenuResult Menu::update(const MenuInput& input, int scale, int w, int h, int originX,
                        int originY)
{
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
        if (index < worlds_.size()) {
            editingLive_ = false;
            creating_ = false;
            selectedName_ = worlds_[index].name;
            selectedDir_ = worlds_[index].path;
            chosenName_ = selectedName_;
            chosenPath_ = selectedDir_;
            chosenFormat_ = worlds_[index].format;
            selected_ = settings::WorldSettings{};
            settings::loadWorldSettings(*fs_, selectedDir_, &selected_);
            open(Screen::WorldSettings);
            return MenuResult::None;
        }
    }

    // X on a server row opens its own screen, as it does on a world row.
    if (input.settings && shown() == Screen::Multiplayer && shownCursor() >= kMpFirst) {
        const usize index = usize(shownCursor() - kMpFirst);
        if (index < servers_.size()) {
            editingServer_ = int(index);
            editing_ = servers_[index];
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
            if (row.id == shownCursor() && row.enabled && stepsValue(row.id)) {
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
            creating_ = false;
            open(Screen::Worlds);
            break;
        case Screen::WorldSettings:
            open(editingLive_ ? Screen::Pause : Screen::Worlds);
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
            stopOnline();
            open(Screen::Options);
            break;
        case Screen::LocalProfiles:
        case Screen::EditProfile:
        case Screen::DeleteProfile:
            backFromProfile();
            break;
        case Screen::NetMode:
            open(Screen::Multiplayer);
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
            open(Screen::Worlds);
            break;
        case Screen::Transfer:
            if (!shareLeaving_) {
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
            gui.quad(list, &sheets.background, GuiDraw::Blend::Alpha, x, y, tile, tile, 0, 0,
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
        gui.centredText(list, w / 2, 16, editingServer_ >= 0 ? "Edit Server" : "Add Server",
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
        // 3DAlpha's words, both of them.
        gui.centredText(list, w / 2, 16, netHosting_ ? "Host a Session" : "Join a Session", kInk);
        gui.centredText(list, w / 2, 44,
                        netHosting_ ? "Who should be able to reach this world?"
                                    : "Where should this console look?",
                        kInkDim);
        break;
    case Screen::LocalJoin:
        gui.centredText(list, w / 2, 16, "Join a Session", kInk);
        break;
    case Screen::Session:
        gui.centredText(list, w / 2, 16, hostWanted_ ? "Hosting" : "Joining", kInk);
        break;
    case Screen::SessionPlayers:
        gui.centredText(list, w / 2, 16, "Players", kInk);
        break;
    case Screen::ImportWorld:
        gui.centredText(list, w / 2, 16, "Import World", kInk);
        break;
    case Screen::Transfer:
        gui.centredText(list, w / 2, 16,
                        share_ != nullptr && share_->exporting() ? "Export World" : "Import World",
                        kInk);
        gui.centredText(list, w / 2, 30, "over the Internet", kInkDim);
        break;
    case Screen::Profile:
        gui.centredText(list, w / 2, 16, "Profile", kInk);
        break;
    case Screen::LocalProfiles:
    case Screen::EditProfile:
    case Screen::DeleteProfile:
        buildProfileText(gui, list);
        break;
    case Screen::ConfirmConvert: {
        const bool toPacked = convertTarget_ == world::WorldFormat::Packed;
        gui.centredText(list, w / 2, 16, "Convert World", kInk);
        gui.centredText(list, w / 2, 40, "'" + chosenName_ + "'", kInkDim);
        gui.centredText(list, w / 2, 56,
                        toPacked ? "Folder -> Packed region files" : "Packed -> Folder of chunk files",
                        kInk);
        char now[24] = {}, after[24] = {}, room[24] = {};
        formatBytes(convertEstimate_.sourceOnDisk, now, sizeof(now));
        formatBytes(convertEstimate_.targetOnDisk, after, sizeof(after));
        formatBytes(convertEstimate_.freeBytes, room, sizeof(room));
        gui.centredText(list, w / 2, 76, std::string("On the card now: ") + now, kInkDim);
        gui.centredText(list, w / 2, 88, std::string("After converting: ") + after, kInkDim);
        gui.centredText(list, w / 2, 100, std::string("Free: ") + room, kInkDim);
        gui.centredText(list, w / 2, 116,
                        std::to_string(convertEstimate_.chunks) + " chunks, "
                            + std::to_string(convertEstimate_.files) + " files",
                        kInkDim);
        gui.centredText(list, w / 2, h - 44, "Nothing is lost; the original stays until", kInkDim);
        gui.centredText(list, w / 2, h - 34, "the copy has been checked.", kInkDim);
        break;
    }
    case Screen::ConfirmDelete:
        gui.centredText(list, w / 2, 16, "Delete World", kInk);
        gui.centredText(list, w / 2, h / 2 - 40, "'" + chosenName_ + "' will be lost forever!",
                        kInkWarn);
        break;
    case Screen::Debug:
        gui.centredText(list, w / 2, 16, "Debug Menu", kInk);
        break;
    case Screen::DebugSpawn:
        gui.centredText(list, w / 2, 16, "Spawn Mob", kInk);
        break;
    case Screen::Pause: {
        std::vector<Row> buttons;
        rows(Screen::Pause, &buttons);
        const bool tight = tightPause(h, int(buttons.size()));
        gui.centredText(list, w / 2, tight ? 8 : 30, "Game menu", kInk);
        gui.clippedText(list, 40, tight ? 19 : 56, liveName_, w - 80, kInkDim);
        if (multiplayer_) {
            // **The code that got everyone here, still on screen.** Once the
            // lobby closes it is nowhere else, and a host who forgets it has no
            // way to invite another friend without leaving the world. The host
            // reads it from the rendezvous client; a guest typed it.
            std::string code = online_ != nullptr ? online_->client().joinCode() : std::string();
            if (code.empty()) {
                code = joinCode_;
            }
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
        gui.centredText(list, w / 2, 70, "Score: " + std::to_string(score_), kInk);
        break;
    case Screen::Info:
    case Screen::Loading:
    case Screen::Controllers:
    case Screen::VersionWarning:
        break;
    }

    if (shown() == Screen::Info) {
        // The licences, scrolled a line at a time.
        std::vector<std::string> lines;
        const int wrapWidth = w - 40;
        gui.wrap(std::string(kAppName) + " " + about::kVersion + "\n\n" + about::kDisclaimer + "\n\n"
                     + about::kLicence,
                 wrapWidth, &lines);
        for (const about::Credit& credit : about::credits()) {
            std::vector<std::string> block;
            gui.wrap(std::string("\xC2\xA7\x66") + credit.who + "\xC2\xA7\x37 -- " + credit.what
                         + (credit.licence != nullptr ? std::string(" (") + credit.licence + ")"
                                                      : std::string()),
                     wrapWidth, &block);
            lines.push_back("");
            for (std::string& line : block) {
                lines.push_back(std::move(line));
            }
        }
        // Scrolling stops with the last line at the foot of the page, not
        // once it has scrolled off the top into an empty screen.
        const int perPage = (h - 40) / 10;
        const int maxScroll = int(lines.size()) > perPage ? int(lines.size()) - perPage : 0;
        infoScrollMax_ = maxScroll;
        const int first = infoScroll_ > maxScroll ? maxScroll : infoScroll_;
        for (int i = 0; i < perPage && first + i < int(lines.size()); ++i) {
            gui.text(list, 20, 20 + i * 10, lines[usize(first + i)], kInk);
        }
        gui.centredText(list, w / 2, h - 12, "B: back", kInkDim);
        return;
    }

    // The Profile screen's own line -- the server's words for a refusal, or
    // this build's for a failure that never reached it -- where every other
    // screen's message goes.
    const bool onlineScreen = shown() == Screen::Profile || shown() == Screen::Multiplayer
                              || shown() == Screen::NetMode
                              || (arrangingSession(shown()) && !sessionLocal_);
    std::string note = onlineScreen && message_.empty() ? onlineMessage_ : message_;
    if (overlay_ != Overlay::None) {
        note.clear();  // said to the screen underneath
    }
    if (shown() == Screen::LocalJoin && note.empty() && local_ != nullptr) {
        // What the scan is doing, or what it came back with.
        if (local_->state() == LocalLink::State::Searching) {
            note = "Searching for sessions nearby...";
        } else if (local_->state() == LocalLink::State::Failed) {
            note = local_->message();
        } else if (local_->sessions().empty()) {
            note = "No sessions nearby. Ask them to press Host.";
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
        // same reason. The rows are untouched either way, so nothing moves
        // under the player.
        if (gui.textWidth(note) <= w - 40) {
            gui.centredText(list, w / 2, 26, note, kInkWarn);
        } else {
            std::vector<std::string> lines;
            gui.wrap(note, w, &lines);
            // Four lines is what the foot holds; a refusal longer than that
            // has said its piece by then, and the whole of it is in the log.
            constexpr int kMaxNoteLines = 4;
            const int shown = int(lines.size()) < kMaxNoteLines ? int(lines.size())
                                                                : kMaxNoteLines;
            const int top = h - 14 - (shown - 1) * 10;
            for (int i = 0; i < shown; ++i) {
                gui.centredText(list, w / 2, top + i * 10, lines[usize(i)], kInkWarn);
            }
        }
    }

    std::vector<Row> rowList;
    rows(shown(), &rowList);
    listWidth_ = w;
    listHeight_ = h;
    int top = 0, pitch = 0, gap = 0, first = 0, visible = 0;
    layoutRows(rowList, w, h, &top, &pitch, &gap, &first, &visible);

    const bool buttons = shown() == Screen::Title || shown() == Screen::Pause
                         || shown() == Screen::GameOver || shown() == Screen::ConfirmDelete
                         || shown() == Screen::DeleteProfile
                         || shown() == Screen::ConfirmConvert || shown() == Screen::NetMode;
    // The question's two halves carry a caption each, so they get the wider row.
    const int rowWidth = buttons && shown() != Screen::NetMode ? kButtonWidth : kSettingsWidth;
    const int rowHeight = buttons ? kMenuButtonHeight : kRowHeight;
    const int x = (w - rowWidth) / 2;

    // One button, at whatever width the line gives it. Pulled out of the loop so
    // a paired line can draw two.
    const auto drawRow = [&](const Row& row, int bx, int bw, int by) {
        drawMenuButton(gui, list, bx, by, bw, rowHeight, row.name, row.id == shownCursor(),
                       row.enabled);
    };

    int y = top;
    for (int k = 0; k < visible && first + k < int(rowList.size()); ++k) {
        const int i = first + k;
        const Row& row = rowList[usize(i)];
        if (i > 0 && rowList[usize(i - 1)].half) {
            continue;  // drawn already, beside the row that owns the line
        }
        if (k > 0 && row.group != rowList[usize(i - 1)].group) {
            // **The rule 3DAlpha draws between a session and a server list**,
            // and only there. Everything above it is two consoles meeting;
            // everything below is an address to go to. The gap before Back is
            // just a gap -- a second line there would be separating a button
            // from the list it belongs to. A bevelled pair, like its buttons.
            if (shown() == Screen::Multiplayer && row.group == 1) {
                gui.fill(list, x - 2, y + gap / 2 - 1, rowWidth + 4, 1, kBevelDark);
                gui.fill(list, x - 2, y + gap / 2, rowWidth + 4, 1, kBevelLight);
            }
            y += gap;
        }
        // **A paired line: two buttons with a gap between them**, splitting the
        // same width one row would have had.
        if (row.half && i + 1 < int(rowList.size())) {
            const bool question = shown() == Screen::NetMode;
            const int halfGap = question ? kNetHalfGap : 8;
            const int halfWidth = (rowWidth - halfGap) / 2;
            const int rightX = x + rowWidth - halfWidth;
            drawRow(row, x, halfWidth, y);
            drawRow(rowList[usize(i + 1)], rightX, halfWidth, y);
            if (question) {
                // The Multiplayer screen's rule, stood on end between the two
                // answers and what each one reaches.
                const int ruleHeight = pitch + gap - 8;
                gui.fill(list, w / 2 - 1, y - 2, 1, ruleHeight, kBevelDark);
                gui.fill(list, w / 2, y - 2, 1, ruleHeight, kBevelLight);
                const auto caption = [&](int bx, const char* text) {
                    std::vector<std::string> lines;
                    gui.wrap(text, halfWidth, &lines);
                    for (int n = 0; n < int(lines.size()) && n < kNetCaptionLines; ++n) {
                        gui.centredText(list, bx + halfWidth / 2, y + rowHeight + 7 + n * 10,
                                        lines[usize(n)], kInkDim);
                    }
                };
                caption(x, "another Switch in the same room");
                caption(rightX, "another console anywhere, through AlphaComputer");
            }
            y += pitch;
            continue;
        }
        drawButtonFace(gui, list, x, y, rowWidth, rowHeight, row.id == shownCursor(),
                       row.enabled);

        const u32 ink = buttonInk(row.id == shownCursor(), row.enabled);
        if (row.value.empty()) {
            gui.centredText(list, x + rowWidth / 2, y + (rowHeight - 8) / 2, row.name, ink);
        } else {
            // **The value is right-aligned and the name is clipped to what is
            // left of it.** A settings row is a short name and a short value,
            // which is what the fixed column 3DAlpha draws at was for; a pack
            // or skin row is a file name off a card, as long as FAT allows, and
            // that ran straight under "in use".
            const int textY = y + (rowHeight - 8) / 2;
            // The version dot takes the right end; the value moves left of it.
            const int markRoom = row.versionMark != 0 ? gui::kVersionDotSize + kDotGap : 0;
            const int valueRoom = rowWidth - kSettingsValueX - 10 - markRoom;
            const int valueWidth = std::min(gui.textWidth(row.value), valueRoom);
            const int valueX = x + rowWidth - 10 - markRoom - valueWidth;
            gui.clippedText(list, x + 10, textY, row.name, valueX - (x + 10) - 6, kInkDim);
            gui.clippedText(list, valueX, textY, row.value, valueWidth,
                            row.dimValue ? kInkDim : ink);
        }
        if (row.versionMark != 0) {
            drawVersionDot(gui, list, x + rowWidth - 10 - gui::kVersionDotSize,
                           y + (rowHeight - gui::kVersionDotSize) / 2,
                           row.versionMark);
        }
        y += pitch;
    }

    // Which way there is more list.
    if (first > 0) {
        gui.centredText(list, x + rowWidth + 12, top, "^", kInkDim);
    }
    if (first + visible < int(rowList.size())) {
        gui.centredText(list, x + rowWidth + 12, y - pitch, "v", kInkDim);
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
    if (preview_ == nullptr || !secondShown_ || overlay_ != Overlay::None || live_ != nullptr
        || inGameScreen()) {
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
        // core/texture/skin_list puts Default first, and it is the active
        // pack's own page rather than a file -- see `PreviewRow::isDefault`.
        out.reserve(skins_.size());
        for (const texture::SkinEntry& skin : skins_) {
            PreviewRow row;
            row.key = "skin:" + skin.key;
            row.path = skin.path;
            row.fromPack = skin.source == texture::SkinSource::Pack;
            row.isDefault = skin.source == texture::SkinSource::Default;
            out.push_back(std::move(row));
        }
        break;
    case Screen::TexturePacks: {
        // Dev Art first, as the button list has it: an empty path is what every
        // builder in core/texture reads as "the generated pack".
        PreviewRow devArt;
        devArt.key = "pack:";
        out.push_back(std::move(devArt));
        for (const texture::PackEntry& pack : packs_) {
            if (pack.builtIn) {
                continue;
            }
            PreviewRow row;
            row.key = "pack:" + pack.path;
            row.path = pack.path;
            out.push_back(std::move(row));
        }
        break;
    }
    case Screen::Worlds:
        // "+ Create New World" has no world behind it, and an empty key is what
        // the preview reads as a row that draws the bare table.
        out.emplace_back();
        for (const world::WorldEntry& world : worlds_) {
            PreviewRow row;
            row.key = world.path;
            row.path = world.path;
            out.push_back(std::move(row));
        }
        break;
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
        if (cursor_ >= kWorldFirst && usize(cursor_ - kWorldFirst) < worlds_.size()) {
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

// **What converting the chosen world would cost**, worked out before anything
// is written so the confirm screen can say it. The preview may be reading this
// very world; a conversion rewrites it.
void Menu::beginConvert()
{
    sizeScan_.cancel();
    forgetPreview(chosenPath_);
    convertTarget_ = chosenFormat_ == world::WorldFormat::Packed ? world::WorldFormat::Folder
                                                                 : world::WorldFormat::Packed;
    convertEstimate_ = world::format::ConvertEstimate();
    const world::format::ConvertResult result =
        world::format::estimateConversion(*fs_, chosenPath_, convertTarget_, &convertEstimate_);
    if (result != world::format::ConvertResult::Ok) {
        message_ = world::format::describeConvertResult(result);
        return;
    }
    open(Screen::ConfirmConvert);
}

void Menu::runConvert(ConvertFrame frame, void* context)
{
    struct Pump {
        ConvertFrame frame;
        void* context;

        static bool observe(void* self, const world::format::ConvertProgress& progress)
        {
            const Pump* pump = static_cast<const Pump*>(self);
            if (pump->frame != nullptr) {
                pump->frame(pump->context, progress.stage, progress.filesDone,
                            progress.filesTotal);
            }
            return true;
        }
    };
    Pump pump{frame, context};
    world::format::ConvertOptions options;
    options.context = &pump;
    options.observe = &Pump::observe;

    const world::format::ConvertResult result =
        world::format::convertWorld(*fs_, chosenPath_, convertTarget_, options);

    // Either way the card may have changed shape and size: re-read rather than
    // patch.
    refreshWorlds();
    chosenFormat_ = world::detectFormat(*fs_, chosenPath_);
    open(Screen::WorldSettings);
    message_ = result == world::format::ConvertResult::Ok
                   ? std::string("Converted.")
                   : std::string(world::format::describeConvertResult(result));
}

// Nothing may hold the world open, or be reading it, while its folder moves:
// the size scan and the preview both have its old path.
void Menu::renameSelected(const std::string& name)
{
    sizeScan_.cancel();
    forgetPreview(selectedDir_);
    switch (world::renameWorld(*fs_, savesDir_, name, &selectedDir_)) {
    case world::RenameResult::Renamed:
        selectedName_ = chosenName_ = name;
        chosenPath_ = selectedDir_;
        refreshWorlds();
        break;
    case world::RenameResult::Taken:
        message_ = "A world with that name exists.";
        break;
    case world::RenameResult::Failed:
        message_ = "Could not rename the world.";
        break;
    case world::RenameResult::Same:
        break;
    }
    sizeScan_.start(*fs_, selectedDir_);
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
        } else if (cursor_ >= kWorldFirst && usize(cursor_ - kWorldFirst) < worlds_.size()) {
            name = worlds_[usize(cursor_ - kWorldFirst)].name;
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
