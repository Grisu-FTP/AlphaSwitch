#include "platform/switch/menu_preview.hpp"

#include "core/entity/player_body.hpp"
#include "core/mesh/mesher.hpp"
#include "core/preview/pack_scene.hpp"
#include "core/preview/preview_window.hpp"
#include "core/render/player_model.hpp"
#include "core/texture/entity_skins.hpp"
#include "core/world/daylight.hpp"
#include "core/world/world_peek.hpp"

#include "platform/switch/log.hpp"
#include "platform/switch/shader_sources.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace mc::nx {

namespace {

// **The 3DS's screen, as a unit.** Every measurement below is the one 3DAlpha
// chose for a 320 x 240 bottom screen; the draw scales the vertical ones by the
// list's height over this and centres the horizontal ones in its width, so the
// GamePad's 427 x 240 is the same picture with the camera seeing further to the
// sides. See the header.
constexpr float kBaseHeight = 240.0f;

constexpr u8 kKindSkin = 1;
constexpr u8 kKindPack = 2;
constexpr u8 kKindWorld = 3;

// Rows either side of the cursor kept ready. 3DAlpha's, and they are about how
// fast a cursor moves rather than how much memory there is: a skin is 8 KB of
// sheet, a pack is a zip inflate, a world is up to 576 chunk reads.
constexpr int kSkinRadius = 8;
constexpr int kPackRadius = 2;
constexpr int kWorldRadius = 2;

// How many 1.8 MB diorama grids the worker keeps. The 3DS measured this against
// its remaining heap every time; a console with a gigabyte does not have to.
constexpr usize kGridLimit = 12;

// What one frame may copy into GPU memory from finished work. An atlas is a
// quarter of a megabyte, a tile buffer usually under a tenth of one.
constexpr usize kUploadBytesPerFrame = 2u << 20;

// The row of skins: how far apart the characters stand, how big they are, and
// how many either side of the selected one are drawn. One more each way than
// the 3DS drew, because the camera is a third wider here and three would leave
// the ends of the row empty.
constexpr float kSkinSpacing = 64.0f;
constexpr float kSkinPixelsPerBlock = 44.0f;
constexpr float kSkinFeetY = 170.0f;
constexpr int kSkinsDrawn = 4;

// The selected character starts from the flat pose and walks into its stride
// over this long, which is what makes the swap from the flat picture seamless.
constexpr float kStrideSeconds = 0.35f;
constexpr float kSpinRadiansPerSecond = 1.0f;

// **How far a walking player's legs swing, derived rather than picked.** On the
// ground a1.1.2 adds `kGroundAcceleration` to the velocity and multiplies by
// `kGroundFrictionBase` every tick, so the step a tick settles at a / (1 - f);
// `limbYaw` chases four times the step, capped at one (mob.cpp, out of the jar),
// and `limbSwing` gains `limbYaw` a tick at twenty ticks a second.
constexpr float kWalkLimbYaw =
    4.0f * entity::kGroundAcceleration / (1.0f - entity::kGroundFrictionBase);
constexpr float kTicksPerSecond = 20.0f;

constexpr float kDioramaRadiansPerSecond = 0.35f;
constexpr float kDioramaPitch = 0.5236f;  // 30 degrees
// Close enough that the table's top fills a 3DS bottom screen's width when it is
// turned corner on, with its top high on the screen and the cube's sides running
// off the bottom edge: the ground is what is worth looking at, not the slab.
constexpr float kDioramaPixelsPerBlock = 0.55f;
constexpr float kDioramaTopCentreY = 100.0f;
// Covers the top's corners (272 blocks out) and the cube reaching 384 down.
constexpr float kDioramaDepthRadius = 450.0f;

constexpr float kPackYaw = 0.6f;
constexpr float kPackPitch = 0.5236f;
constexpr float kPackPixelsPerBlock = 22.0f;
constexpr float kPackCentreY = 118.0f;

// a1.1.2's glAlphaFunc(GL_GREATER, 0.1): leaves and glass are cut-outs here as
// they are in the world.
constexpr float kAlphaRef = 0.1f;

// **a1.1.2's `RenderHelper.enableStandardItemLighting`**, which the inventory's
// player is drawn under: 0.4 ambient plus two 0.6 diffuse lights, in eye space
// (x right, y up, z towards the viewer). Without it every face is full white and
// the figure reads far brighter than the original's.
void shadeModelFaces(mesh::DetailVertex* vertices, int count, float yaw, float pitch = 0.0f)
{
    constexpr float kAmbient = 0.4f;
    constexpr float kDiffuse = 0.6f;
    // (0.2, 1, -0.7) and (-0.2, 1, 0.5), normalised.
    constexpr float kLight0[3] = {0.2f / 1.2288f, 1.0f / 1.2288f, -0.7f / 1.2288f};
    constexpr float kLight1[3] = {-0.2f / 1.1224f, 1.0f / 1.1224f, 0.5f / 1.1224f};
    const float cy = std::cos(yaw);
    const float sy = std::sin(yaw);
    const float cp = std::cos(pitch);
    const float sp = std::sin(pitch);

    // Parts are 24 vertices of six quads. A quad's outward side is the one that
    // faces away from its part's centre, which spares knowing the winding.
    for (int part = 0; part + render::kBoxVertices <= count; part += render::kBoxVertices) {
        mesh::DetailVertex* p = vertices + part;
        float centre[3] = {0.0f, 0.0f, 0.0f};
        for (int i = 0; i < render::kBoxVertices; ++i) {
            centre[0] += float(p[i].x);
            centre[1] += float(p[i].y);
            centre[2] += float(p[i].z);
        }
        for (float& c : centre) {
            c /= float(render::kBoxVertices);
        }
        for (int q = 0; q < render::kBoxVertices; q += 4) {
            const mesh::DetailVertex* a = p + q;
            const float e1[3] = {float(a[1].x - a[0].x), float(a[1].y - a[0].y),
                                 float(a[1].z - a[0].z)};
            const float e2[3] = {float(a[3].x - a[0].x), float(a[3].y - a[0].y),
                                 float(a[3].z - a[0].z)};
            float n[3] = {e1[1] * e2[2] - e1[2] * e2[1], e1[2] * e2[0] - e1[0] * e2[2],
                          e1[0] * e2[1] - e1[1] * e2[0]};
            const float length = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
            if (length <= 0.0f) {
                continue;
            }
            float outward = 0.0f;
            for (int i = 0; i < 3; ++i) {
                n[i] /= length;
            }
            outward += n[0] * (float(a[0].x) - centre[0]) + n[1] * (float(a[0].y) - centre[1])
                       + n[2] * (float(a[0].z) - centre[2]);
            if (outward < 0.0f) {
                for (float& c : n) {
                    c = -c;
                }
            }
            // Model space (y up) into eye space: the view turns by `yaw`.
            const float turned[3] = {n[0] * cy + n[2] * sy, n[1], -n[0] * sy + n[2] * cy};
            // ... and then tipped about X by `pitch`, which the lights do not follow.
            const float eye[3] = {turned[0], turned[1] * cp - turned[2] * sp,
                                  turned[1] * sp + turned[2] * cp};
            const auto lit = [&](const float* l) {
                return std::max(0.0f, eye[0] * l[0] + eye[1] * l[1] + eye[2] * l[2]);
            };
            const float shade =
                std::min(1.0f, kAmbient + kDiffuse * lit(kLight0) + kDiffuse * lit(kLight1));
            const u8 value = u8(shade * 255.0f + 0.5f);
            for (int i = 0; i < 4; ++i) {
                vertices[part + q + i].r = value;
                vertices[part + q + i].g = value;
                vertices[part + q + i].b = value;
            }
        }
    }
}

// The memory every preview vertex buffer lives in: ordinary memory with a GL
// buffer made on first flush, the pool's own allocator.
GlBlockAllocator gBuffers;

void* bufferAlloc(usize bytes)
{
    return gBuffers.allocate(bytes, render::VboTier::Linear);
}

void bufferFree(void* block)
{
    gBuffers.release(block, 0, render::VboTier::Linear);
}

// What both of the diorama read's callbacks travel on: `ask` is whether the
// cursor still wants this world, `MenuPreview::postReadyTile` is the tile
// hand-over, and one context serves both.
struct TileReady {
    preview::PreviewWorker* worker;
    const preview::PreviewJob* job;
    MenuPreview* self;
    const preview::DioramaGrid* grid;
    const preview::DioramaColours* colours;
    u32 revision;

