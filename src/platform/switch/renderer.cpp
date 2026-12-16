#include "platform/switch/renderer.hpp"

#include "platform/switch/perf.hpp"

#include "core/diag/section_timer.hpp"
#include "core/mesh/cube_atlas.hpp"
#include "core/mesh/vertex.hpp"
#include "core/play/view_matrix.hpp"
#include "core/render/arrow_mesh.hpp"
#include "core/render/boat_mesh.hpp"
#include "core/render/break_overlay.hpp"
#include "core/render/entity_fire_mesh.hpp"
#include "core/render/entity_units.hpp"
#include "core/render/entity_view.hpp"
#include "core/render/falling_block_mesh.hpp"
#include "core/render/held_item.hpp"
#include "core/render/item_entity_mesh.hpp"
#include "core/render/minecart_mesh.hpp"
#include "core/render/mob_mesh.hpp"
#include "core/render/outline.hpp"
#include "core/render/painting_mesh.hpp"
#include "core/render/particle_mesh.hpp"
#include "core/render/primed_tnt_mesh.hpp"
#include "core/render/remote_player_mesh.hpp"
#include "core/render/sign_mesh.hpp"
#include "core/render/cloud_mesh.hpp"
#include "core/render/shadow_mesh.hpp"
#include "core/render/snow_mesh.hpp"
#include "core/texture/cloud_image.hpp"
#include "core/texture/shadow_image.hpp"
#include "core/texture/snow_image.hpp"
#include "core/render/sky.hpp"
#include "core/render/spawner_mesh.hpp"
#include "core/render/water_overlay.hpp"
#include "core/texture/entity_skins.hpp"
#include "core/texture/particle_sheet.hpp"
#include "core/texture/atlas_image.hpp"
#include "core/texture/tile_alpha.hpp"
#include "core/texture/water_overlay_image.hpp"
#include "core/world/daylight.hpp"

#include "platform/switch/log.hpp"
#include "platform/switch/shader_sources.hpp"

#include <cmath>
#include <cstring>

