#include "platform/switch/app.hpp"
#include "platform/switch/splash_defaults.hpp"
#include "core/texture/splash_text.hpp"

#include "core/audio/effect_preload.hpp"
#include "core/block/collision.hpp"
#include "core/diag/log.hpp"
#include "core/diag/section_timer.hpp"
#include "core/diag/self_check.hpp"
#include "core/entity/player_vitals.hpp"
#include "core/gui/gui_scale.hpp"
#include "core/gui/player_doll.hpp"
#include "core/item/use.hpp"
#include "core/play/debug_commands.hpp"
#include "core/settings/sensitivity.hpp"
#include "core/net/player_skin.hpp"
#include "core/texture/atlas_image.hpp"
#include "core/texture/tile_alpha.hpp"
#include "core/texture/background.hpp"
#include "core/texture/dev_art.hpp"
#include "core/render/player_model.hpp"
#include "core/texture/entity_skins.hpp"
#include "core/texture/font.hpp"
#include "core/texture/pack_list.hpp"
#include "core/texture/pack_share.hpp"
#include "core/texture/cloud_image.hpp"
#include "core/texture/shadow_image.hpp"
#include "core/texture/snow_image.hpp"
#include "core/texture/particle_sheet.hpp"
#include "core/texture/png.hpp"
#include "core/texture/skin_list.hpp"
#include "core/texture/water_overlay_image.hpp"
#include "core/tick/tick_world.hpp"
#include "core/util/java_random.hpp"
#include "core/world/chunk_cache.hpp"
#include "core/world/spawn_point.hpp"
#include "platform/switch/worker.hpp"
#include "version_slots.hpp"

#include "platform/switch/clock.hpp"
#include "platform/switch/controller_art.hpp"
#include "platform/switch/log.hpp"
#include "platform/switch/memory.hpp"
#include "platform/switch/mouse_cursor.hpp"
#include "platform/switch/user.hpp"

#include <switch.h>

#include <sys/stat.h>

#include <algorithm>
#include <cerrno>
#include <cinttypes>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace mc::nx {

namespace {

// Everything AlphaSwitch keeps that is not a player's own lives under one
// folder on the SD card: worlds, packs, skins, sounds and the log. A player's
// options and online key are in their own save -- see user.hpp.
const char* const kRoot = "sdmc:/alpha";

// a1.1.2's "NORMAL", and what an unset render distance plays as.
// The debug overlay's line pitch: an 8-pixel glyph and two of air.
constexpr int kDebugRowPitch = 10;

constexpr int kDefaultMeshDistance = 8;

// Under the Homebrew Menu's album launch the process is a library applet: its
// heap is a fraction of an application's, and the GL driver, the audio and the
// swapchain take their share from outside it. The plan therefore spends only
// part of what the heap reports, and the view starts, and tops out, nearer.
constexpr int kAppletDefaultDistance = 4;
constexpr int kAppletMaxDistance = 6;
constexpr usize kAppletHeapPercent = 60;

constexpr double kTickSeconds = 0.05;  // 20 ticks a second
// The screen of a console in the hand, which a paired one is played on.
constexpr int kPadWidth = PlayerView::kSecondWidth, kPadHeight = PlayerView::kSecondHeight;
constexpr int kMaxTicksPerFrame = 5;   // a hitch is slowness, not a jump

// **How many can play at once**: a split television has room for four, the
// console's own screen for two.
constexpr int kPlayersDocked = 4;
constexpr int kPlayersHandheld = 2;
// **How far an extra player sees**, one beside the first and more of them. Nobody sees
// further than Player 1 does. A guess, until there are numbers from a console.
constexpr int kSeatDistance = 8;
constexpr int kSeatDistanceOfMany = 6;
// How long somebody's controller may be gone before they are out of the world.
constexpr float kSeatLostSeconds = 30.0f;
// How long Player 1 may be without a controller before they are asked for one.
constexpr float kPlayerOneGrace = 1.0f;

// A held direction in a menu repeats after this long, then this often.
constexpr float kRepeatDelay = 0.35f;
constexpr float kRepeatInterval = 0.12f;

// **How long the Downloading Terrain screen waits for the one column the
// player is standing in**, once the server has placed them. Five seconds at
// 60 Hz, which is 3DAlpha's `kGroundGraceMs` in this loop's own units.
constexpr int kGroundGraceFrames = 300;

i32 chunkOf(double blocks)
{
    return i32(std::floor(blocks / 16.0));
}

void selfCheck()
{
    const i64 start = monotonicNanos();
    const diag::SelfCheckResult result = diag::runSelfCheck();
    logPrintf("self-check: %d/%d columns match the host (%" PRId64 " ms)",
              result.ran - result.failed, result.ran, (monotonicNanos() - start) / 1000000);
    if (result.firstFailure >= 0) {
        const diag::SelfCheckCase& c = diag::kSelfCheckCases[result.firstFailure];
        logPrintf("self-check: seed %" PRId64 " chunk %d,%d hashed %016" PRIx64
                     ", host pinned %016" PRIx64,
                     c.seed, c.chunkX, c.chunkZ, result.firstGot, c.hash);
    }
}

}  // namespace

MemoryPlan App::memoryPlan(usize reclaimable) const
{
    usize total = heapTotalBytes();
    usize free = heapFreeBytes() + reclaimable;
    if (isAppletMode()) {
        total = total / 100 * kAppletHeapPercent;
    }
    const MemoryPlan plan = planMemory(free > total ? total : free, total, meshDistance());
    livePlan_ = plan;
    logPrintf("memory: heap %u MB, %u MB free, distance %d -> meshes %u MB (x2), columns %u MB, "
              "cache %u+%u MB",
              unsigned(total >> 20), unsigned(free >> 20), meshDistance(),
              unsigned(plan.meshArenaBytes >> 20), unsigned(plan.columnBudgetBytes >> 20),
              unsigned(plan.cleanCacheBytes >> 20), unsigned(plan.dirtyCacheBytes >> 20));
    return plan;
}

// How far somebody on another console may see into the world that is open here,
// whatever this one's own render distance is.
int App::servedDistance() const
{
    return std::min(std::max(mc::servedDistance(livePlan_.servedColumns,
                                                net::link::kMaxGuests),
                             meshDistance()),
                    net::WorldServer::kMaxViewerDistance);
}

world::ChunkCache::Config App::cacheConfigFor(const MemoryPlan& plan)
{
    world::ChunkCache::Config config;
    config.cleanCapBytes = plan.cleanCacheBytes;
    config.dirtyCapBytes = plan.dirtyCacheBytes;
    // Let the dirty cap grow with the heap, as the core's hint allows.
    config.dirtyCapMaxBytes = plan.dirtyCacheBytes * 4;
    return config;
}

int App::meshDistance() const
{
    if (watchedDistance_ > 0) {
        return watchedDistance_;  // a gamepad: see `openWatched`
    }
    if (isAppletMode()) {
        const int wanted =
            settings_.renderDistance > 0 ? settings_.renderDistance : kAppletDefaultDistance;
        return wanted < kAppletMaxDistance ? wanted : kAppletMaxDistance;
    }
    return settings_.renderDistance > 0 ? settings_.renderDistance : kDefaultMeshDistance;
}

bool App::init()
{
    // Before any world opens, which is what setWorkerThreadOps requires and
    // also when the first worker (the sound engine's) is created.
    installWorkerThreadOps();
    installHeapQuery();

    selfCheck();

    ::mkdir(kRoot, 0777);
    ::mkdir((std::string(kRoot) + "/saves").c_str(), 0777);
    ::mkdir((std::string(kRoot) + "/debug").c_str(), 0777);
    logOpen(kRoot);
    // core/play's lines (a death, a failed login) go to the same log.
    diag::setLogSink([](const char* line) { logPrintf("%s", line); });

    // **The user, and with them the options.** A title launched from the home
    // menu is handed the user who launched it; one launched from the Homebrew
    // Menu asks, with a system applet -- which is why this comes before the
    // window exists. Their save (or, without one, their folder on the card) is
    // where `settings.ini` lives, so each player has options of their own.
    userInit();
    settingsPath_ = userSettingsPath();
    if (!settings::loadSettings(fs_, settingsPath_.c_str(), &settings_)) {
        logPrintf("settings: none yet for %s, using defaults", currentUser().name.c_str());
    }

    if (!gfx::init()) {
        logPrintf("app: no graphics");
        return false;
    }
    gfx::setFrameSettings(settings_.tvFpsLimit, settings_.tvRenderHeight,
                          settings_.handheldFpsLimit);
    inputInit();
    players_.init(fs_);

    tvWidth_ = gfx::width();
    tvHeight_ = gfx::height();

    startSectionProfiling(kRoot);
#ifndef MC_PROFILE
    // Said here because a build without the timer never reaches the lines in
    // `startSectionProfiling`, and silence reads the same as a missing file.
    logPrintf("profile: this build has NO section timer (configure with -DPROFILE=ON)");
#endif

    std::vector<u8> atlas;
    texture::buildDevArt(&atlas);
    std::vector<u8> itemSheet;
    texture::buildDevArtItems(&itemSheet);

    renderer_ = std::make_unique<Renderer>();
    renderer_->setPoolAllocator(&one_.world.allocator);
    // **Settled before the first frame**, not filling in from the bottom: the
    // constructor runs each simulation the two hundred ticks
    // `applyAnimatedTiles` runs its own, so the first push replaces a baked
    // flame with a flame. Heap rather than a member by value -- 7 KB of field
    // and texels, and the frame budget here is 8.
    flames_ = std::make_unique<texture::FlameAnimation>();
    fluids_ = std::make_unique<texture::FluidAnimation>();
    Renderer::Config config;
    config.meshDistance = meshDistance();
    // The window is 1080p docked and 720p in the hand; the seam growth is sized
    // in pixels of whichever it is.
    config.viewportHeight = tvHeight_;
    gui_ = std::make_unique<GuiDraw>();
    sheets_ = std::make_unique<GuiSheets>();
    keyboard_ = std::make_unique<Keyboard>();
    shared_ = {gui_.get(), sheets_.get(), renderer_.get(), keyboard_.get(), &settings_};
    one_.rules = &worldSettings_;
    const bool ok = renderer_->init(config, atlas) && gui_->init() && sheets_->init(atlas)
                    && one_.init(shared_, atlas, itemSheet);
    gui_->setFont(sheets_->font);
    gui_->setButtons(&sheets_->gui);
    // **The list laid out once here**, so everything that measures in GUI
    // pixels -- a centred container window -- has real numbers on the first
    // frame rather than on the first draw.
    // The icons are rasterised for the GUI scale -- a1.1.2's ScaledResolution,
    // which is 4 docked at 1080p and 2 in the hand at 720p.
    layPanes();

    // **Audio, and nothing to dump for it**: audout is part of the system
    // software. The resources folder is the player's own, in a1.1.2's layout,
    // and an absent one is silence rather than a failure (docs/assets.md). Each
    // version reads its own subfolder, named by the manifest's `resources`.
    audioBackend_ = std::make_unique<AudioOutBackend>();
    audioBackend_->init(settings_.audio != 0);
    sound_ = std::make_unique<audio::SoundEngine>(fs_, *audioBackend_, nowMillis());
    const usize entries = sound_->loadResources(std::string(kRoot) + "/resources/" + mcver::kResources);
    sound_->setMusicVolume(settings_.musicVolume < 0 ? 1.0f
                                                     : float(settings_.musicVolume) / 100.0f);
    sound_->setSoundVolume(settings_.soundVolume < 0 ? 1.0f
                                                     : float(settings_.soundVolume) / 100.0f);
    if (entries > 0 && audioBackend_->available()) {
        // **The click now, everything else while the menu is up.** A click has
        // to be audible on the frame the button was pressed, and a card read on
        // that frame is a dropped one, so it is decoded here. The rest -- every
        // effect key this build can name, block and mob sounds included; see
        // core/audio/effect_preload.hpp -- used to be decoded here too, with the
        // screen black while it ran. Now a worker decodes them and
        // `sound_->update()` commits them a frame at a time; the loading screen
        // waits for any tail, so no effect is silent in a world.
        //
        // The I/O role, not the audio one: the mixer runs at the audio role's
        // priority on the same core and must not queue behind a decoder.
        const usize click = sound_->preloadSound("random.click");
        const bool background = sound_->startPreload(&audio::preloadEffects, WorkerRole::Io);
        if (!background) {
            audio::preloadEffects(*sound_);  // no worker to lend it: here, as it was
        }
        logPrintf("audio: %u resources, click %u, effects %s", unsigned(entries),
                  unsigned(click), background ? "decoding in the background" : "decoded");
    } else {
        logPrintf("audio: %u resources, silent", unsigned(entries));
    }
    if (!keyboard_->init()) {
        logPrintf("app: no system keyboard; the text rows cannot be typed");
    }

    menu_ = std::make_unique<Menu>();
    menu_->init(fs_, std::string(kRoot) + "/saves", &settings_, settingsPath_);
    menu_->setSound(sound_.get());
    menu_->setDebugOptions(&debugOptions_);
    menu_->setPlayers(&players_);
    menu_->setPairing(&radio_, &pairedPads_, &gamepad_);
    // **After the menu, not before it**: the pack is what the menu's preview
    // paints its diorama and its Default skin with, and a pack applied to
    // nothing would have to be applied again the moment the menu appeared.
    applyPack(settings_.texturePack);
    logPrintf("app: %s", ok ? "ready" : "NOT ready");
    return ok;
}

// Says so on the screen the player is looking at, and puts the same line in the
// log with the path. **`errno` is the point of it**: on a console the card is
// the only thing that can refuse, and "nothing happened" is what a failed write
// looks like from the sofa. Reading it here is sound because the failing call
// returned a moment ago on this thread.
void App::failed(const char* what)
{
    const char* reason = std::strerror(errno);
    logPrintf("world: %s %s: %s (errno %d)", what, worldDir_.c_str(), reason, errno);
    if (menu_ != nullptr) {
        menu_->setMessage(std::string(what) + ": " + reason);
    }
}

void App::prepareWorld(const MemoryPlan& plan)
{
    one_.world.prepare(plan, meshDistance(), snowHidesFloor_);
    renderer_->setMeshDistance(meshDistance());
}

bool App::openWorld()
{
    worldDir_ = menu_->worldPath();
    // **Nothing may still be reading it.** The menu's preview holds a world
    // open for as long as it takes to read 576 chunks, and opening one for play
    // writes a lock and its level data -- see menu_preview.hpp. This waits for
    // at most one chunk read, on a press that is about to wait on the card for
    // far longer.
    menu_->quiescePreview(worldDir_);
    worldSettings_ = settings::WorldSettings{};
    if (menu_->creating()) {
        // The world the Create World screen asked for: a1.1.2's snow roll
        // unless the row forced it, its spawn search, then the settings file
        // that carries the gamemode, difficulty and Extra Settings.
        const NewWorld& wanted = menu_->newWorld();
        const i64 now = nowMillis();
        JavaRandom random(now);
        const i64 seed = wanted.seedChosen ? wanted.seed : random.nextLong();
        world::AnyStorage storage(fs_);
        if (storage.create(worldDir_.c_str(), seed, now, wanted.format) != world::OpenResult::Ok) {
            failed("Could not create the world");
            return false;
        }
        const bool snowCovered = wanted.snow == NewWorld::Snow::Roll ? random.nextInt(4) == 0
                                                                    : wanted.snow == NewWorld::Snow::Yes;
        storage.level().snowCovered = snowCovered;
        world::chooseFreshSpawn(seed, snowCovered, random, &storage.level());
        const bool saved = storage.saveLevel();
        storage.close(now);
        if (!saved) {
            failed("Could not write the world");
            return false;
        }
        worldSettings_ = wanted.extras;
        worldSettings_.gamemode = wanted.gamemode;
        worldSettings_.difficulty = wanted.difficulty;
        settings::saveWorldSettings(fs_, worldDir_, worldSettings_);
        logPrintf("world: created %s, seed %" PRId64 ", %s", worldDir_.c_str(), seed,
                     settings::gamemodeLabel(worldSettings_.gamemode));
    } else if (!settings::loadWorldSettings(fs_, worldDir_, &worldSettings_)) {
        // No settings file: 3DAlpha's answer, Spectator -- see WorldSettings.
        logPrintf("world: %s has no settings file", worldDir_.c_str());
    }

    const MemoryPlan plan = memoryPlan(0);
    prepareWorld(plan);
    one_.world.streamer->setServedColumnLimit(plan.servedColumns);
    one_.world.streamer->setGenerateMissing(true);
    one_.world.streamer->setAutosaveSeconds(settings_.autosaveSeconds < 0 ? 30 : settings_.autosaveSeconds);
    world::ChunkCache::Config cacheConfig = cacheConfigFor(plan);
    cacheConfig.threaded = true;
    one_.world.streamer->setCacheConfig(cacheConfig);
    if (!one_.world.streamer->open(worldDir_.c_str(), meshDistance(), nowMillis())) {
        failed("Could not open the world");
        one_.world.drop();
        return false;
    }

    one_.game = std::make_unique<play::Game>(*one_.world.streamer, *one_.world.chunks, nowMillis());
    one_.game->setMeshDistance(meshDistance());
    one_.game->setSound(sound_.get());
    one_.game->begin();
    applyWorldRules();
    applyLook();
    menu_->setWorld(&worldSettings_, worldDir_, menu_->worldName());
    tickDebt_ = 0.0;
    loadingFrames_ = 0;
    logPrintf("world: open %s (%s)", worldDir_.c_str(),
                 settings::gamemodeLabel(worldSettings_.gamemode));
    return true;
}