    static bool ask(void* context)
    {
        const TileReady& ready = *static_cast<const TileReady*>(context);
        return ready.worker->stillWanted(*ready.job);
    }
};

}  // namespace

// ---------------------------------------------------------------------------
// Set-up
// ---------------------------------------------------------------------------

bool MenuPreview::init()
{
    shutdown();

    if (!buildProgram(&program_, shaders::kDetailVert, shaders::kDetailFrag, "preview")) {
        logPrintf("preview: detail shader did not load");
        return false;
    }
    // Both set before the next failure can happen, so `shutdown` frees the
    // program whatever goes wrong under it.
    loaded_ = true;
    ready_ = true;

    uViewProj_ = uniformOf(program_, "uViewProj");
    uOrigin_ = uniformOf(program_, "uOrigin");
    uFog_ = uniformOf(program_, "uFog");
    uFogColour_ = uniformOf(program_, "uFogColour");
    uAlphaRef_ = uniformOf(program_, "uAlphaRef");
    sAtlas_ = 0;
    sLightmap_ = 1;
    if (uViewProj_ < 0 || uOrigin_ < 0) {
        logPrintf("preview: detail shader has no view-projection uniform");
        shutdown();
        return false;
    }

    // One white texel, which is what the diorama's coloured stream samples: its
    // colour is in the vertex.
    // The skin sheet is 4 x 8 pages of 64 x 32, which is 256 x 256 -- the same
    // shape the entity sheet has, for the same reason.
    if (!white_.create(8, 8) || !lightmap_.create(16, 16)
        || !skinSheet_.create(4 * texture::kSkinPageWidth, 8 * texture::kSkinPageHeight)) {
        logPrintf("preview: out of memory for the sheets");
        shutdown();
        return false;
    }
    for (int y = 0; y < 8; ++y) {
        std::memset(white_.row(y), 0xFF, 8 * 4);
    }
    white_.flush();

    // **Noon, written once.** The diorama is never at night and the skins and
    // the pack scene are drawn at full brightness, so nothing here ever moves
    // the lightmap the way `Renderer::setWorldTime` does.
    for (int sky = 0; sky < 16; ++sky) {
        u8* row = lightmap_.row(sky);
        for (int block = 0; block < 16; ++block) {
            const int level = world::effectiveLightLevel(sky, block, 0);
            const u8 v = u8(world::lightBrightness(level) * 255.0f + 0.5f);
            row[block * 4 + 0] = v;
            row[block * 4 + 1] = v;
            row[block * 4 + 2] = v;
            row[block * 4 + 3] = 255;
        }
    }
    lightmap_.flush();

    // The characters on the Skins screen, rebuilt every frame: one model each,
    // and **two buffers**, because at most one frame is in flight and the one
    // the GPU may still be reading must not be the one being written. See
    // `Scratch` in renderer.hpp, which is the same bargain.
    const usize playerBytes = usize(2 * kSkinsDrawn + 1) * usize(render::kPlayerPreviewVertices)
                              * sizeof(mesh::DetailVertex) * 2;
    playerVertices_ = bufferAlloc(playerBytes);
    if (playerVertices_ == nullptr) {
        logPrintf("preview: out of memory for the skin models");
        shutdown();
        return false;
    }

    // The pack scene, once for the life of the menu.
    mesh::MeshBuilder builder;
    preview::buildPackScene(&builder);
    sceneCount_ = u32(builder.detailVertexCount());
    const usize sceneBytes = usize(sceneCount_) * sizeof(mesh::DetailVertex);
    sceneVertices_ = bufferAlloc(sceneBytes);
    if (sceneVertices_ == nullptr) {
        logPrintf("preview: out of memory for the pack scene");
        shutdown();
        return false;
    }
    std::memcpy(sceneVertices_, builder.detailVertices(), sceneBytes);
    flushPooled(sceneVertices_, 0, sceneBytes);

    // The table with no world on it: the slab's top and its four sides. Its
    // tiles do not depend on the pack's colours, only on the block table.
    preview::DioramaColours tiles;
    texture::AtlasImage none;
    preview::buildDioramaColours(none, &tiles);
    preview::DioramaGrid empty;
    empty.reset(0, 0);
    for (int t = 0; t < preview::kDioramaTiles * preview::kDioramaTiles; ++t) {
        preview::DioramaMesh mesh;
        preview::buildDioramaTile(empty, t % preview::kDioramaTiles, t / preview::kDioramaTiles,
                                  tiles, &mesh);
        TileBuffer& buffer = emptyTiles_[t];
        buffer.textured = u32(mesh.textured.size());
        for (int f = 0; f < mesh::kFaceCount; ++f) {
            buffer.run[f] = mesh.run[f];
        }
        if (!fillBuffer(&buffer, reinterpret_cast<const u8*>(mesh.textured.data()),
                        mesh.textured.size() * sizeof(mesh::DetailVertex))) {
            shutdown();
            return false;
        }
        buffer.ready = true;
    }
    preview::DioramaMesh sides;
    preview::buildDioramaSides(tiles, &sides);
    sides_.textured = u32(sides.textured.size());
    if (!fillBuffer(&sides_, reinterpret_cast<const u8*>(sides.textured.data()),
                    sides.textured.size() * sizeof(mesh::DetailVertex))) {
        shutdown();
        return false;
    }
    sides_.ready = true;

    // Not core 1: the main thread is drawing the menu this feeds.
    worker_.start(&MenuPreview::handleJob, this, WorkerRole::Generation);
    return true;
}

void MenuPreview::shutdown()
{
    // The worker first: it reads `colours_` and writes nothing the GPU sees, but
    // it must not be mid-job while the object around it goes away.
    worker_.stop();
    havePending_ = false;
    pending_ = preview::PreviewResult{};
    grids_.clear();
    gridOrder_.clear();

    if (!ready_) {
        return;
    }
    screen_ = PreviewScreen::None;

    for (PackTexture& pack : packTextures_) {
        pack.texture.destroy();
        pack.key.clear();
        pack.ready = false;
        pack.failed = false;
    }
    for (WorldMeshes& slot : worldSlots_) {
        for (TileBuffer& tile : slot.tiles) {
            freeBuffer(&tile);
        }
        slot = WorldMeshes{};
    }
    for (TileBuffer& tile : emptyTiles_) {
        freeBuffer(&tile);
    }
    freeBuffer(&sides_);
    bufferFree(sceneVertices_);
    sceneVertices_ = nullptr;
    sceneCount_ = 0;
    bufferFree(playerVertices_);
    playerVertices_ = nullptr;

    atlas_.destroy();
    atlasReady_ = false;
    skinSheet_.destroy();
    lightmap_.destroy();
    white_.destroy();
    for (SkinPage& page : skinPages_) {
        page = SkinPage{};
    }
    rows_.clear();
    cursor_ = 0;
    lastPackTexture_ = -1;
    havePack_ = false;
    packRevision_ = 0;

    if (loaded_) {
        destroyProgram(&program_);
        loaded_ = false;
    }
    ready_ = false;
}

void MenuPreview::freeBuffer(TileBuffer* buffer)
{
    bufferFree(buffer->data);
    buffer->data = nullptr;
    buffer->capacity = 0;
    buffer->coloured = 0;
    buffer->textured = 0;
    for (u32& run : buffer->run) {
        run = 0;
    }
    buffer->ready = false;
}

bool MenuPreview::fillBuffer(TileBuffer* buffer, const u8* bytes, usize size)
{
    if (size > buffer->capacity) {
        bufferFree(buffer->data);
        buffer->data = size > 0 ? bufferAlloc(size) : nullptr;
        buffer->capacity = buffer->data != nullptr ? size : 0;
        if (buffer->data == nullptr && size > 0) {
            return false;
        }
    }
    if (size > 0) {
        std::memcpy(buffer->data, bytes, size);
        flushPooled(buffer->data, 0, size);
    }
    return true;
}

