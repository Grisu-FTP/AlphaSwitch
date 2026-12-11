#include "platform/switch/app.hpp"
#include "platform/switch/splash_defaults.hpp"
#include "core/texture/splash_text.hpp"

#include "core/audio/effect_preload.hpp"
#include "core/block/collision.hpp"
#include "core/diag/log.hpp"
#include "core/diag/section_timer.hpp"
#include "core/diag/self_check.hpp"
#include "core/entity/player_vitals.hpp"
#include "core/item/use.hpp"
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
constexpr int kMaxTicksPerFrame = 5;   // a hitch is slowness, not a jump

// A held direction in a menu repeats after this long, then this often.
constexpr float kRepeatDelay = 0.35f;
constexpr float kRepeatInterval = 0.12f;

float stickDeadzone(float v)
{
    constexpr float kDead = 0.12f;
    if (std::fabs(v) < kDead) {
        return 0.0f;
    }
    return (v - std::copysign(kDead, v)) / (1.0f - kDead);
}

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

    tvWidth_ = gfx::width();
    tvHeight_ = gfx::height();
    tvAspect_ = float(tvWidth_) / float(tvHeight_);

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
    renderer_->setPoolAllocator(&allocator_);
    // **Settled before the first frame**, not filling in from the bottom: the
    // constructor runs each simulation the two hundred ticks
    // `applyAnimatedTiles` runs its own, so the first push replaces a baked
    // flame with a flame. Heap rather than a member by value -- 7 KB of field
    // and texels, and the frame budget here is 8.
    flames_ = std::make_unique<texture::FlameAnimation>();
    fluids_ = std::make_unique<texture::FluidAnimation>();
    compass_ = std::make_unique<texture::CompassTexture>();
    compassTile_ = texture::compassTile();
    Renderer::Config config;
    config.meshDistance = meshDistance();
    // The window is 1080p docked and 720p in the hand; the seam growth is sized
    // in pixels of whichever it is.
    config.viewportHeight = tvHeight_;
    gui_ = std::make_unique<GuiDraw>();
    sheets_ = std::make_unique<GuiSheets>();
    hud_ = std::make_unique<Hud>();
    container_ = std::make_unique<ContainerScreen>();
    creative_ = std::make_unique<CreativeScreen>();
    const bool ok = renderer_->init(config, atlas) && gui_->init() && sheets_->init(atlas)
                    && hud_->init(*sheets_, atlas, itemSheet)
                    && container_->init(atlas, itemSheet)
                    && creative_->init(atlas, itemSheet);
    gui_->setFont(sheets_->font);
    // **The list laid out once here**, so everything that measures in GUI
    // pixels -- a centred container window -- has real numbers on the first
    // frame rather than on the first draw.
    gui_->open(&list_, tvWidth_, tvHeight_, settings_.tvBorder, settings_.guiScale);
    // The icons are rasterised for the GUI scale -- a1.1.2's ScaledResolution,
    // which is 4 docked at 1080p and 2 in the hand at 720p.
    hud_->setIconScale(list_.scale);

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
    keyboard_ = std::make_unique<Keyboard>();
    if (!keyboard_->init()) {
        logPrintf("app: no system keyboard; the text rows cannot be typed");
    }

    menu_ = std::make_unique<Menu>();
    menu_->init(fs_, std::string(kRoot) + "/saves", &settings_, settingsPath_);
    menu_->setSound(sound_.get());
    menu_->setDebugOptions(&debugOptions_);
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
    allocator_.resize(plan.meshArenaBytes);
    chunks_ = std::make_unique<render::ChunkRenderer>();
    render::ChunkRendererConfig chunkConfig;
    chunkConfig.meshDistance = meshDistance();
    chunkConfig.budget = {0, plan.meshBudgetBytes};
    chunkConfig.meshBudgetPerFrame = 16;
    chunks_->reset(&allocator_, chunkConfig);
    renderer_->setMeshDistance(meshDistance());

    streamer_ = std::make_unique<render::WorldStreamer>();
    streamer_->setSnowHidesFloor(snowHidesFloor_, *chunks_);
    streamer_->setMemoryBudget(plan.columnBudgetBytes);
    streamer_->setGenerateMissing(true);
    streamer_->setAutosaveSeconds(settings_.autosaveSeconds < 0 ? 30 : settings_.autosaveSeconds);
    world::ChunkCache::Config cacheConfig = cacheConfigFor(plan);
    cacheConfig.threaded = true;
    streamer_->setCacheConfig(cacheConfig);
    if (!streamer_->open(worldDir_.c_str(), meshDistance(), nowMillis())) {
        failed("Could not open the world");
        streamer_.reset();
        chunks_->shutdown();
        chunks_.reset();
        return false;
    }

    game_ = std::make_unique<play::Game>(*streamer_, *chunks_, nowMillis());
    game_->setMeshDistance(meshDistance());
    game_->setSound(sound_.get());
    game_->begin();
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
    allocator_.resize(plan.meshArenaBytes);
    chunks_ = std::make_unique<render::ChunkRenderer>();
    render::ChunkRendererConfig chunkConfig;
    chunkConfig.meshDistance = meshDistance();
    chunkConfig.budget = {0, plan.meshBudgetBytes};
    chunkConfig.meshBudgetPerFrame = 16;
    chunks_->reset(&allocator_, chunkConfig);
    renderer_->setMeshDistance(meshDistance());

    streamer_ = std::make_unique<render::WorldStreamer>();
    streamer_->setSnowHidesFloor(snowHidesFloor_, *chunks_);
    streamer_->setMemoryBudget(plan.columnBudgetBytes);
    streamer_->setGenerateMissing(false);
    streamer_->setAutosaveSeconds(0);
    if (!streamer_->openRemote(meshDistance())) {
        failed("Could not open the world");
        streamer_.reset();
        chunks_->shutdown();
        chunks_.reset();
        return false;
    }

    session_ = std::make_unique<net::ClientSession>();
    if (!session_->start(menu_->serverHost(), menu_->serverPort(), menu_->username())) {
        session_.reset();
        streamer_->close(nowMillis(), nullptr, nullptr);
        streamer_.reset();
        chunks_->shutdown();
        chunks_.reset();
        menu_->showDisconnected("Failed to connect to the server",
                                "The network thread could not be started.");
        return false;
    }
    net_ = std::make_unique<play::NetPlay>(*session_);

    chat_.clear();
    game_ = std::make_unique<play::Game>(*streamer_, *chunks_, nowMillis());
    game_->setMeshDistance(meshDistance());
    game_->setNet(net_.get());
    game_->setSound(sound_.get());
    game_->begin();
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
    allocator_.resize(plan.meshArenaBytes);
    chunks_ = std::make_unique<render::ChunkRenderer>();
    render::ChunkRendererConfig chunkConfig;
    chunkConfig.meshDistance = meshDistance();
    chunkConfig.budget = {0, plan.meshBudgetBytes};
    chunkConfig.meshBudgetPerFrame = 16;
    chunks_->reset(&allocator_, chunkConfig);
    renderer_->setMeshDistance(meshDistance());

    streamer_ = std::make_unique<render::WorldStreamer>();
    streamer_->setSnowHidesFloor(snowHidesFloor_, *chunks_);
    streamer_->setMemoryBudget(plan.columnBudgetBytes);
    streamer_->setGenerateMissing(true);
    streamer_->setAutosaveSeconds(settings_.autosaveSeconds < 0 ? 30 : settings_.autosaveSeconds);
    world::ChunkCache::Config cacheConfig = cacheConfigFor(plan);
    cacheConfig.threaded = true;
    streamer_->setCacheConfig(cacheConfig);
    // **Before the world opens**, because the generator is built inside `open`
    // and reads this once. A guest's terrain then reaches it without the
    // streamer or the generator knowing a session exists.
    streamer_->setTerrainSource(host_->terrainSource());
    if (!streamer_->open(worldDir_.c_str(), meshDistance(), nowMillis())) {
        failed("Could not open the world");
        streamer_.reset();
        chunks_->shutdown();
        chunks_.reset();
        host_.reset();
        return false;
    }

    // **The session's world opens after the world does**, because what a guest
    // needs in order to make terrain for it -- the seed and this world's own
    // generation switches -- is not known until level.dat has been read.
    mcver::WorldGenOptions options;
    options.snowCovered = streamer_->level().snowCovered;
    options.fixOreVeinBounds = worldSettings_.fixOreGeneration;
    options.fixBedrockHole = worldSettings_.fixBedrockHole;
    net::link::GeneratorId id;
    id.seed = streamer_->level().randomSeed;
    id.options = net::link::packOptions(options);
    id.version = net::link::generatorVersion();

    // **Every block this world writes, so the guests can be told.** The one
    // choke point every edit goes through -- the player's, the tick's, a
    // fluid's -- so a session never has to be told about a change twice and
    // never misses one.
    streamer_->setBlockWatcher(&play::HostPlay::blockWatcher, host_.get());

    // **Before `open`**, which welcomes everybody already in the lobby and
    // reads this world's spawn point to place them. See `bindWorld`.
    host_->bindWorld(streamer_.get());

    std::string sessionError;
    if (!host_->open(menu_->hostWorldName(), menu_->username(), id, &sessionError)) {
        // The world is open and playable; only the session failed. Said where
        // the player is about to be looking rather than dropping them back to a
        // menu with a world half-loaded behind it.
        logPrintf("host: %s", sessionError.c_str());
        chat_.post(gui_->fontWidths(), "\xC2\xA7\x37" "The session could not be opened: "
                   + sessionError);
    }
    // **How this world is played, before anybody can join it.** A guest has no
    // other way to learn it -- protocol 2 has nowhere to put it, and a joining
    // console must not simply keep its own.
    host_->setWorldRules(worldSettings_.gamemode, worldSettings_.difficulty);
    host_->setSkin(ownSkinPage_.data(), ownSkinPage_.size());

    chat_.clear();
    game_ = std::make_unique<play::Game>(*streamer_, *chunks_, nowMillis());
    game_->setMeshDistance(meshDistance());
    game_->setSound(sound_.get());
    // **Before `begin`**, which binds the guests' bodies into the scene and
    // into the click targets. The world is still this console's own -- see
    // `Game::setHost` for what a host does and does not hand over.
    game_->setHost(host_.get());
    game_->begin();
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

    worldDir_.clear();
    worldSettings_ = settings::WorldSettings{};
    worldSettings_.gamemode = guest_->gamemode();
    worldSettings_.difficulty = guest_->difficulty();

    const MemoryPlan plan = memoryPlan(0);
    allocator_.resize(plan.meshArenaBytes);
    chunks_ = std::make_unique<render::ChunkRenderer>();
    render::ChunkRendererConfig chunkConfig;
    chunkConfig.meshDistance = meshDistance();
    chunkConfig.budget = {0, plan.meshBudgetBytes};
    chunkConfig.meshBudgetPerFrame = 16;
    chunks_->reset(&allocator_, chunkConfig);
    renderer_->setMeshDistance(meshDistance());

    streamer_ = std::make_unique<render::WorldStreamer>();
    streamer_->setSnowHidesFloor(snowHidesFloor_, *chunks_);
    streamer_->setMemoryBudget(plan.columnBudgetBytes);
    streamer_->setGenerateMissing(false);
    streamer_->setAutosaveSeconds(0);
    // **What the other end actually sends.** A Java server sends ten columns
    // each way; a console sends fewer, and the difference is not a preference
    // -- it decides whether a cell with no column is one to wait for or one to
    // mesh against.
    streamer_->setServerViewRadius(net::WorldServer::kViewDistance);
    if (!streamer_->openRemote(meshDistance())) {
        failed("Could not open the world");
        streamer_.reset();
        chunks_->shutdown();
        chunks_.reset();
        guest_.reset();
        return false;
    }

    net_ = std::make_unique<play::NetPlay>(guest_->channel());
    // **The other end is this port**, so it understands the packets protocol 2
    // does not have: `UseEntity`, and the stance.
    net_->allowExtensions(true);
    net_->setOwnSkin(ownSkinPage_.data(), ownSkinPage_.size());

    chat_.clear();
    game_ = std::make_unique<play::Game>(*streamer_, *chunks_, nowMillis());
    game_->setMeshDistance(meshDistance());
    game_->setNet(net_.get());
    game_->setSound(sound_.get());
    game_->begin();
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
    if (net_ == nullptr) {
        return;
    }
    const bool closed = net_->closed();
    std::string title = net_->closeTitle();
    std::string detail = net_->closeDetail();
    const bool everPlaced = net_->placed();

    session_->stop("Quitting");
    net_.reset();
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
    if (game_ == nullptr) {
        return;
    }
    game_->setRules(worldSettings_.gamemode, worldSettings_.difficulty);
    // **And the guests are told**, because they have no other way to learn it:
    // protocol 2 has nowhere to put a gamemode, and a console that kept its own
    // would be playing by different rules in the same world.
    if (host_ != nullptr) {
        host_->setWorldRules(worldSettings_.gamemode, worldSettings_.difficulty);
    }
    if (tick::TickWorld* tick = streamer_->worldTick()) {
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
        closeCreative();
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
    self->menu_->setLoading("Converting the world", line,
                            total == 0 ? -1 : int((u64(done) * 100) / total));
    self->draw();
    ++self->frame_;
}