// **A world on somebody else's machine.** The shape is `openWorld`'s -- the
// same chunk renderer, the same streamer, the same `Game` -- with three things
// turned the other way: the streamer generates nothing, the level has no
// settings file of its own to read, and the session is what fills the grid.
//
// **The connection is not waited for here.** `ClientSession::start` only
// spawns the thread; the connect, the handshake and the login happen on it, and
// the loading screen reads `NetPlay::stage()` while they do. A failure arrives
// as a Closed event like any other and goes to the disconnect screen, so an
// address that does not answer and a server that kicks are the same road.
bool App::openServer()
{
    std::string error;
    if (!startNetwork(&error)) {
        menu_->showDisconnected("Failed to connect to the server", error);
        return false;
    }

    worldDir_.clear();
    // A server's world has no settings file on this card. Survival and Normal
    // are what a protocol-2 server plays; the gamemode rows are not offered
    // for it (see `Menu::setMultiplayer`).
    worldSettings_ = settings::WorldSettings{};
    worldSettings_.gamemode = settings::Gamemode::Survival;

    const MemoryPlan plan = memoryPlan(0);
    prepareWorld(plan);
    one_.world.streamer->setGenerateMissing(false);
    one_.world.streamer->setAutosaveSeconds(0);
    if (!one_.world.streamer->openRemote(meshDistance())) {
        failed("Could not open the world");
        one_.world.drop();
        return false;
    }

    session_ = std::make_unique<net::ClientSession>();
    if (!session_->start(menu_->serverHost(), menu_->serverPort(), menu_->username())) {
        session_.reset();
        one_.world.streamer->close(nowMillis(), nullptr, nullptr);
        one_.world.drop();
        menu_->showDisconnected("Failed to connect to the server",
                                "The network thread could not be started.");
        return false;
    }
    one_.net = std::make_unique<play::NetPlay>(*session_);

    one_.chat.clear();
    one_.game = std::make_unique<play::Game>(*one_.world.streamer, *one_.world.chunks, nowMillis());
    one_.game->setMeshDistance(meshDistance());
    one_.game->setNet(one_.net.get());
    one_.game->setSound(sound_.get());
    one_.game->begin();
    applyWorldRules();
    applyLook();
    menu_->setWorld(&worldSettings_, std::string(), menu_->serverName());
    menu_->setMultiplayer(true);
    tickDebt_ = 0.0;
    loadingFrames_ = 0;
    // **Reset, or a second join skips its own wait.** This counts frames since
    // the server placed the player, and a stale count from the last session
    // would let the Downloading Terrain screen fall through the ground grace on
    // its first frame.
    placedFrames_ = 0;
    logPrintf("net: joining %s port %u as %s", menu_->serverHost().c_str(),
                 unsigned(menu_->serverPort()), menu_->username().c_str());
    return true;
}

// **A world this console serves.** The same open as a local world -- same
// save, same authority, the player is playing their own world -- with a session
// beside it that was already up before the world was chosen. Everything
// multiplayer about it is `HostPlay`; `Game` is told nothing.
bool App::openHostedWorld()
{
    host_ = menu_->takeHost();
    if (host_ == nullptr) {
        menu_->showMultiplayer();
        return false;
    }
    host_->setConsoleName(currentUser().name);  // not `username()`, which a login changes

    // **The gap the lobby's guests are about to sit through, announced before
    // it starts.** Nothing pumps the session between here and the game loop's
    // first frame, and reading a world off the card is not instant -- so a
    // guest that was not warned counts that read against its own timeout and
    // leaves before the world it was waiting for exists. Twenty seconds is
    // more than a world takes and less than the minute `kMaxAwayMs` allows.
    host_->announceAway(20000);

    worldDir_ = menu_->hostWorldPath();
    menu_->quiescePreview(worldDir_);
    worldSettings_ = settings::WorldSettings{};
    if (!settings::loadWorldSettings(fs_, worldDir_, &worldSettings_)) {
        logPrintf("world: %s has no settings file", worldDir_.c_str());
    }

    const MemoryPlan plan = memoryPlan(0);
    prepareWorld(plan);
    one_.world.streamer->setServedColumnLimit(plan.servedColumns);
    one_.world.streamer->setGenerateMissing(true);
    one_.world.streamer->setAutosaveSeconds(settings_.autosaveSeconds < 0 ? 30 : settings_.autosaveSeconds);
    world::ChunkCache::Config cacheConfig = cacheConfigFor(plan);
    cacheConfig.threaded = true;
    one_.world.streamer->setCacheConfig(cacheConfig);
    // **Before the world opens**, because the generator is built inside `open`
    // and reads this once. A guest's terrain then reaches it without the
    // streamer or the generator knowing a session exists.
    one_.world.streamer->setTerrainSource(host_->terrainSource());
    if (!one_.world.streamer->open(worldDir_.c_str(), meshDistance(), nowMillis())) {
        failed("Could not open the world");
        one_.world.drop();
        host_.reset();
        return false;
    }

    // **The session's world opens after the world does**, because what a guest
    // needs in order to make terrain for it -- the seed and this world's own
    // generation switches -- is not known until level.dat has been read.
    mcver::WorldGenOptions options;
    options.snowCovered = one_.world.streamer->level().snowCovered;
    options.fixOreVeinBounds = worldSettings_.fixOreGeneration;
    options.fixBedrockHole = worldSettings_.fixBedrockHole;
    net::link::GeneratorId id;
    id.seed = one_.world.streamer->level().randomSeed;
    id.options = net::link::packOptions(options);
    id.version = net::link::generatorVersion();

    // **Every block this world writes, so the guests can be told.** The one
    // choke point every edit goes through -- the player's, the tick's, a
    // fluid's -- so a session never has to be told about a change twice and
    // never misses one.
    one_.world.streamer->setBlockWatcher(&play::HostPlay::blockWatcher, host_.get());

    // **Before `open`**, which welcomes everybody already in the lobby and
    // reads this world's spawn point to place them. See `bindWorld`.
    host_->bindWorld(one_.world.streamer.get());

    std::string sessionError;
    if (!host_->open(menu_->hostWorldName(), menu_->username(), id, &sessionError)) {
        // The world is open and playable; only the session failed. Said where
        // the player is about to be looking rather than dropping them back to a
        // menu with a world half-loaded behind it.
        logPrintf("host: %s", sessionError.c_str());
        one_.chat.post(gui_->fontWidths(), "\xC2\xA7\x37" "The session could not be opened: "
                   + sessionError);
    }
    // **How this world is played, before anybody can join it.** A guest has no
    // other way to learn it -- protocol 2 has nowhere to put it, and a joining
    // console must not simply keep its own.
    host_->setWorldRules(worldSettings_.gamemode, worldSettings_.difficulty);
    host_->setSkin(ownSkinPage_.data(), ownSkinPage_.size());
    host_->setMaxGuestDistance(servedDistance());

    one_.chat.clear();
    one_.game = std::make_unique<play::Game>(*one_.world.streamer, *one_.world.chunks, nowMillis());
    one_.game->setMeshDistance(meshDistance());
    one_.game->setSound(sound_.get());
    // **Before `begin`**, which binds the guests' bodies into the scene and
    // into the click targets. The world is still this console's own -- see
    // `Game::setHost` for what a host does and does not hand over.
    one_.game->setHost(host_.get());
    one_.game->begin();
    applyWorldRules();
    applyLook();
    menu_->setWorld(&worldSettings_, worldDir_, menu_->hostWorldName());
    menu_->setMultiplayer(true);
    tickDebt_ = 0.0;
    loadingFrames_ = 0;
    logPrintf("host: serving %s, seed %" PRId64, worldDir_.c_str(), id.seed);
    return true;
}

// **A world on another console.** `openServer` with `GuestPlay`'s channel where
// the TCP session would be: `NetPlay` is handed a `PacketChannel` and does not
// ask what is behind it.
bool App::openGuestWorld()
{
    guest_ = menu_->takeGuest();
    if (guest_ == nullptr) {
        menu_->showMultiplayer();
        return false;
    }
    guest_->setConsoleName(loginName());  // not `username()`, which a login changes

    worldDir_.clear();
    worldSettings_ = settings::WorldSettings{};
    worldSettings_.gamemode = guest_->gamemode();
    worldSettings_.difficulty = guest_->difficulty();

    const MemoryPlan plan = memoryPlan(0);
    prepareWorld(plan);
    one_.world.streamer->setGenerateMissing(false);
    one_.world.streamer->setAutosaveSeconds(0);
    // **What the other end actually sends.** A Java server sends ten columns
    // each way; a console sends fewer, and the difference is not a preference
    // -- it decides whether a cell with no column is one to wait for or one to
    // mesh against.
    // This is what one sends that is not asked; `wantDistance` asks.
    one_.world.streamer->setServerViewRadius(net::WorldServer::kViewDistance);
    if (!one_.world.streamer->openRemote(meshDistance())) {
        failed("Could not open the world");
        one_.world.drop();
        guest_.reset();
        return false;
    }

    one_.net = std::make_unique<play::NetPlay>(guest_->channel());
    // **The other end is this port**, so it understands the packets protocol 2
    // does not have: `UseEntity`, and the stance.
    one_.net->allowExtensions(true);
    one_.net->wantDistance(std::min(meshDistance(), net::WorldServer::kMaxViewerDistance));
    one_.net->setOwnSkin(ownSkinPage_.data(), ownSkinPage_.size());

    one_.chat.clear();
    one_.game = std::make_unique<play::Game>(*one_.world.streamer, *one_.world.chunks, nowMillis());
    one_.game->setMeshDistance(meshDistance());
    one_.game->setNet(one_.net.get());
    one_.game->setSound(sound_.get());
    one_.game->begin();
    applyWorldRules();
    applyLook();
    menu_->setWorld(&worldSettings_, std::string(), guest_->worldName());
    menu_->setMultiplayer(true);
    tickDebt_ = 0.0;
    loadingFrames_ = 0;
    placedFrames_ = 0;
    logPrintf("guest: joined %s, hosted by %s", guest_->worldName().c_str(),
                 guest_->hostName().c_str());
    return true;
}

// **Why the session ended, in the words the player needs.** A session that
// closed itself gets a1.1.2's disconnect screen; one the player walked out of
// simply goes back to the list, because they already know why.
void App::closeSession()
{
    if (one_.net == nullptr) {
        return;
    }
    const bool closed = one_.net->closed();
    std::string title = one_.net->closeTitle();
    std::string detail = one_.net->closeDetail();
    const bool everPlaced = one_.net->placed();

    session_->stop("Quitting");
    one_.net.reset();
    session_.reset();
    menu_->setMultiplayer(false);

    if (!closed) {
        menu_->showMultiplayer();
        return;
    }
    if (!everPlaced) {
        // **Which address it actually used**, because the one thing a player
        // cannot check from the disconnect screen is whether the row says what
        // they think it says.
        char tried[128];
        std::snprintf(tried, sizeof(tried), "  (tried %s port %u)", menu_->serverHost().c_str(),
                      unsigned(menu_->serverPort()));
        detail += tried;
    }
    if (!haveAddress()) {
        detail += "  The console has no network address at all: check its internet connection "
                  "in System Settings.";
    }
    menu_->showDisconnected(title, detail);
}

// The world's own rules, after a change on its settings screen as well as on
// open. The generator's two fixes are read by the streamer when it opens; the
// fence rule is the tick world's.
void App::applyWorldRules()
{
    if (one_.game == nullptr) {
        return;
    }
    // **Another player may have changed it** while this one has a window open, and
    // Spectator has none: it goes before the body does, which drops what it holds.
    if (worldSettings_.gamemode == settings::Gamemode::Spectator) {
        one_.closeScreens();
    }
    one_.game->setRules(worldSettings_.gamemode, worldSettings_.difficulty);
    // **And the guests are told**, because they have no other way to learn it:
    // protocol 2 has nowhere to put a gamemode, and a console that kept its own
    // would be playing by different rules in the same world.
    if (host_ != nullptr) {
        host_->setWorldRules(worldSettings_.gamemode, worldSettings_.difficulty);
    }
    if (viewers_ != nullptr) {
        viewers_->setWorldRules(worldSettings_.gamemode, worldSettings_.difficulty);
    }
    for (const std::unique_ptr<Seat>& seat : seats_) {
        if (seat != nullptr) {
            seat->applyRules();
        }
    }
    if (tick::TickWorld* tick = one_.world.streamer->worldTick()) {
        tick->setImprovedFencePlacement(worldSettings_.improvedFencePlacement);
        tick->setImprovedSlabPlacement(worldSettings_.improvedSlabPlacement);
        tick->setBedrockBridging(worldSettings_.bedrockBridging);
    }
    // **A screen the new mode does not have goes away with it.** Spectator has
    // no inventory and only Creative has a palette, so the window loses the
    // world it was open in -- here rather than at world open, because the pause
    // menu can change the gamemode without leaving the world, and a host's can
    // change a guest's.
    if (worldSettings_.gamemode != settings::Gamemode::Creative) {
        one_.closeCreative();
    }
}

// **The save screen, drawn from inside the save.** `WorldStreamer::close` takes
// a callback and pumps its write queue around it for exactly this: a card with
// a few hundred dirty columns on it takes seconds, and this console's writes go
// through FSA one IPC round trip at a time, so on hardware the still frame read
// as a freeze. 3DAlpha draws its world behind the bar here; this draws the menu
// only, because the frame that draws the world is the one that crashed on the
// 3DS (see the note in `WorldStreamer::close`).
void App::onSaveProgress(void* context, const char* stage, u32 done, u32 total)
{
    static_cast<App*>(context)->drawSaving(stage, done, total);
}

// **The phase's name, and a count only when the phase is counted.** This used
// to print "%u / %u chunks" whatever it was handed, and `close` only called it
// from the drain -- so a world whose columns the autosave had already written
// showed `0 / 0 chunks` for the first frame and then nothing moved again until
// the whole save was over. The count was honest and useless: the wait was in
// the phases either side of it, which now have names and frames of their own.
void App::drawSaving(const char* stage, u32 done, u32 total)
{
    char line[64];
    if (total > 0) {
        std::snprintf(line, sizeof(line), "%s: %u / %u chunks", stage, unsigned(done),
                      unsigned(total));
    } else {
        std::snprintf(line, sizeof(line), "%s", stage);
    }
    // -1 is the bar with no number behind it, which is what a phase that counts
    // nothing gets. See Menu::setLoading.
    menu_->setLoading("Saving the world", line,
                      total == 0 ? -1 : int((u64(done) * 100) / total));
    pairedPads_.keepAlive(u32(monotonicNanos() / 1000000));
    draw();
    ++frame_;
}

void App::onConvertProgress(void* context, const char* stage, u32 done, u32 total)
{
    App* self = static_cast<App*>(context);
    char line[64];
    if (total > 0) {
        std::snprintf(line, sizeof(line), "%s: %u / %u files", stage, unsigned(done),
                      unsigned(total));
    } else {
        std::snprintf(line, sizeof(line), "%s", stage);
    }
    self->menu_->setLoading(self->busyTitle_, line,
                            total == 0 ? -1 : int((u64(done) * 100) / total));
    self->pairedPads_.keepAlive(u32(monotonicNanos() / 1000000));
    self->draw();
    ++self->frame_;
}

void App::closeWorld()
{
    if (one_.world.streamer == nullptr) {
        return;
    }
    if (watch_ != nullptr) {
        closeWatched();
        return;
    }
    // The extra players first of all: what they carry goes into the save below.
    closeSeats();
    // The consoles that draw this world let go of it first, and of the server
    // they had it from.
    pairedPads_.serveWorld(nullptr, 0);
    if (viewers_ != nullptr) {
        viewersServed_ = false;
        one_.world.streamer->setBlockWatcher(nullptr, nullptr);
        if (one_.game != nullptr) {
            one_.game->setHost(nullptr);
        }
        viewers_->close(std::string());
        viewers_.reset();
    }
    // **The entities go before the session that owns them.** Every pointer in
    // the scene is into `Game`'s pools, and all three paths below reset it;
    // leaving them behind would let a frame drawn during the save read a pool
    // that had gone. An empty scene draws nothing, which is what a world being
    // taken down wants anyway.
    if (renderer_ != nullptr) {
        renderer_->setScene(play::EntityScene{}, 0.0, 0.0, 0.0, 0.0f, 0.0f);
        renderer_->forgetPlayerSkins();
    }
    one_.scene = play::EntityScene{};
    // ...and the sign the editor was up for went with the world.
    one_.closeSignEditor();
    one_.pendingTile = PlayerView::PendingTile{};
    toldWriteFailures_ = 0;
    // **The generation thread is told to stop first of all**, so it is already
    // winding down while the screens close and the session is torn down, rather
    // than being asked for the first time inside the save and joined there. See
    // `WorldStreamer::requestWorkerStop`.
    one_.world.streamer->requestWorkerStop();
    if (host_ != nullptr) {
        // **A hosted world is this card's and is saved like any other**; what
        // is extra is the session, which is told before the save starts so the
        // guests are not left waiting on a console that has gone quiet.
        host_->close("the host closed the world");
        // **The session object outlives the save, and that is the fix for the
        // crash on saving after an online session.** The streamer was handed
        // pointers *into* this object when the world opened -- the block
        // watcher's context is the `HostPlay` and the terrain source's is its
        // `pool_` -- and `one_.world.streamer->close` below still runs the generator and
        // the tick, both of which reach them. Resetting it here left both
        // dangling for the whole save. The watcher is taken off (nobody is
        // left to tell) and `Game` forgets its pointer; the object itself is
        // freed once the streamer has finished with it. See the end of this
        // function.
        one_.world.streamer->setBlockWatcher(nullptr, nullptr);
        if (one_.game != nullptr) {
            one_.game->setHost(nullptr);
        }
        // **And the login the session was running over.** The menu pinned it
        // when it handed the session over; this is what takes the pin off.
        menu_->endSession();
        menu_->setMultiplayer(false);
    }
    if (guest_ != nullptr) {
        // **Nothing here is this card's either**, and the link goes with it.
        one_.closeInventory();
        one_.closeCreative();
        one_.game->end();
        mode_ = Mode::Loading;
        // Why, when it was not the player who left: a host that closed the
        // world, or one that walked out of range.
        const bool ended = one_.net != nullptr && one_.net->closed();
        const std::string title = ended ? one_.net->closeTitle() : std::string();
        const std::string detail = ended ? one_.net->closeDetail() : std::string();
        guest_->leave("left the world");
        guest_.reset();
        one_.net.reset();
        menu_->endSession();
        menu_->setMultiplayer(false);
        one_.game.reset();
        one_.world.streamer->close(nowMillis(), nullptr, nullptr);
        one_.world.drop();
        menu_->setWorld(nullptr, std::string(), std::string());
        one_.chat.clear();
        if (ended) {
            menu_->showDisconnected(title, detail);
        } else {
            menu_->showMultiplayer();
        }
        return;
    }
    if (one_.net != nullptr) {
        // **Nothing here is this card's.** The columns came off the wire and
        // the level is a stub, so there is no save to draw a screen for: the
        // session is told goodbye, the grid is dropped, and the menu says why.
        one_.closeInventory();
        one_.closeCreative();
        one_.game->end();
        mode_ = Mode::Loading;
        closeSession();
        one_.game.reset();
        one_.world.streamer->close(nowMillis(), nullptr, nullptr);
        one_.world.drop();
        menu_->setWorld(nullptr, std::string(), std::string());
        one_.chat.clear();
        return;
    }
    logPrintf("world: saving");
    // The screen goes before the save, so what it was holding is on the ground
    // and in the columns about to be written rather than nowhere.
    one_.closeInventory();
    one_.closeCreative();
    one_.game->end();
    // Loading mode keeps `draw` off the world: the grid and the tick are being
    // taken apart under it while this screen is up.
    mode_ = Mode::Loading;
    menu_->setLoading("Saving the world", "", -1);
    menu_->open(Menu::Screen::Loading);
    drawSaving(render::WorldStreamer::kSaveStageCollecting, 0, 0);
    const i64 savingFrom = monotonicNanos();
    one_.world.streamer->close(nowMillis(), this, &App::onSaveProgress);
    pairedPads_.worldClosed();
    logPrintf("world: saved in %.1f s", secondsSince(savingFrom));
    if (const u32 lost = one_.world.streamer->saveFailures()) {
        // **Said where it can be read.** The card refused these columns and
        // nothing will try again, so the world is short by them -- which the old
        // behaviour hid by never finishing.
        logPrintf("world: %u chunks could not be written", unsigned(lost));
        char why[48];
        one_.world.streamer->lastFailureText(why, sizeof(why));
        char line[96];
        std::snprintf(line, sizeof(line), "%u chunks not written (%s)", unsigned(lost), why);
        for (int i = 0; i < 240; ++i) {
            drawSaving(line, 0, 0);
        }
    }
    one_.game.reset();
    one_.world.drop();
    menu_->setWorld(nullptr, std::string(), std::string());
    // The streamer is gone, so nothing holds a pointer into the session any
    // more. See the host branch at the top.
    host_.reset();
}