namespace mc::nx {

using play::lookView;
using play::multiply;
using play::perspective;

namespace {

// The near plane is 3DAlpha's (and close to a1.1.2's 0.05); the far plane sits
// one chunk past the mesh distance, where fog is already solid.
constexpr float kNearPlane = 0.05f;

// a1.1.2's glAlphaFunc(GL_GREATER, 0.1).
constexpr float kAlphaRef = 0.1f;

// **What one frame may draw, per pool.** Every one of these is the core
// builder's own budget (`render::k*MaxVertices`, argued for in that header)
// except the four below it that the pool itself bounds. Past a budget the
// *nearest* are drawn and the rest are skipped, never clamped -- see
// core/render/draw_budget.hpp.
//
// How many dropped-item vertices one frame may draw, both sheets together.
// 1,024 quads is far past what a1.1.2 can have on the ground in view -- a
// stack is at most four copies of six quads.
constexpr int kMaxItemVertices = 4096;
// 512 particles, which is the pool's own size, at one quad each.
constexpr int kMaxParticleVertices = 512 * 4;
// Eight pictures on the walls in view at once, each at most six cells.
constexpr int kMaxPaintingVertices = 8 * render::kPaintingMaxVertices;
// **The other people, appended to the mob buffer**, so a visitor costs no bind
// and no draw call of their own -- a biped is a box model off the same entity
// sheet. Eight is `net::WorldServer::kMaxPlayers` with room over.
constexpr int kMaxRemotePlayers = 8;
// ...and room for this console's own body in the third-person views.
constexpr int kMaxBodies = kMaxRemotePlayers + 1;
// **How many animals one frame draws, on this console.** The core builders
// take a buffer and size nothing themselves (core/render/mob_mesh.hpp); every
// pass that follows the mobs -- the slime's shell, the spider's eyes, the
// flames, the shadows -- is sized from this one number. The Switch 2 has the
// CPU and the GPU for four times as many. a1.1.2 caps natural spawning at 15
// animals and 200 monsters, and draws a monster to 64 blocks.
#ifdef __SWITCH2__
constexpr int kMobBudget = 512;
#else
constexpr int kMobBudget = 128;
#endif
constexpr int kMobVertices = render::mobMaxVertices(kMobBudget);
// Armour is at most ten boxes a body; a held item is at most one sprite.
constexpr int kMaxArmourVertices = kMaxBodies * render::kArmourPreviewVertices;
constexpr int kMaxCarriedVertices = kMaxBodies * render::kMaxHeldItemVertices;
// The animals, the cage miniatures and the other players share one buffer and
// one draw. Each is given room of its own rather than the remainder, so a field
// of sheep cannot make a spawner's zombie or a visitor invisible.
constexpr int kMaxMobVertices = kMobVertices + render::kSpawnerMaxVertices
                                + kMaxBodies * render::kRemotePlayerVerticesEach;

// **The eye's block, folded into the matrix.** Every entity builder is handed
// this as its origin rather than the origin chunk the terrain uses: a
// `mesh::DetailVertex` position is a signed short, and in the entity encoding
// (core/render/entity_units.hpp) it reaches 164 blocks either way of this --
// 1/1024 of a block near it, coarser further out -- where a chunk-relative one
// would have to reach the whole render distance at one precision. Flooring
// keeps the translation exact in a float.
// **The hand's own near plane and its own slice of the depth buffer.**
//
// a1.1.2 clears the depth buffer before drawing the hand
// (`glClear(GL_DEPTH_BUFFER_BIT)` at offset 704 of `EntityRenderer`'s method), so the item can
// never be clipped by a wall the player is standing against. There is no
// mid-frame depth clear here either; the same effect comes from compressing
// this pass into the nearest twentieth of the depth range, which is a viewport
// depth range rather than a matrix.
//
// **A twentieth and not a hundredth**, because the hand still has to sort
// against *itself*: an extruded icon is a sixteenth of a block thick, and a
// twentieth of the range leaves about a dozen depth levels across it where a
// hundredth would leave two or three. The near plane is a1.1.2's 0.05, stated
// separately from the world's because the two are pinned to different things.
constexpr float kHeldNearPlane = 0.05f;
constexpr float kHeldDepthNear = 0.0f;
constexpr float kHeldDepthFar = 0.05f;

Mat4 foldTranslation(const Mat4& vp, float tx, float ty, float tz)
{
    Mat4 out = vp;
    for (int r = 0; r < 4; ++r) {
        out.m[r][3] = vp.m[r][0] * tx + vp.m[r][1] * ty + vp.m[r][2] * tz + vp.m[r][3];
    }
    return out;
}

void setColour(float* out, const world::SkyColour& c)
{
    out[0] = c.r;
    out[1] = c.g;
    out[2] = c.b;
    out[3] = 1.0f;
}

}  // namespace

// **Two buffers and a count.** See `Scratch` in the header for why there are
// two; the count is this frame's, written by `prepareFrame` and read by the two
// `drawWorld` calls that follow it.
bool Scratch::create(int maxVertices, usize stride)
{
    destroy();
    if (maxVertices <= 0 || stride == 0) {
        return false;
    }
    if (!store_.create(stride * usize(maxVertices))) {
        return false;
    }
    max_ = maxVertices;
    stride_ = stride;
    return true;
}

void Scratch::destroy()
{
    store_.destroy();
    max_ = 0;
    count_ = 0;
    stride_ = 0;
}

void Scratch::wrote(int parity, int vertices)
{
    count_ = vertices > 0 ? vertices : 0;
    if (count_ > 0) {
        store_.upload(parity, stride_ * usize(count_));
    }
}

bool Renderer::loadPipeline(Pipeline* pipeline, const char* vertex, const char* fragment,
                            VertexLayout layout, const char* name)
{
    if (!buildProgram(&pipeline->program, vertex, fragment, name)) {
        return false;
    }
    pipeline->layout = layout;
    const Program& program = pipeline->program;
    // world and detail split the matrix; sky and outline draw once a frame
    // and keep the whole thing in uMvp.
    pipeline->uMvp = uniformOf(program, "uViewProj");
    if (pipeline->uMvp < 0) {
        pipeline->uMvp = uniformOf(program, "uMvp");
    }
    pipeline->uOrigin = uniformOf(program, "uOrigin");
    pipeline->uFog = uniformOf(program, "uFog");
    pipeline->uEye = uniformOf(program, "uEye");
    pipeline->uSeam = uniformOf(program, "uSeam");
    pipeline->uSeamDir = uniformOf(program, "uSeamDir");
    pipeline->uFogColour = uniformOf(program, "uFogColour");
    pipeline->uColour = uniformOf(program, "uColour");
    pipeline->uAlphaRef = uniformOf(program, "uAlphaRef");
    pipeline->uCloudUv = uniformOf(program, "uCloudUv");
    pipeline->uCloudFade = uniformOf(program, "uCloudFade");
    pipeline->sAtlas = (uniformOf(program, "uAtlas") >= 0 || uniformOf(program, "uSource") >= 0)
                           ? 0
                           : -1;
    pipeline->sLightmap = uniformOf(program, "uLightmap") >= 0 ? 1 : -1;
    if (pipeline->uMvp < 0 && pipeline != &blit_) {
        logPrintf("renderer: %s has no view-projection uniform", name);
        return false;
    }
    pipeline->loaded = true;
    return true;
}

bool Renderer::init(const Config& config, const std::vector<u8>& terrainRgba)
{
    shutdown();
    config_ = config;

    if (!loadPipeline(&worldSolid_, shaders::kWorldVert, shaders::kWorld_solidFrag,
                      VertexLayout::World, "world solid")
        || !loadPipeline(&world_, shaders::kWorldVert, shaders::kWorldFrag, VertexLayout::World,
                      "world")
        || !loadPipeline(&detail_, shaders::kDetailVert, shaders::kDetailFrag,
                         VertexLayout::Detail, "detail")
        || !loadPipeline(&sky_, shaders::kSkyVert, shaders::kSkyFrag, VertexLayout::Detail, "sky")
        || !loadPipeline(&celestial_, shaders::kCelestialVert, shaders::kCelestialFrag,
                         VertexLayout::Detail, "celestial")
        || !loadPipeline(&outline_, shaders::kOutlineVert, shaders::kOutlineFrag,
                         VertexLayout::Line, "outline")
        || !loadPipeline(&blit_, shaders::kBlitVert, shaders::kBlitFrag, VertexLayout::Detail,
                         "blit")
        || !loadPipeline(&cloud_, shaders::kCloudVert, shaders::kCloudFrag, VertexLayout::Detail,
                         "cloud")
        || !loadPipeline(&shadow_, shaders::kDetailVert, shaders::kShadowFrag,
                         VertexLayout::Detail, "shadow")
        || !loadPipeline(&snow_, shaders::kSnowVert, shaders::kSnowFrag, VertexLayout::Detail,
                         "snow")) {
        return false;
    }

    // The terrain atlas, for the detail and translucent passes.
    if (terrainRgba.size() != texture::kAtlasBytes
        || !terrain_.create(texture::kAtlasEdge, texture::kAtlasEdge, Texture::Tiling::Tiled)) {
        logPrintf("renderer: terrain atlas missing or out of memory");
        return false;
    }
    terrain_.upload(terrainRgba.data());

    // The cube atlas: every tile a cube face shows, three copies across in a
    // gutter, so a greedy-merged quad can repeat it -- core/mesh/cube_atlas.hpp.
    if (!cube_.create(mesh::kCubeAtlasEdge, mesh::kCubeAtlasEdge, Texture::Tiling::Tiled)) {
        logPrintf("renderer: cube atlas out of memory");
        return false;
    }
    for (int y = 0; y < mesh::kCubeAtlasEdge; ++y) {
        u8* out = cube_.row(y);
        for (int x = 0; x < mesh::kCubeAtlasEdge; ++x) {
            int ax = 0, ay = 0;
            if (mesh::cubeAtlasSource(x, y, &ax, &ay)) {
                std::memcpy(out + x * 4, &terrainRgba[(usize(ay) * texture::kAtlasEdge + ax) * 4], 4);
            } else {
                std::memset(out + x * 4, 0, 4);
            }
        }
    }
    cube_.flush();

    // 16 x 16: block light across, sky light down.
    if (!lightmap_.create(16, 16)
        || !items_[0].create(texture::kAtlasEdge, texture::kAtlasEdge, Texture::Tiling::Tiled)
        // The three sheets only the entity passes sample, and the font a sign's
        // text comes off. All four are made here and filled by `applyPack`; a
        // pack that supplies none of them leaves them empty and the passes that
        // need them draw nothing, which is the same bargain the item sheet takes.
        || !entity_[0].create(texture::kEntitySheetWidth, texture::kEntitySheetHeight,
                           Texture::Tiling::Tiled)
        || !art_.create(texture::kAtlasEdge, texture::kAtlasEdge, Texture::Tiling::Tiled)
        || !armour_.create(texture::kArmourSheetEdge, texture::kArmourSheetEdge,
                           Texture::Tiling::Tiled)
        || !particleSheet_.create(texture::kParticleSheetEdge, texture::kParticleSheetEdge,
                                  Texture::Tiling::Tiled)
        || !font_.create(texture::kFontEdge, texture::kFontEdge, Texture::Tiling::Tiled)
        || !waterOverlay_.create(texture::kWaterOverlayEdge, texture::kWaterOverlayEdge,
                                 Texture::Tiling::Tiled)) {
        return false;
    }
    lightmapSubtracted_ = -1;
    writeLightmap(0);

    // shadow.png: the stand-in until `setShadowSheet` brings the pack's.
    if (!shadowSheet_.create(texture::kShadowSheetEdge, texture::kShadowSheetEdge,
                             Texture::Tiling::Tiled)) {
        return false;
    }
    {
        std::vector<u8> disc;
        texture::buildDevArtShadow(&disc);
        shadowSheet_.upload(disc.data());
    }

    // snow.png: filled by `setSnowSheet`; none without it.
    if (!snowSheet_.create(texture::kSnowSheetWidth, texture::kSnowSheetHeight,
                           Texture::Tiling::Tiled)) {
        return false;
    }

    // The blit's four corners: clip space at 1024 units to the edge, the whole
    // source across. Written once -- nothing about it depends on the frame.
    if (!blitVerts_.create(4 * sizeof(mesh::DetailVertex))) {
        return false;
    }
    {
        mesh::DetailVertex* v = static_cast<mesh::DetailVertex*>(blitVerts_.data(0));
        const i16 kEdge = 1024, kUv = 16384;
        // Counter-clockwise from the bottom left. A GL texture's first row is
        // its bottom, so v runs the way y does.
        const i16 xs[4] = {-kEdge, kEdge, kEdge, -kEdge};
        const i16 ys[4] = {-kEdge, -kEdge, kEdge, kEdge};
        const i16 us[4] = {0, kUv, kUv, 0};
        const i16 vs[4] = {0, 0, kUv, kUv};
        for (int i = 0; i < 4; ++i) {
            v[i] = {};
            v[i].x = xs[i];
            v[i].y = ys[i];
            v[i].z = 0;
            v[i].u = us[i];
            v[i].v = vs[i];
        }
        blitVerts_.upload(0, 4 * sizeof(mesh::DetailVertex));
    }

    // The sky never changes shape, so it is built once into GPU memory.
    const int maxSky = render::kSkyVertexCount;
    if (!skyVerts_.create(usize(maxSky) * sizeof(mesh::DetailVertex))) {
        return false;
    }
    skyVertexCount_ = render::buildSky(static_cast<mesh::DetailVertex*>(skyVerts_.data(0)), maxSky);
    skyVerts_.upload(0, usize(skyVertexCount_) * sizeof(mesh::DetailVertex));

    // **The cloud grid changes only with the render distance** -- see
    // core/render/cloud_mesh.hpp -- so it is built here and again by
    // `setMeshDistance`. The texture is filled by `setCloudSheet`.
    if (!clouds_.create(texture::kCloudSheetEdge, texture::kCloudSheetEdge,
                        Texture::Tiling::Tiled)
        || !buildCloudGrid()) {
        return false;
    }

    // **Every frame-built buffer, in one place.** Together they are a little
    // under a megabyte of memory -- two copies of some twenty-eight thousand
    // 16-byte vertices -- allocated when the renderer starts and never again:
    // nothing here allocates on a frame.
    constexpr usize kDetail = sizeof(mesh::DetailVertex);
    constexpr usize kLine = sizeof(render::OutlineVertex);
    const bool buffers =
        outlineBuf_.create(render::kOutlineLineVertexCount, kLine)
        && breakBuf_.create(render::kBreakOverlayMaxVertices, kDetail)
        && itemBuf_.create(kMaxItemVertices, kDetail)
        && particleBuf_.create(kMaxParticleVertices, kDetail)
        && fallingBuf_.create(render::kFallingBlockMaxVertices, kDetail)
        && tntBuf_.create(render::kPrimedTntMaxVertices, kDetail)
        && tntFlashBuf_.create(render::kPrimedTntFlashMaxVertices, kLine)
        && paintingBuf_.create(kMaxPaintingVertices, kDetail)
        && arrowBuf_.create(render::kArrowMaxVertices, kDetail)
        && boatBuf_.create(render::kBoatMaxVertices, kDetail)
        && cartBuf_.create(render::kMinecartMaxVertices, kDetail)
        && cartBlockBuf_.create(render::kMinecartBlockMaxVertices, kDetail)
        && mobBuf_.create(kMaxMobVertices, kDetail)
        && mobShellBuf_.create(render::mobShellMaxVertices(kMobBudget), kDetail)
        && mobEyeBuf_.create(render::mobEyeMaxVertices(kMobBudget), kDetail)
        && fireBuf_.create(render::entityFireMaxVertices(kMobBudget), kDetail)
        && signBuf_.create(render::kSignMaxVertices, kDetail)
        && heldBuf_.create(render::kMaxHeldItemVertices, kDetail)
        && bodyArmourBuf_.create(kMaxArmourVertices, kDetail)
        && bodyHeldBuf_[0].create(kMaxCarriedVertices, kDetail)
        && bodyHeldBuf_[1].create(kMaxCarriedVertices, kDetail)
        && waterOverlayBuf_.create(render::kWaterOverlayVertices, kDetail)
        && fireOverlayBuf_.create(render::kFireOverlayVertices, kDetail)
        && insideBlockBuf_.create(render::kInsideBlockOverlayVertices, kDetail)
        && shadowBuf_.create(render::shadowMaxVertices(kMobBudget), kDetail)
        && snowBuf_.create(render::kSnowMaxVertices, kDetail);
    if (!buffers) {
        logPrintf("renderer: no memory for the frame buffers");
        return false;
    }

    // **The flames over a burning player's view never change shape** -- see
    // core/render/fire_overlay.hpp -- so they are built once here, into both
    // of the scratch buffer's parities, rather than every frame `drawFireOverlay`
    // runs the way the water overlay's quad (which does move) is.
    for (int parity = 0; parity < 2; ++parity) {
        auto* verts = static_cast<mesh::DetailVertex*>(fireOverlayBuf_.write(parity));
        const int count = render::buildFireOverlay(verts, fireOverlayBuf_.max());
        fireOverlayBuf_.wrote(parity, count);
    }

    setWorldTime(0, 0.0f);
    return true;
}

bool Renderer::setAtlas(const std::vector<u8>& terrainRgba)
{
    if (terrainRgba.size() != texture::kAtlasBytes || !terrain_.valid() || !cube_.valid()) {
        return false;
    }
    terrain_.upload(terrainRgba.data());
    for (int y = 0; y < mesh::kCubeAtlasEdge; ++y) {
        u8* out = cube_.row(y);
        for (int x = 0; x < mesh::kCubeAtlasEdge; ++x) {
            int ax = 0, ay = 0;
            if (mesh::cubeAtlasSource(x, y, &ax, &ay)) {
                std::memcpy(out + x * 4, &terrainRgba[(usize(ay) * texture::kAtlasEdge + ax) * 4],
                            4);
            } else {
                std::memset(out + x * 4, 0, 4);
            }
        }
    }
    cube_.flush();
    solidCubesNeedAlphaTest_ = texture::solidCubeTilesHaveHoles(terrainRgba.data());
    // The whole of both surfaces has just gone out; nothing a tile push wrote
    // before the pack changed is still owed a copy.
    atlasDirtyFirst_ = atlasDirtyLast_ = -1;
    cubeDirtyFirst_ = cubeDirtyLast_ = -1;
    return true;
}

void Renderer::markAtlasRows(int* first, int* last, int y0, int rows)
{
    if (*first < 0 || y0 < *first) {
        *first = y0;
    }
    if (y0 + rows > *last) {
        *last = y0 + rows;
    }
}

// **The body of both tile pushes.** The terrain atlas and the items sheet are
// the same 256 x 256 of 16-texel tiles at the same pitch -- they have to be,
// because the mesher's UV convention does not know which sheet it is sampling
// -- so a run of tiles in one is the arithmetic of a run in the other.
bool Renderer::writeSheetTile(Texture* sheet, int* first, int* last, int tile, const u8* texels,
                              int across)
{
    constexpr int kPx = texture::kAtlasTilePixels;
    if (!sheet->valid() || texels == nullptr || across < 1 || tile < 0
        || tile + across > mesh::kAtlasTileCount) {
        return false;
    }
    const int x0 = (tile % texture::kAtlasTilesPerEdge) * kPx;
    const int y0 = (tile / texture::kAtlasTilesPerEdge) * kPx;
    // A run that would wrap onto the next row of tiles is not one the caller
    // meant: `tileSize = 2` names a square block, never a wrap.
    if (x0 + across * kPx > texture::kAtlasEdge) {
        return false;
    }
    for (int y = 0; y < kPx; ++y) {
        u8* out = sheet->row(y0 + y) + usize(x0) * 4;
        for (int n = 0; n < across; ++n) {
            std::memcpy(out + usize(n) * kPx * 4, texels + usize(y) * kPx * 4, usize(kPx) * 4);
        }
    }
    markAtlasRows(first, last, y0, kPx);
    return true;
}

bool Renderer::setAtlasTile(int tile, const u8* texels, int across)
{
    if (!writeSheetTile(&terrain_, &atlasDirtyFirst_, &atlasDirtyLast_, tile, texels, across)) {
        return false;
    }
    for (int n = 0; n < across; ++n) {
        setCubeSlotTile(tile + n, texels);
    }
    return true;
}

bool Renderer::setItemsTile(int tile, const u8* texels)
{
    // **Only if the pack had a sheet at all.** `hasItemSheet_` false means flat
    // items are not drawn in the world, so there is nothing for a needle to be
    // drawn on; the GUI consumers keep their own copies and are patched
    // separately.
    return hasItemSheet_
           && writeSheetTile(&items_[view_], &itemsDirtyFirst_[view_], &itemsDirtyLast_[view_],
                             tile, texels, 1);
}

void Renderer::setCubeSlotTile(int tile, const u8* texels)
{
    if (!cube_.valid()) {
        return;
    }
    const u8 slot = mesh::kCubeAtlas.slotOfTile[tile];
    if (slot == mesh::kNoCubeSlot) {
        return;
    }
    // The whole 64 x 64 slot: three copies of the tile side by side with an
    // 8-texel gutter either end, which is what `cubeSlotTexel` spells out and
    // what `setAtlas` builds the slot with in the first place.
    constexpr int kPx = texture::kAtlasTilePixels;
    const int x0 = int(slot % mesh::kCubeSlotsPerEdge) * mesh::kCubeSlotPixels;
    const int y0 = int(slot / mesh::kCubeSlotsPerEdge) * mesh::kCubeSlotPixels;
    for (int y = 0; y < mesh::kCubeSlotPixels; ++y) {
        u8* out = cube_.row(y0 + y) + usize(x0) * 4;
        const int ty = mesh::cubeSlotTexel(y);
        for (int x = 0; x < mesh::kCubeSlotPixels; ++x) {
            const int tx = mesh::cubeSlotTexel(x);
            std::memcpy(out + usize(x) * 4, texels + (usize(ty) * kPx + usize(tx)) * 4, 4);
        }
    }
    markAtlasRows(&cubeDirtyFirst_, &cubeDirtyLast_, y0, mesh::kCubeSlotPixels);
}

bool Renderer::setItemSheet(const std::vector<u8>& itemsRgba)
{
    hasItemSheet_ = itemsRgba.size() == texture::kAtlasBytes && items_[0].valid();
    if (hasItemSheet_) {
        packItems_ = itemsRgba;
        for (int view = 0; view < views_; ++view) {
            items_[view].upload(itemsRgba.data());
            itemsDirtyFirst_[view] = itemsDirtyLast_[view] = -1;
        }
    }
    return hasItemSheet_;
}

bool Renderer::setEntitySheet(const std::vector<u8>& entityRgba)
{
    hasEntitySheet_ = entityRgba.size() == texture::kEntitySheetBytes && entity_[0].valid();
    if (hasEntitySheet_) {
        packEntity_ = entityRgba;
        for (int view = 0; view < views_; ++view) {
            entity_[view].upload(entityRgba.data());
        }
        // The whole sheet was just replaced, remote skins and all: every slot is
        // owed to it again.
        forgetPlayerSkins();
    }
    return hasEntitySheet_;
}

bool Renderer::ensureViews(int count)
{
    count = count < kMaxViews ? count : kMaxViews;
    for (int view = views_; view < count; ++view) {
        if (!items_[view].create(texture::kAtlasEdge, texture::kAtlasEdge, Texture::Tiling::Tiled)
            || !entity_[view].create(texture::kEntitySheetWidth, texture::kEntitySheetHeight,
                                     Texture::Tiling::Tiled)) {
            logPrintf("renderer: no room for the sheets of view %d", view);
            return false;
        }
        for (Scratch* b : frameBuffers()) {
            if (!b->ensureCopies(2 * (view + 1))) {
                logPrintf("renderer: no room for the buffers of view %d", view);
                return false;
            }
        }
        if (hasItemSheet_) {
            items_[view].upload(packItems_.data());
        }
        if (hasEntitySheet_) {
            entity_[view].upload(packEntity_.data());
        }
        for (u32& revision : skinRevision_[view]) {
            revision = ~u32(0);
        }
        views_ = view + 1;
    }
    return views_ >= count;
}

void Renderer::syncPlayerSkins(const net::PlayerSkins& skins)
{
    if (!hasEntitySheet_ || !entity_[view_].valid()) {
        return;
    }
    for (int slot = 0; slot < net::PlayerSkins::kSlots; ++slot) {
        if (skinRevision_[view_][slot] == skins.revision(slot)) {
            continue;
        }
        int x0 = 0;
        int y0 = 0;
        const u8* page = skins.page(slot);
        if (page == nullptr || !texture::remoteSkinOrigin(slot, &x0, &y0)) {
            continue;
        }
        for (int y = 0; y < texture::kSkinPageHeight; ++y) {
            std::memcpy(entity_[view_].row(y0 + y) + usize(x0) * 4,
                        page + usize(y) * texture::kSkinPageWidth * 4,
                        usize(texture::kSkinPageWidth) * 4);
        }
        entity_[view_].flushRows(y0, texture::kSkinPageHeight);
        skinRevision_[view_][slot] = skins.revision(slot);
    }
}

void Renderer::forgetPlayerSkins()
{
    for (auto& view : skinRevision_) {
        for (u32& revision : view) {
            revision = ~u32(0);
        }
    }
}

void Renderer::forgetViewSkins()
{
    for (u32& revision : skinRevision_[view_]) {
        revision = ~u32(0);
    }
}

void Renderer::setPlayerPage(const u8* page)
{
    if (!hasEntitySheet_ || !entity_[view_].valid() || page == nullptr) {
        return;
    }
    int x0 = 0, y0 = 0;
    texture::skinOrigin(texture::EntitySkin::Player, &x0, &y0);
    for (int y = 0; y < texture::kSkinPageHeight; ++y) {
        std::memcpy(entity_[view_].row(y0 + y) + usize(x0) * 4,
                    page + usize(y) * texture::kSkinPageWidth * 4,
                    usize(texture::kSkinPageWidth) * 4);
    }
    entity_[view_].flushRows(y0, texture::kSkinPageHeight);
}

bool Renderer::setArtSheet(const std::vector<u8>& artRgba)
{
    hasArtSheet_ = artRgba.size() == texture::kAtlasBytes && art_.valid();
    if (hasArtSheet_) {
        art_.upload(artRgba.data());
    }
    return hasArtSheet_;
}

bool Renderer::setArmourSheet(const std::vector<u8>& armourRgba)
{
    hasArmourSheet_ = armourRgba.size() == texture::kArmourSheetBytes && armour_.valid();
    if (hasArmourSheet_) {
        armour_.upload(armourRgba.data());
    }
    return hasArmourSheet_;
}

bool Renderer::setParticleSheet(const std::vector<u8>& particleRgba)
{
    hasParticleSheet_ =
        particleRgba.size() == texture::kParticleSheetBytes && particleSheet_.valid();
    if (hasParticleSheet_) {
        particleSheet_.upload(particleRgba.data());
    }
    return hasParticleSheet_;
}

bool Renderer::setShadowSheet(const std::vector<u8>& rgba)
{
    if (rgba.size() != texture::kShadowSheetBytes || !shadowSheet_.valid()) {
        return false;
    }
    shadowSheet_.upload(rgba.data());
    return true;
}

void Renderer::setMeshDistance(int chunks)
{
    config_.meshDistance = chunks;
    if (cloudGridRadius_ > 0) {
        buildCloudGrid();  // a failure leaves no grid, and drawClouds draws none
    }
}

bool Renderer::buildCloudGrid()
{
    const int radius = render::cloudGridRadius(float(config_.meshDistance) * 16.0f);
    if (radius == cloudGridRadius_ && cloudGridVertices_ > 0) {
        return true;
    }
    // Only a render distance change gets here, never a frame: the buffer grows
    // to the largest grid asked for and stays.
    const int needed = render::cloudGridVertices(radius);
    if (needed > cloudGridCapacity_) {
        cloudGridVertices_ = 0;
        cloudGridRadius_ = 0;
        cloudGridCapacity_ = 0;
        if (!cloudGrid_.create(usize(needed) * sizeof(mesh::DetailVertex))) {
            logPrintf("renderer: no room for a %d-slab cloud grid", radius);
            return false;
        }
        cloudGridCapacity_ = needed;
    }
    cloudGridVertices_ = render::buildCloudGrid(
        static_cast<mesh::DetailVertex*>(cloudGrid_.data(0)), cloudGridCapacity_, radius);
    cloudGrid_.upload(0, usize(cloudGridVertices_) * sizeof(mesh::DetailVertex));
    cloudGridRadius_ = cloudGridVertices_ > 0 ? radius : 0;
    return cloudGridVertices_ > 0;
}

bool Renderer::setCloudSheet(const std::vector<u8>& rgba)
{
    hasCloudSheet_ = rgba.size() == texture::kCloudSheetBytes && clouds_.valid();
    if (hasCloudSheet_) {
        clouds_.upload(rgba.data());
    }
    return hasCloudSheet_;
}

bool Renderer::setSnowSheet(const std::vector<u8>& rgba)
{
    hasSnowSheet_ = rgba.size() == texture::kSnowSheetBytes && snowSheet_.valid();
    if (hasSnowSheet_) {
        snowSheet_.upload(rgba.data());
    }
    return hasSnowSheet_;
}

bool Renderer::setWaterOverlay(const std::vector<u8>& overlayRgba)
{
    hasWaterOverlay_ =
        overlayRgba.size() == texture::kWaterOverlayBytes && waterOverlay_.valid();
    if (hasWaterOverlay_) {
        // **`glColor4f(b, b, b, 0.5F)`'s constant half, baked into the upload.**
        // The PICA original applies it as a texenv combiner stage; this has no
        // per-draw texture-alpha scale, and `detail.frag` already outputs the
        // sampled alpha unchanged for every other draw that shares it. Halving
        // the sheet's own alpha here is the same result under the sampler's
        // filtering, since scaling commutes with a linear interpolation.
        std::vector<u8> scaled = overlayRgba;
        for (usize i = 3; i < scaled.size(); i += 4) {
            scaled[i] = u8(float(scaled[i]) * render::kWaterOverlayAlpha + 0.5f);
        }
        waterOverlay_.upload(scaled.data());
    }
    return hasWaterOverlay_;
}

bool Renderer::setFont(const texture::FontImage& font)
{
    if (font.empty() || !font_.valid()) {
        return false;
    }
    // Kept as well as uploaded: `buildSignText` needs the glyph *widths* to lay
    // a line out, and those are not in the texture.
    fontImage_ = font;
    font_.upload(font.rgba.data());
    return true;
}

void Renderer::setScene(const play::EntityScene& scene, double eyeX, double eyeY, double eyeZ,
                        float viewYawDegrees, float partialTicks, float viewPitchDegrees)
{
    scene_ = scene;
    if (scene.world == nullptr) {
        cloudTicks_ = 0;  // RenderGlobal's counter starts again with the next world
    }
    eyeX_ = eyeX;
    eyeY_ = eyeY;
    eyeZ_ = eyeZ;
    viewYaw_ = viewYawDegrees;
    viewPitch_ = viewPitchDegrees;
    partial_ = partialTicks;
}

void Renderer::setHeldItem(item::ItemId item, float equipped, float swing, u8 light)
{
    heldVisible_ = true;
    heldItem_ = item;
    heldEquipped_ = equipped;
    heldSwing_ = swing;
    heldLight_ = light;
}

void Renderer::entityOrigin(double* x, double* y, double* z) const
{
    *x = std::floor(eyeX_);
    *y = std::floor(eyeY_);
    *z = std::floor(eyeZ_);
}

// Every buffer `prepareFrame` and `drawWorld` write, which is all of them but the
// flames': those never change.
std::vector<Scratch*> Renderer::frameBuffers()
{
    return {&outlineBuf_, &breakBuf_, &itemBuf_, &particleBuf_, &fallingBuf_, &tntBuf_,
            &tntFlashBuf_, &paintingBuf_, &arrowBuf_, &boatBuf_, &cartBuf_, &cartBlockBuf_,
            &mobBuf_, &mobShellBuf_, &mobEyeBuf_, &fireBuf_, &signBuf_, &heldBuf_,
            &waterOverlayBuf_, &insideBlockBuf_, &bodyArmourBuf_, &bodyHeldBuf_[0],
            &bodyHeldBuf_[1], &shadowBuf_, &snowBuf_};
}

void Renderer::shutdown()
{
    for (Pipeline* p :
         {&world_, &worldSolid_, &detail_, &sky_, &celestial_, &outline_, &blit_, &cloud_, &shadow_, &snow_}) {
        destroyProgram(&p->program);
        *p = Pipeline{};
    }
    for (Texture* t : {&terrain_, &cube_, &lightmap_, &art_, &armour_,
                       &particleSheet_, &font_, &waterOverlay_, &snowSheet_}) {
        t->destroy();
    }
    hasItemSheet_ = false;
    hasEntitySheet_ = false;
    hasArtSheet_ = false;
    hasArmourSheet_ = false;
    hasParticleSheet_ = false;
    hasWaterOverlay_ = false;
    hasSnowSheet_ = false;
    skyVerts_.destroy();
    cloudGrid_.destroy();
    cloudGridVertices_ = 0;
    cloudGridRadius_ = 0;
    cloudGridCapacity_ = 0;
    skyVertexCount_ = 0;
    blitVerts_.destroy();
    for (int view = 0; view < kMaxViews; ++view) {
        items_[view].destroy();
        entity_[view].destroy();
        worldTarget_[view].destroy();
    }
    view_ = 0;
    views_ = 1;
    for (Scratch* b : {&outlineBuf_, &breakBuf_, &itemBuf_, &particleBuf_, &fallingBuf_,
                       &tntBuf_, &tntFlashBuf_, &paintingBuf_, &arrowBuf_, &boatBuf_,
                       &cartBuf_, &cartBlockBuf_, &mobBuf_, &mobShellBuf_, &mobEyeBuf_,
                       &fireBuf_, &signBuf_, &heldBuf_, &waterOverlayBuf_, &bodyArmourBuf_,
                       &bodyHeldBuf_[0], &bodyHeldBuf_[1]}) {
        b->destroy();
    }
    scene_ = play::EntityScene{};
}

void Renderer::setSelection(const AABB* box)
{
    hasSelection_ = box != nullptr;
    if (box != nullptr) {
        selection_ = *box;
    }
}

void Renderer::setBreak(block::BlockId id, u8 metadata, int stage, i32 x, int y, i32 z)
{
    breakBlock_ = id;
    breakMeta_ = metadata;
    breakStage_ = stage;
    breakX_ = x;
    breakY_ = y;
    breakZ_ = z;
}

void Renderer::prepareFrame()
{
    MC_SECTION("render.prepare");
    frameParity_ = (frameParity_ + 1) % (2 * views_);

    // **The tiles a `TextureFX` rewrote this tick, into the GPU's copy.**
    // Queued behind the last frame's draws by the driver, so this copy is
    // behind every draw submitted for the last frame and in front of every
    // draw this frame submits -- which is the ordering "the tile changed, now
    // draw with it" needs, and the reason it belongs here and not inside
    // `drawWorld`, which runs twice.
    if (atlasDirtyFirst_ >= 0) {
        terrain_.flushRows(atlasDirtyFirst_, atlasDirtyLast_ - atlasDirtyFirst_);
        atlasDirtyFirst_ = atlasDirtyLast_ = -1;
    }
    if (cubeDirtyFirst_ >= 0) {
        cube_.flushRows(cubeDirtyFirst_, cubeDirtyLast_ - cubeDirtyFirst_);
        cubeDirtyFirst_ = cubeDirtyLast_ = -1;
    }
    if (itemsDirtyFirst_[view_] >= 0) {
        items_[view_].flushRows(itemsDirtyFirst_[view_],
                                itemsDirtyLast_[view_] - itemsDirtyFirst_[view_]);
        itemsDirtyFirst_[view_] = itemsDirtyLast_[view_] = -1;
    }

    outlineBuf_.clear();
    if (hasSelection_ && outlineBuf_.valid()) {
        auto* verts = static_cast<render::OutlineVertex*>(outlineBuf_.write(frameParity_));
        outlineBuf_.wrote(frameParity_,
                          render::buildOutlineLines(selection_, double(originChunkX_) * 16.0,
                                                    0.0, double(originChunkZ_) * 16.0, verts,
                                                    outlineBuf_.max()));
    }
    breakBuf_.clear();
    if (breakStage_ >= 0 && breakBuf_.valid()) {
        auto* verts = static_cast<mesh::DetailVertex*>(breakBuf_.write(frameParity_));
        breakBuf_.wrote(frameParity_, render::buildBreakOverlay(breakBlock_, breakMeta_,
                                                               breakStage_, verts,
                                                               breakBuf_.max(), 0.0));
    }
    prepareEntities();

    // **The hand**, which is built with the rest and not inside `drawWorld`:
    // that runs twice, for the television and the GamePad, and a draw is a
    // recorded command against an address the GPU reads later.
    heldMesh_ = render::HeldItemMesh{};
    if (heldVisible_ && heldBuf_.valid()) {
        heldMesh_ = render::buildHeldItem(
            heldItem_, heldEquipped_, heldSwing_, aspect_, heldLight_,
            static_cast<mesh::DetailVertex*>(heldBuf_.write(frameParity_)), heldBuf_.max());
        heldBuf_.wrote(frameParity_, heldMesh_.vertices);
    } else {
        heldBuf_.clear();
    }
}

// **One builder call per pool**, all of them into the eye's block and all of
// them once a frame -- `drawWorld` then runs twice, for the television and the
// GamePad, and reads what this wrote.
//
// **Every span of every buffer is built before any of them is drawn.** A draw is
// a recorded command against an address that the GPU does not read until the
// frame is submitted, so building over a span that has already been "drawn"
// draws the new geometry with the old texture. That is why the two- and
// three-sheet passes below fill disjoint parts of one buffer here rather than
// building and drawing a span at a time.
void Renderer::prepareEntities()
{
    for (Scratch* b : {&itemBuf_, &particleBuf_, &fallingBuf_, &tntBuf_, &tntFlashBuf_,
                       &paintingBuf_, &arrowBuf_, &boatBuf_, &cartBuf_, &cartBlockBuf_,
                       &mobBuf_, &mobShellBuf_, &mobEyeBuf_, &fireBuf_, &signBuf_, &bodyArmourBuf_,
                       &bodyHeldBuf_[0], &bodyHeldBuf_[1], &shadowBuf_, &snowBuf_}) {
        b->clear();
    }
    itemTerrainCount_ = 0;
    itemSheetCount_ = 0;
    particleSpan_[0] = particleSpan_[1] = particleSpan_[2] = 0;
    signBoardCount_ = 0;
    signTextCount_ = 0;
    if (scene_.world == nullptr) {
        return;  // no world open; nothing here exists
    }

    double ox = 0.0, oy = 0.0, oz = 0.0;
    entityOrigin(&ox, &oy, &oz);

    // **What the camera can see**, in the builders' own origin. Asked before
    // each pass's budget -- see core/render/entity_view.hpp.
    render::EntityView view(frustum_, ox - double(originChunkX_) * 16.0, oy,
                            oz - double(originChunkZ_) * 16.0);
    // **And where a1.1.2 measures its draw distances from**: the player's
    // interpolated position (`dm.e(F)`, whose `posY` is the eye). In first
    // person that is the camera. In the third-person views the camera is up to
    // four blocks back along the boom and the player is the body drawn in front
    // of it, whose feet plus 1.62 are that same `posY`.
    if (scene_.self != nullptr) {
        view.setEye(scene_.self->renderX(partial_) - ox,
                    scene_.self->renderY(partial_) + double(entity::kEyeHeight) - oy,
                    scene_.self->renderZ(partial_) - oz);
    } else {
        view.setEye(eyeX_ - ox, eyeY_ - oy, eyeZ_ - oz);
    }

    // **The camera basis a billboard is spanned by**, which the particles and
    // the name tags both want. 3DAlpha builds the horizontal half from the same
    // yaw, in radians there and degrees here; the vertical half is the view
    // matrix's own second row, which *is* the camera's up -- the projection
    // scales that row and nothing else, so normalising recovers it, lean and
    // all.
    render::Billboard basis{};
    {
        constexpr float kDeg = 3.14159265358979f / 180.0f;
        basis.rightX = std::cos(viewYaw_ * kDeg);
        basis.rightY = 0.0f;
        basis.rightZ = std::sin(viewYaw_ * kDeg);
        const float upX = viewProjection_.m[1][0], upY = viewProjection_.m[1][1],
                    upZ = viewProjection_.m[1][2];
        const float len = std::sqrt(upX * upX + upY * upY + upZ * upZ);
        const float k = len > 0.0f ? 1.0f / len : 0.0f;
        basis.upX = upX * k;
        basis.upY = upY * k;
        basis.upZ = upZ * k;
    }

    // **The particles, off three sheets.** Ten of a1.1.2's twelve kinds are
    // sprites on `particles.png`, a digging fleck is a quarter of a terrain
    // tile and the two breaking ones are a quarter of an item icon -- see
    // core/entity/particle.hpp. The three share one `DrawCutoff`, settled by the
    // first, which is the one handed the whole buffer as draw_budget.hpp asks.
    if (scene_.particles != nullptr && particleBuf_.valid()) {
        auto* verts = static_cast<mesh::DetailVertex*>(particleBuf_.write(frameParity_));
        const entity::ParticleSheet order[3] = {entity::ParticleSheet::Particles,
                                                entity::ParticleSheet::Terrain,
                                                entity::ParticleSheet::Items};
        render::DrawCutoff cutoff;
        int built = 0;
        for (int i = 0; i < 3; ++i) {
            // A pack with no `gui/items.png`, or a console with no memory for
            // `particles.png`, cannot draw those kinds. A missing sprite rather
            // than a lie, which is the call the dropped items already make.
            const bool have = order[i] == entity::ParticleSheet::Items    ? hasItemSheet_
                              : order[i] == entity::ParticleSheet::Particles
                                  ? hasParticleSheet_
                                  : true;
            if (!have) {
                continue;
            }
            particleSpan_[i] =
                render::buildParticles(*scene_.particles, basis, ox, oy, oz, partial_, order[i],
                                       verts + built, particleBuf_.max() - built, &cutoff, &view);
            built += particleSpan_[i];
        }
        particleBuf_.wrote(frameParity_, built);
    }

    // **The dropped items, off two.** A quarter-size spinning block out of the
    // terrain atlas, or a half-block sprite off `gui/items.png` turned to face
    // the camera. One cutoff for both: every entity belongs to exactly one
    // sheet, the first pass settles the distance against the whole buffer and
    // the second charges what is left, so the nearest items are the ones drawn.
    if (scene_.items != nullptr && itemBuf_.valid()) {
        auto* verts = static_cast<mesh::DetailVertex*>(itemBuf_.write(frameParity_));
        render::DrawCutoff cutoff;
        itemTerrainCount_ =
            render::buildItemEntities(*scene_.items, viewYaw_, ox, oy, oz, partial_,
                                      item::IconSheet::Terrain, verts, itemBuf_.max(), &cutoff, &view);
        itemSheetCount_ =
            hasItemSheet_ ? render::buildItemEntities(*scene_.items, viewYaw_, ox, oy, oz,
                                                      partial_, item::IconSheet::Items,
                                                      verts + itemTerrainCount_,
                                                      itemBuf_.max() - itemTerrainCount_,
                                                      &cutoff, &view)
                          : 0;
        // **Thrown snowballs ride the same sheet pass**, appended after the
        // dropped sprites: they are `gui/items.png` quads like those.
        if (hasItemSheet_ && scene_.snowballs != nullptr) {
            const int used = itemTerrainCount_ + itemSheetCount_;
            itemSheetCount_ += render::buildSnowballs(*scene_.snowballs, viewYaw_, viewPitch_, ox, oy, oz,
                                                      partial_, verts + used,
                                                      itemBuf_.max() - used, &view);
        }
        itemBuf_.wrote(frameParity_, itemTerrainCount_ + itemSheetCount_);
    }

    // Full-size terrain cubes, not turned to face anybody.
    if (scene_.fallingBlocks != nullptr && fallingBuf_.valid()) {
        fallingBuf_.wrote(
            frameParity_,
            render::buildFallingBlocks(
                *scene_.fallingBlocks, ox, oy, oz, partial_,
                static_cast<mesh::DetailVertex*>(fallingBuf_.write(frameParity_)),
                fallingBuf_.max(), &view));
    }

    // **TNT is two draws, because `hw` is two draws.** The cube is a falling
    // block that swells with the fuse; the white flash cannot be a colour on it,
    // because the detail pipeline modulates the atlas by the vertex colour and
    // modulation only darkens. The flash goes through the outline pipeline --
    // texture-free, blended, uniform-tinted -- which is a faithful reading of
    // disabling texturing and setting a white colour with the given alpha.
    //
    // **The tint is a uniform, so the flash is one draw per entity.** Each one's
    // geometry is built into its own slice of the buffer here and the alpha goes
    // beside it, because a draw cannot rebuild what an earlier draw is pointing
    // at.
    if (scene_.primedTnt != nullptr && tntBuf_.valid()) {
        tntBuf_.wrote(frameParity_,
                      render::buildPrimedTnt(
                          *scene_.primedTnt, ox, oy, oz, partial_,
                          static_cast<mesh::DetailVertex*>(tntBuf_.write(frameParity_)),
                          tntBuf_.max(), &view));
        int flashVertices = 0;
        tntFlashes_ = 0;
        if (tntFlashBuf_.valid()) {
            auto* verts = static_cast<render::OutlineVertex*>(tntFlashBuf_.write(frameParity_));
            const int live = scene_.primedTnt->count();
            for (int i = 0; i < live && tntFlashes_ < render::kPrimedTntFlashBudget; ++i) {
                const entity::PrimedTnt& e = (*scene_.primedTnt)[i];
                const int written = render::buildPrimedTntFlash(
                    e, ox, oy, oz, partial_, verts + flashVertices,
                    tntFlashBuf_.max() - flashVertices, &view);
                if (written == 0) {
                    continue;
                }
                tntFlashAlpha_[tntFlashes_] = render::primedTntFlashAlpha(e.fuse, partial_);
                tntFlashFirst_[tntFlashes_] = flashVertices;
                tntFlashCount_[tntFlashes_] = written;
                ++tntFlashes_;
                flashVertices += written;
            }
            tntFlashBuf_.wrote(frameParity_, flashVertices);
        }
    }

    // Paintings do not move and do not interpolate, so this is the pool and an
    // origin and nothing else.
    if (scene_.paintings != nullptr && hasArtSheet_ && paintingBuf_.valid()) {
        paintingBuf_.wrote(
            frameParity_,
            render::buildPaintings(
                *scene_.paintings, ox, oy, oz,
                static_cast<mesh::DetailVertex*>(paintingBuf_.write(frameParity_)),
                paintingBuf_.max(), &view));
    }

    // The three box models off the entity sheet. All of them are invisible
    // without it, every UV in them naming one of its pages.
    if (hasEntitySheet_) {
        if (scene_.arrows != nullptr && arrowBuf_.valid()) {
            arrowBuf_.wrote(
                frameParity_,
                render::buildArrows(*scene_.arrows, ox, oy, oz, partial_,
                                    static_cast<mesh::DetailVertex*>(
                                        arrowBuf_.write(frameParity_)),
                                    arrowBuf_.max(), &view));
        }
        if (scene_.boats != nullptr && boatBuf_.valid()) {
            boatBuf_.wrote(frameParity_,
                           render::buildBoats(*scene_.boats, ox, oy, oz, partial_,
                                              static_cast<mesh::DetailVertex*>(
                                                  boatBuf_.write(frameParity_)),
                                              boatBuf_.max(), &view));
        }
        if (scene_.minecarts != nullptr && cartBuf_.valid()) {
            cartBuf_.wrote(frameParity_,
                           render::buildMinecarts(*scene_.minecarts, *scene_.world, ox, oy, oz,
                                                  partial_,
                                                  static_cast<mesh::DetailVertex*>(
                                                      cartBuf_.write(frameParity_)),
                                                  cartBuf_.max(), &view));
        }
    }
    // **A chest or furnace cart's cargo is a terrain cube**, not a page of the
    // entity sheet, so it is a pass of its own and needs no sheet.
    if (scene_.minecarts != nullptr && cartBlockBuf_.valid()) {
        cartBlockBuf_.wrote(
            frameParity_,
            render::buildMinecartBlocks(
                *scene_.minecarts, *scene_.world, ox, oy, oz, partial_,
                static_cast<mesh::DetailVertex*>(cartBlockBuf_.write(frameParity_)),
                cartBlockBuf_.max(), &view));
    }

    // **The animals, the cages' miniatures and the other people, in one
    // buffer.** All three are box models off the entity sheet, so they cost one
    // bind and one draw call between them; each is given room of its own rather
    // than the remainder, so a field of sheep cannot hide a visitor.
    //
    // **Which animals were drawn is kept**, so the two blended passes below draw
    // the shell and the eyes of exactly those -- see `buildMobShells`.
    render::DrawCutoff mobsDrawn;
    if (hasEntitySheet_ && mobBuf_.valid()) {
        auto* verts = static_cast<mesh::DetailVertex*>(mobBuf_.write(frameParity_));
        int written = 0;
        if (scene_.mobs != nullptr) {
            written = render::buildMobs(*scene_.mobs, ox, oy, oz, partial_, verts, kMobVertices,
                                        &view, &mobsDrawn);
        }
        if (scene_.spawners != nullptr) {
            written += render::buildSpawnerMobs(*scene_.spawners, ox, oy, oz, partial_,
                                                verts + written, render::kSpawnerMaxVertices, &view);
        }
        render::PlayerPasses bodies;
        bodies.body = verts + written;
        bodies.bodyMax = kMaxMobVertices - written;
        if (bodyArmourBuf_.valid() && hasArmourSheet_) {
            bodies.armour = static_cast<mesh::DetailVertex*>(bodyArmourBuf_.write(frameParity_));
            bodies.armourMax = bodyArmourBuf_.max();
        }
        for (int sheet = 0; sheet < 2; ++sheet) {
            if (bodyHeldBuf_[sheet].valid() && (sheet == 0 || hasItemSheet_)) {
                bodies.held[sheet] =
                    static_cast<mesh::DetailVertex*>(bodyHeldBuf_[sheet].write(frameParity_));
                bodies.heldMax[sheet] = bodyHeldBuf_[sheet].max();
            }
        }
        if (scene_.players != nullptr) {
            syncPlayerSkins(scene_.players->skins());
            render::buildRemotePlayers(*scene_.players, ox, oy, oz, partial_, &bodies, &view);
        }
        if (scene_.self != nullptr) {
            render::buildSelfPlayer(*scene_.self, ox, oy, oz, partial_, &bodies);
        }
        written += bodies.bodyCount;
        bodyArmourBuf_.wrote(frameParity_, bodies.armourCount);
        bodyHeldBuf_[0].wrote(frameParity_, bodies.heldCount[0]);
        bodyHeldBuf_[1].wrote(frameParity_, bodies.heldCount[1]);
        mobBuf_.wrote(frameParity_, written);

        // **`gq`'s render pass 0**: the slime's outer jelly, the one thing in
        // the game that is neither opaque nor cut out -- its texels are alpha
        // 199 and the world's 0.1 alpha reference would pass all of them at full
        // opacity. Its own buffer, so the blended pass can run after everything
        // solid has gone down. And **`ok`'s render pass 0**: the spider's head
        // redrawn from the eye page, blended at `(1 - brightness) * 0.5`, whose
        // alpha the combiner computes out of the lightmap.
        if (scene_.mobs != nullptr) {
            mobShellBuf_.wrote(
                frameParity_,
                render::buildMobShells(
                    *scene_.mobs, ox, oy, oz, partial_,
                    static_cast<mesh::DetailVertex*>(mobShellBuf_.write(frameParity_)),
                    mobShellBuf_.max(), &view, &mobsDrawn));
            mobEyeBuf_.wrote(
                frameParity_,
                render::buildMobEyes(
                    *scene_.mobs, ox, oy, oz, partial_,
                    static_cast<mesh::DetailVertex*>(mobEyeBuf_.write(frameParity_)),
                    mobEyeBuf_.max(), &view, &mobsDrawn));
        }
    }

    // **Everything alight, in one buffer and one draw.** Every sheet is the same
    // tile of the same atlas, so a world with four things burning in it costs
    // one draw call rather than four -- see core/render/entity_fire_mesh.hpp.
    if (fireBuf_.valid()) {
        render::FireScene fire;
        fire.mobs = scene_.mobs;
        fire.items = scene_.items;
        fire.boats = scene_.boats;
        fire.minecarts = scene_.minecarts;
        fire.fallingBlocks = scene_.fallingBlocks;
        fire.primedTnt = scene_.primedTnt;
        fire.self = scene_.self;
        fireBuf_.wrote(frameParity_,
                       render::buildEntityFires(
                           fire, viewYaw_, ox, oy, oz, partial_,
                           static_cast<mesh::DetailVertex*>(fireBuf_.write(frameParity_)),
                           fireBuf_.max(), &view));
    }

    // **The signs, boards then text, in one buffer and two draws.** The board is
    // a page of the entity sheet and a glyph is a cell of the pack's font, so
    // the two cannot share a bind; they do share a cutoff, so a sign near enough
    // for a board is near enough for its words.
    if (scene_.signs != nullptr && hasEntitySheet_ && signBuf_.valid()) {
        auto* verts = static_cast<mesh::DetailVertex*>(signBuf_.write(frameParity_));
        render::DrawCutoff cutoff;
        signBoardCount_ = render::buildSignBoards(*scene_.signs, ox, oy, oz, verts,
                                                  signBuf_.max(), &cutoff, &view);
        signTextCount_ =
            fontImage_.empty()
                ? 0
                : render::buildSignText(*scene_.signs, fontImage_, ox, oy, oz,
                                        verts + signBoardCount_,
                                        signBuf_.max() - signBoardCount_, &cutoff, &view);
        // **The name over each head rides the sign's text span**, which is what
        // core/render/remote_player_mesh.hpp asks for: the font is already
        // bound, so a nametag costs no bind and no draw call of its own.
        if (scene_.players != nullptr && !fontImage_.empty()) {
            signTextCount_ += render::buildNameTags(
                *scene_.players, fontImage_, basis, ox, oy, oz, partial_,
                verts + signBoardCount_ + signTextCount_,
                signBuf_.max() - signBoardCount_ - signTextCount_);
        }
        signBuf_.wrote(frameParity_, signBoardCount_ + signTextCount_);
    }

    // **Shadows**, `Render.renderShadow` for every entity that casts one. Switchable.
    if (shadowsOn_ && scene_.world != nullptr && shadowBuf_.valid()) {
        auto* verts = static_cast<mesh::DetailVertex*>(shadowBuf_.write(frameParity_));
        shadowBuf_.wrote(frameParity_,
                         render::buildShadows(*scene_.world, play::shadowCasters(scene_), eyeX_,
                                              eyeY_, eyeZ_, ox, oy, oz, partial_, verts,
                                              shadowBuf_.max(), &view));
    }

    // **Falling snow**, `EntityRenderer.renderSnow`: only in a world that rolled `SnowCovered`.
    // The jar picks the columns from the camera entity's current position and
    // places them from its interpolated one; this has only the interpolated one,
    // so the cell choice and the fade lag by at most one tick of movement.
    if (scene_.world != nullptr && hasSnowSheet_ && snowBuf_.valid()) {
        render::SnowView snow;
        snow.posX = snow.camX = eyeX_;
        snow.posY = snow.camY = eyeY_;
        snow.posZ = snow.camZ = eyeZ_;
        snow.originX = ox;
        snow.originY = oy;
        snow.originZ = oz;
        snow.ticks = cloudTicks_;
        snow.partial = partial_;
        auto* verts = static_cast<mesh::DetailVertex*>(snowBuf_.write(frameParity_));
        snowBuf_.wrote(frameParity_, render::buildSnow(*scene_.world, snow, verts, snowBuf_.max()));
    }

    // **Not into `stats_`**, which `App` resets between the build and the two
    // draws: a count taken here would always read as zero by the time anything
    // asked for it. `drawEntities` copies it across instead, which is also
    // idempotent -- the world is drawn twice, for the television and the
    // GamePad, and this is one frame's geometry either way.
    entityVertices_ = 0;
    for (const Scratch* b : {&itemBuf_, &particleBuf_, &fallingBuf_, &tntBuf_, &paintingBuf_,
                             &arrowBuf_, &boatBuf_, &cartBuf_, &cartBlockBuf_, &mobBuf_,
                             &mobShellBuf_, &mobEyeBuf_, &fireBuf_, &signBuf_, &bodyArmourBuf_,
                             &bodyHeldBuf_[0], &bodyHeldBuf_[1]}) {
        entityVertices_ += b->count();
    }
}

// The state every entity pass runs under: the detail shader, the world's fog,
// the view-projection folded around the eye's block, both faces (a sprite is one
// quad seen from either side and a spinning block shows its back half the time),
// and a1.1.2's alpha test. The lightmap goes back on because the TNT flash
// leaves the outline pipeline bound behind it.
void Renderer::beginEntityPass(float unitScale)
{
    double ox = 0.0, oy = 0.0, oz = 0.0;
    entityOrigin(&ox, &oy, &oz);
    bind(detail_);
    const float fogEnd = fogEndBlocks();
    setFog(detail_, fogEnd * 0.25f, fogEnd);
    setMvp(detail_, viewProjection_);
    setOrigin(detail_, float(ox - double(originChunkX_) * 16.0), float(oy),
              float(oz - double(originChunkZ_) * 16.0), unitScale);
    if (detail_.sLightmap >= 0) {
        gfx::bindTexture(detail_.sLightmap, lightmap_.id(), Sampler::Nearest);
    }
    gfx::depth(true, true, gfx::Compare::LessEqual);
    gfx::cull(false);
    gfx::blend(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA,
               GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    setAlphaTest(true);
}

void Renderer::drawSpan(const Scratch& buffer, const Texture& sheet, int first, int count)
{
    if (count < 4 || !buffer.valid() || !sheet.valid()) {
        return;
    }
    if (detail_.sAtlas >= 0) {
        gfx::bindTexture(detail_.sAtlas, sheet.id(), Sampler::Nearest);
    }
    // **The whole buffer, with the span as a first vertex**, which is what
    // `drawPass` already does for a section's detail range.
    gfx::draw(buffer.buffer(frameParity_), current_->layout, Primitive::Quads, u32(first),
              u32(count));
    ++stats_.drawCalls;
    stats_.quads += usize(count) / 4;
}

// **`EntityRenderer.renderWorld`'s entity block**, in `RenderGlobal`'s order and
// in the place it holds there: after the opaque terrain and *before* the
// translucent pass, so that water in front of a cow hides it and water behind it
// does not. Each pool is one draw, or two where it has two sheets.
void Renderer::drawEntities()
{
    if (scene_.world == nullptr) {
        return;
    }
    drawShadows();
    // Everything in this pass is written in the entity encoding.
    beginEntityPass(render::kEntityUnitScale);

    // The particles first: `particles.png`, then the terrain flecks, then the
    // item ones.
    drawSpan(particleBuf_, particleSheet_, 0, particleSpan_[0]);
    drawSpan(particleBuf_, terrain_, particleSpan_[0], particleSpan_[1]);
    drawSpan(particleBuf_, items_[view_], particleSpan_[0] + particleSpan_[1], particleSpan_[2]);

    drawSpan(itemBuf_, terrain_, 0, itemTerrainCount_);
    drawSpan(itemBuf_, items_[view_], itemTerrainCount_, itemSheetCount_);

    drawSpan(fallingBuf_, terrain_, 0, fallingBuf_.count());
    drawSpan(tntBuf_, terrain_, 0, tntBuf_.count());
    drawSpan(paintingBuf_, art_, 0, paintingBuf_.count());
    drawSpan(arrowBuf_, entity_[view_], 0, arrowBuf_.count());
    drawSpan(boatBuf_, entity_[view_], 0, boatBuf_.count());
    drawSpan(cartBuf_, entity_[view_], 0, cartBuf_.count());
    drawSpan(cartBlockBuf_, terrain_, 0, cartBlockBuf_.count());
    drawSpan(mobBuf_, entity_[view_], 0, mobBuf_.count());
    drawSpan(bodyArmourBuf_, armour_, 0, bodyArmourBuf_.count());
    drawSpan(bodyHeldBuf_[0], terrain_, 0, bodyHeldBuf_[0].count());
    drawSpan(bodyHeldBuf_[1], items_[view_], 0, bodyHeldBuf_[1].count());

    // **The two blended mob passes.** Depth writes go off and the test relaxes
    // to `LEQUAL`: both redraw geometry that the pass above has already written
    // at exactly this depth, so a strict `LESS` would reject every fragment. The
    // alpha test goes off with them -- the jelly is alpha 199 everywhere and the
    // 0.1 reference would pass all of it opaque, which was the whole bug the
    // 3DS build found. Writes stay off so neither leaves a surface behind.
    if (mobShellBuf_.count() >= 4 || mobEyeBuf_.count() >= 4) {
        gfx::depth(true, false, gfx::Compare::LessEqual);
        setAlphaTest(false);
        drawSpan(mobShellBuf_, entity_[view_], 0, mobShellBuf_.count());
        drawSpan(mobEyeBuf_, entity_[view_], 0, mobEyeBuf_.count());
        gfx::depth(true, true, gfx::Compare::LessEqual);
        setAlphaTest(true);
    }

    drawSpan(fireBuf_, terrain_, 0, fireBuf_.count());

    // The signs and the names over the other players' heads.
    drawSpan(signBuf_, entity_[view_], 0, signBoardCount_);
    drawSpan(signBuf_, font_, signBoardCount_, signTextCount_);

    drawPrimedTntFlash();
    // The colour write mask goes back to the world's, which every pass after
    // this one sets for itself but which `drawWorld` must not be left holding.
    gfx::blendOff();
}

// The white half of the TNT pass. Split out because everything in it is state
// the textured half must not inherit, and because the loop is one draw per
// entity rather than one for the lot.
void Renderer::drawPrimedTntFlash()
{
    if (tntFlashes_ == 0 || !tntFlashBuf_.valid()) {
        return;
    }
    double ox = 0.0, oy = 0.0, oz = 0.0;
    entityOrigin(&ox, &oy, &oz);
    // The flash is plain floats in blocks, so the eye's block is folded into
    // the matrix rather than carried as a separate origin: the outline pipeline
    // has no uOrigin.
    const Mat4 mvp = foldTranslation(viewProjection_,
                                     float(ox - double(originChunkX_) * 16.0), float(oy),
                                     float(oz - double(originChunkZ_) * 16.0));
    bind(outline_);
    setMvp(outline_, mvp);
    // **Depth test on, writes off, and `LEQUAL` rather than `LESS`.** This
    // redraws the same vertices through the same matrix, so its fragments land
    // at exactly the depth the textured pass wrote and a strict comparison
    // would reject all of them -- the flash would never appear. `hw` expands
    // nothing, so nothing here does either.
    gfx::depth(true, false, gfx::Compare::LessEqual);
    gfx::cull(false);
    setAlphaTest(false);
    // `hw` asks for `GL_SRC_ALPHA, GL_DST_ALPHA`, which on a buffer with no
    // destination alpha is not what it reads as; the ordinary over-blend is
    // what the effect looks like on a real client.
    gfx::blend(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA,
               GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    for (int i = 0; i < tntFlashes_; ++i) {
        if (outline_.uColour >= 0) {
            // `glColor4f(1.0F, 1.0F, 1.0F, f1)`.
            const float colour[4] = {1.0f, 1.0f, 1.0f, tntFlashAlpha_[i]};
            gfx::uniform4(outline_.uColour, colour, 1);
        }
        gfx::draw(tntFlashBuf_.buffer(frameParity_), VertexLayout::Line, Primitive::Triangles,
                  u32(tntFlashFirst_[i]), u32(tntFlashCount_[i]));
        ++stats_.drawCalls;
    }
}

// a1.1.2's destroy stages multiplied into the block: GL_DST_COLOR,
// GL_SRC_COLOR, depth-tested and not written, out of the terrain atlas.
void Renderer::drawBreak()
{
    if (breakBuf_.count() < 4) {
        return;
    }
    bind(detail_);
    const float fogEnd = fogEndBlocks();
    setFog(detail_, fogEnd * 0.25f, fogEnd);
    const float tx = float(double(breakX_) - double(originChunkX_) * 16.0);
    const float tz = float(double(breakZ_) - double(originChunkZ_) * 16.0);
    setMvp(detail_, viewProjection_);
    setOrigin(detail_, tx, float(breakY_), tz);
    gfx::depth(true, false, gfx::Compare::LessEqual);
    gfx::cull(true);
    setAlphaTest(false);
    gfx::blend(GL_DST_COLOR, GL_SRC_COLOR,
               GL_DST_ALPHA, GL_SRC_ALPHA);
    // `glPolygonOffset(-3, -3)`, as the jar does, instead of growing the boxes.
    gfx::polygonOffset(-3.0f, -3.0f);
    gfx::draw(breakBuf_.buffer(frameParity_), VertexLayout::Detail, Primitive::Quads, 0,
              u32(breakBuf_.count()));
    gfx::polygonOffset(0.0f, 0.0f);
    gfx::blendOff();
    ++stats_.drawCalls;
}

// a1.1.2's selection box: twelve lines two pixels wide, black at 0.4 alpha,
// blended, depth-tested, no depth writes -- `RenderGlobal.drawSelectionBox`
// without the PICA200's triangle substitute, because GL draws lines.
void Renderer::drawSelection()
{
    if (outlineBuf_.count() <= 0) {
        return;
    }
    bind(outline_);
    setMvp(outline_, viewProjection_);
    if (outline_.uColour >= 0) {
        const float colour[4] = {0.0f, 0.0f, 0.0f, 0.4f};
        gfx::uniform4(outline_.uColour, colour, 1);
    }
    gfx::depth(true, false, gfx::Compare::LessEqual);
    gfx::cull(false);
    setAlphaTest(false);
    gfx::lineWidth(render::kOutlineLineWidth);
    gfx::blend(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA,
               GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    gfx::draw(outlineBuf_.buffer(frameParity_), VertexLayout::Line, Primitive::Lines, 0,
              u32(outlineBuf_.count()));
    gfx::blendOff();
    gfx::lineWidth(1.0f);
    ++stats_.drawCalls;
}

void Renderer::writeLightmap(int subtracted)
{
    if (subtracted == lightmapSubtracted_ || !lightmap_.valid()) {
        return;
    }
    lightmapSubtracted_ = subtracted;
    for (int sky = 0; sky < 16; ++sky) {
        u8* row = lightmap_.row(sky);
        for (int block = 0; block < 16; ++block) {
            const int level = world::effectiveLightLevel(sky, block, subtracted);
            const u8 v = u8(world::lightBrightness(level) * 255.0f + 0.5f);
            row[block * 4 + 0] = v;
            row[block * 4 + 1] = v;
            row[block * 4 + 2] = v;
            row[block * 4 + 3] = 255;
        }
    }
    lightmap_.flush();
}

void Renderer::setWorldTime(i64 timeTicks, float partialTicks, world::FogMedium medium,
                            float fogBrightness)
{
    const world::ViewFog fog =
        world::viewFog(timeTicks, partialTicks, config_.meshDistance, medium, fogBrightness);
    setColour(fogColour_, fog.colour);
    fogDensityExp2_ = fog.density > 0.0f ? fog.density * 1.4426950408889634f : 0.0f;  // log2(e)
    setColour(cloudColour_, world::cloudColour(timeTicks, partialTicks));
    const world::SkyColour sky = world::skyColour(timeTicks, partialTicks);
    setColour(skyColour_, sky);
    setColour(voidColour_, render::voidPlaneColour(sky));
    celestialAngle_ = world::celestialAngle(timeTicks, partialTicks);
    starBrightness_ = world::starBrightness(timeTicks, partialTicks);
    writeLightmap(world::skyLightSubtracted(timeTicks, partialTicks));
}

void Renderer::setCamera(const play::Camera& camera, float aspect)
{
    aspect_ = aspect > 0.0f ? aspect : aspect_;
    fovDegrees_ = camera.fovDegrees > 0.0f ? camera.fovDegrees : config_.fovDegrees;
    originChunkX_ = i32(std::floor(camera.x / 16.0));
    originChunkZ_ = i32(std::floor(camera.z / 16.0));
    const Vec3 eye{float(camera.x - double(originChunkX_) * 16.0), float(camera.y),
                   float(camera.z - double(originChunkZ_) * 16.0)};
    eyeFog_[0] = eye.x;
    eyeFog_[1] = eye.y;
    eyeFog_[2] = eye.z;
    // **Far enough to clip nothing that is loaded.** The far plane cuts by depth
    // along the view axis, but the loaded chunks are a square whose corners lie
    // up to sqrt(2) times further than its edges, so at a diagonal glance a
    // plane at the edge distance sliced through terrain, even mid-polygon.
    const Mat4 projection =
        perspective(fovDegrees_, aspect, kNearPlane, play::farPlaneFor(config_.meshDistance));
    // The lean goes between the projection and the view, which is where GL put
    // it -- outside the camera's own rotation, inside the projection.
    // **The held item is drawn under the same effects** (`EntityRenderer.b(F, I)`
    // calls hurtCameraEffect and setupViewBobbing too), so `drawHeldItem` keeps them.
    handEffect_ = play::cameraEffects(camera);
    const Mat4 view = multiply(handEffect_, lookView(eye, camera.yaw, camera.pitch));
    const Mat4 skyView = multiply(handEffect_, lookView(Vec3{}, camera.yaw, camera.pitch));
    viewProjection_ = multiply(projection, view);
    skyViewProjection_ = multiply(projection, skyView);
    frustum_.setFromViewProjection(viewProjection_, ClipRange::NegativeOneToOne);
    frustum_.setOrigin(originChunkX_, originChunkZ_);
}

void Renderer::bind(const Pipeline& pipeline)
{
    current_ = &pipeline;
    gfx::use(pipeline.program);
}

// `EntityRenderer`'s method's two modes, as one uniform: `GL_LINEAR` in x/y, or -- while the
// head is in water or lava -- `GL_EXP` in z with the line zeroed instead, which
// is what the vertex shader's `max` needs to pick it up exclusively. See
// shaders/detail.vert and world.vert, and core/world/view_fog.hpp for why the
// two never mix.
void Renderer::setFog(const Pipeline& pipeline, float start, float end)
{
    if (pipeline.uFog >= 0) {
        float fog[4];
        if (fogDensityExp2_ > 0.0f) {
            fog[0] = 0.0f;
            fog[1] = 0.0f;
            fog[2] = fogDensityExp2_;
            fog[3] = 0.0f;
        } else {
            const float slope = end > start ? 1.0f / (end - start) : 0.0f;
            fog[0] = slope;
            fog[1] = -start * slope;
            fog[2] = 0.0f;
            fog[3] = 0.0f;
        }
        gfx::uniform4(pipeline.uFog, fog, 1);
    }
    if (pipeline.uEye >= 0) {
        gfx::uniform4(pipeline.uEye, eyeFog_, 1);
    }
    if (pipeline.uFogColour >= 0) {
        gfx::uniform4(pipeline.uFogColour, fogColour_, 1);
    }
}

void Renderer::setMvp(const Pipeline& pipeline, const Mat4& mvp)
{
    gfx::uniform4(pipeline.uMvp, &mvp.m[0][0], 4);
}

void Renderer::setAlphaTest(bool enabled)
{
    if (current_ != nullptr) {
        gfx::uniform1(current_->uAlphaRef, enabled ? kAlphaRef : -1.0f);
    }
}

void Renderer::setOrigin(const Pipeline& pipeline, float x, float y, float z, float unitScale)
{
    if (pipeline.uOrigin < 0) {
        return;
    }
    // **w says how `shaders/detail.vert` counts a position.** A positive w is
    // the size of one unit as a multiple of 1/1024: 1 for the meshers and the
    // overlays, and what a menu preview asks. `render::kEntityUnitScale` (zero)
    // is the entity encoding every entity builder writes, signs included:
    // 1/1024 near the eye and coarser out to a1.1.2's draw distances -- see
    // core/render/entity_units.hpp. `world.vert` ignores it.
    const float origin[4] = {x, y, z, unitScale};
    gfx::uniform4(pipeline.uOrigin, origin, 1);
}

// **`RenderGlobal.renderSky`, in the original's order**: the sky plane, then the
// sun, the moon and the stars added over it, then the plane below. Nothing here
// writes depth, so the order is the occlusion: the void plane comes last to
// cover whatever of the celestial half is under the horizon.
void Renderer::drawSky()
{
    if (!skyVerts_.valid() || skyVertexCount_ <= 0) {
        return;
    }
    bind(sky_);
    // Depth is pinned to 1.0 by sky.vert: test against what the opaque passes
    // wrote, never write, so only uncovered pixels are shaded.
    gfx::depth(true, false, gfx::Compare::LessEqual);
    gfx::cull(false);
    gfx::blendOff();
    setAlphaTest(false);

    const float fogEnd = fogEndBlocks();
    setFog(sky_, fogEnd * render::kSkyFogStartScale, fogEnd * render::kSkyFogEndScale);
    setMvp(sky_, skyViewProjection_);

    if (sky_.uColour >= 0) {
        gfx::uniform4(sky_.uColour, skyColour_, 1);
    }
    gfx::draw(skyVerts_.buffer(0), VertexLayout::Detail, Primitive::Quads, render::kSkyPlaneFirst,
              render::kSkyPlaneVertices);
    ++stats_.drawCalls;

    drawCelestial();

    bind(sky_);
    gfx::blendOff();
    setFog(sky_, fogEnd * render::kSkyFogStartScale, fogEnd * render::kSkyFogEndScale);
    setMvp(sky_, skyViewProjection_);
    if (sky_.uColour >= 0) {
        gfx::uniform4(sky_.uColour, voidColour_, 1);
    }
    gfx::draw(skyVerts_.buffer(0), VertexLayout::Detail, Primitive::Quads, render::kVoidPlaneFirst,
              render::kVoidPlaneVertices);
    ++stats_.drawCalls;
}

// The half of the sky that turns: one rotation about the world's X axis, no fog,
// and added (`glBlendFunc(GL_ONE, GL_ONE)`) rather than blended. Depth and
// culling are as `drawSky` set them; it states its own blend again afterwards.
void Renderer::drawCelestial()
{
    const float angle = celestialAngle_ * 6.28318530717958648f;
    const float s = std::sin(angle), c = std::cos(angle);
    Mat4 turn = Mat4::identity();  // glRotatef(celestialAngle * 360, 1, 0, 0)
    turn.m[1][1] = c;
    turn.m[1][2] = -s;
    turn.m[2][1] = s;
    turn.m[2][2] = c;
    const Mat4 mvp = multiply(skyViewProjection_, turn);

    // The target's alpha is left as it is.
    gfx::blend(GL_ONE, GL_ONE, GL_ZERO, GL_ONE);

    const Texture& sheet = entity_[view_];
    if (hasEntitySheet_ && sheet.valid() && celestial_.sAtlas >= 0) {
        bind(celestial_);
        setMvp(celestial_, mvp);
        gfx::bindTexture(celestial_.sAtlas, sheet.id(), Sampler::Nearest);
        // The moon's quad follows the sun's in the buffer: one draw for both.
        static_assert(render::kMoonFirst == render::kSunFirst + render::kSunVertices);
        gfx::draw(skyVerts_.buffer(0), VertexLayout::Detail, Primitive::Quads, render::kSunFirst,
                  render::kSunVertices + render::kMoonVertices);
        ++stats_.drawCalls;
    }

    // Exactly zero by day, which is the original's own `if`.
    if (starBrightness_ > 0.0f && sky_.uColour >= 0) {
        bind(sky_);
        setMvp(sky_, mvp);
        if (sky_.uFog >= 0) {
            const float none[4] = {0.0f, 0.0f, 0.0f, 0.0f};
            gfx::uniform4(sky_.uFog, none, 1);
        }
        const float colour[4] = {starBrightness_, starBrightness_, starBrightness_, 1.0f};
        gfx::uniform4(sky_.uColour, colour, 1);
        gfx::draw(skyVerts_.buffer(0), VertexLayout::Detail, Primitive::Quads, render::kStarsFirst,
                  render::kStarVertices);
        ++stats_.drawCalls;
    }
}

// **`Render.renderShadow`**, drawn for each entity right after its model in the jar and
// here all together before the entity pass: blended, depth-tested, depth writes
// off, fog on. The quads carry their own alpha; see shaders/shadow.frag.
void Renderer::drawShadows()
{
    if (!shadowsOn_ || shadowBuf_.count() < 4 || !shadow_.loaded || scene_.world == nullptr) {
        return;
    }
    double ox = 0.0, oy = 0.0, oz = 0.0;
    entityOrigin(&ox, &oy, &oz);
    bind(shadow_);
    const float fogEnd = fogEndBlocks();
    setFog(shadow_, fogEnd * 0.25f, fogEnd);
    setMvp(shadow_, viewProjection_);
    setOrigin(shadow_, float(ox - double(originChunkX_) * 16.0), float(oy),
              float(oz - double(originChunkZ_) * 16.0));
    setAlphaTest(true);
    if (shadow_.sAtlas >= 0) {
        gfx::bindTexture(shadow_.sAtlas, shadowSheet_.id(), Sampler::Nearest);
    }
    if (shadow_.sLightmap >= 0) {
        gfx::bindTexture(shadow_.sLightmap, lightmap_.id(), Sampler::Nearest);
    }
    gfx::depth(true, false, gfx::Compare::LessEqual);
    gfx::cull(false);
    gfx::blend(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    gfx::draw(shadowBuf_.buffer(frameParity_), VertexLayout::Detail, Primitive::Quads, 0,
              u32(shadowBuf_.count()));
    ++stats_.drawCalls;
    stats_.quads += usize(shadowBuf_.count()) / 4;
    gfx::depth(true, true, gfx::Compare::LessEqual);
}

// **`RenderGlobal.renderClouds` (the fancy path, e.c(F)V)**, which `EntityRenderer`
// calls after the translucent pass with fog on and the depth mask on. The grid
// is drawn twice: first with colour writes off, so only the nearest slab face
// survives at each pixel, then in colour. See core/render/cloud_mesh.hpp.
void Renderer::drawClouds()
{
    if (!cloudsOn_ || !hasCloudSheet_ || cloudGridVertices_ < 4 || scene_.world == nullptr
        || !cloud_.loaded) {
        return;
    }
    const render::CloudFrame frame =
        render::cloudFrame(eyeX_, eyeY_, eyeZ_, cloudTicks_, partial_);

    bind(cloud_);
    const float fogEnd = fogEndBlocks();
    setFog(cloud_, fogEnd * 0.25f, fogEnd);
    setMvp(cloud_, skyViewProjection_);
    setAlphaTest(true);
    if (cloud_.uOrigin >= 0) {
        const float origin[4] = {frame.offsetX, frame.height, frame.offsetZ, 0.0f};
        gfx::uniform4(cloud_.uOrigin, origin, 1);
    }
    if (cloud_.uCloudUv >= 0) {
        const float uv[4] = {frame.u0, frame.v0, frame.drawBottom ? 0.0f : 1.0f,
                             frame.drawTop ? 0.0f : 1.0f};
        gfx::uniform4(cloud_.uCloudUv, uv, 1);
    }
    if (cloud_.uCloudFade >= 0) {
        const render::CloudFade fade = render::cloudFade(fogEnd, cloudGridRadius_);
        const float span = fade.end - fade.start;
        const float values[4] = {fade.start, fade.end, span > 0.0f ? 1.0f / span : 1.0f, 0.0f};
        gfx::uniform4(cloud_.uCloudFade, values, 1);
    }
    if (cloud_.uColour >= 0) {
        gfx::uniform4(cloud_.uColour, cloudColour_, 1);
    }
    if (cloud_.sAtlas >= 0) {
        gfx::bindTexture(cloud_.sAtlas, clouds_.id(), Sampler::Repeat);
    }
    gfx::depth(true, true, gfx::Compare::LessEqual);
    gfx::cull(false);
    gfx::blend(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);

    gfx::colourMask(false);
    gfx::draw(cloudGrid_.buffer(0), VertexLayout::Detail, Primitive::Quads, 0,
              u32(cloudGridVertices_));
    gfx::colourMask(true);
    gfx::draw(cloudGrid_.buffer(0), VertexLayout::Detail, Primitive::Quads, 0,
              u32(cloudGridVertices_));
    stats_.drawCalls += 2;
    stats_.quads += usize(cloudGridVertices_) / 2;
    gfx::blendOff();
}

// **`EntityRenderer.renderSnow` (iq.h)**: crossed quads round the camera, blended,
// alpha-tested, no fog, drawn after the clouds and before the hand. Depth writes
// stay on, as the jar leaves them.
void Renderer::drawSnow()
{
    if (snowBuf_.count() < 4 || !snow_.loaded || !hasSnowSheet_ || scene_.world == nullptr) {
        return;
    }
    double ox = 0.0, oy = 0.0, oz = 0.0;
    entityOrigin(&ox, &oy, &oz);
    bind(snow_);
    setMvp(snow_, viewProjection_);
    setOrigin(snow_, float(ox - double(originChunkX_) * 16.0), float(oy),
              float(oz - double(originChunkZ_) * 16.0));
    setAlphaTest(true);
    if (snow_.sAtlas >= 0) {
        gfx::bindTexture(snow_.sAtlas, snowSheet_.id(), Sampler::Repeat);
    }
    gfx::depth(true, true, gfx::Compare::LessEqual);
    gfx::cull(false);
    gfx::blend(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    gfx::draw(snowBuf_.buffer(frameParity_), VertexLayout::Detail, Primitive::Quads, 0,
              u32(snowBuf_.count()));
    ++stats_.drawCalls;
    stats_.quads += usize(snowBuf_.count()) / 4;
    gfx::blendOff();
}

void Renderer::drawPass(const render::ChunkRenderer& chunks, Pass pass)
{
    if (pass != Pass::Cube) {
        drawRanges(chunks, pass, detail_, CubePart::Whole);
    } else if (solidCubesNeedAlphaTest_) {
        drawRanges(chunks, pass, world_, CubePart::Whole);
    } else {
        // **Solid faces through a shader with no `discard` in it**, because
        // the driver gives up early depth for a whole program that has one,
        // whether or not it ever runs. The mesher writes a section's cutout
        // faces after its solid ones (`MeshRanges`), so the nine faces in ten
        // that need no alpha test go first, and the rest follow through the
        // ordinary program.
        drawRanges(chunks, pass, worldSolid_, CubePart::Solid);
        drawRanges(chunks, pass, world_, CubePart::Cutout);
    }
}

void Renderer::drawRanges(const render::ChunkRenderer& chunks, Pass pass, const Pipeline& pipeline,
                          CubePart part)
{
    bind(pipeline);

    const float fogEnd = fogEndBlocks();
    setFog(pipeline, fogEnd * 0.25f, fogEnd);
    // Once for the pass; only uOrigin moves per section.
    setMvp(pipeline, viewProjection_);
    if (pipeline.sAtlas >= 0) {
        gfx::bindTexture(pipeline.sAtlas, pass == Pass::Cube ? cube_.id() : terrain_.id(), Sampler::Nearest);
    }
    if (pipeline.sLightmap >= 0) {
        gfx::bindTexture(pipeline.sLightmap, lightmap_.id(), Sampler::Nearest);
    }
    if (pass == Pass::Cube) {
        // The seam growth: a constant fraction of a pixel at any distance,
        // with a floor for large quads close up. 3DAlpha's numbers, with the
        // focal length taken from this screen's height instead of 240 lines.
        constexpr float kSeamPixels = 0.125f;
        constexpr float kSeamFloorBlocks = 1.0f / 1024.0f;
        // **The height the world is rasterised at**, not the panel's: a 1080p
        // panel drawing a 720-line world has 720 pixels for the seam to be a
        // fraction of, and sizing it off 1080 would leave the slivers open by
        // a third.
        const float lines = worldHeight_ > 0 ? float(worldHeight_) : float(config_.viewportHeight);
        const float focalPixels =
            lines * 0.5f / std::tan(fovDegrees_ * (3.14159265358979f / 360.0f));
        const float seam[4] = {kSeamPixels / focalPixels, kSeamFloorBlocks,
                               0.0f, 0.0f};
        if (pipeline.uSeam >= 0) {
            gfx::uniform4(pipeline.uSeam, seam, 1);
        }
        if (pipeline.uSeamDir >= 0) {
            float dirs[mesh::kSeamTableSize * 4];
            for (int s = 0; s < mesh::kSeamTableSize; ++s) {
                const mesh::SeamDirection d = mesh::seamDirection(s);
                dirs[s * 4 + 0] = float(d.x);
                dirs[s * 4 + 1] = float(d.y);
                dirs[s * 4 + 2] = float(d.z);
                dirs[s * 4 + 3] = 0.0f;
            }
            gfx::uniform4(pipeline.uSeamDir, dirs, mesh::kSeamTableSize);
        }
    }

    switch (pass) {
    case Pass::Cube:
        // Faces are wound counter-clockwise seen from outside
        // (core/mesh/vertex.hpp), and the GL of this port is the reference for which way that
        // is -- checked by capture. **A buried camera looks exactly like
        // inverted culling** (from inside rock you see the caves), which is
        // how this was once "fixed" to CW and turned the world inside out.
        gfx::depth(true, true, gfx::Compare::Less);
        // **Cutout cubes are drawn two-sided.** Leaves hide the faces between
        // two leaf blocks (side_rule.hpp), so a canopy is only its outer
        // skin, and with back faces culled you look through the holes of the
        // near skin at nothing. Without culling the far side of the skin
        // shows its inner face instead -- a canopy that reads as solid for
        // no extra quads, only the fragments of faces that were already
        // there. Glass and the spawner cage share the part and are
        // unharmed: their back faces sit behind their own front ones.
        gfx::cull(part != CubePart::Cutout);
        gfx::blendOff();
        // **The alpha test is on here too**, and switching it off was a bug
        // this pass looked immune to. A cube face is a full quad of the atlas,
        // so a *cutout* cube -- glass (49), the fancy leaves (52), the mob
        // spawner's cage (65) -- carries its shape in its transparency and
        // nothing else; an untested fragment writes `rgba(0,0,0,0)` as opaque
        // black, which is a solid dark block where the player expects to see
        // through. 3DAlpha hit the same latent bug from the other end, on the
        // torch, and recorded it in docs/status.md S30: `iq.class` does
        // enabling the alpha test with a threshold of 0.1 once at
        // startup and calls neither again, so the test is on for **every pass
        // in the game** and there is no judgement call to make.
        //
        // The reason to hesitate is early-Z, which this pass carrying 97 % of
        // the world's geometry is where it would show; the PICA disables it
        // under an alpha test and Latte's HiZ (`cafe::enableHiZ`) is in the
        // same position. On the 3DS the cost measured as nothing, because that
        // renderer never reached the fragment stage in quantity. Here it is
        // only paid by the faces that need it; see `drawPass`.
        setAlphaTest(true);
        break;
    case Pass::Detail:
        gfx::depth(true, true, gfx::Compare::Less);
        gfx::cull(false);
        gfx::blendOff();
        setAlphaTest(true);
        break;
    case Pass::Translucent:
        gfx::depth(true, false, gfx::Compare::LessEqual);
        gfx::cull(false);
        gfx::blend(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA,
                   GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
        setAlphaTest(false);
        break;
    }

    const render::VboPool& pool = chunks.pool();
    const std::vector<render::VisibleSection>& list = chunks.drawList();
    const int count = int(list.size());
    const bool reversed = pass == Pass::Translucent;
    const bool batched = gfx::canBaseVertex();
    bool vertexStateSet = false;
    for (int i = 0; i < count; ++i) {
        const render::VisibleSection& section = list[reversed ? count - 1 - i : i];
        if (section.slot == render::SectionField::kNoMesh || !pool.resident(section.slot)
            || pool.generation(section.slot) != section.slotGeneration) {
            if (part != CubePart::Cutout) {
                ++stats_.staleSkipped;
            }
            continue;
        }
        const mesh::MeshRanges& ranges = pool.ranges(section.slot);
        if (pass == Pass::Cube && ranges.cubeFormat != mesh::CubeFormat::Vertices) {
            continue;  // the 3DS geometry-shader format; never selected here
        }
        const usize stride = pass == Pass::Cube ? sizeof(mesh::WorldVertex)
                                                : sizeof(mesh::DetailVertex);
        const usize cubeBytes = part == CubePart::Whole    ? ranges.cubeBytes
                                : part == CubePart::Cutout ? ranges.cutoutCubeBytes
                                                           : ranges.solidCubeBytes();
        const usize bytes = pass == Pass::Cube     ? cubeBytes
                            : pass == Pass::Detail ? ranges.detailBytes
                                                   : ranges.translucentBytes;
        const usize offset = pass == Pass::Cube
                                 ? (part == CubePart::Cutout ? ranges.solidCubeBytes() : 0)
                             : pass == Pass::Detail ? ranges.detailOffset()
                                                    : ranges.translucentOffset();
        const u32 vertices = u32(bytes / stride);
        if (vertices == 0) {
            continue;
        }
        // The slot's own GL buffer, and the pass as a first vertex: the detail
        // and translucent ranges start on a 16-byte boundary, which is a whole
        // number of 16-byte DetailVertex strides.
        const u32 first = u32(offset / stride);
        const BufferRef block = allocator_->refOf(pool.data(section.slot));
        setOrigin(pipeline, float(section.chunkX - originChunkX_) * 16.0f,
                  float(section.sectionY) * 16.0f,
                  float(section.chunkZ - originChunkZ_) * 16.0f);
        if (batched && block.offset % stride == 0) {
            // **Vertex state set once for the pass**, then an indexed draw with a
            // base vertex per section -- see `gfx::bindVertices`.
            if (!vertexStateSet) {
                gfx::bindVertices(block.buffer, pipeline.layout);
                vertexStateSet = true;
            }
            gfx::drawQuadsFrom(u32(block.offset / stride) + first, vertices);
        } else {
            gfx::draw(block.buffer, pipeline.layout, Primitive::Quads, first, vertices,
                      block.offset);
            vertexStateSet = false;
        }
        ++stats_.drawCalls;
        stats_.quads += vertices / 4;
        // A section is counted once, by whichever part draws it first.
        if (pass == Pass::Cube && (part != CubePart::Cutout || ranges.solidCubeBytes() == 0)) {
            ++stats_.sections;
        }
    }

    if (pass == Pass::Translucent) {
        gfx::blendOff();
    }
}

// **`ItemRenderer`'s method -- renderItemInFirstPerson**, and three things about it are not
// the world's:
//
// **One: it is drawn with the projection alone.** `renderHand` calls
// `glLoadIdentity()` on the modelview and then this, so the item never sees the
// camera's position or its heading -- the geometry comes out of the builder in
// camera space already. The origin is therefore zero and the matrix is a
// perspective and nothing else.
//
// **Two: its own near plane**, equal to the world's since that came down to
// a1.1.2's 0.05, and stated separately because the two are pinned to different
// things.
//
// **Three: its own slice of the depth buffer**, which is this port's answer to
// the `glClear(GL_DEPTH_BUFFER_BIT)` the original does first. See the constants.
void Renderer::drawHeldItem(int width, int height)
{
    if (heldMesh_.vertices < 4 || !heldBuf_.valid()) {
        return;
    }
    // **A pack with no `gui/items.png` draws no held sprite**, which is the same
    // answer the dropped items give: there is no fallback here that would not be
    // a lie about what the player is holding. The skin cannot be missing the
    // same way -- `buildEntitySkins` lays its stand-in down before it reads a
    // pack -- so an empty hand with no `char.png` is a black arm and not no arm.
    const Texture* sheet = &terrain_;
    if (heldMesh_.sheet == render::HeldSheet::Items) {
        if (!hasItemSheet_) {
            return;
        }
        sheet = &items_[view_];
    } else if (heldMesh_.sheet == render::HeldSheet::PlayerSkin) {
        if (!hasEntitySheet_) {
            return;
        }
        sheet = &entity_[view_];
    }

    bind(detail_);
    // **No fog on the hand**, which `renderHand` does by drawing it after
    // `glDisable(GL_FOG)`. The vertex shader writes `clamp(w * x + y, 0, 1)`
    // into the alpha and the pixel shader mixes *towards the fog colour* by it,
    // so a zero slope with a **zero** offset is "clear at any distance" -- an
    // offset of one is the opposite, and paints the hand as a flat sky-coloured
    // silhouette, which is what it did.
    if (detail_.uFog >= 0) {
        const float clear[4] = {0.0f, 0.0f, 0.0f, 0.0f};
        gfx::uniform4(detail_.uFog, clear, 1);
    }
    if (detail_.uFogColour >= 0) {
        gfx::uniform4(detail_.uFogColour, fogColour_, 1);
    }
    const float farPlane = float(config_.meshDistance + 1) * 16.0f;
    setMvp(detail_, multiply(perspective(fovDegrees_, aspect_, kHeldNearPlane, farPlane),
                             handEffect_));
    setOrigin(detail_, 0.0f, 0.0f, 0.0f);
    if (detail_.sLightmap >= 0) {
        gfx::bindTexture(detail_.sLightmap, lightmap_.id(), Sampler::Nearest);
    }
    if (detail_.sAtlas >= 0) {
        gfx::bindTexture(detail_.sAtlas, sheet->id(), Sampler::Nearest);
    }
    // **Culling off and the depth test on**, which is what the detail passes
    // already run under: the sprite's two faces and its sixty-four edge strips
    // are wound the class file's way rather than this renderer's, and depth is
    // what sorts them instead.
    gfx::viewport(0, 0, width, height);
    gfx::depthRange(kHeldDepthNear, kHeldDepthFar);
    gfx::depth(true, true, gfx::Compare::Less);
    gfx::cull(false);
    gfx::blendOff();
    setAlphaTest(true);
    gfx::draw(heldBuf_.buffer(frameParity_), VertexLayout::Detail, Primitive::Quads, 0,
              u32(heldMesh_.vertices));
    ++stats_.drawCalls;
    stats_.quads += usize(heldMesh_.vertices) / 4;
    // The whole range back, for whatever is drawn onto this panel next -- the
    // blit, the GUI, or the other screen's world.
    gfx::viewport(0, 0, width, height);
    gfx::depthRange(0.0f, 1.0f);
}

// **The flames over a burning player's view** -- `ItemRenderer`'s method, which
// `renderOverlays` runs straight after the hand with the modelview still at
// identity. The hand's own pass with two differences: the fixed geometry
// `core/render/fire_overlay.cpp` built once at startup (the flames move
// because the tick loop keeps rewriting the two fire tiles under them, the
// same free ride the block fire and the compass get -- see the animated tiles
// entry in docs/current-work.md -- not because anything here rebuilds the
// quad), and no depth write, so nothing drawn after this can be hidden by it.
//
// **One platform deviation.** a1.1.2 draws this blended at a flat 0.9 alpha
// (`glColor4f(1, 1, 1, 0.9F)`), which the 3DS expresses as a texenv combiner
// constant -- a per-draw multiply the blend here has no
// equivalent of, and editing detail.frag to add one would change every other
// draw that shares it (see its own header: it "must match world.vert exactly
// or a flower is lit differently"). The fire tile is a hard cutout with no
// partial alpha in the first place -- terrain.png draws it 0 or 255, never
// between -- so this draws it alpha-tested instead, the same as the block
// fire and the held item: fully opaque rather than 10 % see-through. Not
// measured against a Cemu capture; the shape and the tiles it animates with
// are the same either way.
void Renderer::drawFireOverlay(int width, int height)
{
    if (!burning_ || fireOverlayBuf_.count() < 4 || !fireOverlayBuf_.valid()) {
        return;
    }

    bind(detail_);
    // No fog, exactly as drawHeldItem: this rides on the screen, not the world.
    if (detail_.uFog >= 0) {
        const float clear[4] = {0.0f, 0.0f, 0.0f, 0.0f};
        gfx::uniform4(detail_.uFog, clear, 1);
    }
    if (detail_.uFogColour >= 0) {
        gfx::uniform4(detail_.uFogColour, fogColour_, 1);
    }
    const float farPlane = float(config_.meshDistance + 1) * 16.0f;
    setMvp(detail_, perspective(fovDegrees_, aspect_, kHeldNearPlane, farPlane));
    setOrigin(detail_, 0.0f, 0.0f, 0.0f);
    if (detail_.sLightmap >= 0) {
        gfx::bindTexture(detail_.sLightmap, lightmap_.id(), Sampler::Nearest);
    }
    if (detail_.sAtlas >= 0) {
        gfx::bindTexture(detail_.sAtlas, terrain_.id(), Sampler::Nearest);
    }
    // **The hand's own slice of depth, and the hand's own near plane.** The
    // original draws this after the hand's depth clear with the test still on,
    // so a held item nearer than the sheets covers them; writing no depth is
    // what keeps the flames from mattering to anything drawn after.
    gfx::viewport(0, 0, width, height);
    gfx::depthRange(kHeldDepthNear, kHeldDepthFar);
    gfx::depth(true, false, gfx::Compare::Less);
    gfx::cull(false);
    gfx::blendOff();
    setAlphaTest(true);
    const int count = fireOverlayBuf_.count();
    gfx::draw(fireOverlayBuf_.buffer(0), VertexLayout::Detail, Primitive::Quads, 0,
              u32(count));
    ++stats_.drawCalls;
    stats_.quads += usize(count) / 4;
    // The whole range back, for whatever draws onto this panel next.
    gfx::viewport(0, 0, width, height);
    gfx::depthRange(0.0f, 1.0f);
}

// **The block over the view** while the eye is inside an opaque one -- the quad the
// jar draws with the colour 0.1 and blending off, after the flames and before the
// water. Depth-tested against the hand's slice like the flames, writing none.
void Renderer::drawInsideBlockOverlay(int width, int height)
{
    if (insideBlockTile_ < 0 || !insideBlockBuf_.valid()) {
        return;
    }
    auto* verts = static_cast<mesh::DetailVertex*>(insideBlockBuf_.write(frameParity_));
    const int count = render::buildInsideBlockOverlay(insideBlockTile_, verts,
                                                      insideBlockBuf_.max());
    insideBlockBuf_.wrote(frameParity_, count);
    if (count < render::kInsideBlockOverlayVertices) {
        return;
    }

    bind(detail_);
    if (detail_.uFog >= 0) {
        const float clear[4] = {0.0f, 0.0f, 0.0f, 0.0f};
        gfx::uniform4(detail_.uFog, clear, 1);
    }
    if (detail_.uFogColour >= 0) {
        gfx::uniform4(detail_.uFogColour, fogColour_, 1);
    }
    const float farPlane = float(config_.meshDistance + 1) * 16.0f;
    setMvp(detail_, perspective(fovDegrees_, aspect_, kHeldNearPlane, farPlane));
    setOrigin(detail_, 0.0f, 0.0f, 0.0f);
    if (detail_.sLightmap >= 0) {
        gfx::bindTexture(detail_.sLightmap, lightmap_.id(), Sampler::Nearest);
    }
    if (detail_.sAtlas >= 0) {
        gfx::bindTexture(detail_.sAtlas, terrain_.id(), Sampler::Nearest);
    }
    gfx::viewport(0, 0, width, height);
    gfx::depthRange(0.0f, 1.0f);
    gfx::depth(false, false, gfx::Compare::Always);
    gfx::cull(false);
    gfx::blendOff();
    setAlphaTest(false);
    gfx::draw(insideBlockBuf_.buffer(frameParity_), VertexLayout::Detail, Primitive::Quads, 0,
              u32(count));
    ++stats_.drawCalls;
    stats_.quads += usize(count) / 4;
}

// **The water over the view** while the head is under it -- `ItemRenderer`'s method, the
// last thing `renderOverlays` draws, straight after the flames. The hand's own
// pass with three differences: its own sheet, wrapped rather than clamped
// since the UVs scroll past its edge as the camera turns; no depth test at
// all, because the original clears depth before the hand and this sheet sits
// in front of everything, the hand included; and real alpha blending rather
// than a cutout, since the point is to see the world through it. See
// core/render/water_overlay.hpp.
void Renderer::drawWaterOverlay(int width, int height)
{
    if (!underwater_ || !hasWaterOverlay_ || !waterOverlayBuf_.valid()) {
        return;
    }
    auto* verts = static_cast<mesh::DetailVertex*>(waterOverlayBuf_.write(frameParity_));
    const int count = render::buildWaterOverlayQuad(waterYaw_, waterPitch_, waterLight_, verts,
                                                     waterOverlayBuf_.max());
    waterOverlayBuf_.wrote(frameParity_, count);
    if (count < render::kWaterOverlayVertices) {
        return;
    }

    bind(detail_);
    // No fog: this rides on the screen, not in the world -- see drawHeldItem.
    if (detail_.uFog >= 0) {
        const float clear[4] = {0.0f, 0.0f, 0.0f, 0.0f};
        gfx::uniform4(detail_.uFog, clear, 1);
    }
    if (detail_.uFogColour >= 0) {
        gfx::uniform4(detail_.uFogColour, fogColour_, 1);
    }
    const float farPlane = float(config_.meshDistance + 1) * 16.0f;
    setMvp(detail_, perspective(fovDegrees_, aspect_, kHeldNearPlane, farPlane));
    setOrigin(detail_, 0.0f, 0.0f, 0.0f);
    if (detail_.sLightmap >= 0) {
        gfx::bindTexture(detail_.sLightmap, lightmap_.id(), Sampler::Nearest);
    }
    if (detail_.sAtlas >= 0) {
        gfx::bindTexture(detail_.sAtlas, waterOverlay_.id(), Sampler::Repeat);
    }
    gfx::viewport(0, 0, width, height);
    gfx::depthRange(0.0f, 1.0f);
    gfx::depth(false, false, gfx::Compare::Always);
    gfx::cull(false);
    gfx::blend(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA,
               GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    setAlphaTest(false);
    gfx::draw(waterOverlayBuf_.buffer(frameParity_), VertexLayout::Detail, Primitive::Quads, 0,
              u32(count));
    ++stats_.drawCalls;
    stats_.quads += usize(count) / 4;
}

RenderTarget* Renderer::targetFor(const Display& display)
{
    if (display.height <= 0) {
        return nullptr;
    }
    // Native (0), or a height at or over the panel's, is the panel itself: no target
    // and no blit. A part of the window has one always: the passes set the viewport
    // themselves, from a corner of their own.
    const bool part = display.windowHeight > 0;
    const bool native = display.renderHeight <= 0 || display.renderHeight >= display.height;
    if (native && !part) {
        return nullptr;
    }
    // The panel's aspect, so the camera matrix does not have to know about any
    // of this: 1920 x 1080 at 720 becomes 1280 x 720 and the projection is
    // unchanged.
    const int height = native ? display.height : display.renderHeight;
    const int width = (display.width * height + display.height / 2) / display.height;
    RenderTarget& own = worldTarget_[view_];
    if (own.width() != width || own.height() != height) {
        if (!own.create(width, height)) {
            // Out of memory for the target is not a reason not to draw: fall
            // back to the panel.
            logPrintf("renderer: no %dx%d world target; drawing at %dx%d", width, height,
                         display.width, display.height);
            own.destroy();
            return nullptr;
        }
        logPrintf("renderer: view %d at %dx%d onto a %dx%d panel", view_, width, height,
                     display.width, display.height);
    }
    return &own;
}

void Renderer::blit(const Display& display, const RenderTarget& target)
{
    gfx::bindWindow();
    if (display.windowHeight > 0) {
        gfx::viewport(display.x, display.windowHeight - display.y - display.height,
                      display.width, display.height);
    }
    gfx::depthRange(0.0f, 1.0f);

    bind(blit_);
    if (blit_.sAtlas >= 0) {
        gfx::bindTexture(blit_.sAtlas, target.texture(), Sampler::Linear);
    }
    // Every pixel is written, so there is nothing to test against and nothing
    // to blend with; the depth buffer is left alone for the GUI that follows.
    gfx::depth(false, false, gfx::Compare::Always);
    gfx::cull(false);
    gfx::blendOff();
    setAlphaTest(false);
    gfx::draw(blitVerts_.buffer(0), VertexLayout::Detail, Primitive::Quads, 0, 4);
}

void Renderer::drawWorld(const render::ChunkRenderer& chunks, const Display& display)
{
    RenderTarget* target = targetFor(display);
    if (target == nullptr && display.windowHeight > 0) {
        return;  // no room for a part's: it stays black rather than cover the others
    }
    if (target != nullptr) {
        target->bind(fogColour_);
        worldHeight_ = target->height();
    } else {
        gfx::bindWindow();
        gfx::clear(fogColour_[0], fogColour_[1], fogColour_[2], 1.0f);
        worldHeight_ = display.height;
    }
    gfx::depthRange(0.0f, 1.0f);
    stats_.worldWidth = target != nullptr ? target->width() : display.width;
    stats_.worldHeight = worldHeight_;

    gpuMarkReset();
    drawPass(chunks, Pass::Cube);
    MC_GPU_MARK("cube");
    drawPass(chunks, Pass::Detail);
    MC_GPU_MARK("detail");
    // **The sky goes after the opaque terrain**, depth-tested at the far plane,
    // so it shades only the pixels nothing opaque covered. It must still come
    // before the translucent pass, which writes no depth.
    drawSky();
    MC_GPU_MARK("sky");
    // **The entities go between the opaque terrain and the translucent pass**,
    // which is where `RenderGlobal` puts them and where the dropped items were
    // not: drawn after the water, an item behind it showed through it, because
    // the translucent pass writes no depth for a later draw to be rejected by.
    drawEntities();
    MC_GPU_MARK("entities");
    drawPass(chunks, Pass::Translucent);
    MC_GPU_MARK("translucent");
    drawSelection();
    drawBreak();
    MC_GPU_MARK("selection");
    drawClouds();
    MC_GPU_MARK("clouds");
    drawSnow();
    MC_GPU_MARK("snow");
    // **The last thing in the world and the first thing in front of it**, which
    // is where `EntityRenderer.renderWorld` leaves it: after everything the
    // world has and before the GUI.
    drawHeldItem(target != nullptr ? target->width() : display.width,
                 target != nullptr ? target->height() : display.height);
    drawFireOverlay(target != nullptr ? target->width() : display.width,
                    target != nullptr ? target->height() : display.height);
    drawInsideBlockOverlay(target != nullptr ? target->width() : display.width,
                           target != nullptr ? target->height() : display.height);
    drawWaterOverlay(target != nullptr ? target->width() : display.width,
                     target != nullptr ? target->height() : display.height);
    MC_GPU_MARK("hand");

    if (target != nullptr) {
        blit(display, *target);
        MC_GPU_MARK("blit");
    }
}

}  // namespace mc::nx