void MenuPreview::setScreen(PreviewScreen screen)
{
    if (!ready_) {
        screen = PreviewScreen::None;
    }
    if (screen == screen_) {
        return;
    }
    screen_ = screen;
    // A screen that is not up wants nothing read for it.
    if (screen_ != PreviewScreen::Skins) {
        worker_.setWanted(kKindSkin, {});
    }
    if (screen_ != PreviewScreen::Packs) {
        worker_.setWanted(kKindPack, {});
    }
    if (screen_ != PreviewScreen::Worlds) {
        worker_.setWanted(kKindWorld, {});
    }
    wantedDirty_ = true;
}

void MenuPreview::setRows(std::vector<PreviewRow> rows)
{
    rows_ = std::move(rows);
    if (cursor_ >= int(rows_.size())) {
        cursor_ = rows_.empty() ? 0 : int(rows_.size()) - 1;
    }
    writeDefaultSkin();
    wantedDirty_ = true;
}

void MenuPreview::setCursor(int row)
{
    if (row == cursor_) {
        return;
    }
    cursor_ = row;
    if (screen_ == PreviewScreen::Skins) {
        // A different character starts its stride from the flat pose.
        walkSeconds_ = 0.0f;
        limbSwing_ = 0.0f;
    }
    wantedDirty_ = true;
}

void MenuPreview::setActivePack(const texture::AtlasImage& atlas, u32 revision)
{
    if (!ready_ || (havePack_ && revision == packRevision_)) {
        return;
    }
    havePack_ = true;
    packRevision_ = revision;

    if (atlas.rgba.size() == texture::kAtlasBytes) {
        if (!atlasReady_) {
            atlasReady_ = atlas_.create(texture::kAtlasEdge, texture::kAtlasEdge);
        }
        if (atlasReady_) {
            atlas_.upload(atlas.rgba.data());
        }
    }

    // The Default skin is the active pack's own page, which the entity sheet
    // already holds -- no file and no job.
    defaultSkin_.assign(usize(texture::kSkinPageWidth) * texture::kSkinPageHeight * 4, 0);
    if (atlas.entityRgba.size() == texture::kEntitySheetBytes) {
        int ox = 0;
        int oy = 0;
        texture::skinOrigin(texture::EntitySkin::Player, &ox, &oy);
        for (int y = 0; y < texture::kSkinPageHeight; ++y) {
            std::memcpy(&defaultSkin_[usize(y) * texture::kSkinPageWidth * 4],
                        &atlas.entityRgba[(usize(oy + y) * texture::kEntitySheetWidth + usize(ox))
                                          * 4],
                        usize(texture::kSkinPageWidth) * 4);
        }
    }
    writeDefaultSkin();

    auto colours = std::make_shared<preview::DioramaColours>();
    preview::buildDioramaColours(atlas, colours.get());
    {
        std::lock_guard<std::mutex> guard(coloursLock_);
        colours_ = std::move(colours);
        ++coloursRevision_;
    }
    wantedDirty_ = true;
}

void MenuPreview::setRemoteWorld(u16 id, const preview::PackedTile* tiles)
{
    setScreen(PreviewScreen::Worlds);
    if (screen_ != PreviewScreen::Worlds) {
        return;
    }
    if (!remoteShown_ || id != remoteId_) {
        remoteShown_ = true;
        remoteId_ = id;
        std::vector<PreviewRow> row(1);
        if (id != 0) {
            row[0].key = "pad:" + std::to_string(remoteConsole_) + ":" + std::to_string(int(id));
        }
        setCursor(0);
        setRows(std::move(row));
    }
    if (id == 0 || tiles == nullptr) {
        return;
    }
    const std::string& key = rows_[0].key;
    bool came = false;
    int have = 0;
    for (int t = 0; t < preview::kPanoramaTiles; ++t) {
        have += tiles[t] != nullptr ? 1 : 0;
    }
    {
        std::lock_guard<std::mutex> guard(remoteLock_);
        auto at = std::find_if(remotes_.begin(), remotes_.end(),
                               [&](const Remote& r) { return r.key == key; });
        if (at == remotes_.end()) {
            if (remotes_.size() == kRemotes) {
                remotes_.erase(remotes_.begin());
            }
            remotes_.emplace_back();
            at = remotes_.end() - 1;
            at->key = key;
        }
        if (at->have != have) {
            came = true;
            at->have = have;
            for (int t = 0; t < preview::kPanoramaTiles; ++t) {
                at->tiles[t] = tiles[t];
            }
        }
    }
    // Asked for when a tile comes, and `apply` asks again when a job ends that had
    // fewer. **And now and then besides**: a job given up because the cursor left is
    // not started again by a cursor that is back before it has stopped. Not every
    // frame, which would mesh the table over while its last one waits its turn to be
    // uploaded.
    const int slot = worldSlotFor(key, false);
    const bool lacking = slot < 0 || worldSlots_[slot].applied < have;
    if (came || !lacking) {
        remoteWait_ = 0;
    }
    if (came || (lacking && ++remoteWait_ >= kRemoteRetryFrames)) {
        remoteWait_ = 0;
        wantedDirty_ = true;
    }
}

void MenuPreview::clearRemote()
{
    if (!remoteShown_) {
        return;
    }
    // **Nothing waits for the worker here**: the next console's worlds have other
    // keys, so whatever it still says about these is about nobody's row.
    remoteShown_ = false;
    remoteId_ = 0;
    ++remoteConsole_;
    setScreen(PreviewScreen::None);
    setRows({});
    for (WorldMeshes& slot : worldSlots_) {
        for (TileBuffer& tile : slot.tiles) {
            freeBuffer(&tile);
        }
        slot = WorldMeshes{};
    }
    std::lock_guard<std::mutex> guard(remoteLock_);
    remotes_.clear();
}

void MenuPreview::quiesce(const std::string& key)
{
    worker_.quiesce(key);
}

void MenuPreview::forgetWorld(const std::string& worldPath)
{
    // **Quiesce first, and that is what makes touching `grids_` legal here.** It
    // is the worker's map everywhere else; after quiesce there is no job about
    // this world running or queued, so the main thread owns it for as long as it
    // takes to erase one entry.
    worker_.quiesce(worldPath);

    grids_.erase(worldPath);
    gridOrder_.erase(std::remove(gridOrder_.begin(), gridOrder_.end(), worldPath),
                     gridOrder_.end());

    const int slot = worldSlotFor(worldPath, false);
    if (slot >= 0) {
        for (TileBuffer& tile : worldSlots_[slot].tiles) {
            freeBuffer(&tile);
        }
        worldSlots_[slot] = WorldMeshes{};
    }
    wantedDirty_ = true;
}

// ---------------------------------------------------------------------------
// The caches
// ---------------------------------------------------------------------------

void MenuPreview::writeSkinPage(int page, const u8* rgba)
{
    const int px = (page % 4) * texture::kSkinPageWidth;
    const int py = (page / 4) * texture::kSkinPageHeight;
    const usize rowBytes = usize(texture::kSkinPageWidth) * 4;
    for (int y = 0; y < texture::kSkinPageHeight; ++y) {
        std::memcpy(skinSheet_.row(py + y) + usize(px) * 4, rgba + usize(y) * rowBytes, rowBytes);
    }
    skinSheet_.flushRows(py, texture::kSkinPageHeight);
}

void MenuPreview::writeDefaultSkin()
{
    if (!skinSheet_.valid() || screen_ != PreviewScreen::Skins) {
        return;
    }
    for (const PreviewRow& row : rows_) {
        if (!row.isDefault || row.key.empty()) {
            continue;
        }
        const int page = skinPageFor(row.key, true);
        if (page >= 0
            && defaultSkin_.size()
                   == usize(texture::kSkinPageWidth) * texture::kSkinPageHeight * 4) {
            writeSkinPage(page, defaultSkin_.data());
            skinPages_[page].ready = true;
        }
    }
}