// **The pack the player chose, or Dev Art.** A pack supplies what it has and
// the built-in art stands in for the rest, which is a1.1.2's own arrangement --
// a pack is a handful of files, not a complete set. `from` is where it is read,
// at `fromPath`: the card when null, else another console's pack in memory.
void App::applyPack(const std::string& name, io::FileSystem* from, const char* fromPath)
{
    io::FileSystem& fs = from != nullptr ? *from : fs_;
    std::vector<u8> terrain;
    std::vector<u8> items;
    std::vector<u8> icons;
    std::vector<u8> tile;
    std::vector<u8> guiSheet;
    std::vector<u8> vignetteSheet;
    std::vector<u8> windows[kWindowSheetCount];
    texture::FontImage font;
    texture::AtlasImage atlas;
    // **The three sheets only the entities sample**, and all three are built
    // rather than cut from the atlas: the entity sheet is seventeen 64 x 32
    // pages of its own (core/texture/entity_skins.hpp), the art sheet is
    // `art/kz.png` whole, and `particles.png` is a 128 x 128 grid. Each builder
    // stands its own art in for what a pack does not have, so none of them can
    // fail and none of them has anything to check.
    std::vector<u8> entitySheet;
    std::vector<u8> artSheet;
    std::vector<u8> armourSheet;
    std::vector<u8> particleSheet;
    // `water.png`, the sheet drawn over a submerged view -- always filled, a
    // pack's own image over Dev Art's mottled stand-in, so this needs no
    // fallback branch the way the atlas above does.
    std::vector<u8> waterOverlay;
    // `clouds.png`, the cloud map. Empty when the pack has none, and then there
    // are no clouds: the jar's file is never shipped. See core/texture/cloud_image.hpp.
    std::vector<u8> cloudSheet;
    // `shadow.png`: the pack's, else a stand-in disc of the same shape.
    std::vector<u8> shadowSheet;
    // `snow.png`, the falling snow. Empty without one, and then it does not fall.
    std::vector<u8> snowSheet;
    std::vector<std::string> splashes;

    if (!name.empty()) {
        const std::string path = from != nullptr ? std::string(fromPath)
                                                 : texture::packPath(texture::kPacksDir, name);
        const texture::PackError error = texture::buildAtlas(fs, path, &atlas);
        if (error != texture::PackError::Ok || atlas.empty()) {
            logPrintf("pack: %s -- %s", name.c_str(), texture::packErrorText(error));
        } else {
            terrain = atlas.rgba;
            if (atlas.hasItems()) {
                items = atlas.itemsRgba;
            }
            if (atlas.hasIcons()) {
                icons = atlas.iconsRgba;
            }
            texture::buildBackground(fs, path, atlas, &tile);
            // The sheets `buildAtlas` does not cut: a field of another original class, which is the
            // hotbar and its selection box, and the four container windows.
            // All five are square and are scaled to 256 x 256 as the atlases
            // are, so an HD pack lands on the same coordinates -- which is why
            // the stand-ins are laid out on them.
            auto readSquare = [&](const char* entry, std::vector<u8>* out) {
                std::vector<u8> raw;
                texture::Image image;
                if (texture::readPackFile(fs, path, entry, &raw) == texture::PackError::Ok
                    && texture::decodePng(ConstByteSpan(raw.data(), raw.size()), &image)
                           == texture::PngError::Ok
                    && image.width == image.height) {
                    texture::scaleSquare(image, kGuiSheetEdge, out);
                }
            };
            readSquare("gui/gui.png", &guiSheet);
            readSquare("misc/vignette.png", &vignetteSheet);
            for (int i = 0; i < kWindowSheetCount; ++i) {
                readSquare(kWindowSheetPaths[i], &windows[i]);
            }
            texture::FontImage packFont;
            if (texture::buildFont(fs, path, &packFont) == texture::PackError::Ok
                && !packFont.empty()) {
                font = packFont;
            }
            texture::buildEntitySkins(fs, path, &entitySheet);
            texture::buildArtSheet(fs, path, &artSheet);
            texture::buildArmourSheet(fs, path, &armourSheet);
            texture::buildParticleSheet(fs, path, &particleSheet);
            texture::buildWaterOverlay(fs, path, &waterOverlay);
            texture::buildCloudSheet(fs, path, &cloudSheet);
            texture::buildShadowSheet(fs, path, &shadowSheet);
            texture::buildSnowSheet(fs, path, &snowSheet);
            texture::loadPackSplashes(fs, path, &splashes);
            logPrintf("pack: %s", name.c_str());
        }
    }
    // The platform's list only stands in when the pack brought none.
    if (splashes.empty()) {
        defaultSplashes(&splashes);
    }

    if (terrain.empty()) {
        texture::buildDevArt(&terrain);
        atlas = texture::AtlasImage{};
        atlas.rgba = terrain;
        texture::buildBackground(fs_, "", atlas, &tile);
        if (name.empty()) {
            logPrintf("pack: Dev Art");
        }
    }
    if (items.empty()) {
        texture::buildDevArtItems(&items);
    }
    if (font.empty()) {
        font = sheets_->fallbackFont();
    }
    // Dev Art's own stand-ins, which is what these three builders answer for a
    // pack that is not there at all.
    if (entitySheet.empty()) {
        texture::buildEntitySkins(fs_, "", &entitySheet);
    }
    if (artSheet.empty()) {
        texture::buildArtSheet(fs_, "", &artSheet);
    }
    if (armourSheet.empty()) {
        texture::buildArmourSheet(fs_, "", &armourSheet);
    }
    if (particleSheet.empty()) {
        texture::buildParticleSheet(fs_, "", &particleSheet);
    }
    if (waterOverlay.empty()) {
        texture::buildWaterOverlay(fs_, "", &waterOverlay);
    }
    // **The pack's own character, kept before the line below paints this
    // console's choice over it.** `buildAtlas` fills `entityRgba` for a real
    // pack and the Dev Art path above threw the image away, so this is the one
    // case that has to put it back: the Skins screen's Default row means the
    // pack's character, not the player's.
    if (atlas.entityRgba.size() != texture::kEntitySheetBytes) {
        atlas.entityRgba = entitySheet;
    }
    packSkinPage_.resize(net::kSkinPageBytes);
    if (!net::copyPlayerPage(atlas.entityRgba, packSkinPage_.data())) {
        packSkinPage_.clear();
    }

    renderer_->setAtlas(terrain);
    // Whether a snow layer hides what is under it depends on the pack's snow.
    // Kept here as well, because a pack is applied before any world exists and
    // each world opened gets a streamer of its own.
    snowHidesFloor_ = terrain.size() != texture::kAtlasBytes
                      || !texture::snowLayerHasHoles(terrain.data());
    if (one_.world.streamer != nullptr && one_.world.chunks != nullptr) {
        one_.world.streamer->setSnowHidesFloor(snowHidesFloor_, *one_.world.chunks);
    }
    renderer_->setItemSheet(items);
    renderer_->setEntitySheet(entitySheet);
    applySkin();
    renderer_->setArtSheet(artSheet);
    renderer_->setArmourSheet(armourSheet);
    renderer_->setParticleSheet(particleSheet);
    renderer_->setWaterOverlay(waterOverlay);
    renderer_->setCloudSheet(cloudSheet);
    renderer_->setSnowSheet(snowSheet);
    if (shadowSheet.empty()) {
        texture::buildShadowSheet(fs_, "", &shadowSheet);
    }
    renderer_->setShadowSheet(shadowSheet);
    renderer_->setFont(font);
    sheets_->setIcons(icons);
    sheets_->setGui(guiSheet);
    sheets_->setVignette(vignetteSheet);
    for (int i = 0; i < kWindowSheetCount; ++i) {
        sheets_->setWindow(gui::ArtSheet(i), windows[i]);
    }
    sheets_->setBackground(tile);
    sheets_->font = font;
    gui_->setFont(font);
    one_.setSheets(terrain, items);
    sheetTerrain_ = terrain;
    sheetItems_ = items;
    for (const std::unique_ptr<Seat>& seat : seats_) {
        if (seat == nullptr) {
            continue;
        }
        seat->view().setSheets(terrain, items);
        if (seat->inWorld()) {
            WorldView& world = seat->view().world;
            world.streamer->setSnowHidesFloor(snowHidesFloor_, *world.chunks);
            wearSkin(*seat);
        }
    }
    map_.setPalette(atlas);
    // **And the menu's preview**, which paints the world diorama's blocks, the
    // table's slab and the Skins screen's Default page out of the same atlas.
    if (menu_ != nullptr) {
        menu_->setActivePack(atlas);
        menu_->setSplashes(std::move(splashes));
    }
    packApplied_ = name;
}

void App::applyLook()
{
    if (one_.game == nullptr) {
        return;
    }
    const int percent = settings_.lookSensitivity < 0 ? settings::kDefaultSensitivity
                                                      : settings_.lookSensitivity;
    one_.controls = play::playerSettingsOf(settings_);
    one_.game->setLook(settings::sensitivityGain(percent), settings_.invertLook);
    const int mousePercent = settings_.mouseSensitivity < 0 ? settings::kDefaultSensitivity
                                                            : settings_.mouseSensitivity;
    one_.game->setMouseLook(settings::sensitivityGain(mousePercent));
    one_.game->setViewBobbing(settings_.viewBobbing);
    if (renderer_ != nullptr) {
        renderer_->setEffects(settings_.entityShadows, settings_.clouds);
    }
}

void App::readTouch(const PadStatus& pad)
{
    // **The mouse's left button is a finger** on the menus and the sign
    // editor, at the pointer: a row is entered on the release over it, as it
    // is on a lift. A real finger comes first, and puts the pointer away.
    const bool mouseBefore = mouseTouchBefore_;
    // A gamepad with a page of its own while a menu is up: the finger is on that.
    const bool onPage =
        mode_ != Mode::Playing && pairedPads_.hasMenuPage(players_.slots().padFor(0));
    // A finger on this console's own screen is Player 1's where their part of it is.
    int x = pad.touchX * tvWidth_ / kTouchWidth, y = pad.touchY * tvHeight_ / kTouchHeight;
    const bool theirs = pad.ownTouch || one_.secondUp
                        || (one_.onTelevision && (touchedBefore_ || one_.pane.contains(x, y)));
    const bool finger = pad.touched && !onPage && theirs;
    bool touching = finger;
    if (touching) {
        one_.mouseCursor = false;
    } else if (mouseTouchBefore_) {
        touching = (one_.mouseHeld & MOUSE_BUTTON_LEFT) != 0;
    } else if (mouseClicksAsTouch()) {
        // Only from the press: a button already held when the menu came up
        // (digging, when + paused) is not a click on whatever row is under it.
        touching = (one_.mousePressed & MOUSE_BUTTON_LEFT) != 0;
    }
    const bool fromMouse = touching && !finger;
    mouseTouchBefore_ = fromMouse;
    one_.touchNew = touching && !touchedBefore_;
    one_.touchTaken = false;
    one_.touchHeld = touching;
    one_.touchUp = !touching && touchedBefore_;
    if (finger) {
        // The touch screen is 1280 x 720 whatever the window is: docked there is
        // no touch to read, but a window that is 1920 wide in the hand never
        // happens, so this is a straight scale and not a calibration.
        if (one_.secondUp) {
            one_.touchX = pad.touchX * kPadWidth / kTouchWidth;
            one_.touchY = pad.touchY * kPadHeight / kTouchHeight;
        } else if (pad.ownTouch) {
            one_.touchFromPad(pad.touchX, pad.touchY);
        } else {
            one_.touchX = x - one_.pane.x;
            one_.touchY = y - one_.pane.y;
        }
    } else if (fromMouse || (one_.touchUp && mouseBefore)) {
        // Where the button is, or where it came up: the release is the click.
        one_.touchX = one_.mouseX;
        one_.touchY = one_.mouseY;
    }
    touchedBefore_ = touching;
}

void App::readMouse(PadStatus* pad)
{
    // **Player 1's Joy-Con, or none**: with another player holding the only one of
    // that side, the pointer would be moved by them.
    const int firstPad = players_.slots().menuPad();
    const bool ownJoyCon =
        firstPad >= 0
        && padHasJoyCon(players_.slots().pad(firstPad),
                        settings_.mouseMode == settings::MouseMode::Right);
    mouseEnable(ownJoyCon ? settings_.mouseMode : settings::MouseMode::Off);
    mouseRead(&one_.mouse);
    one_.mouseMoved = false;
    if (!one_.mouse.present) {
        one_.mouseHeld = one_.mousePressed = 0;
        mouseStdBefore_ = one_.mouseStdPressed = 0;
        one_.mouseCursor = false;
        mouseZ_ = false;
        return;
    }
    if (mouseSkipDelta_) {
        one_.mouse.dx = 0.0f;
        one_.mouse.dy = 0.0f;
        mouseSkipDelta_ = false;
    }
    one_.mouseStdPressed = one_.mouse.mouseButtons & ~mouseStdBefore_;
    mouseStdBefore_ = one_.mouse.mouseButtons;
    one_.mouseX = std::min(one_.pane.width - 1, std::max(0, int(one_.mouse.x * float(one_.pane.width))));
    one_.mouseY = std::min(one_.pane.height - 1, std::max(0, int(one_.mouse.y * float(one_.pane.height))));
    // **Moved by the hand**, not by `mouseCentre`: the sensor's own movement.
    one_.mouseMoved = one_.mouse.dx != 0.0f || one_.mouse.dy != 0.0f;
    if (one_.mouseMoved) {
        one_.mouseCursor = true;
    }
    const bool screen = pointerScreenUp();
    if (!screen && (one_.mouse.x < 0.15f || one_.mouse.x > 0.85f || one_.mouse.y < 0.15f || one_.mouse.y > 0.85f)) {
        // **In the world the pointer is only a turn**, and a pointer pressed
        // against the edge of its area may stop reporting the movement that
        // would take it further. So it is put back in the middle well before
        // it gets there, and the frame after is not read as a turn where that
        // could be the jump.
        mouseSkipDelta_ = mouseCentre();
    }

    // **The pointing hand's two shoulder buttons**: ZR is the left click and R
    // brings the pointer back to the middle (ZL and L on the left Joy-Con).
    // **With no Joy-Con pointing there are none**: a USB mouse has buttons of
    // its own, and the pad beside it keeps all of its.
    const settings::MouseMode hand = mouseHand();
    const bool leftHand = hand == settings::MouseMode::Left;
    const bool noHand = hand == settings::MouseMode::Off;
    const u32 clickButton = noHand ? 0u : (leftHand ? PAD_BUTTON_ZL : PAD_BUTTON_ZR);
    const u32 centreButton = noHand ? 0u : (leftHand ? PAD_BUTTON_L : PAD_BUTTON_R);
    const auto strike = [pad](u32 bits) {
        pad->hold &= ~bits;
        pad->trigger &= ~bits;
        pad->release &= ~bits;
    };
    if (screen) {
        // **In every screen, cursor or not**: a pointer that has wandered off
        // or been put away by the d-pad is brought back where it can be seen.
        if ((pad->trigger & centreButton) != 0) {
            mouseSkipDelta_ = mouseCentre();
            one_.mouseX = one_.pane.width / 2;
            one_.mouseY = one_.pane.height / 2;
            one_.mouseMoved = true;
            one_.mouseCursor = true;
        }
        strike(centreButton);
    }
    // **ZR clicks only once the cursor is up** -- the mouse has moved since the
    // pad last pointed -- and only from a press made then: a ZR still held from
    // digging when the inventory opened is not a click in it. Until then it is
    // the screen's own ZR (quick-move, the palette's page).
    if ((pad->hold & clickButton) == 0) {
        mouseZ_ = false;
    }
    if (mouseOwnsScreen()) {
        if ((pad->trigger & clickButton) != 0) {
            mouseZ_ = true;
        }
        strike(clickButton);
    }
    // The left click is that ZR or a standard mouse's left button; the right
    // click is a standard mouse's alone.
    const u32 held = (one_.mouse.mouseButtons & (MOUSE_BUTTON_LEFT | MOUSE_BUTTON_RIGHT))
                     | (mouseZ_ ? MOUSE_BUTTON_LEFT : 0u);
    one_.mousePressed = held & ~one_.mouseHeld;
    one_.mouseHeld = held;
}