void App::closeWorld()
{
    if (streamer_ == nullptr) {
        return;
    }
    // **The entities go before the session that owns them.** Every pointer in
    // the scene is into `Game`'s pools, and all three paths below reset it;
    // leaving them behind would let a frame drawn during the save read a pool
    // that had gone. An empty scene draws nothing, which is what a world being
    // taken down wants anyway.
    if (renderer_ != nullptr) {
        renderer_->setScene(play::EntityScene{}, 0.0, 0.0, 0.0, 0.0f, 0.0f);
    }
    // ...and the sign the editor was up for went with the world.
    closeSignEditor();
    pendingTile_ = PendingTile{};
    toldWriteFailures_ = 0;
    // **The generation thread is told to stop first of all**, so it is already
    // winding down while the screens close and the session is torn down, rather
    // than being asked for the first time inside the save and joined there. See
    // `WorldStreamer::requestWorkerStop`.
    streamer_->requestWorkerStop();
    if (host_ != nullptr) {
        // **A hosted world is this card's and is saved like any other**; what
        // is extra is the session, which is told before the save starts so the
        // guests are not left waiting on a console that has gone quiet.
        host_->close("the host closed the world");
        // **The session object outlives the save, and that is the fix for the
        // crash on saving after an online session.** The streamer was handed
        // pointers *into* this object when the world opened -- the block
        // watcher's context is the `HostPlay` and the terrain source's is its
        // `pool_` -- and `streamer_->close` below still runs the generator and
        // the tick, both of which reach them. Resetting it here left both
        // dangling for the whole save. The watcher is taken off (nobody is
        // left to tell) and `Game` forgets its pointer; the object itself is
        // freed once the streamer has finished with it. See the end of this
        // function.
        streamer_->setBlockWatcher(nullptr, nullptr);
        if (game_ != nullptr) {
            game_->setHost(nullptr);
        }
        // **And the login the session was running over.** The menu pinned it
        // when it handed the session over; this is what takes the pin off.
        menu_->endSession();
        menu_->setMultiplayer(false);
    }
    if (guest_ != nullptr) {
        // **Nothing here is this card's either**, and the link goes with it.
        closeInventory();
        closeCreative();
        game_->end();
        mode_ = Mode::Loading;
        // Why, when it was not the player who left: a host that closed the
        // world, or one that walked out of range.
        const bool ended = net_ != nullptr && net_->closed();
        const std::string title = ended ? net_->closeTitle() : std::string();
        const std::string detail = ended ? net_->closeDetail() : std::string();
        guest_->leave("left the world");
        guest_.reset();
        net_.reset();
        menu_->endSession();
        menu_->setMultiplayer(false);
        game_.reset();
        streamer_->close(nowMillis(), nullptr, nullptr);
        streamer_.reset();
        chunks_->shutdown();
        chunks_.reset();
        menu_->setWorld(nullptr, std::string(), std::string());
        chat_.clear();
        if (ended) {
            menu_->showDisconnected(title, detail);
        } else {
            menu_->showMultiplayer();
        }
        return;
    }
    if (net_ != nullptr) {
        // **Nothing here is this card's.** The columns came off the wire and
        // the level is a stub, so there is no save to draw a screen for: the
        // session is told goodbye, the grid is dropped, and the menu says why.
        closeInventory();
        closeCreative();
        game_->end();
        mode_ = Mode::Loading;
        closeSession();
        game_.reset();
        streamer_->close(nowMillis(), nullptr, nullptr);
        streamer_.reset();
        chunks_->shutdown();
        chunks_.reset();
        menu_->setWorld(nullptr, std::string(), std::string());
        chat_.clear();
        return;
    }
    logPrintf("world: saving");
    // The screen goes before the save, so what it was holding is on the ground
    // and in the columns about to be written rather than nowhere.
    closeInventory();
    closeCreative();
    game_->end();
    // Loading mode keeps `draw` off the world: the grid and the tick are being
    // taken apart under it while this screen is up.
    mode_ = Mode::Loading;
    menu_->setLoading("Saving the world", "", -1);
    menu_->open(Menu::Screen::Loading);
    drawSaving(render::WorldStreamer::kSaveStageCollecting, 0, 0);
    const i64 savingFrom = monotonicNanos();
    streamer_->close(nowMillis(), this, &App::onSaveProgress);
    logPrintf("world: saved in %.1f s", secondsSince(savingFrom));
    if (const u32 lost = streamer_->saveFailures()) {
        // **Said where it can be read.** The card refused these columns and
        // nothing will try again, so the world is short by them -- which the old
        // behaviour hid by never finishing.
        logPrintf("world: %u chunks could not be written", unsigned(lost));
        char why[48];
        streamer_->lastFailureText(why, sizeof(why));
        char line[96];
        std::snprintf(line, sizeof(line), "%u chunks not written (%s)", unsigned(lost), why);
        for (int i = 0; i < 240; ++i) {
            drawSaving(line, 0, 0);
        }
    }
    game_.reset();
    streamer_.reset();
    chunks_->shutdown();
    chunks_.reset();
    menu_->setWorld(nullptr, std::string(), std::string());
    // The streamer is gone, so nothing holds a pointer into the session any
    // more. See the host branch at the top.
    host_.reset();
}