int MenuPreview::skinPageFor(const std::string& key, bool claim)
{
    int free = -1;
    for (int i = 0; i < kSkinPages; ++i) {
        if (!skinPages_[i].key.empty() && skinPages_[i].key == key) {
            return i;
        }
        if (free < 0 && skinPages_[i].key.empty()) {
            free = i;
        }
    }
    if (!claim) {
        return -1;
    }
    if (free < 0) {
        // The page whose row is furthest from the cursor gives way.
        int rows[kSkinPages];
        for (int i = 0; i < kSkinPages; ++i) {
            rows[i] = -1;
            for (usize r = 0; r < rows_.size(); ++r) {
                if (rows_[r].key == skinPages_[i].key) {
                    rows[i] = int(r);
                    break;
                }
            }
            if (rows[i] < 0) {
                free = i;  // a page for a row no longer listed
                break;
            }
        }
        if (free < 0) {
            free = preview::farthestOutside(rows, kSkinPages, cursor_, kSkinRadius);
        }
        if (free < 0) {
            return -1;
        }
    }
    skinPages_[free].key = key;
    skinPages_[free].ready = false;
    return free;
}

int MenuPreview::packTextureFor(const std::string& key, bool claim)
{
    int free = -1;
    for (int i = 0; i < kPackTextures; ++i) {
        if (!packTextures_[i].key.empty() && packTextures_[i].key == key) {
            // Claimed and still loading counts as resident only to a caller that
            // is about to fill it.
            return claim || packTextures_[i].ready || packTextures_[i].failed ? i : -1;
        }
        if (free < 0 && packTextures_[i].key.empty()) {
            free = i;
        }
    }
    if (!claim) {
        return -1;
    }
    if (free < 0) {
        int rows[kPackTextures];
        for (int i = 0; i < kPackTextures; ++i) {
            rows[i] = -1;
            for (usize r = 0; r < rows_.size(); ++r) {
                if (rows_[r].key == packTextures_[i].key) {
                    rows[i] = int(r);
                    break;
                }
            }
            if (rows[i] < 0) {
                free = i;
                break;
            }
        }
        if (free < 0) {
            free = preview::farthestOutside(rows, kPackTextures, cursor_, kPackRadius);
        }
        if (free < 0) {
            return -1;
        }
    }
    if (lastPackTexture_ == free) {
        lastPackTexture_ = -1;
    }
    packTextures_[free].key = key;
    packTextures_[free].ready = false;
    packTextures_[free].failed = false;
    return free;
}

int MenuPreview::worldSlotFor(const std::string& key, bool claim)
{
    int free = -1;
    for (int i = 0; i < kWorldSlots; ++i) {
        if (!worldSlots_[i].key.empty() && worldSlots_[i].key == key) {
            return i;
        }
        if (free < 0 && worldSlots_[i].key.empty()) {
            free = i;
        }
    }
    if (!claim) {
        return -1;
    }
    if (free < 0) {
        int rows[kWorldSlots];
        for (int i = 0; i < kWorldSlots; ++i) {
            rows[i] = -1;
            for (usize r = 0; r < rows_.size(); ++r) {
                if (rows_[r].key == worldSlots_[i].key) {
                    rows[i] = int(r);
                    break;
                }
            }
            if (rows[i] < 0) {
                free = i;
                break;
            }
        }
        if (free < 0) {
            free = preview::farthestOutside(rows, kWorldSlots, cursor_, kWorldRadius);
        }
        if (free < 0) {
            return -1;
        }
    }
    WorldMeshes& slot = worldSlots_[free];
    for (TileBuffer& tile : slot.tiles) {
        tile.ready = false;
        tile.coloured = 0;
        tile.textured = 0;
    }
    slot.key = key;
    slot.complete = false;
    slot.applied = 0;
    slot.revision = 0;
    return free;
}

void MenuPreview::refreshWanted()
{
    wantedDirty_ = false;
    if (screen_ == PreviewScreen::None) {
        return;
    }
    int order[64];
    const int radius = screen_ == PreviewScreen::Skins   ? kSkinRadius
                       : screen_ == PreviewScreen::Packs ? kPackRadius
                                                         : kWorldRadius;
    const int n = preview::wantedOrder(cursor_, int(rows_.size()), radius, order, 64);

    u32 revision = 0;
    if (screen_ == PreviewScreen::Worlds) {
        std::lock_guard<std::mutex> guard(coloursLock_);
        revision = coloursRevision_;
    }

    std::vector<preview::PreviewJob> jobs;
    for (int i = 0; i < n; ++i) {
        const PreviewRow& row = rows_[usize(order[i])];
        if (row.key.empty()) {
            continue;  // a pinned row, which has nothing behind it
        }
        switch (screen_) {
        case PreviewScreen::Skins: {
            if (row.isDefault) {
                continue;  // written straight out of the active pack
            }
            const int page = skinPageFor(row.key, false);
            if (page >= 0 && skinPages_[page].ready) {
                continue;
            }
            break;
        }
        case PreviewScreen::Packs:
            if (packTextureFor(row.key, false) >= 0) {
                continue;
            }
            break;
        case PreviewScreen::Worlds: {
            const int slot = worldSlotFor(row.key, false);
            if (slot >= 0 && worldSlots_[slot].complete && worldSlots_[slot].revision == revision) {
                continue;
            }
            if (row.path.empty()) {
                // Another console's, which has no more to do than has come.
                std::lock_guard<std::mutex> guard(remoteLock_);
                const auto at = std::find_if(remotes_.begin(), remotes_.end(),
                                             [&](const Remote& r) { return r.key == row.key; });
                if (at == remotes_.end() || at->have == 0
                    || (slot >= 0 && worldSlots_[slot].revision == revision
                        && worldSlots_[slot].applied >= at->have)) {
                    continue;
                }
            }
            break;
        }
        case PreviewScreen::None:
            continue;
        }
        preview::PreviewJob job;
        job.kind = screen_ == PreviewScreen::Skins   ? kKindSkin
                   : screen_ == PreviewScreen::Packs ? kKindPack
                                                     : kKindWorld;
        job.index = order[i];
        job.key = row.key;
        job.path = row.path;
        jobs.push_back(std::move(job));
    }
    const u8 kind = screen_ == PreviewScreen::Skins   ? kKindSkin
                    : screen_ == PreviewScreen::Packs ? kKindPack
                                                      : kKindWorld;
    worker_.setWanted(kind, std::move(jobs));
}

void MenuPreview::update(float seconds)
{
    if (!ready_ || screen_ == PreviewScreen::None) {
        return;
    }
    parity_ ^= 1;

    // Animation first: none of it depends on what has loaded.
    const float follow = std::min(1.0f, seconds * 12.0f);
    skinScroll_ += (float(cursor_) - skinScroll_) * follow;
    walkSeconds_ += seconds;
    const float stride = std::min(1.0f, walkSeconds_ / kStrideSeconds);
    limbSwing_ += kWalkLimbYaw * stride * kTicksPerSecond * seconds;
    dioramaAngle_ = std::fmod(dioramaAngle_ + kDioramaRadiansPerSecond * seconds, 6.2831853f);

    usize budget = kUploadBytesPerFrame;
    bool first = true;
    while (budget > 0 || first) {
        if (!havePending_) {
            if (!worker_.poll(&pending_)) {
                break;
            }
            havePending_ = true;
        }
        const usize cost = pending_.bytes.size();
        if (!first && cost > budget) {
            break;  // next frame
        }
        apply(pending_);
        havePending_ = false;
        pending_ = preview::PreviewResult{};
        budget = cost >= budget ? 0 : budget - cost;
        first = false;
    }

    if (wantedDirty_) {
        refreshWanted();
    }
}