bool App::pointerScreenUp() const
{
    // Not the loading screen: it has nothing to point at.
    return mode_ == Mode::Menu || mode_ == Mode::Paused || mode_ == Mode::Dead
           || (mode_ == Mode::Playing && one_.uiTakesButtons()
               && (!one_.secondUp || one_.signEditor.isOpen()));  // it points at the television
}

bool App::mouseOwnsScreen() const
{
    return one_.mouse.present && one_.mouseCursor && pointerScreenUp();
}

bool App::mouseClicksAsTouch() const
{
    return mouseOwnsScreen() && (mode_ != Mode::Playing || one_.signEditor.isOpen());
}

MenuInput App::menuInput(const PadStatus& pad, float dt)
{
    MenuInput in;
    const u32 trigger = pad.trigger;
    in.accept = (trigger & PAD_BUTTON_A) != 0;
    in.back = (trigger & PAD_BUTTON_B) != 0;
    in.settings = (trigger & PAD_BUTTON_X) != 0;
    in.controllers = (trigger & PAD_BUTTON_MINUS) != 0;
    in.pair = (trigger & PAD_BUTTON_L) != 0;
    in.connect = (trigger & PAD_BUTTON_R) != 0;
    in.style = (trigger & PAD_BUTTON_Y) != 0;

    // The d-pad, or the left stick read as one, with a held direction
    // repeating -- 1 up, 2 down, 3 left, 4 right.
    int dir = 0;
    if ((pad.hold & PAD_BUTTON_UP) != 0 || pad.leftStick.y > 0.5f) {
        dir = 1;
    } else if ((pad.hold & PAD_BUTTON_DOWN) != 0 || pad.leftStick.y < -0.5f) {
        dir = 2;
    } else if ((pad.hold & PAD_BUTTON_LEFT) != 0 || pad.leftStick.x < -0.5f) {
        dir = 3;
    } else if ((pad.hold & PAD_BUTTON_RIGHT) != 0 || pad.leftStick.x > 0.5f) {
        dir = 4;
    }
    bool fire = false;
    if (dir != repeatDir_) {
        repeatDir_ = dir;
        repeatTimer_ = kRepeatDelay;
        fire = dir != 0;
    } else if (dir != 0) {
        repeatTimer_ -= dt;
        if (repeatTimer_ <= 0.0f) {
            repeatTimer_ = kRepeatInterval;
            fire = true;
        }
    }
    if (fire) {
        in.up = dir == 1;
        in.down = dir == 2;
        in.left = dir == 3;
        in.right = dir == 4;
        // The pad is pointing now, so the mouse's arrow goes until it moves.
        one_.mouseCursor = false;
    }
    if (mouseOwnsScreen()) {
        in.pointerMoved = one_.mouseMoved;
        in.pointerX = one_.mouseX;
        in.pointerY = one_.mouseY;
        // The right button backs out, and a mouse's wheel walks the rows.
        in.back = in.back || (one_.mousePressed & MOUSE_BUTTON_RIGHT) != 0;
        if (one_.mouse.wheel != 0) {
            in.up = one_.mouse.wheel > 0;
            in.down = one_.mouse.wheel < 0;
        }
    }

    // A new touch, in window pixels; the menu divides by the GUI scale itself.
    if (one_.touchNew && !one_.touchTaken) {
        one_.touchTaken = true;
        in.touched = true;
    }
    // Where the finger is now, or was when it lifted: the menu enters a row on
    // the lift, not the landing.
    in.touchHeld = one_.touchHeld;
    in.touchUp = one_.touchUp;
    in.touchX = one_.touchX;
    in.touchY = one_.touchY;
    return in;
}

// **Player 1's controller went**: ask for another, over whatever is up, since
// nothing else on the console can move a menu. Not at once -- docking and
// undocking takes the controller away and gives it back -- and not while a world
// is being opened or saved, which is over by itself. Asked once; somebody who
// sends the question away with a finger has the touch screen.
void App::watchPlayerOne(float dt)
{
    if (!players_.slots().playerOneLost()) {
        playerOneLostFor_ = 0.0f;
        playerOneAsked_ = false;
        return;
    }
    playerOneLostFor_ += dt;
    if (mode_ == Mode::Loading) {
        playerOneAsked_ = false;  // the loading screen took the question down
        return;
    }
    if (playerOneLostFor_ < kPlayerOneGrace || playerOneAsked_) {
        return;
    }
    playerOneAsked_ = true;
    if (mode_ == Mode::Playing) {
        // As + does, so that going back goes to the pause menu.
        one_.closeScreens();
        mode_ = Mode::Paused;
        menu_->open(Menu::Screen::Pause);
    }
    menu_->openControllers();
}

void App::frame(float dt)
{
    ++frame_;
    panoramaDt_ = dt;
    if ((frame_ % 120) == 0) {
        logFlush();
    }
    // The options are in a save that is only durable once committed; a menu that
    // changed one has already asked, and this catches the rest.
    if ((frame_ % 1800) == 0) {
        userCommit();
    }
    // **Everything below is Player 1's**: the menus and the world answer to one
    // controller, and which one that is settles here.
    inputPoll();
    const u32 nowMs = u32(monotonicNanos() / 1000000);
    radio_.service();
    gamepad_.service(nowMs);
    // Before the players: a paired console is a controller among the others.
    pairedPads_.pump(nowMs);
    u32 playing = 0, seated = 0;  // by the controller, and by the player
    play::UserRef inWorld[Seat::kMax];
    int inWorldCount = 0;
    for (const std::unique_ptr<Seat>& seat : seats_) {
        if (seat != nullptr) {
            playing |= seat->pad() >= 0 ? 1u << seat->pad() : 0u;
            seated |= 1u << seat->player();
        }
        if (seat != nullptr && seat->inWorld()) {
            inWorld[inWorldCount++] = seat->user();
        }
    }
    players_.setInWorld(inWorld, inWorldCount);
    players_.update(gfx::docked() ? kPlayersDocked : kPlayersHandheld, playing);
    if (menu_->controllersOpen()) {
        players_.takeOverOnCombo();
    }
    pairedPads_.tell(players_.slots(), mode_ != Mode::Playing, menu_->hasSecondPage(),
                     packApplied_, seated);
    servePack();
    refreshDisplay();
    layGuiOut();
    PadStatus pad;
    inputRead(players_.activePad(), &pad);
    if (gamepad_.stage() == GamepadMode::Stage::Here || mode_ == Mode::Gamepad) {
        gamepadFrame(pad, dt);
        return;
    }
    readMouse(&pad);
    pad_ = pad;
    one_.triggerTaken = 0;
    readTouch(pad);
    if ((pad.hold & PAD_BUTTON_B) == 0) {
        one_.jumpLocked = false;
    }

    if (keyboard_ != nullptr) {
        keyboard_->settle(&pad_);
    }
    // The system keyboard takes everything while it is up -- it is modal, so
    // `update` shows it and returns its answer.
    if (keyboard_ != nullptr && keyboard_->visible()) {
        // **The other consoles are told first**, because `update` does not come
        // back until the player has finished typing: nothing is sent for all of
        // that, and ten seconds of it reads as a console that has gone.
        if (host_ != nullptr) {
            host_->announceAway(net::link::kAppletAwayMs);
        }
        if (guest_ != nullptr) {
            guest_->announceAway(net::link::kAppletAwayMs);
        }
        pairedPads_.announceAway(nowMs, net::link::kAppletAwayMs);
        std::string typed;
        const Keyboard::Result result = keyboard_->update(&pad_, &typed);
        // **A sign owns the keyboard when its editor opened it**, and the
        // menu's rows own it otherwise. The two cannot both be up: the editor
        // takes the buttons the pause menu would be opened with. Either way the
        // editor stays up for the next line.
        PlayerView* writer = one_.signEditor.awaitingLine() ? &one_ : nullptr;
        for (const std::unique_ptr<Seat>& seat : seats_) {
            if (seat != nullptr && seat->view().signEditor.awaitingLine()) {
                writer = &seat->view();
            }
        }
        if (writer != nullptr) {
            if (result == Keyboard::Result::Ok) {
                writer->finishSignLine(&typed);
            } else if (result == Keyboard::Result::Cancel) {
                writer->finishSignLine(nullptr);
            }
            return;
        }
        if (result == Keyboard::Result::Ok) {
            const bool wasChat = menu_->pendingEdit() == Menu::Edit::Chat;
            menu_->applyEdit(typed);
            // The Teleport row's line, read into a command by `applyEdit`.
            runDebugCommand(0);
            // **A typed line goes out and the pause ends with it**, which is
            // what a1.1.2's chat screen does: `Material` closes on Enter and hands
            // the player straight back to the world. Nothing else the keyboard
            // is opened for leaves the screen it was opened from.
            if (wasChat) {
                const std::string line = menu_->takeChat();
                if (one_.net != nullptr && !line.empty()) {
                    one_.net->chat(line);
                } else if (host_ != nullptr && !line.empty()) {
                    // **A host's own line goes to everybody and is written to
                    // its own log**, which is 3DAlpha's `applyPause`: the server
                    // echoes a guest's line to the others and the host is not
                    // one of its own guests, so nothing would ever show it.
                    // Without this the host could read the guests and they
                    // could never read the host.
                    host_->say(line);
                    one_.chat.add(gui_->fontWidths(), line);
                }
                if (mode_ == Mode::Paused) {
                    mode_ = Mode::Playing;
                }
            }
        } else if (result == Keyboard::Result::Cancel) {
            menu_->cancelEdit();
        }
        return;
    }

    watchPlayerOne(dt);

    if (sound_ != nullptr) {
        MC_SECTION("app.soundUpdate");
        sound_->update();
    }

    // **The menu's own login, if it has one.** Null and a return in every
    // single-player frame -- see `Menu::pumpOnline`.
    //
    // **Only while there is no world**, because once there is, `HostPlay` and
    // `GuestPlay` service the same link themselves and a second service in the
    // same frame reads the socket and drains the events out from under them.
    //
    // **On the session's clock, milliseconds of `monotonicNanos`**, the one
    // `Online`, `HostPlay` and `GuestPlay` pump the same login with. This was
    // `nowMillis()`, the wall clock: once a joiner's lobby serviced the link too,
    // the login saw two clocks every frame, took each switch for a suspension and
    // sent two keep-alives a frame -- and an answer read across a switch failed
    // it with "Lost the connection to the server".
    if (one_.game == nullptr) {
        menu_->pumpOnline(nowMs);
    }
    // **The host's Login has arrived**, which is the moment a guest has a world
    // to be in. Polled rather than returned from `update`, because it lands on
    // the network's schedule and not on a button press.
    if (one_.game == nullptr && menu_->guestReady()) {
        if (openGuestWorld()) {
            mode_ = Mode::Loading;
            menu_->open(Menu::Screen::Loading);
        }
    }

    // The menus take the pad whenever one is up.
    if (mode_ == Mode::Menu || mode_ == Mode::Paused || mode_ == Mode::Dead) {
        MenuResult result = menu_->update(menuInput(pad, dt), one_.list.scale, one_.list.width, one_.list.height,
                                          one_.list.originX, one_.list.originY);
        if (result == MenuResult::BackupWorld) {
            // Blocks and draws as it goes, like ConvertWorld below; what comes
            // back is what Continue would have been.
            busyTitle_ = "Copying the world";
            menu_->open(Menu::Screen::Loading);
            menu_->setLoading(busyTitle_, "Starting", -1);
            draw();
            ++frame_;
            result = menu_->runBackup(&App::onConvertProgress, this);
        }
        switch (result) {
        case MenuResult::PlayWorld:
            if (openWorld()) {
                mode_ = Mode::Loading;
                menu_->open(Menu::Screen::Loading);
            }
            break;
        case MenuResult::JoinServer:
            if (openServer()) {
                mode_ = Mode::Loading;
                menu_->open(Menu::Screen::Loading);
            }
            break;
        case MenuResult::HostWorld:
            if (openHostedWorld()) {
                mode_ = Mode::Loading;
                menu_->open(Menu::Screen::Loading);
            }
            break;
        case MenuResult::JoinSession:
            break;
        case MenuResult::SendChat:
            break;
        case MenuResult::DebugCommand:
            runDebugCommand(pad.trigger);
            break;
        case MenuResult::ConvertWorld:
            // **Blocks until it is done, drawing as it goes**: the world is
            // closed, so there is nothing else to run, and the converter never
            // touches the original until its copy is verified.
            busyTitle_ = "Converting the world";
            menu_->open(Menu::Screen::Loading);
            menu_->setLoading(busyTitle_, "Starting", -1);
            draw();
            ++frame_;
            menu_->runConvert(&App::onConvertProgress, this);
            break;
        case MenuResult::Resume:
            mode_ = Mode::Playing;
            // The press that closed the menu is the menu's, not the game's: A
            // resumes here and throws the held item out there.
            one_.triggerTaken |= pad.trigger;
            break;
        case MenuResult::ExitWorld:
        case MenuResult::TitleMenu: {
            // **A session chooses its own next screen.** `closeSession` puts up
            // the server list, or a1.1.2's disconnect screen when the server
            // ended it, and forcing the title over that would throw away the
            // one thing the player needs to read.
            const bool wasRemote = one_.net != nullptr || guest_ != nullptr;
            const bool wasHost = host_ != nullptr;
            closeWorld();
            mode_ = Mode::Menu;
            if (wasHost) {
                menu_->showMultiplayer();
            } else if (!wasRemote) {
                menu_->open(Menu::Screen::Title);
            }
            break;
        }
        case MenuResult::Quit:
            logPrintf("app: quit to the home menu");
            quit_ = true;
            break;
        case MenuResult::Respawn:
            one_.game->respawn();
            mode_ = Mode::Playing;
            one_.triggerTaken |= pad.trigger;
            break;
        case MenuResult::SettingsChanged:
            applyLook();
            one_.layOut();
            for (const std::unique_ptr<Seat>& seat : seats_) {
                if (seat != nullptr) {
                    seat->view().layOut();
                    seat->applyLook();
                }
            }
            gfx::setFrameSettings(settings_.tvFpsLimit, settings_.tvRenderHeight,
                          settings_.handheldFpsLimit);
            if (sound_ != nullptr) {
                sound_->setMusicVolume(settings_.musicVolume < 0
                                           ? 1.0f
                                           : float(settings_.musicVolume) / 100.0f);
                sound_->setSoundVolume(settings_.soundVolume < 0
                                           ? 1.0f
                                           : float(settings_.soundVolume) / 100.0f);
            }
            userCommit();
            if (settings_.texturePack != packApplied_) {
                applyPack(settings_.texturePack);
            } else if (settings_.skin != skinApplied_) {
                applySkin();
            }
            if (one_.game != nullptr) {
                applyWorldRules();
                one_.world.streamer->setAutosaveSeconds(settings_.autosaveSeconds < 0
                                                  ? 30
                                                  : settings_.autosaveSeconds);
                if (meshDistance() != one_.world.chunks->config().meshDistance) {
                    one_.world.resize(meshDistance(),
                                      [this](usize reclaim) { return memoryPlan(reclaim); });
                    renderer_->setMeshDistance(meshDistance());
                    if (one_.game != nullptr) {
                        one_.game->setMeshDistance(meshDistance());
                    }
                    if (one_.net != nullptr) {
                        one_.net->wantDistance(
                            std::min(meshDistance(), net::WorldServer::kMaxViewerDistance));
                    }
                    resizeSeats();
                }
            }
            break;
        case MenuResult::EditText:
            // **A row that asked for the keyboard and did not get one says
            // so.** Silently doing nothing is indistinguishable from a dead
            // button, which is exactly how this looked from the outside.
            if (keyboard_ == nullptr
                || !keyboard_->open(menu_->editInitial(), menu_->editMaxLength())) {
                menu_->cancelEdit();
                menu_->setMessage("The system keyboard would not open.");
            }
            break;
        case MenuResult::None:
            break;
        }
    }

    if (one_.game == nullptr) {
        return;
    }

    // **The session, before anything reads the world.** A guest moves bytes
    // between the link and the channel `NetPlay` parses out of; a host applies
    // what the guests did and serves them what changed.
    if (guest_ != nullptr) {
        guest_->pump();
        // **The host's rules, adopted rather than chosen.** A guest in a
        // Survival world must not be flying and a guest in a Creative one must
        // not be starving, and the host's pause menu can change it without
        // anybody leaving the world.
        if (guest_->takeRulesChange()) {
            worldSettings_.gamemode = guest_->gamemode();
            worldSettings_.difficulty = guest_->difficulty();
            applyWorldRules();
        }
    }
    if (host_ != nullptr) {
        // **This world's own pools, not a bare set of them.** Everything a
        // guest does is applied through these: its break drops a stack and
        // throws particles, its place fills a pool, its punch has to find the
        // animal in one -- and `WorldServer` reads the mob pool through
        // `ServerWorld::mobs` to decide what to tell the guests about at all.
        // An empty `item::Effects` here was a host that sent no mob spawns, so
        // a guest saw the items on the ground and nothing else alive.
        const item::Effects effects = one_.game->effects();
        // **Where this console is standing, before the session is pumped.**
        // The server decides where the next guest lands from it and every
        // guest draws this player from it, so without it the host was a body
        // at the world origin that never moved. Once a frame; `reportPose` is
        // what throttles the radio down to a tick.
        //
        // **Before `pump` rather than after it, which is 3DAlpha's order.**
        // `pump` is what logs a waiting guest in, and the Named Entity Spawn
        // it writes for this console is built from the pose -- and every guest
        // who joined the lobby logs in on the *first* frame the world is open,
        // which is exactly the frame that has no pose yet. After `pump` they
        // each saw the host standing at 0, 0, 0 until the next position update
        // moved them. `reportPose` says the same thing about itself: the
        // server has to know this before anybody has joined.
        host_->reportPose(one_.game->body(), one_.game->camera(1.0f));
        host_->pump(*one_.world.streamer, *one_.world.chunks, effects, one_.game->editableDrops(),
                    one_.game->editableFallingBlocks(), one_.game->editablePrimedTnt(), one_.chat,
                    gui_->fontWidths());
    }
    serveLocals();

    // **Everything the session delivered, before anything reads the world.**
    // This is where a method of another original class polls its handler in a1.1.2: the columns, the
    // block changes, the teleport that places the player, and the chat.
    if (one_.net != nullptr) {
        one_.net->pump(*one_.world.streamer, *one_.world.chunks, *one_.game, one_.chat, gui_->fontWidths());
        if (one_.net->closed()) {
            // The world goes, `closeSession` says why, and the frame ends
            // here -- there is nothing left for it to tick.
            closeWorld();
            mode_ = Mode::Menu;
            return;
        }
    }

    pumpSeats();

    // A running world: the clock, the ticks, the stream. **A menu stops it only once
    // nobody is playing**: the others go on beside it.
    int ticks = 0;
    const bool running = !everybodyPaused();
    if (running) {
        tickDebt_ += double(dt);
        while (tickDebt_ >= kTickSeconds && ticks < kMaxTicksPerFrame) {
            tickDebt_ -= kTickSeconds;
            ++ticks;
        }
        if (tickDebt_ > kTickSeconds) {
            tickDebt_ = 0.0;
        }
    }
    partial_ = float(tickDebt_ / kTickSeconds);

    // **The palette's icons are drawn a couple a frame in the background**, so
    // opening it and turning its pages never has to rasterise a page at once.
    if (mode_ == Mode::Playing && one_.creative != nullptr
        && worldSettings_.gamemode == settings::Gamemode::Creative) {
        one_.creative->warm(2);
    }

    if (mode_ != Mode::Playing) {
        minus_.cancel();  // `-` is the menus' there
    }
    if (mode_ == Mode::Playing) {
        // **- and Y together open the debug menu**: a pause screen over the
        // world with the overlay's switches. Either button may land last.
        constexpr u32 kDebugCombo = PAD_BUTTON_MINUS | PAD_BUTTON_Y;
        const u32 landed = pad.trigger & ~one_.triggerTaken;
        const gui::HoldChord::Event minus =
            minus_.step((pad.hold & PAD_BUTTON_MINUS) != 0, (landed & PAD_BUTTON_MINUS) != 0,
                        (pad.hold & PAD_BUTTON_Y) != 0, (landed & PAD_BUTTON_Y) != 0);
        if (minus == gui::HoldChord::Event::Chord) {
            one_.closeScreens();
            one_.triggerTaken |= kDebugCombo;
            mode_ = Mode::Paused;
            menu_->open(Menu::Screen::Debug);
        } else if ((pad.trigger & PAD_BUTTON_PLUS) != 0) {
            one_.closeScreens();
            mode_ = Mode::Paused;
            menu_->open(Menu::Screen::Pause);
        } else {
            // **Y is the Creative palette**, in a Creative world and nowhere
            // else, and unlike X it is a toggle: this is the screen a player is
            // in and out of every few seconds, and asking them to reach for B
            // every time would put the two halves of one gesture on two
            // buttons. It works from the world, which is what `uiTakesButtons`
            // gates -- with the buttons already a screen's, Y is that screen's
            // own (`creativeInput` closes with it, and the container window
            // right-clicks with it).
            if (one_.secondUp && !one_.signEditor.isOpen()) {
                one_.secondInput(pad, minus == gui::HoldChord::Event::Tap);
            }
            one_.play(pad, dt, tickCount_, partial_);
            // **A card that stops taking writes is said out loud**, once a second at
            // most and only when the count has moved: it used to be a world that
            // simply never finished saving.
            if (one_.world.streamer != nullptr && !one_.game->remote() && (frame_ % 60) == 0) {
                const u32 refused = one_.world.streamer->writeFailures();
                if (refused != toldWriteFailures_) {
                    toldWriteFailures_ = refused;
                    i32 cx = 0, cz = 0;
                    one_.world.streamer->lastFailedWrite(&cx, &cz);
                    char why[48];
                    one_.world.streamer->lastFailureText(why, sizeof(why));
                    char line[128];
                    std::snprintf(line, sizeof(line),
                                  "\xC2\xA7\x63" "Chunk writes refused: %u (%d, %d) %s",
                                  unsigned(refused), int(cx), int(cz), why);
                    one_.chat.post(gui_->fontWidths(), line);
                    logPrintf("world: %s", line + 3);
                }
            }
            // **Which pool turned a click down, said out loud.** A click that
            // spawned nothing looks identical from outside whether the item had
            // nowhere to go or the heap said stop; the pools count their
            // refusals and this is the sentence for the one that rose.
            if (const char* message = item::limitMessage(one_.game->takeRefusal())) {
                one_.chat.post(gui_->fontWidths(), message);
            }
        }
    }
    seatFrame(dt, nowMs);
    // **A remote player does not tick until the server has said where they
    // are.** a method of another original class is what places them, and until it arrives the body is
    // standing at whatever `openRemote`'s stub level says -- so ticking it
    // would walk it down through columns that have not arrived, and the
    // teleport would then have to drag it back up. 3DAlpha's pre-play loop
    // does the same: it pumps the session and the streamer and nothing else.
    const bool waitingForSpawn = one_.net != nullptr && !one_.net->placed();
    if (running && !waitingForSpawn) {
        one_.game->tick(mode_ == Mode::Playing ? one_.gameInput(pad) : play::GameInput{}, ticks);
        tickCount_ += ticks;
        renderer_->advanceCloudTicks(ticks);
        // a1.1.2's music counter runs on world ticks, not on frames.
        {
            MC_SECTION("app.soundTick");
            sound_->tick(ticks);
        }
        // `GuiIngame`'s method -- and so does the chat, which is why a line fades over ten
        // seconds of *world* time and stands still while the game is paused.
        one_.chat.tick(ticks);
        for (const std::unique_ptr<Seat>& seat : seats_) {
            if (seat != nullptr) {
                seat->tick(ticks);
            }
        }
    }

    if (ticks > 0) {
        double px = 0.0, py = 0.0, pz = 0.0;
        one_.game->feet(&px, &py, &pz);
        animateTiles(ticks, px, pz, one_.game->yaw());
        for (const std::unique_ptr<Seat>& seat : seats_) {
            if (seat != nullptr && seat->inWorld()) {
                const play::Game& game = *seat->view().game;
                game.feet(&px, &py, &pz);
                seat->view().animateCompass(ticks, px, pz, game.yaw());
            }
        }
    }

    if (mode_ == Mode::Loading && one_.net != nullptr && (pad.trigger & PAD_BUTTON_PLUS) != 0) {
        // **A way out of a download that is going nowhere.** There is no pause
        // menu here -- the world is not up yet -- so this is the only button
        // this screen reads, and 3DAlpha's progress screen says so too.
        closeWorld();
        mode_ = Mode::Menu;
        return;
    }
    if (mode_ == Mode::Loading && one_.net != nullptr) {
        // **a1.1.2's Downloading Terrain screen, which waits for a position
        // and not for terrain**: a method of another original class is what closes it. Until then the
        // screen says which stage the session reached and how much has arrived,
        // because a download that does not finish is the one failure whose
        // cause is invisible from the outside -- "connecting" with nothing in
        // is a network or an address, "playing" with bytes but no columns is
        // the server, and columns climbing is simply a slow link.
        char line[96];
        std::snprintf(line, sizeof(line), "%s -- %lu KB, %d chunks", one_.net->stage(),
                      (unsigned long)(one_.net->bytesIn() / 1024), one_.net->columns());
        menu_->setLoading("Downloading terrain", line, -1);
        // **And then the ground under them**, because a player dropped into a
        // column that has not arrived falls through the world for as long as
        // it takes. Bounded: past `kGroundGraceFrames` the world is entered
        // anyway, since a server that will not send that one column is a
        // failure the disconnect screen cannot describe and standing in the
        // air at least says something.
        const tick::TickWorld* ground = one_.world.streamer->worldTick();
        const bool standing =
            ground != nullptr
            && ground->chunkResident(chunkOf(one_.game->body().x), chunkOf(one_.game->body().z));
        placedFrames_ = one_.net->placed() ? placedFrames_ + 1 : 0;
        if (++loadingFrames_ > 30 && one_.net->placed()
            && (standing || placedFrames_ > kGroundGraceFrames) && !soundsLoading()) {
            mode_ = Mode::Playing;
        }
    } else if (mode_ == Mode::Loading) {
        const int side = 2 * meshDistance() + 1;
        const int percent = one_.world.streamer->stats().columnsResident * 100 / (side * side);
        menu_->setLoading("Loading level", "Building terrain", percent > 100 ? 100 : percent);
        // At least a few frames of the screen, so it is seen rather than
        // flashed, and then as soon as the player is standing somewhere.
        if (++loadingFrames_ > 30 && one_.game->ready() && !soundsLoading()) {
            mode_ = Mode::Playing;
        }
    }
    if (mode_ == Mode::Playing && one_.game->dead()) {
        // A dead player has no inventory to arrange, and the screen would
        // otherwise still be drawn under the game-over menu with nothing
        // feeding it input.
        one_.closeScreens();
    }
    if (mode_ == Mode::Playing && one_.game->dead()
        && one_.game->vitals().deathTime >= entity::kPlayerDeathTicks) {
        mode_ = Mode::Dead;
        menu_->setScore(one_.game->score());
        menu_->open(Menu::Screen::GameOver);
    }

    one_.game->syncSelfBody(partial_);
    net::ViewState view;
    one_.describeView(partial_, mode_ == Mode::Playing, !running, &view);
    // Where the ears are: a1.1.2 sets this from the render view entity every
    // frame, and `playSoundAt` is attenuated against it.
    audio::Listener ears[audio::kMaxListeners];
    int listening = 0;
    ears[listening++] = {view.camera.x, view.camera.y, view.camera.z, view.camera.yaw};
    for (const std::unique_ptr<Seat>& seat : seats_) {
        if (seat != nullptr && seat->worldShown()) {
            const play::Camera at = seat->view().game->camera(partial_);
            ears[listening++] = {at.x, at.y, at.z, at.yaw};
        }
    }
    sound_->setListeners(ears, listening);
    // **Before this console draws it**: the others draw it too, and are behind by
    // the way there already. Not from behind a loading screen.
    const int views = 1 + seatsIn();
    for (const std::unique_ptr<Seat>& seat : seats_) {
        if (seat != nullptr) {
            seat->stream(frame_, views, dt, partial_, !running);
        }
    }
    if (pairedPads_.watched() && mode_ != Mode::Loading) {
        one_.describeDoll(&view);
        const net::ViewState* seen[play::kMaxPanes] = {&view};
        for (const std::unique_ptr<Seat>& seat : seats_) {
            if (seat != nullptr && seat->worldShown()) {
                seen[seat->player()] = &seat->view().shown;
            }
        }
        pairedPads_.show(seen, nowMs);
    }
    one_.stream(view, one_.game->scene(), frame_, mode_ == Mode::Playing, views, dt, partial_);
    // **The Autosave option's timer, which nothing here ever ticked.** The
    // interval was set at world open and the menu row changed it, but without
    // this call every edit of a session waited for Exit World, which is the
    // long "Saving the world" freeze. The streamer queues the writes for the
    // I/O thread; a no-op when the timer is off or the world is a remote one.
    {
        MC_SECTION("app.tickSaves");
        one_.world.streamer->tickSaves(nowMillis());
    }

}