// **The pack the player chose, or Dev Art.** A pack supplies what it has and
// the built-in art stands in for the rest, which is a1.1.2's own arrangement --
// a pack is a handful of files, not a complete set.
void App::applyPack(const std::string& name)
{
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
        const std::string path = texture::packPath(texture::kPacksDir, name);
        const texture::PackError error = texture::buildAtlas(fs_, path, &atlas);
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
            texture::buildBackground(fs_, path, atlas, &tile);
            // The sheets `buildAtlas` does not cut: a field of another original class, which is the
            // hotbar and its selection box, and the four container windows.
            // All five are square and are scaled to 256 x 256 as the atlases
            // are, so an HD pack lands on the same coordinates -- which is why
            // the stand-ins are laid out on them.
            auto readSquare = [&](const char* entry, std::vector<u8>* out) {
                std::vector<u8> raw;
                texture::Image image;
                if (texture::readPackFile(fs_, path, entry, &raw) == texture::PackError::Ok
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
            if (texture::buildFont(fs_, path, &packFont) == texture::PackError::Ok
                && !packFont.empty()) {
                font = packFont;
            }
            texture::buildEntitySkins(fs_, path, &entitySheet);
            texture::buildArtSheet(fs_, path, &artSheet);
            texture::buildArmourSheet(fs_, path, &armourSheet);
            texture::buildParticleSheet(fs_, path, &particleSheet);
            texture::buildWaterOverlay(fs_, path, &waterOverlay);
            texture::buildCloudSheet(fs_, path, &cloudSheet);
            texture::buildShadowSheet(fs_, path, &shadowSheet);
            texture::buildSnowSheet(fs_, path, &snowSheet);
            texture::loadPackSplashes(fs_, path, &splashes);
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
    // **The skin the player chose, over the pack's own `char.png`.** It writes
    // the `Player` page and only that one, so the other people on a server wear
    // the pack's character rather than this console's choice -- see
    // `EntitySkin::OtherPlayer`. Default is the pack's, which is already there.
    if (!settings_.skin.empty()) {
        std::string skinPath;
        bool fromPack = false;
        if (texture::skinPathForKey(settings_.skin, texture::kPacksDir, texture::kSkinsDir,
                                    &skinPath, &fromPack)
            && !texture::applyPlayerSkin(fs_, skinPath, fromPack, &entitySheet)) {
            // The file vanished between being chosen and being read. The page
            // keeps the pack's character, which is a fallback and not a hole.
            logPrintf("skin: %s could not be read", settings_.skin.c_str());
        }
    }

    // What other players are sent of this one: the page just made, whichever of
    // the pack's own character and a chosen skin it holds.
    ownSkinPage_.resize(net::kSkinPageBytes);
    if (!net::copyPlayerPage(entitySheet, ownSkinPage_.data())) {
        ownSkinPage_.clear();
    }

    renderer_->setAtlas(terrain);
    // Whether a snow layer hides what is under it depends on the pack's snow.
    // Kept here as well, because a pack is applied before any world exists and
    // each world opened gets a streamer of its own.
    snowHidesFloor_ = terrain.size() != texture::kAtlasBytes
                      || !texture::snowLayerHasHoles(terrain.data());
    if (streamer_ != nullptr && chunks_ != nullptr) {
        streamer_->setSnowHidesFloor(snowHidesFloor_, *chunks_);
    }
    renderer_->setItemSheet(items);
    // **The pack's own compass face**, which the needle is drawn over every
    // tick -- so a pack that drew a compass keeps its face and gets a working
    // needle on it. Re-seeded here rather than once at startup because the face
    // is the pack's; `setBase` also forces the next tick to report a change, so
    // every consumer is handed the new pack's face rather than the old one's.
    if (compassTile_ >= 0 && compass_ != nullptr && items.size() == texture::kAtlasBytes) {
        u8 face[texture::kAtlasTilePixels * texture::kAtlasTilePixels * 4];
        texture::readTile(items.data(), compassTile_, face);
        compass_->setBase(face);
    }
    renderer_->setEntitySheet(entitySheet);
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
    hud_->setSheets(terrain, items);
    container_->setSheets(terrain, items);
    if (creative_ != nullptr) {
        creative_->setSheets(terrain, items);
    }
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
    if (game_ == nullptr) {
        return;
    }
    const int percent = settings_.lookSensitivity < 0 ? settings::kDefaultSensitivity
                                                      : settings_.lookSensitivity;
    game_->setLook(settings::sensitivityGain(percent), settings_.invertLook);
    const int mousePercent = settings_.mouseSensitivity < 0 ? settings::kDefaultSensitivity
                                                            : settings_.mouseSensitivity;
    game_->setMouseLook(settings::sensitivityGain(mousePercent));
    game_->setViewBobbing(settings_.viewBobbing);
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
    bool touching = pad.touched;
    if (touching) {
        mouseCursor_ = false;
    } else if (mouseTouchBefore_) {
        touching = (mouseHeld_ & MOUSE_BUTTON_LEFT) != 0;
    } else if (mouseClicksAsTouch()) {
        // Only from the press: a button already held when the menu came up
        // (digging, when + paused) is not a click on whatever row is under it.
        touching = (mousePressed_ & MOUSE_BUTTON_LEFT) != 0;
    }
    const bool fromMouse = touching && !pad.touched;
    mouseTouchBefore_ = fromMouse;
    touchNew_ = touching && !touchedBefore_;
    touchTaken_ = false;
    touchHeld_ = touching;
    touchUp_ = !touching && touchedBefore_;
    if (pad.touched) {
        // The touch screen is 1280 x 720 whatever the window is: docked there is
        // no touch to read, but a window that is 1920 wide in the hand never
        // happens, so this is a straight scale and not a calibration.
        touchX_ = pad.touchX * tvWidth_ / kTouchWidth;
        touchY_ = pad.touchY * tvHeight_ / kTouchHeight;
    } else if (fromMouse || (touchUp_ && mouseBefore)) {
        // Where the button is, or where it came up: the release is the click.
        touchX_ = mouseX_;
        touchY_ = mouseY_;
    }
    touchedBefore_ = touching;
}

void App::readMouse(PadStatus* pad)
{
    mouseEnable(settings_.mouseMode);
    mouseRead(&mouse_);
    mouseMoved_ = false;
    if (!mouse_.present) {
        mouseHeld_ = mousePressed_ = 0;
        mouseStdBefore_ = mouseStdPressed_ = 0;
        mouseCursor_ = false;
        mouseZ_ = false;
        return;
    }
    if (mouseSkipDelta_) {
        mouse_.dx = 0.0f;
        mouse_.dy = 0.0f;
        mouseSkipDelta_ = false;
    }
    mouseStdPressed_ = mouse_.mouseButtons & ~mouseStdBefore_;
    mouseStdBefore_ = mouse_.mouseButtons;
    mouseX_ = std::min(tvWidth_ - 1, std::max(0, int(mouse_.x * float(tvWidth_))));
    mouseY_ = std::min(tvHeight_ - 1, std::max(0, int(mouse_.y * float(tvHeight_))));
    // **Moved by the hand**, not by `mouseCentre`: the sensor's own movement.
    mouseMoved_ = mouse_.dx != 0.0f || mouse_.dy != 0.0f;
    if (mouseMoved_) {
        mouseCursor_ = true;
    }
    const bool screen = pointerScreenUp();
    if (!screen && (mouse_.x < 0.15f || mouse_.x > 0.85f || mouse_.y < 0.15f || mouse_.y > 0.85f)) {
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
            mouseX_ = tvWidth_ / 2;
            mouseY_ = tvHeight_ / 2;
            mouseMoved_ = true;
            mouseCursor_ = true;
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
    const u32 held = (mouse_.mouseButtons & (MOUSE_BUTTON_LEFT | MOUSE_BUTTON_RIGHT))
                     | (mouseZ_ ? MOUSE_BUTTON_LEFT : 0u);
    mousePressed_ = held & ~mouseHeld_;
    mouseHeld_ = held;
}

bool App::pointerScreenUp() const
{
    // Not the loading screen: it has nothing to point at.
    return mode_ == Mode::Menu || mode_ == Mode::Paused || mode_ == Mode::Dead
           || (mode_ == Mode::Playing && uiTakesButtons());
}

bool App::mouseOwnsScreen() const
{
    return mouse_.present && mouseCursor_ && pointerScreenUp();
}

bool App::mouseClicksAsTouch() const
{
    return mouseOwnsScreen() && (mode_ != Mode::Playing || signEditor_.isOpen());
}

MenuInput App::menuInput(const PadStatus& pad, float dt)
{
    MenuInput in;
    const u32 trigger = pad.trigger;
    in.accept = (trigger & PAD_BUTTON_A) != 0;
    in.back = (trigger & PAD_BUTTON_B) != 0;
    in.settings = (trigger & PAD_BUTTON_X) != 0;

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
        mouseCursor_ = false;
    }
    if (mouseOwnsScreen()) {
        in.pointerMoved = mouseMoved_;
        in.pointerX = mouseX_;
        in.pointerY = mouseY_;
        // The right button backs out, and a mouse's wheel walks the rows.
        in.back = in.back || (mousePressed_ & MOUSE_BUTTON_RIGHT) != 0;
        if (mouse_.wheel != 0) {
            in.up = mouse_.wheel > 0;
            in.down = mouse_.wheel < 0;
        }
    }

    // A new touch, in window pixels; the menu divides by the GUI scale itself.
    if (touchNew_ && !touchTaken_) {
        touchTaken_ = true;
        in.touched = true;
    }
    // Where the finger is now, or was when it lifted: the menu enters a row on
    // the lift, not the landing.
    in.touchHeld = touchHeld_;
    in.touchUp = touchUp_;
    in.touchX = touchX_;
    in.touchY = touchY_;
    return in;
}

play::GameInput App::gameInput(const PadStatus& pad) const
{
    // **Not a press the menu already used.** The pause menu's A is Resume, and the
    // game frame that follows in the same pass sees the same A -- which is also
    // the throw. Whatever a menu took this frame is in `triggerTaken_`.
    const u32 trigger = pad.trigger & ~triggerTaken_;
    play::GameInput input;
    // The Controls row: which stick walks and which one turns.
    const PadVec2& move = settings_.swapSticks ? pad.rightStick : pad.leftStick;
    const PadVec2& look = settings_.swapSticks ? pad.leftStick : pad.rightStick;
    input.moveX = stickDeadzone(move.x);
    input.moveY = stickDeadzone(move.y);
    input.lookX = stickDeadzone(look.x);
    input.lookY = stickDeadzone(look.y);
    // **A mouse turns by the pointer's movement**, in its counts, +Y up as the
    // stick's is (the service's +Y is down the screen).
    if (mouse_.present) {
        input.mouseTurnX = mouse_.dx;
        input.mouseTurnY = -mouse_.dy;
    }
    // **A container window takes both sticks**: the left is its pointer (see
    // `containerInput`) and the right would turn the player behind a screen
    // that is not looking at the world.
    // **So does the sign editor**: the left stick picks its line, and the
    // world behind it is the board's backdrop, not somewhere to walk or look.
    if ((container_ != nullptr && container_->isOpen())
        || (creative_ != nullptr && creative_->isOpen()) || signEditor_.isOpen()) {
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
    const bool creativeFlight = game_ != nullptr && game_->flying();
    input.ascend = (pad.hold & PAD_BUTTON_B) != 0;
    // **Spectator dives on the sneak button too**, so every flight in the game
    // goes down on the same stick click, and Y is left free to be its speed-up.
    const bool spectating = game_ != nullptr && game_->spectating();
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
    if (mouse_.present) {
        input.attackHeld = input.attackHeld || (mouse_.mouseButtons & MOUSE_BUTTON_LEFT) != 0;
        input.attackPressed =
            input.attackPressed || (mouseStdPressed_ & MOUSE_BUTTON_LEFT) != 0;
        input.useHeld = input.useHeld || (mouse_.mouseButtons & MOUSE_BUTTON_RIGHT) != 0;
        input.usePressed = input.usePressed || (mouseStdPressed_ & MOUSE_BUTTON_RIGHT) != 0;
        if (input.hotbarStep == 0 && mouse_.wheel != 0) {
            input.hotbarStep = mouse_.wheel > 0 ? -1 : 1;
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
    }
    // ...and for as long as the B that closed one is still down. See
    // `jumpLocked_`.
    if (jumpLocked_) {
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
int App::hotbarTouch()
{
    if (!touchNew_ || touchTaken_ || uiTakesButtons() || game_ == nullptr
        || worldSettings_.gamemode == settings::Gamemode::Spectator || game_->dead()) {
        return -1;
    }
    const int x = (touchX_ - list_.originX) / list_.scale;
    const int y = (touchY_ - list_.originY) / list_.scale;
    const int left = list_.width / 2 - 91;
    if (y < list_.height - 22 || y >= list_.height || x < left || x >= left + 182) {
        return -1;
    }
    touchTaken_ = true;
    const int slot = (x - left - 1) / 20;
    return slot < 0 ? 0 : (slot >= item::kHotbarSlots ? item::kHotbarSlots - 1 : slot);
}

// The pad as the container screen means it. A touch is taken once, on the frame
// the finger lands -- the same edge `menuInput` takes.
ContainerInput App::containerInput(const PadStatus& pad, float dt)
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
    // Less whatever has already been spent this frame -- see `triggerTaken_`.
    const u32 trigger = buttons ? (pad.trigger & ~triggerTaken_) : 0u;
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
    in.pointerX = stickDeadzone(pad.leftStick.x);
    in.pointerY = -stickDeadzone(pad.leftStick.y);
    in.scrollY = -stickDeadzone(pad.rightStick.y);
    if (in.pointerX != 0.0f || in.pointerY != 0.0f || in.stepX != 0 || in.stepY != 0) {
        mouseCursor_ = false;
    }
    // **The mouse is the pointer, and its buttons the clicks**: left is A,
    // right is Y, held as well as pressed, so a drag with a stack spreads it
    // as a1.1.2's does.
    if (buttons && mouseOwnsScreen()) {
        int originX = 0, originY = 0;
        containerOrigin(&originX, &originY);
        in.mouseMoved = mouseMoved_;
        in.mouseX = (mouseX_ - list_.originX) / list_.scale - originX;
        in.mouseY = (mouseY_ - list_.originY) / list_.scale - originY;
        in.click = in.click || (mousePressed_ & MOUSE_BUTTON_LEFT) != 0;
        in.rightClick = in.rightClick || (mousePressed_ & MOUSE_BUTTON_RIGHT) != 0;
        in.clickHeld = in.clickHeld || (mouseHeld_ & MOUSE_BUTTON_LEFT) != 0;
        in.rightHeld = in.rightHeld || (mouseHeld_ & MOUSE_BUTTON_RIGHT) != 0;
    }
    if (touchHeld_) {
        int originX = 0, originY = 0;
        containerOrigin(&originX, &originY);
        in.touchHeld = true;
        in.heldX = (touchX_ - list_.originX) / list_.scale - originX;
        in.heldY = (touchY_ - list_.originY) / list_.scale - originY;
    }
    in.dt = dt;
    if (touchNew_ && !touchTaken_) {
        touchTaken_ = true;
        // **Into the window's own pixels**, through the scaled GUI and then the
        // origin the window was drawn at.
        int originX = 0, originY = 0;
        containerOrigin(&originX, &originY);
        in.touched = true;
        in.touchX = (touchX_ - list_.originX) / list_.scale - originX;
        in.touchY = (touchY_ - list_.originY) / list_.scale - originY;
    }
    return in;
}

// The pad as the palette means it. The shape is `containerInput`'s and the
// once-a-frame touch edge is the same one; what differs is which button does
// what, because the two screens do different things -- see creative.hpp.
CreativeInput App::creativeInput(const PadStatus& pad, float dt)
{
    CreativeInput in;
    const bool buttons = uiTakesButtons();
    const u32 trigger = buttons ? (pad.trigger & ~triggerTaken_) : 0u;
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
    // L and R pick the hand slot, as they walk the hotbar in the world.
    in.handStep = ((trigger & PAD_BUTTON_R) != 0 ? 1 : 0)
                  - ((trigger & PAD_BUTTON_L) != 0 ? 1 : 0);
    in.pointerX = stickDeadzone(pad.leftStick.x);
    in.pointerY = -stickDeadzone(pad.leftStick.y);
    in.dt = dt;
    in.stepX = ((trigger & PAD_BUTTON_RIGHT) != 0 ? 1 : 0)
               - ((trigger & PAD_BUTTON_LEFT) != 0 ? 1 : 0);
    in.stepY = ((trigger & PAD_BUTTON_DOWN) != 0 ? 1 : 0)
               - ((trigger & PAD_BUTTON_UP) != 0 ? 1 : 0);
    if (in.pointerX != 0.0f || in.pointerY != 0.0f || in.stepX != 0 || in.stepY != 0) {
        mouseCursor_ = false;
    }
    // The mouse points, left takes (A) and right gives the stack (X).
    if (buttons && mouseOwnsScreen()) {
        int originX = 0, originY = 0;
        creativeOrigin(&originX, &originY);
        in.mouseMoved = mouseMoved_;
        in.mouseX = (mouseX_ - list_.originX) / list_.scale - originX;
        in.mouseY = (mouseY_ - list_.originY) / list_.scale - originY;
        in.take = in.take || (mousePressed_ & MOUSE_BUTTON_LEFT) != 0;
        in.give = in.give || (mousePressed_ & MOUSE_BUTTON_RIGHT) != 0;
    }
    if (touchNew_ && !touchTaken_) {
        touchTaken_ = true;
        int originX = 0, originY = 0;
        creativeOrigin(&originX, &originY);
        in.touched = true;
        in.touchX = (touchX_ - list_.originX) / list_.scale - originX;
        in.touchY = (touchY_ - list_.originY) / list_.scale - originY;
    }
    return in;
}

// Where the container window's top-left corner goes: a1.1.2's own centring over
// the darkened world.
void App::containerOrigin(int* x, int* y) const
{
    *x = 0;
    *y = 0;
    if (container_ == nullptr) {
        return;
    }
    // **Centred in the list rather than in the window**, because with a
    // television border those are different sizes and the window belongs to the
    // part the player can see. The list is opened at init and again every frame
    // in `draw`, and what it carries only changes when the display or the border
    // does -- so reading it a frame before the draw, which is when a touch is
    // read, is reading the same numbers.
    container_->centredOrigin(list_.width, list_.height, x, y);
}

// The same for the palette. It is a different size, so it cannot share the
// container's answer.
void App::creativeOrigin(int* x, int* y) const
{
    *x = 0;
    *y = 0;
    if (creative_ == nullptr) {
        return;
    }
    creative_->centredOrigin(list_.width, list_.height, x, y);
}

// **Whether the pad's buttons are a screen's**: an open container window, the
// Creative palette or the sign editor.
bool App::uiTakesButtons() const
{
    return (container_ != nullptr && container_->isOpen())
           || (creative_ != nullptr && creative_->isOpen()) || signEditor_.isOpen();
}

void App::openInventory()
{
    if (game_ == nullptr || container_ == nullptr || container_->isOpen()) {
        return;
    }
    // Nothing to open with: a spectator has no inventory and a dead player's
    // is already on the ground.
    if (worldSettings_.gamemode == settings::Gamemode::Spectator || game_->dead()) {
        return;
    }
    // **One screen at a time.** The palette is the other window a Creative
    // player can have up, and two of them on one display would be two views of
    // one hotbar with nothing saying which the buttons belong to.
    closeCreative();
    container_->openInventory();
}

bool App::creativeOpen() const
{
    return creative_ != nullptr && creative_->isOpen();
}

// **Y, in a Creative world.** See app.hpp on why it is a toggle where X is not.
void App::openCreative()
{
    if (game_ == nullptr || creative_ == nullptr || creative_->isOpen()) {
        return;
    }
    // Nothing to open: the palette is Creative's alone, and a dead player has
    // no hand for a stack to go into. (A Creative player is invulnerable, so
    // the second of those is a world switched out of Creative and back.)
    if (worldSettings_.gamemode != settings::Gamemode::Creative || game_->dead()) {
        return;
    }
    closeInventory();
    creative_->open();
    creativeSerial_ = creative_->serial();
}

void App::closeCreative()
{
    if (creative_ == nullptr || !creative_->isOpen()) {
        return;
    }
    // **Nothing to spill.** The catalogue holds no stack and there is no cursor
    // carrying one, which is the whole difference between this screen and
    // `ContainerScreen::close`.
    creative_->close();
}

// **The workbench, the furnace and the chest.** The click that opens one lands
// inside `Game::editBlocks` -- `blockActivated` reaching
// `TickWorld::openContainer` -- which is halfway through a frame and in a class
// that has no screen to open; `Game` parks the request and this acts on it. See
// `Game::takeContainerRequest`.
void App::openBlockContainer()
{
    if (game_ == nullptr || container_ == nullptr) {
        return;
    }
    const play::ContainerRequest request = game_->takeContainerRequest();
    if (!request.open) {
        return;
    }
    if (net_ != nullptr && request.kind != tick::TickWorld::ContainerKind::Workbench) {
        // **Protocol 2 has no window packets at all**, so a chest's or a furnace's
        // contents never reach this console by themselves. A host that is this
        // port sends them on request (`packet::TileOpen`); anything else cannot
        // open one, and says so rather than ignoring the click -- a right click
        // that does nothing with no explanation is the worst kind of failure to
        // report.
        if (!net_->extensionsAllowed()) {
            chat_.post(gui_->fontWidths(),
                       "\xC2\xA7\x37" "Chests and furnaces need a newer protocol than this "
                       "server speaks.");
            return;
        }
        pendingTile_ = PendingTile{};
        pendingTile_.waiting = true;
        pendingTile_.request = request;
        net_->openTile(request.x, request.y, request.z);
        return;
    }
    openBlockScreen(request);
}

// A guest's chest or furnace, once the host has answered -- or given up on it.
void App::pumpPendingTile()
{
    if (!pendingTile_.waiting || net_ == nullptr || game_ == nullptr) {
        pendingTile_.waiting = false;
        return;
    }
    const play::ContainerRequest& request = pendingTile_.request;
    if (pendingTile_.cart ? net_->tileArrived(pendingTile_.cartEntity, net::kCartTileY, 0)
                          : net_->tileArrived(request.x, request.y, request.z)) {
        pendingTile_.waiting = false;
        if (pendingTile_.cart) {
            openCartScreen(pendingTile_.cartId);
        } else {
            openBlockScreen(request);
        }
        return;
    }
    // Five seconds at sixty frames: a host that is not answering is not going to,
    // and a click that silently did nothing is worse than a sentence.
    if (++pendingTile_.frames > 300 || net_->takeTileClosed()) {
        pendingTile_.waiting = false;
        net_->closeTile();
        chat_.post(gui_->fontWidths(), "\xC2\xA7\x37" "The host did not open that.");
    }
}

void App::openBlockScreen(const play::ContainerRequest& request)
{
    tick::TickWorld* world = game_->screenWorld();
    if (world == nullptr) {
        return;
    }
    // **One screen at a time.** A workbench clicked with another window up
    // shuts it first and drops what it was holding, which is a1.1.2's
    // `onGuiClosed` and 3DAlpha's `Overlay::openContainer`.
    closeInventory();
    closeCreative();
    if (!container_->openBlock(*world, request.kind, request.x, request.y, request.z)) {
        // The block was not the container it should be: broken, or out of a
        // resident column, since the click. Nothing opened.
        logPrintf("app: no container at %d %d %d", int(request.x), request.y,
                  int(request.z));
        return;
    }
    containerSerial_ = container_->serial();
}

// **A chest minecart's 27 slots.** The same window a chest opens, on an entity
// rather than a cell: `EntityMinecart` implements `IInventory` itself and
// `player.displayGUIChest(minecart)` opens `GuiChest` on the cart. The click
// lands in `Game::editBlocks`, which parks the cart's id for the same reason a
// block's cell is parked -- see `Game::takeMinecartChestRequest`.
void App::openMinecartChest()
{
    if (game_ == nullptr || container_ == nullptr) {
        return;
    }
    const u32 cart = game_->takeMinecartChestRequest();
    if (cart == 0) {
        return;
    }
    if (net_ != nullptr) {
        // **The host's cart is asked for, as a chest is**, and opens once its
        // slots have arrived -- see `net::kCartTileY`. Protocol 2 has no window
        // packets at all, so against anything else the cart's contents never
        // reach this console: the same limit a chest hits, said the same way.
        const int index = game_->minecarts().indexOfId(cart);
        const i32 entity = index >= 0 ? game_->minecarts()[index].entityId : 0;
        if (!net_->vehiclesShared() || entity == 0) {
            chat_.post(gui_->fontWidths(),
                       "\xC2\xA7\x37" "Chest minecarts need a newer protocol than this "
                       "server speaks.");
            return;
        }
        pendingTile_ = PendingTile{};
        pendingTile_.waiting = true;
        pendingTile_.cart = true;
        pendingTile_.cartId = cart;
        pendingTile_.cartEntity = entity;
        net_->openTile(entity, net::kCartTileY, 0);
        return;
    }
    openCartScreen(cart);
}

void App::openCartScreen(u32 cart)
{
    closeInventory();
    closeCreative();
    if (!container_->openMinecartChest(game_->minecarts(), cart)) {
        // Run over, broken, or streamed out since the click.
        logPrintf("app: no chest cart %u", unsigned(cart));
        return;
    }
    containerSerial_ = container_->serial();
}

// **A sign was just placed and wants to be written on.** `ItemSign.onItemUse`
// ends with `displayGUIEditSign`, so a placement and the editor are one action
// in the original; a sign with no way to type into it can never say anything.
// The store hands the index back once and clears it, so this fires on the
// placement and not on every click afterwards.
void App::editPlacedSign()
{
    if (game_ == nullptr || keyboard_ == nullptr || keyboard_->visible()) {
        return;
    }
    const int sign = game_->takeJustPlacedSign();
    if (sign < 0) {
        return;
    }
    const world::SignText& placed = game_->signs()[sign];
    // One screen at a time, as every other opener here does.
    closeInventory();
    closeCreative();
    // The stick as it is now, so one still held from walking up is not a pick.
    signEditor_.open(placed.x, placed.y, placed.z, pad_.leftStick.x, pad_.leftStick.y);
}

// The editor's frame. B and A are its while it is up -- see `uiTakesButtons` --
// and so are both sticks (`gameInput`): the left one picks the line, as the
// d-pad does. A touch is taken on the frame it lands, as the other screens take
// it.
void App::updateSignEditor(const PadStatus& pad, float dt)
{
    if (game_ == nullptr || !signEditor_.isOpen()) {
        return;
    }
    const u32 trigger = pad.trigger & ~triggerTaken_;
    gui::SignEditorInput in;
    in.back = (trigger & PAD_BUTTON_B) != 0;
    in.accept = (trigger & PAD_BUTTON_A) != 0;
    in.padY = (pad.hold & PAD_BUTTON_UP) != 0 ? 1 : ((pad.hold & PAD_BUTTON_DOWN) != 0 ? -1 : 0);
    in.stickX = pad.leftStick.x;
    in.stickY = pad.leftStick.y;
    in.dt = dt;
    if (in.padY != 0 || stickDeadzone(in.stickX) != 0.0f || stickDeadzone(in.stickY) != 0.0f) {
        mouseCursor_ = false;
    }
    // The mouse's left button is a touch (see `readTouch`); its right backs out.
    if (mouseOwnsScreen() && (mousePressed_ & MOUSE_BUTTON_RIGHT) != 0) {
        in.back = true;
    }
    if (touchNew_ && !touchTaken_) {
        touchTaken_ = true;
        in.touched = true;
        in.touchX = (touchX_ - list_.originX) / list_.scale;
        in.touchY = (touchY_ - list_.originY) / list_.scale;
    }
    const gui::SignEditorLayout layout = gui::signEditorLayout(list_.width, list_.height);
    switch (signEditor_.update(in, game_->signs(), layout)) {
    case gui::SignEditor::Action::EditLine: {
        const int at = signEditor_.find(game_->signs());
        const std::string current =
            at >= 0 ? game_->signs()[at].lines[signEditor_.cursor()] : "";
        // **Over what the line already says**, so a line is rewritten rather
        // than retyped, and capped at the editor's fifteen.
        if (keyboard_ == nullptr || !keyboard_->open(current, world::kSignLineLength)) {
            // A button that silently does nothing is the worst kind of
            // failure, so the player is told why.
            finishSignLine(nullptr);
            chat_.post(gui_->fontWidths(),
                       "\xC2\xA7\x37" "The system keyboard would not open.");
        }
        break;
    }
    case gui::SignEditor::Action::Closed:
        if ((pad.hold & PAD_BUTTON_B) != 0) {
            // ...and B is the jump, still held. See `jumpLocked_`.
            jumpLocked_ = true;
        }
        break;
    case gui::SignEditor::Action::None:
        break;
    }
}

void App::finishSignLine(const std::string* typed)
{
    if (game_ == nullptr) {
        return;
    }
    const std::string_view view = typed != nullptr ? std::string_view(*typed) : std::string_view();
    if (signEditor_.finishLine(game_->signs(), typed != nullptr ? &view : nullptr)) {
        // `nv` closing calls setChunkModified. Text is not a block, so nothing
        // else marks the column, and without this a line typed onto a sign
        // would never reach the card.
        streamer_->markColumnModified(signEditor_.x(), signEditor_.z());
    }
}

void App::closeSignEditor()
{
    // A keyboard asked for and not yet shown is the sign's; withdrawn, so its
    // answer cannot land on the menu's rows instead.
    if (signEditor_.awaitingLine() && keyboard_ != nullptr) {
        keyboard_->close();
    }
    signEditor_.close();
}

// The editor's picture, in this port's GUI calls: the text in the pack's font,
// the board off the entity sheet, Done as the menus' button.
void App::drawSignEditor(GuiDraw::List* list)
{
    const int at = signEditor_.find(game_->signs());
    if (at < 0) {
        return;
    }
    const bool sheet = renderer_ != nullptr && renderer_->hasEntitySheet();
    gui::SignEditorPicture picture;
    gui::buildSignEditor(gui::signEditorLayout(list_.width, list_.height), game_->signs()[at],
                         signEditor_.cursor(), sheet, gui_->fontWidths(), &picture);
    for (int i = 0; i < picture.count; ++i) {
        const gui::SignEditorItem& item = picture.items[i];
        switch (item.kind) {
        case gui::SignEditorItem::Kind::Text:
            gui_->text(list, item.x, item.y, item.text, item.argb, item.shadow, item.scale);
            break;
        case gui::SignEditorItem::Kind::Board:
            gui_->quad(list, &renderer_->entityTexture(), GuiDraw::Blend::Alpha, item.x, item.y,
                       item.w, item.h, item.u, item.v, item.uw, item.vh,
                       texture::kEntitySheetWidth, texture::kEntitySheetHeight);
            break;
        case gui::SignEditorItem::Kind::Fill:
            gui_->fill(list, item.x, item.y, item.w, item.h, item.argb);
            break;
        case gui::SignEditorItem::Kind::Button:
            drawMenuButton(*gui_, list, item.x, item.y, item.w, item.h, item.text, item.selected);
            break;
        }
    }
}

void App::closeInventory()
{
    if (container_ == nullptr || !container_->isOpen()) {
        return;
    }
    // The host stops watching what this screen was on.
    if (net_ != nullptr
        && (container_->session().kind() == item::ScreenKind::Chest
            || container_->session().kind() == item::ScreenKind::Furnace
            || container_->session().kind() == item::ScreenKind::MinecartChest)) {
        net_->closeTile();
    }
    // At most ten: the cursor and a 3 x 3 grid. See ContainerSession::close.
    item::ItemStack spilled[16];
    const int count = container_->close(spilled, 16);
    if (game_ != nullptr) {
        game_->spill(spilled, count);
        game_->noteInventoryEdited();
    }
}

void App::frame(float dt)
{
    ++frame_;
    if ((frame_ % 120) == 0) {
        logFlush();
    }
    // The options are in a save that is only durable once committed; a menu that
    // changed one has already asked, and this catches the rest.
    if ((frame_ % 1800) == 0) {
        userCommit();
    }
    PadStatus pad;
    inputRead(&pad);
    readMouse(&pad);
    pad_ = pad;
    triggerTaken_ = 0;
    refreshDisplay();
    readTouch(pad);
    if ((pad.hold & PAD_BUTTON_B) == 0) {
        jumpLocked_ = false;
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
        std::string typed;
        const Keyboard::Result result = keyboard_->update(&pad_, &typed);
        // **A sign owns the keyboard when its editor opened it**, and the
        // menu's rows own it otherwise. The two cannot both be up: the editor
        // takes the buttons the pause menu would be opened with. Either way the
        // editor stays up for the next line.
        if (signEditor_.awaitingLine()) {
            if (result == Keyboard::Result::Ok) {
                finishSignLine(&typed);
            } else if (result == Keyboard::Result::Cancel) {
                finishSignLine(nullptr);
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
                if (net_ != nullptr && !line.empty()) {
                    net_->chat(line);
                } else if (host_ != nullptr && !line.empty()) {
                    // **A host's own line goes to everybody and is written to
                    // its own log**, which is 3DAlpha's `applyPause`: the server
                    // echoes a guest's line to the others and the host is not
                    // one of its own guests, so nothing would ever show it.
                    // Without this the host could read the guests and they
                    // could never read the host.
                    host_->say(line);
                    chat_.add(gui_->fontWidths(), line);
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
    if (game_ == nullptr) {
        menu_->pumpOnline(u32(monotonicNanos() / 1000000));
    }
    // **The host's Login has arrived**, which is the moment a guest has a world
    // to be in. Polled rather than returned from `update`, because it lands on
    // the network's schedule and not on a button press.
    if (game_ == nullptr && menu_->guestReady()) {
        if (openGuestWorld()) {
            mode_ = Mode::Loading;
            menu_->open(Menu::Screen::Loading);
        }
    }

    // The menus take the pad whenever one is up.
    if (mode_ == Mode::Menu || mode_ == Mode::Paused || mode_ == Mode::Dead) {
        const MenuResult result = menu_->update(menuInput(pad, dt), list_.scale, list_.width, list_.height,
                                                   list_.originX, list_.originY);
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
            menu_->open(Menu::Screen::Loading);
            menu_->setLoading("Converting the world", "Starting", -1);
            draw();
            ++frame_;
            menu_->runConvert(&App::onConvertProgress, this);
            break;
        case MenuResult::Resume:
            mode_ = Mode::Playing;
            // The press that closed the menu is the menu's, not the game's: A
            // resumes here and throws the held item out there.
            triggerTaken_ |= pad.trigger;
            break;
        case MenuResult::ExitWorld:
        case MenuResult::TitleMenu: {
            // **A session chooses its own next screen.** `closeSession` puts up
            // the server list, or a1.1.2's disconnect screen when the server
            // ended it, and forcing the title over that would throw away the
            // one thing the player needs to read.
            const bool wasRemote = net_ != nullptr || guest_ != nullptr;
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
            game_->respawn();
            mode_ = Mode::Playing;
            triggerTaken_ |= pad.trigger;
            break;
        case MenuResult::SettingsChanged:
            applyLook();
            hud_->setIconScale(GuiDraw::scaleFor(tvWidth_, tvHeight_, settings_.guiScale));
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
            }
            if (game_ != nullptr) {
                applyWorldRules();
                streamer_->setAutosaveSeconds(settings_.autosaveSeconds < 0
                                                  ? 30
                                                  : settings_.autosaveSeconds);
                if (meshDistance() != chunks_->config().meshDistance) {
                    // The renderer first, then the streamer -- see
                    // WorldStreamer::setMeshDistance.
                    render::ChunkRendererConfig config = chunks_->config();
                    config.meshDistance = meshDistance();
                    // **Re-planned for the new distance.** The pool is emptied
                    // first so its blocks go back to the arena they came from,
                    // then the arena is made the size the new view wants, and
                    // what the open world already holds counts as free again.
                    const usize reclaim =
                        allocator_.arenaBytes() * 2 + streamer_->stats().blockBytes;
                    chunks_->shutdown();
                    const MemoryPlan plan = memoryPlan(reclaim);
                    allocator_.resize(plan.meshArenaBytes);
                    config.budget = {0, plan.meshBudgetBytes};
                    streamer_->setMemoryBudget(plan.columnBudgetBytes);
                    chunks_->reset(&allocator_, config);
                    streamer_->setMeshDistance(meshDistance(), *chunks_);
                    renderer_->setMeshDistance(meshDistance());
                    if (game_ != nullptr) {
                        game_->setMeshDistance(meshDistance());
                    }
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

    if (game_ == nullptr) {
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
        const item::Effects effects = game_->effects();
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
        host_->reportPose(game_->body(), game_->camera(1.0f));
        host_->pump(*streamer_, *chunks_, effects, game_->editableDrops(),
                    game_->editableFallingBlocks(), game_->editablePrimedTnt(), chat_,
                    gui_->fontWidths());
    }

    // **Everything the session delivered, before anything reads the world.**
    // This is where a method of another original class polls its handler in a1.1.2: the columns, the
    // block changes, the teleport that places the player, and the chat.
    if (net_ != nullptr) {
        net_->pump(*streamer_, *chunks_, *game_, chat_, gui_->fontWidths());
        if (net_->closed()) {
            // The world goes, `closeSession` says why, and the frame ends
            // here -- there is nothing left for it to tick.
            closeWorld();
            mode_ = Mode::Menu;
            return;
        }
    }

    // A running world: the clock, the ticks, the stream.
    int ticks = 0;
    if (mode_ != Mode::Paused) {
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
    if (mode_ == Mode::Playing && creative_ != nullptr
        && worldSettings_.gamemode == settings::Gamemode::Creative) {
        creative_->warm(2);
    }

    if (mode_ == Mode::Playing) {
        // **- and Y together open the debug menu**: a pause screen over the
        // world with the overlay's switches. Either button may land last.
        constexpr u32 kDebugCombo = PAD_BUTTON_MINUS | PAD_BUTTON_Y;
        if ((pad.hold & kDebugCombo) == kDebugCombo && (pad.trigger & kDebugCombo) != 0
            && (pad.trigger & ~triggerTaken_ & kDebugCombo) != 0) {
            closeInventory();
            closeCreative();
            closeSignEditor();
            triggerTaken_ |= kDebugCombo;
            mode_ = Mode::Paused;
            menu_->open(Menu::Screen::Debug);
        } else if ((pad.trigger & PAD_BUTTON_PLUS) != 0) {
            closeInventory();
            closeCreative();
            closeSignEditor();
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
            if (worldSettings_.gamemode == settings::Gamemode::Creative
                && !uiTakesButtons()
                && (pad.trigger & ~triggerTaken_ & PAD_BUTTON_Y) != 0) {
                if (creativeOpen()) {
                    closeCreative();
                } else {
                    openCreative();
                    // The press that opened it is not also the first press
                    // *in* it: the window has the buttons from this point on,
                    // and Y inside it is the way out.
                    triggerTaken_ |= PAD_BUTTON_Y;
                }
                creativeSerial_ = creative_->serial();
            }
            if (signEditor_.isOpen()) {
                // **The sign editor first**: it is opened by a placement rather
                // than a button, and every other screen is shut when it opens.
                updateSignEditor(pad, dt);
            } else if (creative_->isOpen()) {
                // **The palette is checked before the container window**, and
                // the two cannot both be open -- every opener here shuts the
                // other first. The order is only so that one `else if` chain
                // ends at X, which is still the inventory's.
                if (creative_->update(creativeInput(pad, dt), game_->editableInventory())) {
                    const bool closedWithB = (pad.hold & PAD_BUTTON_B) != 0;
                    closeCreative();
                    if (closedWithB) {
                        // ...and B is the jump, still held. See `jumpLocked_`.
                        jumpLocked_ = true;
                    }
                }
                if (creative_->serial() != creativeSerial_) {
                    // A press moved something, so the hotbar the television is
                    // drawing is out of date. The screen and the HUD read one
                    // inventory.
                    creativeSerial_ = creative_->serial();
                    game_->noteInventoryEdited();
                }
            } else if (container_->isOpen()) {
                const bool wantsClose = container_->update(
                    containerInput(pad, dt), game_->screenWorld(), game_->editableInventory());
                item::ItemStack thrown;
                if (container_->takeThrown(&thrown)) {
                    game_->spill(&thrown, 1);
                }
                if (wantsClose) {
                    closeInventory();
                    // The B that closed it is still held, and B is the jump.
                    jumpLocked_ = true;
                } else if (container_->serial() != containerSerial_) {
                    // A click moved something, so the hotbar the TV draws is
                    // out of date. The screen and the HUD read one inventory.
                    containerSerial_ = container_->serial();
                    game_->noteInventoryEdited();
                    // **And the host is told what the chest or furnace now holds**,
                    // because on a guest its contents are the host's and this
                    // console only mirrors them. Only a difference is sent.
                    const item::ContainerSession& session = container_->session();
                    if (net_ != nullptr && game_->screenWorld() != nullptr
                        && (session.kind() == item::ScreenKind::Chest
                            || session.kind() == item::ScreenKind::Furnace)) {
                        net_->sendTileEdits(*game_->screenWorld(), session.x(), session.y(),
                                            session.z());
                    } else if (net_ != nullptr
                               && session.kind() == item::ScreenKind::MinecartChest) {
                        net_->sendCartEdits(game_->minecarts(), session.minecartChest());
                    }
                }
            } else if ((pad.trigger & PAD_BUTTON_X) != 0) {
                openInventory();
                containerSerial_ = container_->serial();
            }
            play::GameInput frameInput = gameInput(pad);
            frameInput.hotbarSelect = hotbarTouch();
            game_->frame(frameInput, dt, tickCount_, partial_);
            // ...and the screen a block clicked inside it asked for. After the
            // frame rather than inside it, so the press that opened the window
            // is not also the first press *in* it.
            openBlockContainer();
            pumpPendingTile();
            // The same, for a chest minecart -- which has no cell to open on --
            // and for a sign, which wants a keyboard rather than a window. Both
            // for the same reason and in the same place.
            openMinecartChest();
            editPlacedSign();
            // **A card that stops taking writes is said out loud**, once a second at
            // most and only when the count has moved: it used to be a world that
            // simply never finished saving.
            if (streamer_ != nullptr && !game_->remote() && (frame_ % 60) == 0) {
                const u32 refused = streamer_->writeFailures();
                if (refused != toldWriteFailures_) {
                    toldWriteFailures_ = refused;
                    i32 cx = 0, cz = 0;
                    streamer_->lastFailedWrite(&cx, &cz);
                    char why[48];
                    streamer_->lastFailureText(why, sizeof(why));
                    char line[128];
                    std::snprintf(line, sizeof(line),
                                  "\xC2\xA7\x63" "Chunk writes refused: %u (%d, %d) %s",
                                  unsigned(refused), int(cx), int(cz), why);
                    chat_.post(gui_->fontWidths(), line);
                    logPrintf("world: %s", line + 3);
                }
            }
            // **Which pool turned a click down, said out loud.** A click that
            // spawned nothing looks identical from outside whether the item had
            // nowhere to go or the heap said stop; the pools count their
            // refusals and this is the sentence for the one that rose.
            if (const char* message = item::limitMessage(game_->takeRefusal())) {
                chat_.post(gui_->fontWidths(), message);
            }
        }
    }
    // **A remote player does not tick until the server has said where they
    // are.** a method of another original class is what places them, and until it arrives the body is
    // standing at whatever `openRemote`'s stub level says -- so ticking it
    // would walk it down through columns that have not arrived, and the
    // teleport would then have to drag it back up. 3DAlpha's pre-play loop
    // does the same: it pumps the session and the streamer and nothing else.
    const bool waitingForSpawn = net_ != nullptr && !net_->placed();
    if (mode_ != Mode::Paused && !waitingForSpawn) {
        game_->tick(mode_ == Mode::Playing ? gameInput(pad) : play::GameInput{}, ticks);
        tickCount_ += ticks;
        renderer_->advanceCloudTicks(ticks);
        // a1.1.2's music counter runs on world ticks, not on frames.
        {
            MC_SECTION("app.soundTick");
            sound_->tick(ticks);
        }
        // `GuiIngame`'s method -- and so does the chat, which is why a line fades over ten
        // seconds of *world* time and stands still while the game is paused.
        chat_.tick(ticks);
    }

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

    // **And the compass, on the same clock.**
    //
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
    if (ticks > 0 && compassTile_ >= 0 && compass_ != nullptr && streamer_ != nullptr) {
        MC_SECTION("app.fxCompass");
        double px = 0.0, py = 0.0, pz = 0.0;
        game_->feet(&px, &py, &pz);
        const world::LevelData& level = streamer_->level();
        bool moved = false;
        for (int i = 0; i < ticks; ++i) {
            moved = compass_->tick(level.spawnX, level.spawnZ, px, pz, game_->yaw()) || moved;
        }
        if (moved) {
            // **Four consumers, because the tile is read four ways**: a compass
            // lying on the ground or held in the hand is a sprite the GPU
            // samples out of the uploaded sheet, and the hotbar, the inventory
            // and the palette rasterise their icons on the CPU out of their own
            // copies. None of them reads another's.
            renderer_->setItemsTile(compassTile_, compass_->texels());
            hud_->setAnimatedItemsTile(compassTile_, compass_->texels());
            container_->setAnimatedItemsTile(compassTile_, compass_->texels());
            if (creative_ != nullptr) {
                creative_->setAnimatedItemsTile(compassTile_, compass_->texels());
            }
        }
    }

    if (mode_ == Mode::Loading && net_ != nullptr && (pad.trigger & PAD_BUTTON_PLUS) != 0) {
        // **A way out of a download that is going nowhere.** There is no pause
        // menu here -- the world is not up yet -- so this is the only button
        // this screen reads, and 3DAlpha's progress screen says so too.
        closeWorld();
        mode_ = Mode::Menu;
        return;
    }
    if (mode_ == Mode::Loading && net_ != nullptr) {
        // **a1.1.2's Downloading Terrain screen, which waits for a position
        // and not for terrain**: a method of another original class is what closes it. Until then the
        // screen says which stage the session reached and how much has arrived,
        // because a download that does not finish is the one failure whose
        // cause is invisible from the outside -- "connecting" with nothing in
        // is a network or an address, "playing" with bytes but no columns is
        // the server, and columns climbing is simply a slow link.
        char line[96];
        std::snprintf(line, sizeof(line), "%s -- %lu KB, %d chunks", net_->stage(),
                      (unsigned long)(net_->bytesIn() / 1024), net_->columns());
        menu_->setLoading("Downloading terrain", line, -1);
        // **And then the ground under them**, because a player dropped into a
        // column that has not arrived falls through the world for as long as
        // it takes. Bounded: past `kGroundGraceFrames` the world is entered
        // anyway, since a server that will not send that one column is a
        // failure the disconnect screen cannot describe and standing in the
        // air at least says something.
        const tick::TickWorld* ground = streamer_->worldTick();
        const bool standing =
            ground != nullptr
            && ground->chunkResident(chunkOf(game_->body().x), chunkOf(game_->body().z));
        placedFrames_ = net_->placed() ? placedFrames_ + 1 : 0;
        if (++loadingFrames_ > 30 && net_->placed()
            && (standing || placedFrames_ > kGroundGraceFrames) && !soundsLoading()) {
            mode_ = Mode::Playing;
        }
    } else if (mode_ == Mode::Loading) {
        const int side = 2 * meshDistance() + 1;
        const int percent = streamer_->stats().columnsResident * 100 / (side * side);
        menu_->setLoading("Loading level", "Building terrain", percent > 100 ? 100 : percent);
        // At least a few frames of the screen, so it is seen rather than
        // flashed, and then as soon as the player is standing somewhere.
        if (++loadingFrames_ > 30 && game_->ready() && !soundsLoading()) {
            mode_ = Mode::Playing;
        }
    }
    if (mode_ == Mode::Playing && game_->dead()) {
        // A dead player has no inventory to arrange, and the screen would
        // otherwise still be drawn under the game-over menu with nothing
        // feeding it input.
        closeInventory();
        closeCreative();
        closeSignEditor();
    }
    if (mode_ == Mode::Playing && game_->dead()
        && game_->vitals().deathTime >= entity::kPlayerDeathTicks) {
        mode_ = Mode::Dead;
        menu_->setScore(game_->score());
        menu_->open(Menu::Screen::GameOver);
    }

    const tick::TickWorld* tick = streamer_->worldTick();
    renderer_->setWorldTime(tick != nullptr ? tick->time() : streamer_->level().time, partial_,
                            game_->fogMedium(), game_->fogBrightness(partial_));
    const play::Camera camera = game_->viewCamera(partial_);
    // Where the ears are: a1.1.2 sets this from the render view entity every
    // frame, and `playSoundAt` is attenuated against it.
    sound_->setListener(camera.x, camera.y, camera.z);
    sound_->setListenerYaw(camera.yaw);
    renderer_->setCamera(camera, tvAspect_);
    const i32 cx = chunkOf(camera.x), cz = chunkOf(camera.z);
    int sectionY = int(std::floor(camera.y / 16.0));
    // Not clamped here: `buildVisibleSet` clamps for its start and, when the
    // camera is outside the world's height, uses the raw value to seed every
    // column instead of dying in the one section nearest the eye.
    // **The eye is what turns the horizon culler on.** Without it
    // `buildVisibleSet` falls back to the frustum and the air-connectivity
    // masks, and over open ground the masks reach every section behind a hill
    // through the sky above it. Measured from the camera chunk's corner on x
    // and z and in absolute blocks on y, which is the frustum's own space.
    const Vec3 eye{float(camera.x - double(cx) * 16.0), float(camera.y),
                   float(camera.z - double(cz) * 16.0)};
    chunks_->beginFrame(frame_, renderer_->frustum(), cx, sectionY, cz, &eye);
    render::WorldStreamer::Budget budget;
    budget.columnsPerFrame = 4;
    budget.generatedPerFrame = 2;
    budget.meshesPerFrame = 16;
    // **While playing, meshing also stops after 4 ms**, so a burst of new ground
    // is spread over frames instead of making one of them long. Loading still
    // takes the whole count: nobody is watching a frame there.
    if (mode_ == Mode::Playing) {
        budget.meshNanos = 4000000;
        budget.clockNanos = &monotonicNanos;
    }
    streamer_->update(*chunks_, cx, cz, budget);
    // **A guest's fog ends where the ground it has been sent does.** The host
    // sends nearest-first at the pace its link allows, so the fog follows the
    // largest complete ring instead of the render distance setting: it opens up
    // as columns arrive and closes in if the player outruns them. A ring's
    // meshes need the ring beyond it, hence one less -- unless that is as far as
    // the server sends at all. Eased, because the ring grows in whole chunks.
    if (streamer_->remote()) {
        const int limit = std::min(meshDistance(), streamer_->serverViewRadius());
        const int complete = streamer_->completeRadius(limit);
        const float target = complete >= limit ? float(limit) : float(std::max(complete - 1, 2));
        if (fogChunks_ <= 0.0f) {
            fogChunks_ = target;  // a world just opened: no fade from nothing
        } else {
            const float rate = target > fogChunks_ ? 1.5f : 4.0f;  // chunks/s per chunk of gap
            fogChunks_ += (target - fogChunks_) * std::min(1.0f, dt * rate);
        }
        renderer_->setFogChunks(fogChunks_);
    } else if (fogChunks_ != 0.0f) {
        fogChunks_ = 0.0f;
        renderer_->setFogChunks(0.0f);
    }
    // **The Autosave option's timer, which nothing here ever ticked.** The
    // interval was set at world open and the menu row changed it, but without
    // this call every edit of a session waited for Exit World, which is the
    // long "Saving the world" freeze. The streamer queues the writes for the
    // I/O thread; a no-op when the timer is off or the world is a remote one.
    {
        MC_SECTION("app.tickSaves");
        streamer_->tickSaves(nowMillis());
    }

    // What the hands are on: the box around the aimed block and the cracks of
    // the one being dug, both from the tick world.
    const entity::RayHit& aim = game_->outlineAim();
    // **An entity under the crosshair takes the block's place**, so there is no
    // box: `objectMouseOver` is the entity, and `RenderGlobal.drawSelectionBox`
    // only ever runs for a `TILE`. See `Game::entityAimed`.
    if (tick != nullptr && aim.hit && !game_->entityAimed() && mode_ == Mode::Playing) {
        const AABB box = block::selectionBox(tick->blockAt(aim.x, aim.y, aim.z),
                                             tick->dataAt(aim.x, aim.y, aim.z))
                             .offset(double(aim.x), double(aim.y), double(aim.z));
        renderer_->setSelection(&box);
    } else {
        renderer_->setSelection(nullptr);
    }
    const item::BlockBreaker& breaker = game_->breaker();
    const int crack = breaker.crackStage(partial_);
    if (tick != nullptr && crack >= 0) {
        renderer_->setBreak(tick->blockAt(breaker.x(), breaker.y(), breaker.z()),
                            tick->dataAt(breaker.x(), breaker.y(), breaker.z()), crack,
                            breaker.x(), breaker.y(), breaker.z());
    } else {
        renderer_->setBreak(block::BlockId(0), 0, -1, 0, 0, 0);
    }
    // **Everything alive in the world**, relative to the eye the camera is at
    // this frame: the animals, the pictures, the boats, the flames and the
    // dropped items, plus the other people when a session is up. See
    // `EntityScene` and Renderer::prepareEntities.
    game_->syncSelfBody(partial_);
    renderer_->setScene(game_->scene(), camera.x, camera.y, camera.z, camera.yaw, partial_,
                         camera.pitch);
    // **What is in the hand**, lit at the cell the player is standing in --
    // `glColor4f(brightness, brightness, brightness, 1)`, which this pass
    // expresses as a lightmap coordinate like everything else in the world.
    if (game_->spectating() || game_->thirdPerson()) {
        // **Not an empty hand -- no hand.** An empty one draws the player's own
        // arm, which is exactly what a camera with no body should not have.
        renderer_->clearHeldItem();
    } else {
        u8 handLight = 0;
        if (tick != nullptr) {
            double hx = 0.0, hy = 0.0, hz = 0.0;
            game_->feet(&hx, &hy, &hz);
            const i32 bx = MathHelper::floorDouble(hx);
            const int by = int(MathHelper::floorDouble(hy));
            const i32 bz = MathHelper::floorDouble(hz);
            handLight = u8((tick->skyLightAt(bx, by, bz) << 4) | tick->blockLightAt(bx, by, bz));
        }
        const render::HeldItemState& hand = game_->hand();
        renderer_->setHeldItem(hand.item(), hand.equippedProgress(partial_),
                               hand.swingProgress(partial_), handLight);
    }
    // **The flames over the view** while the fire counter runs -- `ItemRenderer`'s method
    // asks nothing else. Spectator has no body to be alight.
    renderer_->setBurning(!game_->spectating() && !game_->thirdPerson()
                          && game_->vitals().fire > 0);
    // **The block over the view** while the eye is inside an opaque one.
    renderer_->setInsideBlock(game_->spectating() ? -1 : game_->insideBlockTile());
    // **The water over the view** while the head is under -- the same question
    // the fog above just asked. Spectator has no head to put under, as it has
    // no body to set alight either.
    {
        const bool underwater = !game_->spectating() && game_->eyeInWater();
        const u8 waterLight = underwater ? game_->waterOverlayLight() : 0xFF;
        renderer_->setUnderwater(underwater, camera.yaw, camera.pitch, waterLight);
    }
    renderer_->prepareFrame();
}

Renderer::Display App::display() const
{
    Renderer::Display d;
    d.width = tvWidth_;
    d.height = tvHeight_;
    // **The "TV resolution" row.** An exact line count at or under the window's
    // own: docked at 1080p a player may ask for 720, and the world is drawn there
    // and scaled up while the GUI stays sharp.
    const int chosen = gfx::docked() ? settings_.tvRenderHeight : settings_.handheldRenderHeight;
    d.renderHeight = settings::isTvRenderHeight(chosen) ? chosen : 0;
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
    tvAspect_ = float(tvWidth_) / float(tvHeight_);
    hud_->setIconScale(GuiDraw::scaleFor(tvWidth_, tvHeight_, settings_.guiScale));
    if (renderer_ != nullptr) {
        renderer_->setViewportHeight(tvHeight_);
    }
    logPrintf("app: the window is now %dx%d", tvWidth_, tvHeight_);
}

// **a1.1.2's `lo`**: `RenderPlayer` at (51, 75) of the window, thirty pixels to
// the block, inside the 52 x 70 black square `inventory.png` leaves for it --
// (26, 8) of the window, read off the art. Drawn after the screen's GUI list, so
// it is clipped to that square rather than trusted to stay in it.
void App::drawInventoryPlayer()
{
    constexpr int kFootX = 51;
    constexpr int kFootY = 75;
    constexpr int kBoxX = 26;
    constexpr int kBoxY = 8;
    constexpr int kBoxW = 52;
    constexpr int kBoxH = 70;
    constexpr float kPixelsPerBlock = 30.0f;

    if (container_ == nullptr || !container_->isOpen() || menu_ == nullptr || !renderer_
        || !renderer_->hasEntitySheet()
        || container_->session().kind() != item::ScreenKind::Inventory) {
        return;
    }
    int originX = 0, originY = 0;
    containerOrigin(&originX, &originY);

    int pageX = 0, pageY = 0;
    texture::skinOrigin(texture::EntitySkin::Player, &pageX, &pageY);
    MenuPreview::PlayerPose pose;
    pose.ageTicks = float(tickCount_) + partial_;
    // **`lo`'s mouse-follow, with the pointer, the last touch or the selected slot as the mouse**: the offset
    // from (51, 25) -- the head -- goes through `atan(d / 40)`, and the body
    // turns 20 degrees of it towards the pointer while the head tips 20 degrees
    // of the vertical. (The window's own placement above is `lo`'s too.)
    int slotX = 0, slotY = 0;
    if (container_->lookTarget(&slotX, &slotY)) {
        constexpr float kToRadians = 3.14159265f / 180.0f;
        const float dx = float(slotX - kFootX);
        const float dy = float(slotY - (kFootY - 50));
        // The jar sets `renderYawOffset = atan(f/40)*20`, `rotationYaw = atan(f/40)*40` and
        // `rotationPitch = -atan(g/40)*20`, so the head turns 20 degrees more than the body (it
        // is `rotationYaw - renderYawOffset`, in the model's own -Y sense), and the whole figure is
        // tipped `-atan(g/40)*20` degrees about the feet's X axis before it is drawn.
        const float turn = std::atan(dx / 40.0f) * 20.0f;
        const float lean = std::atan(dy / 40.0f) * 20.0f;
        pose.bodyYaw = turn * kToRadians;
        pose.headYaw = -turn;
        pose.headPitch = lean;
        pose.tilt = lean * kToRadians;
    }
    // **What the player is wearing**, helmet first: `armorInventory[3 - slot]`.
    if (game_ != nullptr) {
        const item::Inventory& worn = game_->inventory();
        for (int slot = 0; slot < 4; ++slot) {
            const item::ItemStack& piece = worn.armour[3 - slot];
            pose.armour[slot] = piece.empty() ? -1 : render::armourMaterialOf(piece.id);
        }
    }
    PreviewView view;
    view.width = list_.width;
    view.height = list_.height;
    view.scale = list_.scale;
    view.originX = list_.originX;
    view.originY = list_.originY;
    view.deviceWidth = list_.deviceWidth;
    view.deviceHeight = list_.deviceHeight;
    menu_->drawPlayer(view, renderer_->entityTexture(),
                      renderer_->armourTexture(), pageX, pageY,
                      float(originX + kFootX), float(originY + kFootY), kPixelsPerBlock,
                      originX + kBoxX, originY + kBoxY, kBoxW, kBoxH, pose);
}

void App::runDebugCommand(u32 trigger)
{
    const DebugCommand command = menu_->takeDebugCommand();
    if (command.kind == DebugCommand::Kind::None) {
        return;
    }
    bool done = false;
    if (game_ != nullptr) {
        switch (command.kind) {
        case DebugCommand::Kind::SpawnMob:
            done = game_->debugSpawnMob(command.mob);
            break;
        case DebugCommand::Kind::Teleport:
            done = game_->debugTeleport(command.x, command.y, command.z);
            break;
        case DebugCommand::Kind::SetTime:
            done = game_->debugSetTimeOfDay(command.timeOfDay);
            break;
        case DebugCommand::Kind::None:
            break;
        }
    }
    if (!done) {
        menu_->setMessage(game_ != nullptr && game_->remote()
                              ? "Not in a world played through a server."
                              : "That did not work here.");
        return;
    }
    mode_ = Mode::Playing;
    // The press that chose the row is the menu's, not the game's.
    triggerTaken_ |= trigger;
}

void App::buildDebugRows(GuiDraw::List* list, int top)
{
    constexpr u32 kWhite = 0xFFFFFFFFu;
    char line[96];
    int y = top;
    const auto row = [&]() {
        gui_->text(list, 2, y, line, kWhite);
        y += kDebugRowPitch;
    };

    if (debugOptions_.coordinates) {
        const play::Camera c = game_->camera(partial_);
        std::snprintf(line, sizeof(line), "XYZ: %.2f / %.2f / %.2f", c.x, c.y, c.z);
        row();
    }
    if (debugOptions_.entities) {
        const play::EntityStats live = game_->entityStats();
        std::snprintf(line, sizeof(line),
                      "Entities: %d (%d animals, %d monsters, %d drops, %d vehicles) +%d particles",
                      live.animals + live.monsters + live.drops + live.vehicles, live.animals,
                      live.monsters, live.drops, live.vehicles, live.particles);
        row();
    }
    if (debugOptions_.performance) {
        debugStats_.update(monotonicNanos());
        const DebugStats::Snapshot& s = debugStats_.snapshot();
        if (s.fps >= 0.0f) {
            std::snprintf(line, sizeof(line), "FPS: %.1f", double(s.fps));
        } else {
            std::snprintf(line, sizeof(line), "FPS: ...");
        }
        row();
        for (int core = 0; core < DebugStats::kCores; ++core) {
            if (s.cpu[core] >= 0) {
                std::snprintf(line, sizeof(line), "CPU %d: %d%%", core, s.cpu[core]);
            } else {
                std::snprintf(line, sizeof(line), "CPU %d: n/a", core);
            }
            row();
        }
        if (s.ramTotal != 0) {
            std::snprintf(line, sizeof(line), "RAM (heap): %u / %u MB (%u%%)",
                          unsigned(s.ramUsed >> 20), unsigned(s.ramTotal >> 20),
                          unsigned(u64(s.ramUsed) * 100 / s.ramTotal));
        } else {
            std::snprintf(line, sizeof(line), "RAM: n/a");
        }
        row();
        // **The pools the heap is shared out into**, each against its cap.
        constexpr double kMb = 1.0 / (1024.0 * 1024.0);
        if (chunks_ != nullptr) {
            const render::VboPool::Stats& pool = chunks_->pool().stats();
            std::snprintf(line, sizeof(line),
                          "  Meshes: %.1f used, %.1f held / %.1f MB budget (%d sections)",
                          double(pool.resident) * kMb, double(pool.reserved) * kMb,
                          double(livePlan_.meshBudgetBytes) * kMb, pool.residents);
            row();
            // **What the visibility walk did this frame**: how many sections it
            // reached, how many the frustum and the horizon turned away, and
            // how many were drawn. A hill that costs core 0 should show up as
            // `drawn` jumping while `horizon` stays at zero.
            const render::ChunkRenderer::FrameStats& walk = chunks_->frameStats();
            std::snprintf(line, sizeof(line),
                          "  Walk: %d reached, %d frustum, %d horizon, %d drawn",
                          walk.sectionsVisited, walk.rejectedByFrustum, walk.rejectedByHorizon,
                          walk.drawn);
            row();
        }
        if (streamer_ != nullptr) {
            const render::WorldStreamer::Stats& st = streamer_->stats();
            std::snprintf(line, sizeof(line), "  Columns: %.1f / %.1f MB (%d resident)",
                          double(st.blockBytes) * kMb, double(livePlan_.columnBudgetBytes) * kMb,
                          st.columnsResident);
            row();
            std::snprintf(line, sizeof(line),
                          "  Chunk cache: clean %.1f / %.1f MB, dirty %.1f / %.1f MB",
                          double(st.io.cleanBytes) * kMb, double(livePlan_.cleanCacheBytes) * kMb,
                          double(st.io.dirtyBytes) * kMb, double(st.io.dirtyCapBytes) * kMb);
            row();
        }
        if (s.gpu >= 0) {
            std::snprintf(line, sizeof(line), "GPU: %d%%", s.gpu);
        } else {
            std::snprintf(line, sizeof(line), "GPU: n/a");
        }
        row();
    }
}

void App::draw()
{
    perf_.stage(FrameProfiler::Stage::Build);
    const bool worldShown = game_ != nullptr && mode_ != Mode::Loading;
    // **A container window is a1.1.2's own centred window over the darkened
    // world**, and so is the palette; the two are never up together -- every
    // opener shuts the other.
    const bool screenShown = worldShown && container_ != nullptr && container_->isOpen();
    const bool paletteShown = worldShown && creative_ != nullptr && creative_->isOpen();
    // The sign editor: over the world, undarkened, as the console editions
    // draw it.
    const bool signShown = worldShown && signEditor_.isOpen();
    // **The window replaces the overlay rather than sitting over it**: its last
    // nine slots are the hand, so drawing both would be two views of one
    // hotbar, one of them stale as soon as a stack moved.
    const bool hudShown = worldShown && !screenShown && !paletteShown && !signShown
                          && worldSettings_.gamemode != settings::Gamemode::Spectator;

    // **The debug rows and the version line are not the overlay's**: a spectator has no
    // hotbar or hearts, and still wants them.
    const bool debugShown = worldShown && !screenShown && !paletteShown && !signShown;

    // The sampler lives exactly as long as its row is on screen: off in the
    // menus and with no world, so nothing of it runs for anyone not debugging.
    debugStats_.setPerformance(debugShown && debugOptions_.performance);

    HudState hudState;
    if (hudShown) {
        // Survival's rows, and Survival's alone -- see `HudState::showVitals`.
        // The three fields below are still filled in, because a mode switched
        // from the pause menu must not have to wait a frame for them.
        hudState.showVitals = worldSettings_.gamemode == settings::Gamemode::Survival;
        const entity::PlayerVitals& vitals = game_->vitals();
        hudState.health = vitals.health;
        hudState.prevHealth = vitals.prevHealth;
        hudState.hurtResistant = vitals.hurtResistant;
        hudState.armour = entity::armourValue(game_->inventory());
        hudState.air = vitals.air;
        hudState.eyeInWater = game_->eyeInWater();
        hudState.ticks = u32(tickCount_);
        hudState.partial = partial_;
        hudState.record = &game_->recordMessage();
        hudState.showCrosshair = !game_->thirdPerson();
        if (settings_.vignette) {
            // `GuiIngame`'s method: 1 - brightness, clamped, eased per frame.
            const float target = std::min(1.0f, std::max(0.0f, 1.0f - game_->eyeBrightness()));
            vignetteLevel_ = float(double(vignetteLevel_) + double(target - vignetteLevel_) * 0.01);
            hudState.vignette = vignetteLevel_;
        }
        hudState.inventory = &game_->inventory();
        hudState.inventorySerial = game_->inventorySerial();
        hud_->update(hudState);
    }

    gui_->begin();
    // **The border is the player's call**: a television crops, and a handheld
    // does not -- the row defaults to off.
    gui_->open(&list_, tvWidth_, tvHeight_, settings_.tvBorder, settings_.guiScale);
    GuiDraw::List* list = &list_;
    if (hudShown) {
        hud_->build(*gui_, list, hudState);
    }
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
    // **The chat is drawn wherever the overlay is**, and while a container
    // screen is up too: a message that arrives while the player is in their
    // inventory is the one they most need to see.
    if (worldShown) {
        drawChat(*gui_, list, chat_);
    }
    if (screenShown) {
        // **The page replaces the overlay rather than sitting over it**: its
        // last nine slots are the hand, so drawing both would be two views of
        // one hotbar. Over the world it takes a1.1.2's darkening.
        int originX = 0, originY = 0;
        containerOrigin(&originX, &originY);
        container_->build(*gui_, list, *sheets_, game_->inventory(), true, originX, originY);
        gui_->open(&cursorList_, tvWidth_, tvHeight_, settings_.tvBorder, settings_.guiScale);
        container_->buildCursor(*gui_, &cursorList_, originX, originY);
    }
    if (paletteShown) {
        // The same place and the same darkening, for the same reason: its bottom
        // row is the hand, so the overlay would be a second view of the one
        // hotbar.
        int originX = 0, originY = 0;
        creativeOrigin(&originX, &originY);
        creative_->build(*gui_, list, *sheets_, game_->inventory(), game_->inventorySerial(),
                         true, originX, originY);
    }
    if (signShown) {
        drawSignEditor(list);
    }
    if (mode_ != Mode::Playing) {
        // The rows alone: the explanation panel and the preview picture were the
        // Wii U's second screen, and there is no second screen.
        menu_->build(*gui_, list, *sheets_, worldShown, false);
    }
    // **The mouse's arrow, over everything**, where its click lands. The
    // windows draw their own pointer, which the mouse moves.
    if (mouseClicksAsTouch()) {
        drawMouseCursor(*gui_, list, (mouseX_ - list_.originX) / list_.scale,
                        (mouseY_ - list_.originY) / list_.scale);
    }
    gui_->end();

    renderer_->resetFrameStats();
    perf_.stage(FrameProfiler::Stage::Draw);
    if (worldShown) {
        renderer_->drawWorld(*chunks_, display());
    } else {
        gfx::bindWindow();
        gfx::clear(0.0f, 0.0f, 0.0f, 1.0f);
    }
    gui_->draw(list_);
    if (screenShown) {
        drawInventoryPlayer();
        gui_->draw(cursorList_);
    }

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
    stopNetwork();
    logPrintf("exit: audio");
    if (game_ != nullptr) {
        game_.reset();
    }
    sound_.reset();
    audioBackend_.reset();
    logPrintf("exit: screens");
    menu_.reset();
    keyboard_.reset();
    creative_.reset();
    container_.reset();
    hud_.reset();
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
            if (game_ != nullptr) {
                const play::Camera c = game_->camera(partial_);
                logPrintf("frame %u: mode %d, world %dx%d, %d sections in %d draws, "
                          "%u quads, %d columns, eye %.2f %.2f %.2f, health %d",
                          unsigned(frame_), int(mode_), stats.worldWidth, stats.worldHeight,
                          stats.sections, stats.drawCalls, unsigned(stats.quads),
                          streamer_->stats().columnsResident, c.x, c.y, c.z,
                          int(game_->vitals().health));
                // **What is alive, beside what was drawn of it.** The two
                // together are the one thing a report of "there are no animals"
                // can be told apart by: a spawn count climbing with no vertices
                // is a sheet that did not load, and no spawn count at all is the
                // spawner. See `EntityStats`, which exists for that reason.
                const play::EntityStats live = game_->entityStats();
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