void MenuPreview::apply(preview::PreviewResult& result)
{
    switch (result.kind) {
    case kKindSkin: {
        const int page = skinPageFor(result.key, true);
        if (page < 0) {
            break;
        }
        if (result.ok
            && result.bytes.size()
                   == usize(texture::kSkinPageWidth) * texture::kSkinPageHeight * 4) {
            writeSkinPage(page, result.bytes.data());
        }
        // A skin that would not decode keeps its page, blank, so it is not asked
        // for again on every cursor move.
        skinPages_[page].ready = true;
        wantedDirty_ = true;
        break;
    }
    case kKindPack: {
        const int index = packTextureFor(result.key, true);
        if (index < 0) {
            break;
        }
        PackTexture& pack = packTextures_[index];
        if (result.ok && result.bytes.size() == texture::kAtlasBytes) {
            if (!pack.texture.valid()) {
                pack.texture.create(texture::kAtlasEdge, texture::kAtlasEdge);
            }
            if (pack.texture.valid()) {
                pack.texture.upload(result.bytes.data());
                pack.ready = true;
            } else {
                pack.failed = true;
            }
        } else {
            pack.failed = true;
        }
        wantedDirty_ = true;
        break;
    }
    case kKindWorld: {
        u32 revision = 0;
        {
            std::lock_guard<std::mutex> guard(coloursLock_);
            revision = coloursRevision_;
        }
        if (u32(result.value[3]) != revision) {
            wantedDirty_ = true;  // painted with a pack that is no longer live
            break;
        }
        const int index = worldSlotFor(result.key, true);
        if (index < 0) {
            break;
        }
        WorldMeshes& slot = worldSlots_[index];
        if (slot.revision != revision) {
            slot.revision = revision;
            slot.complete = false;
            slot.applied = 0;
        }
        if (result.value[0] < 0) {
            // -2 is a remote one that still lacks some.
            slot.complete = result.value[0] == -1;
            slot.applied = result.value[1];
            wantedDirty_ = true;
            break;
        }
        const int tile = result.value[0];
        if (tile >= preview::kDioramaTiles * preview::kDioramaTiles) {
            break;
        }
        TileBuffer& buffer = slot.tiles[tile];
        const usize expected =
            usize(result.value[1] + result.value[2]) * sizeof(mesh::DetailVertex);
        if (expected != result.bytes.size()
            || !fillBuffer(&buffer, result.bytes.data(), result.bytes.size())) {
            buffer.ready = false;
            break;
        }
        buffer.coloured = u32(result.value[1]);
        buffer.textured = u32(result.value[2]);
        for (int f = 0; f < mesh::kFaceCount; ++f) {
            buffer.run[f] = u32(result.value[4 + f]);
        }
        buffer.ready = true;
        break;
    }
    default:
        break;
    }
}

// ---------------------------------------------------------------------------
// The worker's half
// ---------------------------------------------------------------------------

void MenuPreview::handleJob(void* context, preview::PreviewWorker& worker,
                            const preview::PreviewJob& job)
{
    MenuPreview* self = static_cast<MenuPreview*>(context);
    switch (job.kind) {
    case kKindSkin:
        self->runSkinJob(worker, job);
        break;
    case kKindPack:
        self->runPackJob(worker, job);
        break;
    case kKindWorld:
        self->runWorldJob(worker, job);
        break;
    default:
        break;
    }
}

void MenuPreview::runSkinJob(preview::PreviewWorker& worker, const preview::PreviewJob& job)
{
    preview::PreviewResult result;
    result.kind = job.kind;
    result.index = job.index;
    result.key = job.key;
    result.ok = texture::decodePlayerSkinPage(workerFs_, job.path, job.key.compare(0, 10,
                                                                                  "skin:pack:")
                                                                       == 0,
                                              &result.bytes);
    worker.post(std::move(result));
}

void MenuPreview::runPackJob(preview::PreviewWorker& worker, const preview::PreviewJob& job)
{
    texture::AtlasImage image;
    const bool ok =
        texture::buildTerrainAtlas(workerFs_, job.path, &image) == texture::PackError::Ok;
    preview::PreviewResult result;
    result.kind = job.kind;
    result.index = job.index;
    result.key = job.key;
    result.ok = ok && image.rgba.size() == texture::kAtlasBytes;
    if (result.ok) {
        result.bytes = std::move(image.rgba);
    }
    worker.post(std::move(result));
}

void MenuPreview::postReadyTile(void* context, int tileX, int tileZ)
{
    TileReady& ready = *static_cast<TileReady*>(context);
    // The tile, and any neighbour that has ground of its own: its walls along
    // the shared edge were standing against a table that is now terrain. A
    // neighbour still unread is bare table and has no mesh yet.
    constexpr int kSteps[5][2] = {{0, 0}, {-1, 0}, {1, 0}, {0, -1}, {0, 1}};
    for (const auto& step : kSteps) {
        const int nx = tileX + step[0];
        const int nz = tileZ + step[1];
        if (nx < 0 || nz < 0 || nx >= preview::kDioramaTiles || nz >= preview::kDioramaTiles
            || !ready.grid->tileRead(nx, nz)) {
            continue;
        }
        ready.self->postTile(*ready.worker, *ready.job, *ready.grid,
                             nz * preview::kDioramaTiles + nx, *ready.colours, ready.revision);
    }
}

void MenuPreview::postTile(preview::PreviewWorker& worker, const preview::PreviewJob& job,
                           const preview::DioramaGrid& grid, int tile,
                           const preview::DioramaColours& colours, u32 revision)
{
    preview::DioramaMesh mesh;
    preview::buildDioramaTile(grid, tile % preview::kDioramaTiles, tile / preview::kDioramaTiles,
                              colours, &mesh);
    preview::PreviewResult result;
    result.kind = job.kind;
    result.index = job.index;
    result.key = job.key;
    result.ok = true;
    result.value[0] = tile;
    result.value[1] = i32(mesh.coloured.size());
    result.value[2] = i32(mesh.textured.size());
    result.value[3] = i32(revision);
    for (int f = 0; f < mesh::kFaceCount; ++f) {
        result.value[4 + f] = i32(mesh.run[f]);
    }
    const usize colouredBytes = mesh.coloured.size() * sizeof(mesh::DetailVertex);
    const usize texturedBytes = mesh.textured.size() * sizeof(mesh::DetailVertex);
    result.bytes.resize(colouredBytes + texturedBytes);
    if (colouredBytes > 0) {
        std::memcpy(result.bytes.data(), mesh.coloured.data(), colouredBytes);
    }
    if (texturedBytes > 0) {
        std::memcpy(result.bytes.data() + colouredBytes, mesh.textured.data(), texturedBytes);
    }
    worker.post(std::move(result));
}

void MenuPreview::keepGrid(const std::string& key)
{
    // A grid is 1.8 MB -- 96 x 96 x 128 cells, a bit and a light nibble each --
    // so far fewer are kept than there are tile-mesh slots. Dropping one only
    // costs the reads again if the cursor comes back to it.
    gridOrder_.erase(std::remove(gridOrder_.begin(), gridOrder_.end(), key), gridOrder_.end());
    gridOrder_.push_back(key);
    while (gridOrder_.size() > kGridLimit) {
        grids_.erase(gridOrder_.front());
        gridOrder_.erase(gridOrder_.begin());
    }
}