// What is drawn from a tile that moves, `ticks` further on. `x`, `z` and `yaw` are
// the player's, for the needle of a compass.
void App::animateTiles(int ticks, double x, double z, float yaw)
{
    // **The fire tiles, on the world's clock and ahead of the draw.**
    //
    // `RenderEngine.updateDynamicTextures` steps every registered `TextureFX`
    // once per *frame*; this steps them once per *tick*, for the same reason
    // the particles and the music counter do -- a console drawing 30 frames a
    // second and one drawing 60 should see the same fire, only sampled less
    // often. `ticks` is zero on most frames and on a paused game, so the
    // common case is a compare and the flame stands still with the world.
    //
    // Fire was the one animated tile this port drew from the atlas alone: the
    // settled picture `applyAnimatedTiles` bakes in, held still. See
    // core/texture/texture_fx.hpp.
    if (ticks > 0 && flames_ != nullptr && flames_->present()) {
        MC_SECTION("app.fxFlames");
        flames_->tick(ticks);
        for (int which = 0; which < texture::kFlameCount; ++which) {
            const int tile = flames_->tile(which);
            if (tile >= 0) {
                renderer_->setAtlasTile(tile, flames_->texels(which));
            }
        }
    }

    // **Water and lava, on the same clock and in the same place.** Six runs
    // rather than six tiles: a flowing fluid's four tiles hold one picture and
    // a row of two of them is one push, because `setAtlasTile`'s `across`
    // writes a run side by side. That is what `tileSize = 2` means, and those
    // four tiles are the ones core/mesh/fluid.cpp already spins its sample
    // square across.
    if (ticks > 0 && fluids_ != nullptr && fluids_->present()) {
        MC_SECTION("app.fxFluids");
        fluids_->tick(ticks);
        for (int i = 0; i < fluids_->writeCount(); ++i) {
            renderer_->setAtlasTile(fluids_->tile(i), fluids_->texels(i), fluids_->across(i));
        }
    }

    one_.animateCompass(ticks, x, z, yaw);
}

// **Who is in this world without a radio**: the consoles that draw it beside this one,
// and the extra players. A hosted world has the server they have it from; one of this
// console's own gets one with nobody else on it, once there is somebody to serve. It
// stays until the world closes: what is alive here carries the ids that server gave
// it.
play::HostPlay& App::localServer()
{
    if (host_ != nullptr) {
        if (!host_->isOpen()) {
            host_->openLocal(currentUser().name);  // the session failed, and not the world
        }
        return *host_;
    }
    if (viewers_ == nullptr) {
        viewers_ = std::make_unique<play::HostPlay>();
        viewers_->setConsoleName(currentUser().name);
        // The extra players' saves are read here, as the guests' of a session are.
        viewers_->bindWorld(one_.world.streamer.get());
        viewers_->openLocal(currentUser().name);
        viewers_->setWorldRules(worldSettings_.gamemode, worldSettings_.difficulty);
        viewers_->setSkin(ownSkinPage_.data(), ownSkinPage_.size());
        viewers_->setMaxGuestDistance(servedDistance());
        one_.game->setHost(viewers_.get());
    }
    if (!viewersServed_) {
        viewersServed_ = true;
        one_.world.streamer->setBlockWatcher(&play::HostPlay::blockWatcher, viewers_.get());
    }
    return *viewers_;
}

void App::serveLocals()
{
    const bool watched = pairedPads_.watched() && mode_ != Mode::Loading && one_.net == nullptr;
    // Whom each of them watches, by the player they are.
    u8 follows[play::kMaxPanes] = {};
    bool seated = false;
    for (const std::unique_ptr<Seat>& seat : seats_) {
        if (seat != nullptr && seat->hostId != 0) {
            follows[seat->player()] = seat->hostId;
            seated = true;
        }
    }
    if (host_ != nullptr) {
        pairedPads_.serveWorld(watched ? host_.get() : nullptr, servedDistance(), follows);
        pairedPads_.serveMaps(*one_.world.streamer);
        return;
    }
    if (!watched) {
        pairedPads_.serveWorld(nullptr, 0);
        if (!seated) {
            if (viewers_ != nullptr && viewersServed_) {
                viewersServed_ = false;
                one_.world.streamer->setBlockWatcher(nullptr, nullptr);
            }
            return;
        }
    }
    play::HostPlay& server = localServer();
    server.reportPose(one_.game->body(), one_.game->camera(1.0f));
    if (watched) {
        pairedPads_.serveWorld(&server, servedDistance(), follows);
        pairedPads_.serveMaps(*one_.world.streamer);
    }
    const item::Effects effects = one_.game->effects();
    server.pump(*one_.world.streamer, *one_.world.chunks, effects, one_.game->editableDrops(),
                one_.game->editableFallingBlocks(), one_.game->editablePrimedTnt(), one_.chat,
                gui_->fontWidths());
}

// ---- the extra players ---------------------------------------------------------

int App::seatsIn() const
{
    int count = 0;
    for (const std::unique_ptr<Seat>& seat : seats_) {
        count += seat != nullptr && seat->inWorld() ? 1 : 0;
    }
    return count;
}

bool App::everybodyPaused() const
{
    // A world that is somebody else's does not stop for this console, and one of its own
    // not while somebody on another is in it.
    if (mode_ != Mode::Paused || one_.net != nullptr
        || (host_ != nullptr && host_->guests() > 0)) {
        return false;
    }
    for (const std::unique_ptr<Seat>& seat : seats_) {
        if (seat != nullptr && seat->inWorld() && !seat->paused()) {
            return false;
        }
    }
    return true;
}

bool App::seatOn(int pad) const
{
    for (const std::unique_ptr<Seat>& seat : seats_) {
        if (seat != nullptr && pad >= 0 && seat->pad() == pad) {
            return true;
        }
    }
    return false;
}

bool App::seatWaits(const play::UserRef& who) const
{
    for (const std::unique_ptr<Seat>& seat : seats_) {
        if (seat != nullptr && seat->inWorld() && seat->pad() < 0 && seat->user() == who) {
            return true;
        }
    }
    return false;
}

int App::seatDistance(int count) const
{
    return std::min(meshDistance(), count <= 1 ? kSeatDistance : kSeatDistanceOfMany);
}