void MenuPreview::runWorldJob(preview::PreviewWorker& worker, const preview::PreviewJob& job)
{
    std::shared_ptr<const preview::DioramaColours> colours;
    u32 revision = 0;
    {
        std::lock_guard<std::mutex> guard(coloursLock_);
        colours = colours_;
        revision = coloursRevision_;
    }
    if (colours == nullptr) {
        return;
    }

    if (job.path.empty()) {
        runRemoteJob(worker, job, *colours, revision);
        return;
    }

    constexpr int kTileCount = preview::kDioramaTiles * preview::kDioramaTiles;
    world::WorldPeek peek(workerFs_);
    keepGrid(job.key);
    std::unique_ptr<preview::DioramaGrid>& grid = grids_[job.key];
    if (grid == nullptr) {
        grid.reset(new preview::DioramaGrid());
        preview::openDiorama(workerFs_, job.path, &peek, grid.get());
    }

    // What is known already, straight away -- which for a world seen before is
    // everything. A grid with nothing in it yet is the bare table, which the
    // draw already has, so it is not worth a mesh.
    bool anyRead = false;
    for (int t = 0; t < kTileCount; ++t) {
        if (grid->tileRead(t % preview::kDioramaTiles, t / preview::kDioramaTiles)) {
            anyRead = true;
        }
    }
    if (anyRead) {
        for (int t = 0; t < kTileCount; ++t) {
            postTile(worker, job, *grid, t, *colours, revision);
        }
    }

    int tileXs[kTileCount];
    int tileZs[kTileCount];
    preview::dioramaTileOrder(tileXs, tileZs);

    // **Two reads for nine tiles, not nine.** The centre alone first, so the
    // table has something on it as soon as the card can manage it, then the
    // other eight as one batch: what a batch saves is card operations, and eight
    // tiles together coalesce into far fewer reads than eight tiles apart. The
    // meshing does not wait for the batch -- `readDioramaTiles` hands each tile
    // over the moment its last chunk lands.
    TileReady ready{&worker, &job, this, grid.get(), colours.get(), revision};
    constexpr int kPasses[2][2] = {{0, 1}, {1, kTileCount - 1}};
    for (const auto& pass : kPasses) {
        bool owed = false;
        for (int i = pass[0]; i < pass[0] + pass[1]; ++i) {
            owed = owed || !grid->tileRead(tileXs[i], tileZs[i]);
        }
        if (!owed) {
            continue;
        }
        if (!peek.isOpen() && !peek.open(job.path)) {
            std::fill(grid->chunks.begin(), grid->chunks.end(), preview::DioramaChunk::Absent);
            break;
        }
        if (!preview::readDioramaTiles(peek, &tileXs[pass[0]], &tileZs[pass[0]], pass[1],
                                       grid.get(), &TileReady::ask, &MenuPreview::postReadyTile,
                                       &ready)) {
            return;
        }
    }

    finishWorld(worker, job, grid.get(), *colours, revision);
}

// **The same for the tiles another console sent**: those that have come and are not
// in the grid yet, and then the rest of the work once all of them are.
void MenuPreview::runRemoteJob(preview::PreviewWorker& worker, const preview::PreviewJob& job,
                               const preview::DioramaColours& colours, u32 revision)
{
    Remote remote;
    {
        std::lock_guard<std::mutex> guard(remoteLock_);
        for (const Remote& r : remotes_) {
            if (r.key == job.key) {
                remote = r;
            }
        }
    }
    keepGrid(job.key);
    std::unique_ptr<preview::DioramaGrid>& grid = grids_[job.key];
    if (grid == nullptr) {
        grid.reset(new preview::DioramaGrid());
        grid->reset(0, 0);
    }
    int tileXs[preview::kPanoramaTiles];
    int tileZs[preview::kPanoramaTiles];
    preview::dioramaTileOrder(tileXs, tileZs);
    TileReady ready{&worker, &job, this, grid.get(), &colours, revision};
    int missing = 0;
    for (int i = 0; i < preview::kPanoramaTiles; ++i) {
        const int tile = tileZs[i] * preview::kDioramaTiles + tileXs[i];
        if (grid->tileRead(tileXs[i], tileZs[i])) {
            continue;
        }
        if (remote.tiles[tile] == nullptr) {
            ++missing;
            continue;
        }
        if (!worker.stillWanted(job)) {
            return;
        }
        const std::vector<u8>& bytes = *remote.tiles[tile];
        if (!preview::unpackDioramaTile(bytes.data(), bytes.size(), tile, &unpackScratch_,
                                        grid.get())) {
            // Nothing will make it better: its part of the table stays bare.
            for (int z = 0; z < map::kTileChunks; ++z) {
                for (int x = 0; x < map::kTileChunks; ++x) {
                    grid->chunks[usize((tileZs[i] * map::kTileChunks + z)
                                           * preview::kDioramaChunks
                                       + tileXs[i] * map::kTileChunks + x)] =
                        preview::DioramaChunk::Absent;
                }
            }
        }
        preview::openDioramaAir(grid.get(), preview::DioramaOpen::Sky);
        postReadyTile(&ready, tileXs[i], tileZs[i]);
    }
    if (missing == 0) {
        finishWorld(worker, job, grid.get(), colours, revision);
        return;
    }
    preview::PreviewResult part;
    part.kind = job.kind;
    part.index = job.index;
    part.key = job.key;
    part.ok = true;
    part.value[0] = -2;
    part.value[1] = remote.have;
    part.value[3] = i32(revision);
    worker.post(std::move(part));
}

// The whole table is read: now the air is worth following sideways, which is
// what puts the underside on an overhang and the inside on a cave mouth. Every
// tile is meshed once more against it.
void MenuPreview::finishWorld(preview::PreviewWorker& worker, const preview::PreviewJob& job,
                              preview::DioramaGrid* grid, const preview::DioramaColours& colours,
                              u32 revision)
{
    preview::openDioramaAir(grid, preview::DioramaOpen::Full);
    for (int t = 0; t < preview::kPanoramaTiles; ++t) {
        if (!worker.stillWanted(job)) {
            return;
        }
        postTile(worker, job, *grid, t, colours, revision);
    }
    preview::PreviewResult done;
    done.kind = job.kind;
    done.index = job.index;
    done.key = job.key;
    done.ok = true;
    done.value[0] = -1;
    done.value[1] = preview::kPanoramaTiles;
    done.value[3] = i32(revision);
    worker.post(std::move(done));
}

// ---------------------------------------------------------------------------
// Drawing
// ---------------------------------------------------------------------------

void MenuPreview::bindPipeline(const PreviewView& view)
{
    // **The depth buffer is this pass's alone.** The backdrop behind it is GUI
    // quads, which write no depth, and the labels in front of it are the same --
    // so a clear here is the whole of the depth this screen ever uses, and the
    // menu that was drawn before it keeps its colour.
    gfx::bindWindow();
    if (view.wholeHeight > 0) {
        // Left like this: what is drawn over the figure belongs to the same part.
        gfx::viewport(view.windowX, view.wholeHeight - view.windowY - view.windowHeight,
                      view.windowWidth, view.windowHeight);
    }
    gfx::depthRange(0.0f, 1.0f);
    gfx::clearDepth();

    gfx::use(program_);
    gfx::depth(true, true, gfx::Compare::LessEqual);
    // Both faces, as the world's own detail pass draws them: a crossed square is
    // one quad seen from either side.
    gfx::cull(false);
    // Nothing here is translucent -- the cut-outs are the alpha test's -- so the
    // blender is off and the fog is flat.
    gfx::blendOff();
    gfx::uniform1(uAlphaRef_, kAlphaRef);

    if (uFog_ >= 0) {
        const float none[4] = {0.0f, 0.0f, 0.0f, 0.0f};
        gfx::uniform4(uFog_, none, 1);
    }
    if (uFogColour_ >= 0) {
        const float black[4] = {0.0f, 0.0f, 0.0f, 1.0f};
        gfx::uniform4(uFogColour_, black, 1);
    }
    if (sLightmap_ >= 0 && lightmap_.valid()) {
        gfx::bindTexture(sLightmap_, lightmap_.id(), Sampler::Nearest);
    }
}