// What is free, less what the first player's budgets and the others' may still grow
// into.
MemoryPlan App::seatPlan(int distance, const Seat* resized) const
{
    usize promised = one_.world.promised();
    if (one_.net == nullptr) {
        promised += livePlan_.cleanCacheBytes + livePlan_.dirtyCacheBytes;
    }
    for (const std::unique_ptr<Seat>& seat : seats_) {
        if (seat != nullptr && seat.get() != resized && seat->inWorld()) {
            promised += seat->view().world.promised();
        }
    }
    usize free = heapFreeBytes()
                 + (resized != nullptr ? resized->view().world.reclaimable() : 0);
    if (isAppletMode()) {
        free = std::min(free, heapTotalBytes() / 100 * kAppletHeapPercent);
    }
    const MemoryPlan plan = planSeat(free, promised, distance);
    logPrintf("seat: %u MB free, %u MB promised, distance %d -> meshes %u MB (x2), columns %u MB",
              unsigned(free >> 20), unsigned(promised >> 20), distance,
              unsigned(plan.meshArenaBytes >> 20), unsigned(plan.columnBudgetBytes >> 20));
    return plan;
}

void App::resizeSeats()
{
    const int distance = seatDistance(seatsIn());
    for (const std::unique_ptr<Seat>& seat : seats_) {
        if (seat == nullptr || !seat->inWorld() || seat->distance() == distance) {
            continue;
        }
        const MemoryPlan plan = seatPlan(distance, seat.get());
        if (plan.meshArenaBytes > 0) {
            seat->setDistance(distance, plan);
        }
    }
}

std::vector<u8> App::skinPageOf(const play::UserRef& who)
{
    const play::PlayerProfile* profile = players_.profileOf(who);
    return skinPage(profile != nullptr ? profile->settings.skin : std::string());
}

std::vector<u8> App::skinPage(const std::string& key)
{
    std::string path;
    bool fromPack = false;
    if (key.empty() || !texture::skinPathForKey(key, texture::kPacksDir, texture::kSkinsDir, &path,
                                                &fromPack)) {
        return packSkinPage_;
    }
    std::vector<u8> page;
    if (!texture::decodePlayerSkinPage(fs_, path, fromPack, &page)
        || page.size() != net::kSkinPageBytes) {
        // The file vanished between being chosen and being read.
        logPrintf("skin: %s could not be read", key.c_str());
        return packSkinPage_;
    }
    return page;
}

// **Over the pack's own `char.png`, and only on the `Player` page**: the other people on a
// server wear the pack's character rather than this console's choice -- see
// `EntitySkin::OtherPlayer`.
void App::applySkin()
{
    skinApplied_ = settings_.skin;
    ownSkinPage_ = skinPage(settings_.skin);
    if (ownSkinPage_.empty()) {
        return;
    }
    renderer_->setPlayerPage(ownSkinPage_.data());
    if (host_ != nullptr) {
        host_->setSkin(ownSkinPage_.data(), ownSkinPage_.size());
    }
    if (viewers_ != nullptr) {
        viewers_->setSkin(ownSkinPage_.data(), ownSkinPage_.size());
    }
    // In somebody else's world the others see it from the next time on: a host takes one
    // skin from each connection (`WorldServer`, `skinSeen`).
}

// Their own arm and their own figure in the inventory, on their view's sheet.
void App::wearSkin(const Seat& seat)
{
    const std::vector<u8> page = skinPageOf(seat.user());
    if (page.empty()) {
        return;
    }
    renderer_->setView(seat.view().view);
    renderer_->setPlayerPage(page.data());
    renderer_->setView(0);
}

// **A name a Java server takes**: letters, digits and _, at most sixteen of them, and
// nobody else's on this console -- a server throws the first of two out.
std::string App::serverNameOf(const Seat& seat) const
{
    constexpr usize kLongest = 16;
    std::string name;
    for (const char c : players_.nameOf(seat.user())) {
        const bool plain = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z')
                           || (c >= '0' && c <= '9') || c == '_';
        if (plain && name.size() < kLongest) {
            name += c;
        }
    }
    const std::string number = std::to_string(seat.player() + 1);
    if (name.empty()) {
        name = "Player" + number;
    }
    bool used = name == menu_->username();
    for (const std::unique_ptr<Seat>& other : seats_) {
        used = used || (other != nullptr && other.get() != &seat && other->session != nullptr
                        && other->serverName == name);
    }
    if (used) {
        name.resize(std::min(name.size(), kLongest - 2));
        name += "_" + number;
    }
    return name;
}

// Into the world that is open, whoever's it is.
void App::enterSeat(Seat& seat)
{
    const int distance = seatDistance(seatsIn() + 1);
    const MemoryPlan plan = seatPlan(distance, nullptr);
    if (plan.meshArenaBytes == 0 || !renderer_->ensureViews(seat.view().view + 1)) {
        seat.explain("Not enough memory",
                     isAppletMode() ? "Start the game from its icon, or over a game, for more."
                                    : "A shorter render distance leaves more of it.");
        return;
    }
    net::PacketChannel* channel = nullptr;
    seat.ownWorld = one_.net == nullptr;
    std::string why = "This world is full.";
    const std::string name = players_.nameOf(seat.user());
    if (session_ != nullptr) {
        seat.serverName = serverNameOf(seat);
        seat.session = std::make_unique<net::ClientSession>();
        if (seat.session->start(menu_->serverHost(), menu_->serverPort(), seat.serverName)) {
            channel = seat.session.get();
        } else {
            why = "The network thread could not be started.";
        }
    } else if (guest_ != nullptr) {
        if (!guest_->seatsOffered()) {
            why = "The host needs a newer version for that.";
        } else {
            seat.guestSeat = guest_->addSeat(name, seat.user());
            channel = seat.guestSeat >= 0 ? guest_->seatChannel(seat.guestSeat) : nullptr;
        }
    } else {
        play::HostPlay& server = localServer();
        // Where Player 1 stands is where a new one is put.
        server.reportPose(one_.game->body(), one_.game->camera(1.0f));
        seat.hostId = server.addSeat(*one_.world.streamer, name, seat.user(), &why);
        channel = seat.hostId != 0 ? server.seatChannel(seat.hostId) : nullptr;
    }
    if (channel != nullptr
        && !seat.enter(*channel, plan, distance, snowHidesFloor_, session_ == nullptr,
                       skinPageOf(seat.user()))) {
        why = "There is not enough memory.";
        channel = nullptr;
    }
    if (channel == nullptr) {
        leaveWorld(seat);
        seat.explain("Could not join", why);
        return;
    }
    renderer_->setView(seat.view().view);
    renderer_->forgetViewSkins();
    renderer_->setView(0);
    wearSkin(seat);
    resizeSeats();
    logPrintf("seat: player %d is in, %d chunks far", seat.player() + 1, distance);
}

void App::leaveWorld(Seat& seat)
{
    seat.leave();
    // After that: their last words are still in the stream.
    if (seat.hostId != 0) {
        (host_ != nullptr ? *host_ : *viewers_).removeSeat(seat.hostId);
        seat.hostId = 0;
    }
    if (seat.guestSeat >= 0) {
        if (guest_ != nullptr) {
            guest_->removeSeat(seat.guestSeat);
        }
        seat.guestSeat = -1;
    }
    if (seat.session != nullptr) {
        seat.session->stop("Quitting");
        seat.session.reset();
    }
}

void App::removeSeat(int index)
{
    if (seats_[index] == nullptr) {
        return;
    }
    logPrintf("seat: player %d leaves", seats_[index]->player() + 1);
    leaveWorld(*seats_[index]);
    seats_[index].reset();
    layPanes();
}

void App::closeSeats()
{
    for (int i = 0; i < Seat::kMax; ++i) {
        removeSeat(i);
    }
    joinPrompt_.clear();
}

void App::pumpSeats()
{
    for (const std::unique_ptr<Seat>& seat : seats_) {
        if (seat == nullptr || seat->pump()) {
            continue;
        }
        // Their stream ended, and not the world: sent away, or refused.
        const std::string title = seat->view().net->closeTitle();
        const std::string detail = seat->view().net->closeDetail();
        leaveWorld(*seat);
        seat->explain(title, detail);
        resizeSeats();
    }
}

void App::shareSigns(Seat& seat)
{
    world::SignStore& ours = one_.game->signs();
    world::SignStore& theirs = seat.view().game->signs();
    const gui::SignEditor& editor = seat.view().signEditor;
    const world::SignText* writing = nullptr;
    if (editor.isOpen()) {
        const int from = editor.find(theirs);
        const int to = editor.find(ours);
        writing = from >= 0 ? &theirs[from] : nullptr;
        for (int line = 0; from >= 0 && to >= 0 && line < world::kSignLines; ++line) {
            if (std::strcmp(ours[to].lines[line], theirs[from].lines[line]) != 0) {
                ours.setLine(to, line, theirs[from].lines[line]);
                one_.world.streamer->markColumnModified(editor.x(), editor.z());
            }
        }
    }
    theirs.mirror(ours, writing);
}

// **A player is a controller with somebody on it**, and either may move: the Controllers
// screen puts it in another place, a console renumbers it, a battery runs out.
void App::followControllers(float dt)
{
    play::PlayerSlots& slots = players_.slots();
    for (int i = 0; i < Seat::kMax; ++i) {
        if (seats_[i] == nullptr) {
            continue;
        }
        Seat& seat = *seats_[i];
        int found = -1;
        if (!seat.inWorld()) {
            // Still at the list of people, or being told something: it is the
            // controller that counts.
            const play::PadPlace place = slots.placeOf(seat.pad());
            found = slots.connected(seat.pad()) && place.player && place.index > 0 ? seat.pad()
                                                                                    : -1;
        } else {
            for (int player = 1; player < slots.playerCount(); ++player) {
                const int pad = slots.padFor(player);
                if (pad >= 0 && slots.userChosen(pad) && slots.userOf(pad) == seat.user()) {
                    found = pad;
                }
            }
            // Another controller in their place, that nobody has: they go on with it.
            const int here =
                seat.player() < slots.playerCount() ? slots.padFor(seat.player()) : -1;
            if (found < 0 && here >= 0 && !slots.userChosen(here) && !seatOn(here)) {
                players_.choose(here, seat.user());
                found = here;
            }
        }
        if (found >= 0) {
            seat.setPad(found);
            seat.setPlayer(slots.placeOf(found).index);
            seat.lostFor = 0.0f;
            continue;
        }
        // Unassigned, given to somebody else, or the place itself is gone.
        const bool moved = slots.connected(seat.pad()) || seat.player() >= slots.playerCount();
        if (!seat.inWorld() || moved || seat.lostFor > kSeatLostSeconds) {
            removeSeat(i);
            resizeSeats();
            continue;
        }
        if (seat.lostFor == 0.0f) {
            seat.view().closeScreens();
            seat.setPad(-1);  // another controller may be given its number
        }
        seat.lostFor += std::max(dt, 0.001f);
    }
}

void App::joinWith(int pad, int player)
{
    for (int i = 0; i < Seat::kMax; ++i) {
        if (seats_[i] == nullptr || seats_[i]->player() != player) {
            continue;
        }
        // Somebody whose controller is gone: they go on with this one
        // (`followControllers`), unless it is another person's.
        if (seats_[i]->pad() >= 0 || !players_.slots().userChosen(pad)
            || players_.slots().userOf(pad) == seats_[i]->user()) {
            return;
        }
        removeSeat(i);
        resizeSeats();
    }
    // They were in another place, and go on from there.
    if (players_.slots().userChosen(pad) && seatWaits(players_.slots().userOf(pad))) {
        return;
    }
    int free = -1;
    bool viewTaken[Renderer::kMaxViews] = {true};
    for (int i = 0; i < Seat::kMax; ++i) {
        if (seats_[i] == nullptr) {
            free = free < 0 ? i : free;
        } else {
            viewTaken[seats_[i]->view().view] = true;
        }
    }
    if (free < 0) {
        return;
    }
    int view = 1;
    while (viewTaken[view]) {
        ++view;  // three seats, and as many views beside the first
    }
    auto seat = std::make_unique<Seat>(player, view, players_, sound_.get());
    seat->setPad(pad);
    if (!seat->init(shared_, worldSettings_, sheetTerrain_, sheetItems_)) {
        logPrintf("seat: no room for another player's screens");
        one_.chat.post(gui_->fontWidths(),
                       "\xC2\xA7\x37" "There is not enough memory for another player.");
        return;
    }
    logPrintf("seat: controller %d joins as player %d", pad, player + 1);
    seats_[free] = std::move(seat);
    Seat& added = *seats_[free];
    layPanes();
    // Not who the Controllers screen says it is for want of anybody: that is asked.
    const play::UserRef who = players_.slots().userOf(pad);
    if (players_.slots().userChosen(pad) && !players_.slots().taken(who, pad)) {
        added.setUser(who);
        enterSeat(added);
    } else {
        added.chooseUser();
    }
}

void App::seatFrame(float dt, u32 nowMs)
{
    if (mode_ == Mode::Loading) {
        return;
    }
    // While things are being moved about on that screen nothing is anybody's yet.
    const bool settled = !menu_->controllersOpen();
    if (settled) {
        followControllers(dt);
    }
    for (int i = 0; i < Seat::kMax; ++i) {
        if (seats_[i] == nullptr) {
            continue;
        }
        Seat& seat = *seats_[i];
        if (seat.hostId != 0 && seat.inWorld()
            && (seat.view().signEditor.isOpen() || frame_ % 15 == 0)) {
            shareSigns(seat);
        }
        PadStatus pad;
        if (seat.pad() >= 0) {
            inputRead(seat.pad(), &pad);
        }
        // Their own menus are on both, as Player 1's are.
        seat.view().setSecondUp(seat.inWorld() && seat.state() == Seat::State::Playing
                                && pairedPads_.hasSecondScreen(seat.pad()));
        switch (seat.input(pad, dt, tickCount_, partial_)) {
        case Seat::Want::Nothing:
            break;
        case Seat::Want::Enter:
            if (seatWaits(seat.user())) {
                // Back with another controller: that is theirs now, and they go on
                // where they stand (`followControllers`).
                removeSeat(i);
            } else {
                enterSeat(seat);
            }
            break;
        case Seat::Want::Leave:
            removeSeat(i);
            resizeSeats();
            break;
        case Seat::Want::NextGamemode:
            // What the Gamemode row of World Settings does, and for everybody.
            worldSettings_.gamemode =
                settings::Gamemode((int(worldSettings_.gamemode) + 1) % 3);
            settings::saveWorldSettings(fs_, worldDir_, worldSettings_);
            applyWorldRules();
            break;
        }
    }

    play::PlayerSlots& slots = players_.slots();
    if (!settled || slots.playerOneLost()) {
        return;  // any button is an answer to another question then
    }
    for (int id = 0; id < kPadCount; ++id) {
        if (!slots.connected(id) || id == slots.padFor(0) || seatOn(id)) {
            joinPrompt_.clear(id);
            continue;
        }
        PadStatus pad;
        inputRead(id, &pad);
        if ((pad.trigger & PAD_BUTTON_PLUS) == 0) {
            continue;
        }
        using Notice = play::JoinPrompt::Notice;
        const play::PadPlace place = slots.placeOf(id);
        bool room = place.player;
        for (int player = 1; player < slots.playerCount(); ++player) {
            room = room || slots.padFor(player) < 0;
        }
        const Notice refusal = room                                   ? Notice::None
                               : slots.playerCount() < kPlayersDocked ? Notice::Handheld
                                                                      : Notice::Full;
        if (joinPrompt_.press(id, refusal, nowMs)) {
            joinPrompt_.clear(id);
            const int player = slots.join(id);
            if (player > 0) {
                joinWith(id, player);
            }
        }
    }
}

void App::layPanes()
{
    const int first = players_.slots().padFor(0);
    PlayerView* on[play::kMaxPanes] = {};
    int count = 0;
    bool others = false;
    for (const std::unique_ptr<Seat>& seat : seats_) {
        others = others || (seat != nullptr && !pairedPads_.leavesScreen(seat->pad()));
    }
    // **A player who left the television to the others has no part of it.** With a menu
    // up Player 1's is on both, unless somebody is playing there.
    const bool away = one_.game != nullptr && pairedPads_.leavesScreen(first)
                      && (mode_ == Mode::Playing || (mode_ != Mode::Loading && others));
    const play::Pane whole{0, 0, kPadWidth, kPadHeight};
    if (away) {
        one_.place(whole, kPadWidth, kPadHeight, false);
    } else {
        on[count++] = &one_;
    }
    // In the order of the players, which is not the seats'.
    for (int player = 1; player < play::kMaxPanes; ++player) {
        for (const std::unique_ptr<Seat>& seat : seats_) {
            if (seat == nullptr || seat->player() != player) {
                continue;
            }
            if (pairedPads_.leavesScreen(seat->pad())) {
                seat->view().place(whole, kPadWidth, kPadHeight, false);
            } else if (count < play::kMaxPanes) {
                on[count++] = &seat->view();
            }
        }
    }
    play::Pane panes[play::kMaxPanes];
    play::splitScreen(count, tvWidth_, tvHeight_, settings_.splitLayout, panes);
    for (int i = 0; i < count; ++i) {
        on[i]->place(panes[i], tvWidth_, tvHeight_, true);
    }
}

// What lies over every part.
void App::buildOver(u32 nowMs)
{
    gui_->open(&overList_, tvWidth_, tvHeight_, 0, settings_.guiScale);
    GuiDraw::List* list = &overList_;
    // **A line between two parts**, on the first pixels of the later one.
    const auto edge = [&](const PlayerView& view) {
        if (!view.onTelevision) {
            return;
        }
        const play::Pane& p = view.pane;
        const int x = p.x / list->scale, y = p.y / list->scale;
        const int w = p.width / list->scale + 1, h = p.height / list->scale + 1;
        if (p.x > 0) {
            gui_->fill(list, x, y, 1, h, 0xFF000000u);
        }
        if (p.y > 0) {
            gui_->fill(list, x, y, w, 1, 0xFF000000u);
        }
    };
    for (const std::unique_ptr<Seat>& seat : seats_) {
        if (seat != nullptr) {
            edge(seat->view());
        }
    }
    const int pad = joinPrompt_.newest(nowMs);
    if (pad < 0 || !players_.slots().connected(pad) || one_.game == nullptr) {
        return;
    }
    const char* text = "Press + to Join";
    switch (joinPrompt_.notice(pad, nowMs)) {
    case play::JoinPrompt::Notice::None:
        return;
    case play::JoinPrompt::Notice::Join:
        break;
    case play::JoinPrompt::Notice::Full:
        text = "No room for another player";
        break;
    case play::JoinPrompt::Notice::Handheld:
        text = "Only two can play in handheld mode";
        break;
    }
    constexpr int kEdge = 6;
    const int w = gui::kPadArtWidth + gui_->textWidth(text) + 3 * kEdge;
    const int h = gui::kPadArtHeight + 2 * kEdge;
    const int x = (list->width - w) / 2;
    // Clear of a hotbar at the bottom, and of what the television crops.
    const int y = list->height - h - 48 - list->height * settings_.tvBorder / 100;
    gui_->fill(list, x - 1, y - 1, w + 2, h + 2, 0xFF000000u);
    gui_->fill(list, x, y, w, h, 0xE0303030u);
    drawPadArt(*gui_, list, sheets_->controllers, x + kEdge, y + kEdge, players_.slots().pad(pad));
    gui_->text(list, x + 2 * kEdge + gui::kPadArtWidth, y + (h - 8) / 2, text, 0xFFFFFFFFu);
}

// Player 1's second screen, and everybody's part of the first.
void App::layGuiOut()
{
    one_.setSecondUp(mode_ == Mode::Playing && one_.game != nullptr
                     && pairedPads_.hasSecondScreen(players_.slots().padFor(0)));
    layPanes();
}

// Every second screen that is up, and the map of somebody who is not in the game yet.
void App::buildSecondScreens()
{
    one_.buildSecond();
    for (const std::unique_ptr<Seat>& seat : seats_) {
        if (seat != nullptr && seat->inWorld()) {
            seat->view().buildSecond();
        }
    }
    if (pairedPads_.shows(PairedPads::kMapOnly)) {
        BottomScreen only;
        only.setGamemode(settings::Gamemode::Spectator);
        only.setTouchOnly(true);
        gui_->open(&mapOnlyList_, kPadWidth, kPadHeight);
        only.build(*gui_, &mapOnlyList_);
    }
}

Renderer::Display App::display(const play::Pane& part) const
{
    Renderer::Display d;
    d.width = part.width;
    d.height = part.height;
    if (part.width != tvWidth_ || part.height != tvHeight_) {
        d.x = part.x;
        d.y = part.y;
        d.windowHeight = tvHeight_;
    }
    // **The "TV resolution" row.** An exact line count at or under the window's
    // own: docked at 1080p a player may ask for 720, and the world is drawn there
    // and scaled up while the GUI stays sharp. A part has its share of those lines.
    const int chosen = gfx::docked() ? settings_.tvRenderHeight : settings_.handheldRenderHeight;
    d.renderHeight = settings::isTvRenderHeight(chosen) ? chosen * part.height / tvHeight_ : 0;
    return d;
}

// **The window's size, re-read.** The console reports docked or handheld, and
// the window is 1080p or 720p to match -- so the lists, the icon scale, the
// aspect and the seam growth all follow.
void App::refreshDisplay()
{
    if (!gfx::pollSize()) {
        return;
    }
    tvWidth_ = gfx::width();
    tvHeight_ = gfx::height();
    logPrintf("app: the window is now %dx%d", tvWidth_, tvHeight_);
}

// ...and the figure itself, drawn after the GUI of `list`, so it is clipped to its
// square rather than trusted to stay in it.
void App::drawDoll(const net::ViewState& doll, const GuiDraw::List& list, const PlayerView& of)
{
    constexpr int kBoxX = 26;
    constexpr int kBoxY = 8;
    constexpr int kBoxW = 52;
    constexpr int kBoxH = 70;
    constexpr float kPixelsPerBlock = 30.0f;

    if (!doll.doll || menu_ == nullptr || !renderer_ || !renderer_->hasEntitySheet()) {
        return;
    }
    int pageX = 0, pageY = 0;
    texture::skinOrigin(texture::EntitySkin::Player, &pageX, &pageY);
    MenuPreview::PlayerPose pose;
    pose.ageTicks = float(tickCount_) + partial_;
    pose.bodyYaw = doll.dollBodyYaw;
    pose.headYaw = doll.dollHeadYaw;
    pose.headPitch = doll.dollHeadPitch;
    pose.tilt = doll.dollTilt;
    for (int slot = 0; slot < 4; ++slot) {
        pose.armour[slot] = doll.dollArmour[slot];
    }
    PreviewView view;
    view.width = list.width;
    view.height = list.height;
    view.scale = list.scale;
    view.originX = list.originX;
    view.originY = list.originY;
    view.deviceWidth = list.deviceWidth;
    view.deviceHeight = list.deviceHeight;
    view.windowWidth = of.onTelevision ? of.pane.width : tvWidth_;
    view.windowHeight = of.onTelevision ? of.pane.height : tvHeight_;
    view.windowX = of.onTelevision ? of.pane.x : 0;
    view.windowY = of.onTelevision ? of.pane.y : 0;
    view.wholeHeight = tvHeight_;
    renderer_->setView(of.view);
    const int originX = doll.dollX, originY = doll.dollY;
    menu_->drawPlayer(view, renderer_->entityTexture(),
                      renderer_->armourTexture(), pageX, pageY,
                      float(originX + kDollFootX), float(originY + kDollFootY), kPixelsPerBlock,
                      originX + kBoxX, originY + kBoxY, kBoxW, kBoxH, pose);
}

void App::runDebugCommand(u32 trigger)
{
    const play::debug::Command command = menu_->takeDebugCommand();
    if (command.kind == play::debug::Command::Kind::None) {
        return;
    }
    if (one_.game == nullptr || !play::debug::apply(*one_.game, command)) {
        menu_->setMessage(one_.game != nullptr && one_.game->remote()
                              ? "Not in a world played through a server."
                              : "That did not work here.");
        return;
    }
    mode_ = Mode::Playing;
    // The press that chose the row is the menu's, not the game's.
    one_.triggerTaken |= trigger;
}

void App::buildDebugRows(GuiDraw::List* list, int top)
{
    play::debug::Lines lines;
    if (debugOptions_.coordinates) {
        play::debug::addCoordinates(&lines, one_.game->camera(partial_));
    }
    if (debugOptions_.entities) {
        play::debug::addEntities(&lines, one_.game->entityStats());
    }
    if (debugOptions_.performance) {
        debugStats_.update(monotonicNanos());
        const DebugStats::Snapshot& s = debugStats_.snapshot();
        if (debugStats_.fps() >= 0.0f) {
            lines.add("FPS: %.1f", double(debugStats_.fps()));
        } else {
            lines.add("FPS: ...");
        }
        for (int core = 0; core < DebugStats::kCores; ++core) {
            if (s.cpu[core] >= 0) {
                lines.add("CPU %d: %d%%", core, s.cpu[core]);
            } else {
                lines.add("CPU %d: n/a", core);
            }
        }
        play::debug::addHeap(&lines, s.ramUsed, s.ramTotal);
        if (one_.world.chunks != nullptr && one_.world.streamer != nullptr) {
            play::debug::addPools(&lines, one_.world.chunks->pool().stats(), one_.world.chunks->frameStats(),
                                  one_.world.streamer->stats(), livePlan_);
        }
        if (s.gpu >= 0) {
            lines.add("GPU: %d%%", s.gpu);
        } else {
            lines.add("GPU: n/a");
        }
    }
    for (int i = 0; i < lines.count(); ++i) {
        gui_->text(list, 2, top + i * kDebugRowPitch, lines[i], 0xFFFFFFFFu);
    }
}

// **Everything here is the other console's**: the buttons go out as they are, the
// world and the GUI come in, and the menus, the mouse and the pack of this one rest
// until it is over.
void App::gamepadFrame(const PadStatus& pad, float dt)
{
    refreshDisplay();
    one_.place({0, 0, tvWidth_, tvHeight_}, tvWidth_, tvHeight_, true);
    if (mode_ != Mode::Gamepad) {
        logPrintf("app: a gamepad now");
        mode_ = Mode::Gamepad;
    }
    if (sound_ != nullptr) {
        sound_->update();
    }
    panoramaDt_ = dt;
    gamepad_.frame(pad, u32(monotonicNanos() / 1000000), dt, one_.list);
    followHostPack();
    if (gamepad_.stage() != GamepadMode::Stage::Here) {
        // Back to the screen it was connected from, which says why.
        logPrintf("app: no longer a gamepad");
        closeWatched();
        if (menu_->preview() != nullptr) {
            menu_->preview()->clearRemote();
        }
        map_.reset();
        map_.shutdown();
        if (ownPageGone_ || remotePack_ != 0 || packApplied_ != settings_.texturePack) {
            ownPageGone_ = false;
            remotePack_ = 0;
            applyPack(settings_.texturePack);
        }
        mode_ = Mode::Menu;
        touchedBefore_ = pad.touched;
        return;
    }
    watchFrame(dt);
    mapInput(pad, dt);
}

// **The map answers here**, in the hand it is in: which way it looks is nothing the
// other console has to know. The sticks and the d-pad only while the page says they
// are the map's, and a finger on its rows always.
void App::mapInput(const PadStatus& pad, float dt)
{
    const net::UiKind kind = gamepad_.guiKind();
    const bool shown = kind == net::UiKind::Map || kind == net::UiKind::MapFocused;
    if (shown && pad.touched && !mapTouched_) {
        const net::UiFrame& ui = gamepad_.screen()->ui();
        map_.tap((pad.touchX * ui.deviceWidth / kTouchWidth - ui.originX) / ui.scale,
                 (pad.touchY * ui.deviceHeight / kTouchHeight - ui.originY) / ui.scale);
    }
    mapTouched_ = pad.touched;
    if (kind != net::UiKind::MapFocused) {
        map_.clearPan();  // or it would show somewhere else and not say why
        return;
    }
    map_.cycleGrid(((pad.trigger & PAD_BUTTON_RIGHT) != 0 ? 1 : 0)
                   - ((pad.trigger & PAD_BUTTON_LEFT) != 0 ? 1 : 0));
    map_.cycleZoom(((pad.trigger & PAD_BUTTON_UP) != 0 ? 1 : 0)
                   - ((pad.trigger & PAD_BUTTON_DOWN) != 0 ? 1 : 0));
    map_.scroll(stickDeadzone(pad.leftStick.x), stickDeadzone(pad.leftStick.y), dt);
}

// **The other console's world, drawn here.** The same renderer, the same streamer
// and the same meshes as a world of this console's own, with `WatchPlay` where the
// game would be. Opened when the other console has one and is sending it, and again
// when it is another one or reaches another distance.
void App::watchFrame(float dt)
{
    watchShown_ = false;
    const net::pad::State* state = gamepad_.state();
    net::pad::ScreenClient* screen = gamepad_.screen();
    const u16 wantedScreen = state != nullptr && screen != nullptr ? state->screen : u16(0);
    const u8 wanted = wantedScreen != 0 ? state->world : u8(0);
    if (wanted != watchWorld_ || (wanted != 0 && wantedScreen != watchScreen_)) {
        closeWatched();
        if (wanted != 0) {
            if (menu_->preview() != nullptr) {
                menu_->preview()->clearRemote();  // the memory is the world's now
            }
            openWatched(*state);
            // Tried once: a world there is no room for is not asked for again
            // every frame.
            watchWorld_ = wanted;
            watchScreen_ = wantedScreen;
        }
    }
    if (watch_ == nullptr || screen == nullptr) {
        return;
    }
    watch_->feed(&screen->worldBytes());
    watch_->pump(gui_->fontWidths());
    if (watch_->closed()) {
        logPrintf("gamepad: the world could not be read");
        closeWatched(wanted);
        return;
    }
    // The host's player, as the host draws them.
    if (watch_->skin() != nullptr && watch_->skinRevision() != watchSkin_) {
        watchSkin_ = watch_->skinRevision();
        renderer_->setPlayerPage(watch_->skin());
        ownPageGone_ = true;
    }
    if (!screen->view().any()) {
        return;
    }
    // As it is at this moment: the camera, and the player where the camera is
    // behind them.
    const net::ViewState view = screen->view().at(u32(monotonicNanos() / 1000));
    int ticks = 0;
    if (!view.paused) {
        tickDebt_ += double(dt);
        while (tickDebt_ >= kTickSeconds && ticks < kMaxTicksPerFrame) {
            tickDebt_ -= kTickSeconds;
            ++ticks;
        }
        if (tickDebt_ > kTickSeconds) {
            tickDebt_ = 0.0;
        }
    }
    partial_ = float(tickDebt_ / kTickSeconds);
    if (ticks > 0) {
        watch_->tick(view, ticks);
        tickCount_ += ticks;
        renderer_->advanceCloudTicks(ticks);
        animateTiles(ticks, view.feetX, view.feetZ, view.camera.yaw);
    }
    const tick::TickWorld* ground = one_.world.streamer->worldTick();
    if (!watchReady_) {
        watchReady_ = watch_->placed() && ground != nullptr
                      && ground->chunkResident(chunkOf(view.feetX), chunkOf(view.feetZ));
    }
    one_.stream(view, watch_->scene(view, partial_), frame_, watchReady_, 1, dt, partial_);
    watchShown_ = watchReady_;

    // **The map follows the world whatever is on the screen**, or it would have a
    // hole for every minute spent elsewhere; the picture is made when it is seen.
    const net::UiFrame& ui = screen->ui();
    if (gamepad_.guiKind() == net::UiKind::Map || gamepad_.guiKind() == net::UiKind::MapFocused) {
        map_.configure(ui.width, ui.height);
    }
    // The player, where the camera may be behind them.
    mapAt_ = view.camera;
    mapAt_.x = view.feetX;
    mapAt_.y = view.feetY;
    mapAt_.z = view.feetZ;
    map_.update(*one_.world.streamer, mapAt_);
    if (state->style == net::pad::Style::DualScreen) {
        map_.fetch(*screen, *one_.world.streamer, mapAt_, watchedDistance_,
                   u32(monotonicNanos() / 1000000));
    }
}

// **The pack a watching gamepad is sent**: the files of the one in use, read off the
// card when the first gamepad starts watching or the pack changes, and let go when
// nobody watches any more. Dev Art has no files; a gamepad knows it by the empty name.
// Read here, on this thread, as `applyPack` reads it: at most `kMaxPackBytes`, and
// at a moment when a screen of the menus is up anyway.
void App::servePack()
{
    if (!pairedPads_.watched()) {
        if (packShared_ != nullptr || packSharedOf_ != "\x01") {
            packShared_.reset();
            packSharedOf_ = "\x01";
            pairedPads_.setPack(0, nullptr);
        }
        return;
    }
    if (packSharedOf_ != packApplied_) {
        packSharedOf_ = packApplied_;
        packShared_.reset();
        ++packSharedId_;
        if (!packApplied_.empty()) {
            std::vector<u8> blob;
            if (texture::sharePack(fs_, texture::packPath(texture::kPacksDir, packApplied_),
                                   &blob)) {
                logPrintf("pads: sending pack %s, %u KB", packApplied_.c_str(),
                          unsigned(blob.size() >> 10));
                packShared_ = std::make_shared<const std::vector<u8>>(std::move(blob));
            } else {
                logPrintf("pads: pack %s could not be read to send", packApplied_.c_str());
            }
        }
    }
    pairedPads_.setPack(packSharedId_, packShared_);
}

// **The host's pack, as it sent it**: applied once it is whole, out of memory, and
// its bytes let go of then; nothing is written to the card. Until it comes the world
// is in the pack of that name on this card, if there is one (`openWatched`).
void App::followHostPack()
{
    const net::pad::State* state = gamepad_.state();
    net::pad::ScreenClient* screen = gamepad_.screen();
    if (state == nullptr || screen == nullptr) {
        return;
    }
    if (state->pack.empty()) {
        if (!packApplied_.empty() || remotePack_ != 0) {
            remotePack_ = 0;
            applyPack(std::string());  // Dev Art, as the host
        }
        return;
    }
    if (screen->packId() == 0 || screen->packId() == remotePack_ || screen->pack() == nullptr) {
        return;
    }
    remotePack_ = screen->packId();
    texture::SharedPack shared;
    if (!shared.open(screen->pack())) {
        logPrintf("pads: the host's pack did not arrive as a pack");
        screen->releasePack();
        return;
    }
    applyPack(state->pack, &shared, shared.root());
    screen->releasePack();
}

void App::openWatched(const net::pad::State& state)
{
    // **The pack of the other console, when there is one of that name here.** It
    // is a name and never a path, whatever came over the air.
    const bool plain = state.pack.find('/') == std::string::npos
                       && state.pack.find('\\') == std::string::npos;
    const std::string pack = plain ? state.pack : std::string();
    if (pack != packApplied_) {
        applyPack(pack);
    }
    watchSkin_ = 0;
    const int sent = state.distance > 0 ? int(state.distance) : 1;
    watchedDistance_ = isAppletMode() ? std::min(sent, kAppletMaxDistance) : sent;
    const MemoryPlan plan = memoryPlan(0);
    prepareWorld(plan);
    one_.world.streamer->setGenerateMissing(false);
    one_.world.streamer->setAutosaveSeconds(0);
    one_.world.streamer->setServerViewRadius(sent);
    if (one_.world.streamer->openRemote(meshDistance())) {
        watch_ = std::make_unique<play::WatchPlay>(*one_.world.streamer, *one_.world.chunks);
        if (watch_->begin()) {
            renderer_->setEffects(settings_.entityShadows, settings_.clouds);
            one_.world.fog.reset();
            map_.reset();
            {
                // The size the other console lays its page out for.
                GuiDraw::List page;
                gui_->open(&page, kPadWidth, kPadHeight);
                map_.configure(page.width, page.height);
            }
            tickDebt_ = 0.0;
            logPrintf("gamepad: drawing the other console's world, %d chunks far",
                      meshDistance());
            return;
        }
    }
    logPrintf("gamepad: no room for the other console's world");
    closeWatched();
}