void MenuPreview::setView(const PreviewView& view, float yaw, float pitch, float pixelsPerBlock,
                          float centreX, float centreY, float originX, float originY,
                          float originZ, float depthRadius, float unitsPerBlock)
{
    // The three screen axes, in pixels (and depth) per block: x right, y down,
    // z away. 3DAlpha's `MenuPreview::setView`, with the depth the other way up
    // because GL clears to 1 and tests LEQUAL where the PICA cleared to 0.
    const float cy = std::cos(yaw);
    const float sy = std::sin(yaw);
    const float cp = std::cos(pitch);
    const float sp = std::sin(pitch);
    const float s = pixelsPerBlock;
    const float r = depthRadius;

    const float ax[3] = {s * cy, 0.0f, s * sy};
    const float ay[3] = {-s * sp * sy, -s * cp, s * sp * cy};
    const float az[3] = {cp * sy / r, -sp / r, -cp * cy / r};
    const auto dot = [&](const float* row) {
        return row[0] * originX + row[1] * originY + row[2] * originZ;
    };

    // GUI pixels to clip space, through the list's own scale and corner -- the
    // transform `GuiDraw::draw` uses, so the picture lands where the labels
    // think it does even with a television border under it.
    const float perX = 2.0f * float(view.scale) / float(view.deviceWidth);
    const float perY = -2.0f * float(view.scale) / float(view.deviceHeight);
    const float baseX = 2.0f * float(view.originX) / float(view.deviceWidth) - 1.0f;
    const float baseY = 1.0f - 2.0f * float(view.originY) / float(view.deviceHeight);

    Mat4 mvp;
    for (int i = 0; i < 3; ++i) {
        mvp.m[0][i] = perX * ax[i];
        mvp.m[1][i] = perY * ay[i];
        mvp.m[2][i] = az[i];
    }
    mvp.m[0][3] = perX * (centreX - dot(ax)) + baseX;
    mvp.m[1][3] = perY * (centreY - dot(ay)) + baseY;
    mvp.m[2][3] = -dot(az);
    mvp.m[3][3] = 1.0f;
    gfx::uniform4(uViewProj_, &mvp.m[0][0], 4);

    // **The mesh's own units.** `shaders/detail.vert` multiplies a position by
    // `uOrigin.w / 1024`, so a diorama written in 64ths of a block asks for 16
    // and everything in the detail format's own 1024ths asks for 1.
    const float origin[4] = {0.0f, 0.0f, 0.0f, 1024.0f / unitsPerBlock};
    gfx::uniform4(uOrigin_, origin, 1);
}

void MenuPreview::drawVertices(const void* vertices, u32 first, u32 count, const Texture& texture)
{
    if (vertices == nullptr || count < 4 || !texture.valid()) {
        return;
    }
    if (sAtlas_ >= 0) {
        gfx::bindTexture(sAtlas_, texture.id(), Sampler::Nearest);
    }
    // **The whole buffer, with the span as a first vertex**, as
    // `Renderer::drawSpan` does.
    gfx::draw(bufferOf(vertices), VertexLayout::Detail, Primitive::Quads, first, count);
}

void MenuPreview::draw(const PreviewView& view)
{
    if (!ready_ || screen_ == PreviewScreen::None || view.deviceWidth <= 0
        || view.deviceHeight <= 0) {
        return;
    }
    bindPipeline(view);
    switch (screen_) {
    case PreviewScreen::Skins:
        drawSkins(view);
        break;
    case PreviewScreen::Packs:
        drawPacks(view);
        break;
    case PreviewScreen::Worlds:
        drawWorlds(view);
        break;
    case PreviewScreen::None:
        break;
    }
}

void MenuPreview::drawPlayer(const PreviewView& view, const Texture& sheet,
                             const Texture& armourSheet, int pageX, int pageY,
                             float footX, float footY, float pixelsPerBlock, int clipX,
                             int clipY, int clipW, int clipH, const PlayerPose& pose)
{
    if (!ready_ || playerVertices_ == nullptr || !sheet.valid() || view.deviceWidth <= 0
        || view.deviceHeight <= 0) {
        return;
    }
    // Feet at y = 0, face towards the camera -- see `drawSkins`.
    render::Placement place;
    place.x = 0.0;
    place.y = 24.0 * render::kModelUnit;
    place.z = 0.0;
    place.ax[0] = render::kModelUnit;
    place.ay[1] = -render::kModelUnit;
    place.az[2] = -render::kModelUnit;

    // Either half of the skins' allocation will do: nothing draws skins while a
    // world is up. Two, so the half the GPU may still be reading is not the
    // half written.
    playerParity_ ^= 1;
    const int perParity = (2 * kSkinsDrawn + 1) * render::kPlayerPreviewVertices;
    auto* out = static_cast<mesh::DetailVertex*>(playerVertices_) + playerParity_ * perParity;

    render::ModelPart parts[render::kBipedParts];
    render::bipedModel(parts);
    // The model's head turns the other way round from the doll's, and the view
    // tips the other way: `setView` pitches the camera, `tilt` the figure.
    constexpr float kToRadians = 3.14159265f / 180.0f;
    const float yaw = pose.bodyYaw * kToRadians;
    const float pitch = -pose.tilt * kToRadians;
    render::posePlayer(parts, 0.0f, 0.0f, pose.ageTicks, -pose.headYaw, pose.headPitch);
    const int count = render::buildPlayerPreview(parts, place, pageX, pageY, out, perParity);
    if (count == 0) {
        return;
    }
    // Worn armour follows the body in the same buffer and is drawn from the
    // armour sheet, which is a second draw.
    int armourCount = 0;
    if (armourSheet.valid()) {
        armourCount = render::buildPlayerArmour(parts, pose.armour, place, out + count,
                                                perParity - count);
    }
    shadeModelFaces(out, count + armourCount, yaw, pitch);
    flushPooled(playerVertices_,
                usize(playerParity_ * perParity) * sizeof(mesh::DetailVertex),
                usize(count + armourCount) * sizeof(mesh::DetailVertex));

    bindPipeline(view);
    // The rectangle in device pixels, held inside the screen.
    const int sx = std::max(0, view.originX + clipX * view.scale);
    const int sy = std::max(0, view.originY + clipY * view.scale);
    const int ex = std::min(view.deviceWidth, view.originX + (clipX + clipW) * view.scale);
    const int ey = std::min(view.deviceHeight, view.originY + (clipY + clipH) * view.scale);
    if (ex <= sx || ey <= sy) {
        return;
    }
    const int ww = view.windowWidth > 0 ? view.windowWidth : view.deviceWidth;
    const int wh = view.windowHeight > 0 ? view.windowHeight : view.deviceHeight;
    const int left = sx * ww / view.deviceWidth, top = sy * wh / view.deviceHeight;
    gfx::scissor(view.windowX + left, view.windowY + top, ex * ww / view.deviceWidth - left,
                 ey * wh / view.deviceHeight - top,
                 view.wholeHeight > 0 ? view.wholeHeight : wh);
    setView(view, yaw, pitch, pixelsPerBlock, footX, footY, 0.0f, 0.0f, 0.0f, 2.0f,
            float(mesh::kDetailUnitsPerBlock));
    drawVertices(playerVertices_, u32(playerParity_ * perParity), u32(count), sheet);
    if (armourCount > 0) {
        drawVertices(playerVertices_, u32(playerParity_ * perParity + count), u32(armourCount),
                     armourSheet);
    }
    // Whoever draws next on this screen expects the whole of it.
    gfx::scissorOff();
}

void MenuPreview::drawSkins(const PreviewView& view)
{
    if (rows_.empty() || !skinSheet_.valid()) {
        return;
    }
    const int first = std::max(0, cursor_ - kSkinsDrawn);
    const int last = std::min(int(rows_.size()) - 1, cursor_ + kSkinsDrawn);
    int pages[2 * kSkinsDrawn + 1];
    int count = 0;
    for (int row = first; row <= last; ++row) {
        const int page = skinPageFor(rows_[usize(row)].key, false);
        pages[count++] = page >= 0 && skinPages_[page].ready ? page : -1;
    }
    drawSkinRow(view, skinSheet_, first, pages, count);
}