// `keep` is the world not to be opened again.
void App::closeWatched(u8 keep)
{
    watchShown_ = false;
    watchReady_ = false;
    watchWorld_ = keep;
    if (watchedDistance_ == 0) {
        return;
    }
    renderer_->setScene(play::EntityScene{}, 0.0, 0.0, 0.0, 0.0f, 0.0f);
    renderer_->forgetPlayerSkins();
    watch_.reset();
    if (one_.world.streamer != nullptr) {
        one_.world.streamer->close(nowMillis(), nullptr, nullptr);
        one_.world.streamer.reset();
    }
    if (one_.world.chunks != nullptr) {
        one_.world.chunks->shutdown();
        one_.world.chunks.reset();
    }
    watchedDistance_ = 0;
}

// **The world under the other console's cursor**, turning: what it is sent of it
// (core/preview/panorama_share.hpp) is meshed and drawn here, with this console's
// colours.
void App::drawReceivedPanorama()
{
    MenuPreview* preview = menu_->preview();
    if (preview == nullptr) {
        return;
    }
    const net::pad::ScreenClient& screen = *gamepad_.screen();
    if (screen.screen() != panoramaScreen_) {
        // Its numbers start over with the connection.
        panoramaScreen_ = screen.screen();
        preview->clearRemote();
    }
    const u16 id = screen.ui().panorama;
    const net::pad::PanoramaWorld* world = screen.panorama(id);
    preview->setRemoteWorld(id, world != nullptr ? world->tiles : nullptr);
    preview->update(panoramaDt_);
    PreviewView view;
    view.width = receivedList_.width;
    view.height = receivedList_.height;
    view.scale = receivedList_.scale;
    view.originX = receivedList_.originX;
    view.originY = receivedList_.originY;
    view.deviceWidth = receivedList_.deviceWidth;
    view.deviceHeight = receivedList_.deviceHeight;
    view.windowWidth = tvWidth_;
    view.windowHeight = tvHeight_;
    preview->draw(view);
}

// **The other console's skins or pack**, out of the image it sent with the page:
// the characters walk and the scene is laid out here.
void App::drawReceivedPicture(net::UiKind kind)
{
    MenuPreview* preview = menu_->preview();
    if (preview == nullptr) {
        return;
    }
    const net::UiFrame& ui = gamepad_.screen()->ui();
    preview->showRemote(kind == net::UiKind::Skins ? PreviewScreen::Skins : PreviewScreen::Packs,
                        ui.preview.cursor);
    preview->update(panoramaDt_);
    const Texture* sheet = ui.preview.sheet < ui.textures.size()
                               ? gamepad_.texture(ui.textures[ui.preview.sheet].id)
                               : nullptr;
    PreviewView view;
    view.width = receivedList_.width;
    view.height = receivedList_.height;
    view.scale = receivedList_.scale;
    view.originX = receivedList_.originX;
    view.originY = receivedList_.originY;
    view.deviceWidth = receivedList_.deviceWidth;
    view.deviceHeight = receivedList_.deviceHeight;
    view.windowWidth = tvWidth_;
    view.windowHeight = tvHeight_;
    preview->drawRemote(view, sheet, ui.preview);
}

void App::drawGamepad()
{
    gui_->begin();
    // This console's own words, and what stands behind them while there is no
    // world to stand there.
    const net::pad::State* state = gamepad_.state();
    const bool own = gamepad_.ownScreen();
    const net::UiKind kind = own ? net::UiKind::Page : gamepad_.guiKind();
    const bool page = kind != net::UiKind::Overlay;
    const bool mapShown = watch_ != nullptr
                          && (kind == net::UiKind::Map || kind == net::UiKind::MapFocused);
    const bool waiting = watchWorld_ != 0 && watch_ != nullptr && !watchShown_ && !page;
    gui_->open(&noticeList_, tvWidth_, tvHeight_, 0, settings_.guiScale);
    if (!gamepad_.hasGui() || waiting || own) {
        menu_->drawBackdrop(*gui_, &noticeList_, *sheets_);
    }
    gamepad_.buildReceived(*gui_, &receivedList_, &one_.cursorList);
    if (mapShown) {
        map_.refresh(mapAt_);
        mapList_ = receivedList_;  // laid out as the page is
        mapList_.batches.clear();
        map_.build(*gui_, &mapList_, mapAt_, kind == net::UiKind::MapFocused);
    }
    gui_->open(&one_.list, tvWidth_, tvHeight_, 0, settings_.guiScale);
    gamepad_.build(*gui_, &one_.list, *sheets_,
                   waiting && state != nullptr && !state->menuUp ? "Receiving world" : "");
    gui_->end();

    renderer_->resetFrameStats();
    if (watchShown_ && !page) {
        one_.prepareDraw();
        renderer_->drawWorld(*one_.world.chunks, display(one_.pane));
    } else {
        gfx::bindWindow();
        gfx::clear(0.0f, 0.0f, 0.0f, 1.0f);
        gui_->draw(noticeList_);
    }
    if (!own) {
        gui_->draw(receivedList_);
        if (kind == net::UiKind::Panorama) {
            drawReceivedPanorama();
        } else if (kind == net::UiKind::Skins || kind == net::UiKind::Packs) {
            drawReceivedPicture(kind);
        } else if ((watchShown_ || page) && gamepad_.screen()->ui().dollBefore > 0) {
            drawDoll(gamepad_.screen()->view().newest(), receivedList_, one_);
        }
        gui_->draw(one_.cursorList);
    }
    if (mapShown) {
        gui_->draw(mapList_);  // over the page, which has nothing there
    }
    gui_->draw(one_.list);
    gfx::swap();
    perf_.endFrame();
}

void App::draw()
{
    if (mode_ == Mode::Gamepad) {
        drawGamepad();
        return;
    }
    perf_.stage(FrameProfiler::Stage::Build);
    const bool worldShown = one_.game != nullptr && mode_ != Mode::Loading;

    gui_->begin();
    GuiDraw::List* list = &one_.list;
    one_.openList(list);
    PlayerView::Screens screens;
    if (worldShown) {
        screens = one_.buildScreens(tickCount_, partial_);
    }
    // **The debug rows and the version line are not the overlay's**: a spectator has no
    // hotbar or hearts, and still wants them.
    const bool debugShown = worldShown && !screens.any();
    // The sampler lives exactly as long as its row is on screen: off in the
    // menus and with no world, so nothing of it runs for anyone not debugging.
    debugStats_.setPerformance(debugShown && debugOptions_.performance);
    if (debugShown) {
        // **The real game's version line**, top left, when the player asks.
        int debugTop = 2;
        if (settings_.showVersion) {
            gui_->text(list, 2, 2, mcver::kDisplay, 0xFFFFFFFFu);
            debugTop += kDebugRowPitch;
        }
        // **One row per line, under the version line when it is up**, so the
        // two never overlap. Does nothing -- reads nothing -- with every row off.
        if (debugOptions_.any()) {
            buildDebugRows(list, debugTop);
        }
    }
    if (one_.secondUp && one_.second.focused() && !screens.sign && mode_ == Mode::Playing) {
        drawGamepadHint(*gui_, list);
    }
    if (mode_ != Mode::Playing) {
        // The rows alone: what they do and the picture of a world are a second
        // screen's, where there is one (`buildSecondPage`).
        menu_->build(*gui_, list, *sheets_, worldShown, false);
    }
    // **The mouse's arrow, over everything**, where its click lands. The
    // windows draw their own pointer, which the mouse moves.
    if (mouseClicksAsTouch()) {
        drawMouseCursor(*gui_, list, (one_.mouseX - one_.list.originX) / one_.list.scale,
                        (one_.mouseY - one_.list.originY) / one_.list.scale);
    }
    PlayerView::Screens seatScreens[Seat::kMax];
    bool television = one_.onTelevision;
    for (int i = 0; i < Seat::kMax; ++i) {
        if (seats_[i] != nullptr) {
            seatScreens[i] = seats_[i]->build(*menu_, tickCount_, partial_);
            television = television || seats_[i]->view().onTelevision;
        }
    }
    buildOver(u32(monotonicNanos() / 1000000));
    // **Everybody left the television to the others.** Not while a menu is up, which
    // somebody else may need.
    if (!television) {
        gui_->open(&noticeList_, tvWidth_, tvHeight_, settings_.tvBorder, settings_.guiScale);
        menu_->drawBackdrop(*gui_, &noticeList_, *sheets_);
        gui_->centredText(&noticeList_, noticeList_.width / 2, noticeList_.height / 2 - 4,
                          seatsIn() > 0 ? "Everybody is playing on a gamepad"
                                        : "Player 1 is playing on the gamepad",
                          0xFFA0A0A0u);
    }
    if (worldShown) {
        buildSecondScreens();
    }
    const bool menuPage = mode_ != Mode::Playing && menu_->hasSecondPage()
                          && pairedPads_.shows(PairedPads::kMenuPage);
    net::UiKind menuPageKind = net::UiKind::Page;
    menu_->updatePanorama(menuPage);
    // The skins and packs are read here and drawn there, and only while there is a
    // there (`Menu::previewScreen`).
    menu_->updatePreview(panoramaDt_);
    if (menuPage) {
        gui_->open(&menuPageList_, kPadWidth, kPadHeight);
        gui_->open(&menuPageOver_, kPadWidth, kPadHeight);
        menuPageKind = menu_->buildSecondPage(*gui_, &menuPageList_, &menuPageOver_, *sheets_);
    }
    const bool table = menuPageKind == net::UiKind::Panorama;
    const bool picture = menuPageKind == net::UiKind::Skins || menuPageKind == net::UiKind::Packs;
    pairedPads_.setPanorama(table ? menu_->panorama() : u16(0),
                            table ? menu_->panoramaTiles() : nullptr);
    gui_->end();
    if (pairedPads_.watched()) {
        GuiPicture pictures[GuiFeed::kPictures];
        if (pairedPads_.shows(PairedPads::kTelevision)) {
            pictures[PairedPads::kTelevision] = {
                {&one_.list, &one_.cursorList}, screens.window ? 2 : 1, net::UiKind::Overlay};
        }
        if (worldShown && one_.secondUp) {
            pictures[PairedPads::kSecondScreen] = {{&one_.secondList, &one_.cursorList},
                                                   one_.container->isOpen() ? 2 : 1,
                                                   one_.secondKind()};
        }
        if (worldShown && pairedPads_.shows(PairedPads::kMapOnly)) {
            // Its buttons have nothing else to do.
            pictures[PairedPads::kMapOnly] = {
                {&mapOnlyList_, nullptr}, 1, net::UiKind::MapFocused};
        }
        if (menuPage) {
            GuiPicture& page = pictures[PairedPads::kMenuPage];
            page = {{&menuPageList_, &menuPageOver_}, table || picture ? 2 : 1, menuPageKind,
                    table ? menu_->panorama() : u16(0)};
            if (picture) {
                page.sheet = menu_->previewPicture(&menuPicture_);
                page.preview = &menuPicture_;
            }
        }
        for (int i = 0; i < Seat::kMax; ++i) {
            if (seats_[i] == nullptr) {
                continue;
            }
            const PairedPads::Picture at =
                PairedPads::Picture(PairedPads::kPlayerTwo + seats_[i]->player() - 1);
            if (pairedPads_.shows(at)) {
                const PlayerView& view = seats_[i]->view();
                if (view.secondUp) {
                    pictures[at] = {{&view.secondList, &view.cursorList},
                                    view.container->isOpen() ? 2 : 1, view.secondKind()};
                    continue;
                }
                pictures[at] = {{&view.list, &view.cursorList}, seatScreens[i].window ? 2 : 1,
                                seats_[i]->worldShown() ? net::UiKind::Overlay
                                                        : net::UiKind::Page};
            }
        }
        pairedPads_.show(*gui_, pictures, u32(monotonicNanos() / 1000000));
    }

    renderer_->resetFrameStats();
    perf_.stage(FrameProfiler::Stage::Draw);
    // **The parts one after another**: the renderer is told all about one, draws it,
    // and is told all about the next. A part with no world in it stays black under
    // what is drawn there.
    const bool shared = !(one_.pane == play::Pane{0, 0, tvWidth_, tvHeight_});
    if (shared || !television || !worldShown) {
        gfx::bindWindow();
        gfx::clear(0.0f, 0.0f, 0.0f, 1.0f);
    }
    const auto drawWorld = [this](PlayerView& view) {
        view.prepareDraw();
        renderer_->drawWorld(*view.world.chunks, display(view.pane));
    };
    const auto drawGui = [this](PlayerView& view, bool window) {
        gfx::bindWindow();
        gfx::viewport(view.pane.x, tvHeight_ - view.pane.y - view.pane.height, view.pane.width,
                      view.pane.height);
        gui_->draw(view.list);
        if (window) {
            net::ViewState doll;
            view.describeDoll(&doll);
            drawDoll(doll, view.list, view);
            gui_->draw(view.cursorList);
        }
    };
    if (worldShown && one_.onTelevision) {
        drawWorld(one_);
    }
    for (const std::unique_ptr<Seat>& seat : seats_) {
        if (seat != nullptr && seat->worldShown() && seat->view().onTelevision) {
            drawWorld(seat->view());
        }
    }
    if (one_.onTelevision) {
        drawGui(one_, screens.window);
    }
    for (int i = 0; i < Seat::kMax; ++i) {
        if (seats_[i] != nullptr && seats_[i]->view().onTelevision) {
            drawGui(seats_[i]->view(), seatScreens[i].window);
        }
    }
    renderer_->setView(0);
    gfx::bindWindow();
    if (!television) {
        gui_->draw(noticeList_);
    }
    gui_->draw(overList_);

    perf_.stage(FrameProfiler::Stage::Swap);
    gfx::swap();
    perf_.endFrame();
}

void App::shutdown()
{
    // **The world and the session first, then audio, all while the process still
    // owns the services.** Each stage is logged so a hang on the console says
    // which one it was.
    logPrintf("exit: world and network");
    closeWorld();
    if (menu_ != nullptr) {
        // A lobby that never became a world: its goodbye needs the sockets.
        menu_->endSession();
    }
    // Their goodbyes need the sockets too.
    gamepad_.stop();
    closeWatched();
    map_.shutdown();
    pairedPads_.shutdown();
    stopNetwork();
    logPrintf("exit: audio");
    if (one_.game != nullptr) {
        one_.game.reset();
    }
    sound_.reset();
    audioBackend_.reset();
    logPrintf("exit: screens");
    menu_.reset();
    players_.shutdown();
    keyboard_.reset();
    one_.creative.reset();
    one_.container.reset();
    one_.hud.reset();
    if (sheets_ != nullptr) {
        sheets_->shutdown();
    }
    sheets_.reset();
    gui_.reset();
    renderer_.reset();
    // The Nmouse service holds memory it writes into; given back before exit.
    mouseShutdown();
    logPrintf("exit: graphics");
    gfx::shutdown();
    // Last: the user's options are in their save, and whatever the menus wrote
    // is made durable before the account service goes.
    userCommit();
    userShutdown();
}

int App::run()
{
    logPrintf("AlphaSwitch %s", MC_APP_VERSION);

    if (!init()) {
        logPrintf("AlphaSwitch could not start");
        shutdown();
        logClose();
        return 1;
    }

    i64 last = monotonicNanos();
    // appletMainLoop is the system's heartbeat: it returns false when the
    // console wants the title closed (HOME -> Close, a power-off), and it is
    // what lets the system suspend the process when the HOME menu is up.
    while (appletMainLoop() && !quit_) {
        const i64 now = monotonicNanos();
        float dt = float(double(now - last) / 1e9);
        dt = dt > 0.1f ? 0.1f : dt;
        last = now;

        perf_.beginFrame();
        diag::frameBegin();
        {
            MC_SECTION("app.frame");
            frame(dt);
        }
        {
            MC_SECTION("app.draw");
            draw();
        }

        char line[256];
        if (perf_.takeSpike(30.0, line, sizeof(line))) {
            logPrintf("frame %u %s", unsigned(frame_), line);
            char top[400];
            if (diag::formatFrame(top, sizeof(top), 8)) {
                logPrintf("  spike sections (ms): %s", top);
            }
        }
        const u32 periodFrames = perf_.frames();
        if (perf_.report(5.0, line, sizeof(line))) {
            logPrintf("%s", line);
            int cursor = 0;
            char sect[200];
            while (diag::formatPeriod(&cursor, periodFrames, sect, sizeof(sect))) {
                logPrintf("%s", sect);
            }
            diag::resetPeriod();
            const Renderer::FrameStats& stats = renderer_->frameStats();
            if (one_.game != nullptr) {
                const play::Camera c = one_.game->camera(partial_);
                logPrintf("frame %u: mode %d, world %dx%d, %d sections in %d draws, "
                          "%u quads, %d columns, eye %.2f %.2f %.2f, health %d",
                          unsigned(frame_), int(mode_), stats.worldWidth, stats.worldHeight,
                          stats.sections, stats.drawCalls, unsigned(stats.quads),
                          one_.world.streamer->stats().columnsResident, c.x, c.y, c.z,
                          int(one_.game->vitals().health));
                // **What is alive, beside what was drawn of it.** The two
                // together are the one thing a report of "there are no animals"
                // can be told apart by: a spawn count climbing with no vertices
                // is a sheet that did not load, and no spawn count at all is the
                // spawner. See `EntityStats`, which exists for that reason.
                const play::EntityStats live = one_.game->entityStats();
                logPrintf("  entities: %d animals, %d monsters (%d spawned in %d chunks), "
                          "%d drops, %d vehicles, %d cages (%d fired), %d particles",
                          live.animals, live.monsters, int(live.spawned), int(live.chunksTried),
                          live.drops, live.vehicles, live.cages, int(live.cagesFired),
                          live.particles);
                logPrintf("  drawn: %d vertices (%d mob, %d item, %d particle)",
                          renderer_->entityVertices(), renderer_->mobVertices(),
                          renderer_->itemVertices(), renderer_->particleVertices());
            } else {
                logPrintf("frame %u: menu screen %d", unsigned(frame_), int(menu_->screen()));
            }
        }
    }

    shutdown();
    logPrintf("AlphaSwitch exiting");
    logClose();
    return 0;
}

}  // namespace mc::nx