void MenuPreview::drawSkinRow(const PreviewView& view, const Texture& sheet, int first,
                              const int* pages, int count)
{
    if (playerVertices_ == nullptr || !sheet.valid()) {
        return;
    }
    const float vs = float(view.height) / kBaseHeight;

    // Feet at y = 0, face towards the camera: RenderLiving's (-1, -1, 1) scale
    // turned half round, so the model's -Z front faces +Z.
    render::Placement place;
    place.x = 0.0;
    place.y = 24.0 * render::kModelUnit;
    place.z = 0.0;
    place.ax[0] = render::kModelUnit;
    place.ay[1] = -render::kModelUnit;
    place.az[2] = -render::kModelUnit;

    const int perParity = (2 * kSkinsDrawn + 1) * render::kPlayerPreviewVertices;
    auto* base = static_cast<mesh::DetailVertex*>(playerVertices_) + parity_ * perParity;

    render::ModelPart parts[render::kBipedParts];
    int written = 0;
    for (int i = 0; i < count; ++i) {
        const int row = first + i;
        const int page = pages[i];
        if (page < 0 || page >= kSkinPages || row < cursor_ - kSkinsDrawn
            || row > cursor_ + kSkinsDrawn) {
            continue;
        }
        const bool selected = row == cursor_;
        render::bipedModel(parts);
        float yaw = 0.0f;
        if (selected) {
            const float stride = std::min(1.0f, walkSeconds_ / kStrideSeconds);
            render::posePlayer(parts, limbSwing_, kWalkLimbYaw * stride,
                               walkSeconds_ * kTicksPerSecond, 0.0f, 0.0f);
            yaw = walkSeconds_ * kSpinRadiansPerSecond;
        }
        mesh::DetailVertex* out = base + written;
        const int vertices = render::buildPlayerPreview(
            parts, place, (page % 4) * texture::kSkinPageWidth,
            (page / 4) * texture::kSkinPageHeight, out, perParity - written);
        if (vertices == 0) {
            continue;
        }
        flushPooled(playerVertices_,
                    usize(parity_ * perParity + written) * sizeof(mesh::DetailVertex),
                    usize(vertices) * sizeof(mesh::DetailVertex));
        const float x = float(view.width) * 0.5f + (float(row) - skinScroll_) * kSkinSpacing * vs;
        setView(view, yaw, 0.0f, kSkinPixelsPerBlock * vs, x, kSkinFeetY * vs, 0.0f, 0.0f, 0.0f,
                2.0f, float(mesh::kDetailUnitsPerBlock));
        drawVertices(playerVertices_, u32(parity_ * perParity + written), u32(vertices), sheet);
        written += vertices;
    }
}

const Texture* MenuPreview::packShown()
{
    if (usize(cursor_) < rows_.size() && !rows_[usize(cursor_)].key.empty()) {
        const int index = packTextureFor(rows_[usize(cursor_)].key, false);
        if (index >= 0 && packTextures_[index].ready) {
            lastPackTexture_ = index;
        }
    }
    if (lastPackTexture_ >= 0 && packTextures_[lastPackTexture_].ready) {
        return &packTextures_[lastPackTexture_].texture;
    }
    return atlasReady_ ? &atlas_ : nullptr;
}

void MenuPreview::drawPacks(const PreviewView& view)
{
    const Texture* texture = packShown();
    if (texture != nullptr) {
        drawPackScene(view, *texture);
    }
}

void MenuPreview::drawPackScene(const PreviewView& view, const Texture& texture)
{
    const float vs = float(view.height) / kBaseHeight;
    const float middle = float(preview::kPackSceneEdge) * 0.5f;
    setView(view, kPackYaw, kPackPitch, kPackPixelsPerBlock * vs, float(view.width) * 0.5f,
            kPackCentreY * vs, middle, 2.5f, middle, 8.0f, float(mesh::kDetailUnitsPerBlock));
    drawVertices(sceneVertices_, 0, sceneCount_, texture);
}

// ---------------------------------------------------------------------------
// Another console's Skins and Texture Packs
// ---------------------------------------------------------------------------

const Texture* MenuPreview::describe(net::UiPreview* out)
{
    out->sheet = net::kUiNoSheet;
    out->cursor = i16(cursor_);
    out->first = 0;
    out->pages.clear();
    if (!ready_) {
        return nullptr;
    }
    switch (screen_) {
    case PreviewScreen::Skins: {
        if (rows_.empty() || !skinSheet_.valid()) {
            return nullptr;
        }
        const int first = std::max(0, cursor_ - kSkinsDrawn);
        const int last = std::min(int(rows_.size()) - 1, cursor_ + kSkinsDrawn);
        out->first = i16(first);
        for (int row = first; row <= last; ++row) {
            const int page = skinPageFor(rows_[usize(row)].key, false);
            out->pages.push_back(page >= 0 && skinPages_[page].ready ? u8(page) : net::kUiNoSheet);
        }
        return &skinSheet_;
    }
    case PreviewScreen::Packs:
        return packShown();
    case PreviewScreen::Worlds:
    case PreviewScreen::None:
        break;
    }
    return nullptr;
}

void MenuPreview::showRemote(PreviewScreen screen, int cursor)
{
    // The table's one row goes, and `setRemoteWorld` puts it back when the list of
    // worlds is up again; its meshes stay under their key meanwhile.
    remoteShown_ = false;
    setScreen(screen);
    if (screen_ != screen) {
        return;
    }
    if (!rows_.empty()) {
        setRows({});
    }
    setCursor(cursor);
}

void MenuPreview::drawRemote(const PreviewView& view, const Texture* sheet,
                             const net::UiPreview& what)
{
    if (!ready_ || sheet == nullptr || !sheet->valid() || view.deviceWidth <= 0
        || view.deviceHeight <= 0) {
        return;
    }
    if (screen_ == PreviewScreen::Skins) {
        // A sheet of another size is not one of skins.
        if (sheet->width() != skinSheet_.width() || sheet->height() != skinSheet_.height()) {
            return;
        }
        // The host sends the rows it draws round its cursor, which `showRemote` made
        // this one's; `drawSkinRow` leaves out any further off.
        int pages[2 * kSkinsDrawn + 1];
        const int count = std::min(int(what.pages.size()), 2 * kSkinsDrawn + 1);
        for (int i = 0; i < count; ++i) {
            pages[i] = what.pages[usize(i)] == net::kUiNoSheet ? -1 : int(what.pages[usize(i)]);
        }
        bindPipeline(view);
        drawSkinRow(view, *sheet, what.first, pages, count);
    } else if (screen_ == PreviewScreen::Packs) {
        bindPipeline(view);
        drawPackScene(view, *sheet);
    }
}

void MenuPreview::drawWorlds(const PreviewView& view)
{
    if (!atlasReady_) {
        return;
    }
    const float vs = float(view.height) / kBaseHeight;
    // Turned about the middle of the table's top.
    setView(view, dioramaAngle_, kDioramaPitch, kDioramaPixelsPerBlock * vs,
            float(view.width) * 0.5f, kDioramaTopCentreY * vs, 0.0f,
            float(preview::dioramaTableTop()), 0.0f, kDioramaDepthRadius,
            float(preview::kDioramaUnitsPerBlock));

    // Which of the six facing groups are worth submitting at this angle: two of
    // the four wall directions and the undersides always point away, which is
    // about a third of the table. Nothing culls them later -- the diorama draws
    // with both faces on, like the rest of the game -- so left in they would be
    // transformed and rasterised only to lose the depth test.
    bool showFace[mesh::kFaceCount];
    for (int f = 0; f < mesh::kFaceCount; ++f) {
        showFace[f] = preview::dioramaFaceVisible(f, dioramaAngle_, kDioramaPitch);
    }

    for (int i = 0; i < 4; ++i) {
        if (!showFace[preview::kDioramaSideOrder[i]]) {
            continue;
        }
        drawVertices(sides_.data, u32(i) * 4, 4, atlas_);
    }

    const WorldMeshes* slot = nullptr;
    if (usize(cursor_) < rows_.size() && !rows_[usize(cursor_)].key.empty()) {
        const int index = worldSlotFor(rows_[usize(cursor_)].key, false);
        if (index >= 0) {
            slot = &worldSlots_[index];
        }
    }
    for (int t = 0; t < preview::kDioramaTiles * preview::kDioramaTiles; ++t) {
        const TileBuffer* tile = &emptyTiles_[t];
        if (slot != nullptr && slot->tiles[t].ready) {
            tile = &slot->tiles[t];
        }
        // Neighbouring groups that are both shown go out as one draw.
        u32 at = 0;
        u32 runStart = 0;
        u32 runLength = 0;
        for (int f = 0; f <= mesh::kFaceCount; ++f) {
            const bool show = f < mesh::kFaceCount && showFace[preview::kDioramaFaceOrder[f]];
            if (show) {
                if (runLength == 0) {
                    runStart = at;
                }
                runLength += tile->run[f];
            } else if (runLength > 0) {
                drawVertices(tile->data, runStart, runLength, white_);
                runLength = 0;
            }
            if (f < mesh::kFaceCount) {
                at += tile->run[f];
            }
        }
        drawVertices(tile->data, tile->coloured, tile->textured, atlas_);
    }
}

}  // namespace mc::nx
