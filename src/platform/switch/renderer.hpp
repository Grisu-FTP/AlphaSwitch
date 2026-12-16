#pragma once

// The Switch world renderer: what 3DAlpha's platform/ctr/renderer does for the
// terrain and the entities, on OpenGL ES 3.0 (platform/switch/gpu).
//
// Core decides everything about *what* is drawn -- render/chunk_renderer walks
// the visible sections and owns the VboPool their meshes live in, render/sky
// builds the sky, world/daylight says what colour the day is, and one
// `render/*_mesh` builder per entity turns a pool into vertices. This class only
// turns that into GL state and draw calls:
//
//   sky planes      flat colour, rotation-only view, no depth
//   sun, moon, stars  added between the two planes, turned by the time of day
//   cube pass       mesh::WorldVertex out of the cube atlas, back faces culled
//   detail pass     mesh::DetailVertex out of the terrain atlas, alpha-tested
//   entity passes   one per pool; see `drawEntities` for the order and the sheets
//   translucent     the same format, blended, back to front, no depth writes
//   selection box   render/outline around the block under the crosshair, as lines
//   break cracks    render/break_overlay over the block being dug, multiplied in
//
// Quads go to the GPU as quads, four vertices each: `gfx::draw` expands them to
// two triangles through a shared index buffer, so core's meshes are untouched.
//
// Every section is drawn relative to an origin chunk -- the camera's -- so the
// floats in its matrix stay small however far the world goes. **Every entity is
// drawn relative to the eye's block**, for the same reason and with the same
// arithmetic: `mesh::DetailVertex` is a signed 16-bit position, which in the
// entity encoding (core/render/entity_units.hpp) reaches 164 blocks either way
// -- finely near the eye, coarser further off -- so its origin has to follow
// the camera rather than the chunk.

#include "core/block/block_def.hpp"
#include "core/render/chunk_renderer.hpp"
#include "core/render/fire_overlay.hpp"
#include "core/render/inside_block_overlay.hpp"
#include "core/render/held_item.hpp"
#include "core/net/player_skin.hpp"
#include "core/render/primed_tnt_mesh.hpp"
#include "core/texture/font.hpp"
#include "core/util/aabb.hpp"
#include "core/util/frustum.hpp"
#include "core/util/math.hpp"
#include "core/util/types.hpp"
#include "core/world/view_fog.hpp"
#include "core/play/camera.hpp"
#include "core/play/entities.hpp"
#include "platform/switch/gpu.hpp"

#include <vector>

namespace mc::nx {

// **One frame's worth of dynamic geometry**, double buffered: at most one frame
// is in flight, so the buffer the GPU may still be reading is never the one
// being written. Every entity pass owns one of these, which is what keeps
// `init` and `shutdown` from being a list of twenty pointers.
class Scratch {
public:
    ~Scratch() { destroy(); }

    bool create(int maxVertices, usize stride);
    void destroy();
    bool ensureCopies(int copies) { return store_.ensureCopies(copies); }

    // Where this frame's build goes, or null when there is no buffer.
    void* write(int parity) const { return store_.data(parity); }
    // The GL buffer this frame's draw reads.
    GLuint buffer(int parity) const { return store_.buffer(parity); }
    // Publishes `vertices` of it: sends the CPU's copy to the GPU and records
    // the count the draw will use. Zero is the normal "nothing to draw".
    void wrote(int parity, int vertices);
    void clear() { count_ = 0; }

    int count() const { return count_; }
    int max() const { return max_; }
    usize stride() const { return stride_; }
    bool valid() const { return store_.valid(); }

private:
    VertexStore store_;
    int max_ = 0;
    int count_ = 0;
    usize stride_ = 0;
};

class Renderer {
public:
    struct Config {
        int meshDistance = 8;       // chunks
        float fovDegrees = 70.0f;   // a1.1.2's default FOV
        int viewportHeight = 720;   // TV lines; sizes the seam growth
    };

    // The window being drawn into: what to put back after the world has been
    // drawn somewhere else.
    struct Display {
        int width = 0;
        int height = 0;
        // **The part of the window this is**, its corner from the top left, when the
        // window is shared: `windowHeight` is then the whole one's. The world is
        // drawn off-screen first, and put there; 0 is the window itself.
        int x = 0;
        int y = 0;
        int windowHeight = 0;
        // **How many lines tall to rasterise the world, 0 = the window's own.**
        // The "TV resolution" row. Anything under the window's height draws the
        // world into a `RenderTarget` of that height and scales it up with one
        // quad, the GUI still being drawn at the window's real resolution -- see
        // gpu.hpp. It never exceeds the window and never touches the console's
        // output mode.
        int renderHeight = 0;
    };

    struct FrameStats {
        int sections = 0;
        int drawCalls = 0;
        usize quads = 0;
        int staleSkipped = 0;
        // What the world was actually rasterised at this frame, which is the
        // panel's size unless `Display::renderHeight` cut it.
        int worldWidth = 0;
        int worldHeight = 0;
    };

    ~Renderer() { shutdown(); }

    // Loads the shaders and builds the atlases from `terrainRgba` (a 256x256
    // atlas, core/texture's layout). False with a reason in the log.
    bool init(const Config& config, const std::vector<u8>& terrainRgba);
    void shutdown();

    // ---- Several views -------------------------------------------------------
    //
    // **A split screen is one view after another**: everything below that says what
    // the player sees, then `prepareFrame`, then `drawWorld`, for each of them. What
    // cannot be said again each time is kept by view: the target it is drawn into,
    // and the sheets that have other players' skins and the compass on them, which
    // are not the same for two people. View 0 is always there.
    static constexpr int kMaxViews = 4;
    // Room for `count` of them, kept from then on. False without the memory.
    bool ensureViews(int count);
    // Which one is meant from here on.
    void setView(int view) { view_ = view > 0 && view < views_ ? view : 0; }

    // A texture pack changed: the terrain atlas and the cube atlas cut from
    // it are re-uploaded. Same 256 x 256 layout as init's.
    bool setAtlas(const std::vector<u8>& terrainRgba);

    // **One 16 x 16 atlas tile, replaced in place** -- what makes fire move.
    //
    // `RenderEngine.updateDynamicTextures` re-uploads a `TextureFX`'s 256
    // texels every frame; here that is sixteen rows written into the terrain
    // atlas' CPU copy and one `glTexSubImage2D`, which `prepareFrame` does once
    // however many tiles changed. The tile keeps
    // whatever `applyAnimatedTiles` baked into it if this is refused.
    //
    // `texels` is 16 x 16 x 4 bytes, R,G,B,A in memory order and top row
    // first, which is what `texture::FlameAnimation` produces. **`across`
    // writes a run of tiles side by side from the one picture**, which is what
    // a fluid's `tileSize = 2` asks for; a run may not cross the atlas' right
    // edge.
    bool setAtlasTile(int tile, const u8* texels, int across = 1);

    // **The same thing on the items sheet**, which is what the compass needs:
    // `gui/items.png` is a 256 x 256 of 16-texel tiles exactly as the terrain
    // atlas is, so a tile in it is the same arithmetic. False if the pack had
    // no items sheet, in which case flat items are not drawn in the world at
    // all -- see `setItemSheet`. The GUI's own copies of the sheet are patched
    // separately; see `Hud::setAnimatedItemsTile`.
    bool setItemsTile(int tile, const u8* texels);

    // `gui/items.png`, the sheet flat item sprites are cut from, 256 x 256.
    // Empty says the pack has none: those items are then **not drawn on the
    // ground**, which is core/texture/atlas_image's rule -- a terrain tile
    // stood in for a slot on the 3DS's bottom screen, but a sword lying in the
    // world drawn as a block would be a lie rather than a fallback.
    bool setItemSheet(const std::vector<u8>& itemsRgba);

    // **The entity sheet**, 256 x 256: the seventeen 64 x 32 pages every box
    // model is textured from -- core/texture/entity_skins.hpp. Empty means no
    // mob, boat, cart, arrow, sign board or other player is drawn at all,
    // because every one of their UVs names a page of it.
    bool setEntitySheet(const std::vector<u8>& entityRgba);

    // **The other players' skins**, written into their pages of the entity sheet
    // when one changed since the last call -- see core/net/player_skin.hpp. Cheap
    // when nothing did, which is every frame but a join.
    void syncPlayerSkins(const net::PlayerSkins& skins);

    // The sheet itself, for a pass of someone else's that draws a biped from it
    // (the inventory's picture of the player). Invalid until `setEntitySheet`.
    const Texture& entityTexture() const { return entity_[view_]; }
    bool hasEntitySheet() const { return hasEntitySheet_; }

    // `art/kz.png`, 256 x 256: the nineteen paintings, indexed in absolute
    // texels by a table compiled from `EnumArt`. Empty means paintings are not drawn.
    bool setArtSheet(const std::vector<u8>& artRgba);

    // `armor/*.png`, 256 x 256: see `texture::buildArmourSheet`. Invalid until set.
    bool setArmourSheet(const std::vector<u8>& armourRgba);
    const Texture& armourTexture() const { return armour_; }

    // `particles.png`, 128 x 128: the ten particle kinds that are not a block
    // tile or an item icon. `buildParticleSheet` always fills its output, so
    // this never has to stand anything in.
    bool setParticleSheet(const std::vector<u8>& particleRgba);

    // The pack's font, for the text on a sign. The same image the GUI draws
    // with; a sign is the one place it is sampled in world space.
    bool setFont(const texture::FontImage& font);

    // `water.png`, uploaded already repeated 4 x 4; see
    // core/texture/water_overlay_image.hpp. `buildWaterOverlay` always fills
    // its output, so this never has to stand anything in.
    bool setWaterOverlay(const std::vector<u8>& overlayRgba);

    // The allocator the chunk renderer's pool draws from, so a section's block can
    // be turned into the GL buffer and offset its draw reads. Set once, before the
    // first world opens.
    void setPoolAllocator(const GlVboAllocator* allocator) { allocator_ = allocator; }

    // The render distance in chunks, which places the fog and the far plane --
    // and sizes the cloud grid, which is rebuilt here when that changes.
    void setMeshDistance(int chunks);
    // ...and for one view that sees no further than that, which leaves the clouds'
    // grid alone. Before `setCamera` and `setWorldTime`.
    void setViewDistance(int chunks) { config_.meshDistance = chunks; }
    // **Where the fog ends, in chunks, when that is nearer than the render
    // distance** -- a guest whose host has not sent the far ground yet. 0 (the
    // default, and what every world that is not a remote one uses) means the
    // render distance. The sky colour still follows the setting.
    void setFogChunks(float chunks) { fogChunks_ = chunks; }
    float fogEndBlocks() const
    {
        return (fogChunks_ > 0.0f ? fogChunks_ : float(config_.meshDistance)) * 16.0f;
    }
    // The window's height in lines, which sizes the seam growth; follows the
    // console between docked and handheld.
    void setViewportHeight(int lines) { config_.viewportHeight = lines; }

    // The time of day: sky, fog and clear colours, and the lightmap -- plus
    // what the eye is inside, which replaces the ordinary linear fog with the
    // medium's own flat colour and an exponential falloff. See
    // core/world/view_fog.hpp. A caller that never asks stays in ordinary air.
    // **The player's own page of the entity sheet** (`net::kSkinPageBytes`), for a
    // console that draws somebody else as itself. Until the next `setEntitySheet`.
    void setPlayerPage(const u8* page);
    // Between two worlds: the next one counts its skins from the start again, and
    // would be taken to have sent the ones that are still here.
    void forgetPlayerSkins();
    // ...for the view that is meant, which is about to show another world.
    void forgetViewSkins();
    void setWorldTime(i64 timeTicks, float partialTicks,
                      world::FogMedium medium = world::FogMedium::Air,
                      float fogBrightness = 1.0f);

    // **The water over the view** while the head is under it -- `ItemRenderer`'s method.
    // `yawDegrees`/`pitchDegrees` are a1.1.2's own convention (see
    // renderer.hpp's Camera), and `light` is `(sky << 4) | block` at the eye's
    // cell. See core/render/water_overlay.hpp.
    void setUnderwater(bool underwater, float yawDegrees, float pitchDegrees, u8 light)
    {
        underwater_ = underwater;
        waterYaw_ = yawDegrees;
        waterPitch_ = pitchDegrees;
        waterLight_ = light;
    }

    // **The flames over a burning player's view** -- `ItemRenderer`'s method, asked before
    // the water above. `PlayerVitals::fire` above zero and a body to burn; see
    // core/render/fire_overlay.hpp, which the port had never called.
    void setBurning(bool burning) { burning_ = burning; }
    // **The block over the view while the eye is inside one** -- `ItemRenderer`'s
    // method, asked after the flames and before the water. `tile` is the terrain
    // atlas index of the block's side-2 texture, or negative for none. See
    // core/render/inside_block_overlay.hpp.
    void setInsideBlock(int tile) { insideBlockTile_ = tile; }

    // This frame's view: the matrix and frustum for `camera`, relative to the
    // camera's chunk. Call before ChunkRenderer::beginFrame with frustum().
    void setCamera(const play::Camera& camera, float aspect);
    const Frustum& frustum() const { return frustum_; }
    i32 originChunkX() const { return originChunkX_; }
    i32 originChunkZ() const { return originChunkZ_; }

    // What the player is doing to the world, for this frame: the box around
    // the targeted block (none when `box` is null) and the dig cracks (stage
    // below zero for none).
    void setSelection(const AABB* box);
    void setBreak(block::BlockId id, u8 metadata, int stage, i32 x, int y, i32 z);

    // **Everything alive in the world**, borrowed for the frame, with the eye
    // the geometry is built relative to and the yaw the billboards face. A
    // default-constructed scene clears them, which is what a closed world hands
    // over. See `EntityScene` in core/play/entities.hpp.
    void setScene(const play::EntityScene& scene, double eyeX, double eyeY, double eyeZ,
                  float viewYawDegrees, float partialTicks, float viewPitchDegrees = 0.0f);

    // **What is in the player's hand**, in the bottom right: `ItemRenderer`, and the last
    // thing `EntityRenderer.renderWorld` draws before the GUI. `equipped` and
    // `swing` are `render::HeldItemState`'s two interpolated values and `light`
    // is the `(sky << 4) | block` byte where the player is standing.
    //
    // **Item 0 is an empty hand and draws the arm**, which is not the same
    // thing as no hand at all: `clearHeldItem` is a camera with no body, and
    // Spectator is the one mode that wants it.
    void setHeldItem(item::ItemId item, float equipped, float swing, u8 light);
    void clearHeldItem() { heldVisible_ = false; }
    // The Graphics screen's Entity shadows and Clouds toggles.
    // The pack's shadow.png, or the stand-in: 64 x 64 RGBA.
    bool setShadowSheet(const std::vector<u8>& rgba);
    // The pack's clouds.png (256 x 256 RGBA), or empty for none -- and then no clouds.
    bool setCloudSheet(const std::vector<u8>& rgba);
    // The pack's snow.png (64 x 256 RGBA), or empty for none -- and then no snowfall.
    bool setSnowSheet(const std::vector<u8>& rgba);
    // One call per game tick, as RenderGlobal's own counter; reset when the world closes.
    void advanceCloudTicks(int ticks) { cloudTicks_ += ticks; }
    void setEffects(bool shadows, bool clouds)
    {
        shadowsOn_ = shadows;
        cloudsOn_ = clouds;
    }

    // Builds this frame's dynamic geometry. Once a frame, before drawWorld --
    // which may then run twice, for the TV and the GamePad.
    void prepareFrame();

    // Draws sky and world for `display`. Below the height cap that is a draw
    // straight into the window; above it the world goes into the off-screen
    // target and is scaled back on.
    void drawWorld(const render::ChunkRenderer& chunks, const Display& display);

    const FrameStats& frameStats() const { return stats_; }
    // **What the entity passes built this frame**, read straight off the member
    // rather than out of `FrameStats`: the build happens in `frame` and the
    // stats are reset in `draw`, so a count that lived in there would be wiped
    // before anything could ask for it. See `prepareEntities`.
    int entityVertices() const { return entityVertices_; }
    // The three pools worth telling apart when an empty-looking world is being
    // explained: an animal that is there but out of the entity range, a drop
    // that is there but off a sheet the pack has not got, and the flecks a dig
    // sprays. Same lifetime as `entityVertices`.
    int mobVertices() const { return mobBuf_.count(); }
    int itemVertices() const { return itemBuf_.count(); }
    int particleVertices() const { return particleBuf_.count(); }
    void resetFrameStats() { stats_ = {}; }

private:
    struct Pipeline {
        Program program;
        VertexLayout layout = VertexLayout::Detail;
        bool loaded = false;
        // uMvp is the view-projection on the world and detail pipelines and
        // the whole matrix on sky and outline, which draw once a frame.
        GLint uMvp = -1, uOrigin = -1, uFog = -1, uSeam = -1, uSeamDir = -1;
        GLint uFogColour = -1, uColour = -1, uAlphaRef = -1, uEye = -1;
        // The cloud shader's second and third per-draw vec4s; see shaders/cloud.vert.
        GLint uCloudUv = -1, uCloudFade = -1;
        // Texture units the program samples, or -1 for none.
        int sAtlas = -1, sLightmap = -1;
    };
    enum class Pass { Cube, Detail, Translucent };

    bool loadPipeline(Pipeline* pipeline, const char* vertex, const char* fragment,
                      VertexLayout layout, const char* name);
    // The off-screen target for `display`, made or resized on demand, or null
    // when the panel is already at or under the cap.
    RenderTarget* targetFor(const Display& display);
    std::vector<Scratch*> frameBuffers();
    // Puts `display` back as the render target and draws the world onto it.
    void blit(const Display& display, const RenderTarget& target);
    // **And the tile's slot in the cube atlas**, if a cube face can show it.
    // None of a1.1.2's animated tiles can -- fire, water and lava are not
    // cubes -- so this is dormant today; it is here so that a version with an
    // animated cube texture animates the whole slot, gutters included, rather
    // than one of the three copies in it.
    void setCubeSlotTile(int tile, const u8* texels);
    // One run of 16 x 16 tiles into one 256 x 256 sheet's staging, merged into
    // that sheet's dirty band. The body of both tile pushes.
    bool writeSheetTile(Texture* sheet, int* first, int* last, int tile, const u8* texels,
                        int across);
    // Merges a band of atlas rows into the range `prepareFrame` will flush.
    void markAtlasRows(int* first, int* last, int y0, int rows);
    void bind(const Pipeline& pipeline);
    void setFog(const Pipeline& pipeline, float start, float end);
    void setMvp(const Pipeline& pipeline, const Mat4& mvp);
    // a1.1.2's alpha test for the bound pipeline: on at `kAlphaRef` or off.
    void setAlphaTest(bool enabled);
    // The translation the pass's view-projection is missing, and the size of
    // one position unit: four floats a draw where a folded matrix was sixteen.
    // `unitScale` is 1 for the 1/1024 the format's name promises and
    // `render::kEntityUnitScale` for the entity encoding -- see shaders/detail.vert.
    void setOrigin(const Pipeline& pipeline, float x, float y, float z, float unitScale = 1.0f);
    void drawSky();
    // The sun, the moon and the stars; `drawSky` calls it between its two planes.
    void drawCelestial();
    // RenderGlobal.renderClouds, after the translucent pass. See core/render/cloud_mesh.hpp.
    void drawClouds();
    // Builds the cloud grid for `config_.meshDistance` if its radius differs from
    // the one built, growing the buffer when it must. False if that failed.
    bool buildCloudGrid();
    // Falling snow in a `SnowCovered` world: `EntityRenderer.renderSnow` (iq.h). See core/render/snow_mesh.hpp.
    void drawSnow();
    // Entity shadows, before the entity pass: ak.c in the jar. See core/render/shadow_mesh.hpp.
    void drawShadows();
    void drawPass(const render::ChunkRenderer& chunks, Pass pass);
    // Which of a section's cube faces a walk of the draw list covers.
    enum class CubePart : u8 { Whole, Solid, Cutout };
    void drawRanges(const render::ChunkRenderer& chunks, Pass pass, const Pipeline& pipeline,
                    CubePart part);
    void drawBreak();
    void drawSelection();
    // The hand, in its own projection and its own sliver of the depth buffer.
    // `width`/`height` are what the world was actually rasterised at, because
    // restating the viewport is how that sliver is asked for.
    void drawHeldItem(int width, int height);
    // The flames over the screen while burning -- `ItemRenderer`'s method, straight after
    // the hand. See core/render/fire_overlay.hpp.
    void drawFireOverlay(int width, int height);
    void drawInsideBlockOverlay(int width, int height);
    // The water over the screen, straight after the flames -- `ItemRenderer`'s method, the
    // last thing `renderOverlays` draws. See core/render/water_overlay.hpp.
    void drawWaterOverlay(int width, int height);
    void writeLightmap(int subtracted);

    // ---- the entities ----------------------------------------------------
    //
    // One builder call per pool in `prepareEntities`, one draw per pool (or
    // per sheet) in `drawEntities`. Split that way because the build has to
    // happen once and the draw twice, for the television and the GamePad.
    void prepareEntities();
    void drawEntities();
    // The white overlay on a block of primed TNT: one draw per entity, because
    // its alpha is a uniform. See the implementation.
    void drawPrimedTntFlash();
    // The state every entity pass wants: the detail pipeline bound and fogged,
    // the view-projection set, the eye as the origin, both faces drawn (a
    // sprite is one quad seen from either side and a spinning block shows its
    // back half the time) and the alpha test on. Every entity builder writes
    // the entity encoding, so the pass is begun with `render::kEntityUnitScale`.
    void beginEntityPass(float unitScale);
    // One span of one buffer, with `sheet` bound. `first` is a vertex offset
    // into the buffer, for the passes that hold two sheets' geometry in one.
    void drawSpan(const Scratch& buffer, const Texture& sheet, int first, int count);
    // The eye's block, which every entity builder takes as its origin.
    void entityOrigin(double* x, double* y, double* z) const;

    Config config_;
    // This frame's vertical FOV, from the camera (see `Camera::fovDegrees`).
    float fovDegrees_ = 70.0f;
    float fogChunks_ = 0.0f;  // see setFogChunks
    Pipeline world_, worldSolid_, detail_, sky_, celestial_, outline_, blit_, cloud_, shadow_,
        snow_;
    // The pipeline `bind` last made current: the alpha test and the draws read it.
    const Pipeline* current_ = nullptr;
    const GlVboAllocator* allocator_ = nullptr;
    int view_ = 0;
    int views_ = 1;
    RenderTarget worldTarget_[kMaxViews];
    VertexStore blitVerts_;
    // The height the world was rasterised at, which is what the seam growth is
    // measured in pixels of -- not the panel's height.
    int worldHeight_ = 0;
    Texture terrain_, cube_, lightmap_;
    // By view; see `ensureViews`. What the pack had is kept, for a view that comes later.
    Texture items_[kMaxViews], entity_[kMaxViews];
    std::vector<u8> packItems_, packEntity_;
    // shadow.png (64 x 64), the pack's or the stand-in disc; see core/render/shadow_mesh.hpp.
    Texture shadowSheet_;
    Scratch shadowBuf_;
    bool shadowsOn_ = true;
    bool cloudsOn_ = true;
    // clouds.png, from the pack; none without it. The grid changes only with
    // the render distance (`buildCloudGrid`).
    Texture clouds_;
    bool hasCloudSheet_ = false;
    VertexStore cloudGrid_;
    int cloudGridVertices_ = 0;
    int cloudGridRadius_ = 0;    // slabs each way the grid was built with; 0 = none
    int cloudGridCapacity_ = 0;  // vertices `cloudGrid_` holds
    // snow.png from the pack, and the columns built for it each frame.
    Texture snowSheet_;
    bool hasSnowSheet_ = false;
    Scratch snowBuf_;
    // `RenderGlobal.x`: ticks since the world was opened. The snow's own counter
    // (`EntityRenderer.j`) is the same count from the same moment.
    int cloudTicks_ = 0;
    float cloudColour_[4] = {1, 1, 1, 1};
    // **The rows of each atlas that a tile push has rewritten**, as a half-open
    // band and -1 for none. One flush a frame rather than one a tile: two
    // flames are two pushes and sixteen rows apart, and the copy that follows
    // them is the same copy either way.
    int atlasDirtyFirst_ = -1, atlasDirtyLast_ = -1;
    int cubeDirtyFirst_ = -1, cubeDirtyLast_ = -1;
    int itemsDirtyFirst_[kMaxViews] = {-1, -1, -1, -1};
    int itemsDirtyLast_[kMaxViews] = {-1, -1, -1, -1};
    // The three sheets the entity passes sample that the world never does, and
    // the font a sign's text comes off.
    Texture art_, armour_, particleSheet_, font_;
    bool hasItemSheet_ = false;
    // A pack with a hole in a tile meant to be solid; see `drawPass`.
    bool solidCubesNeedAlphaTest_ = false;
    bool hasEntitySheet_ = false;
    // The revision of each remote-skin slot as last written into `entity_`.
    u32 skinRevision_[kMaxViews][net::PlayerSkins::kSlots] = {};
    bool hasArtSheet_ = false;
    bool hasArmourSheet_ = false;
    bool hasParticleSheet_ = false;
    texture::FontImage fontImage_;
    // `water.png`, 64 x 64 already repeated, drawn with the wrapping sampler: the
    // overlay's UVs scroll past the sheet's edge as the camera turns, which the
    // clamped samplers would tear at.
    Texture waterOverlay_;
    bool hasWaterOverlay_ = false;
    VertexStore skyVerts_;
    int skyVertexCount_ = 0;

    Mat4 viewProjection_;
    Mat4 skyViewProjection_;
    Frustum frustum_;
    // The eye relative to the origin chunk, w = 1: the fog's distance origin.
    float eyeFog_[4] = {0.0f, 0.0f, 0.0f, 1.0f};
    i32 originChunkX_ = 0;
    i32 originChunkZ_ = 0;
    // The viewport's width over its height, as `setCamera` was given it. The
    // held item is the one thing that is framed against it rather than simply
    // projected through it -- see core/render/held_item.hpp.
    float aspect_ = 16.0f / 9.0f;

    float fogColour_[4] = {0, 0, 0, 1};
    float skyColour_[4] = {0, 0, 0, 1};
    float voidColour_[4] = {0, 0, 0, 1};
    float celestialAngle_ = 0.0f;  // a fraction of a full turn
    float starBrightness_ = 0.0f;  // 0 by day, 0.5 at most
    int lightmapSubtracted_ = -1;
    // `GL_EXP`'s density times log2(e), for the shader's exp2; zero for the
    // ordinary linear fog. Set by `setWorldTime`, read by `setFog`.
    float fogDensityExp2_ = 0.0f;

    // Set by `setUnderwater`, read by `drawWaterOverlay`: whether the head is
    // under, and the yaw/pitch/light the quad's scroll and tint follow.
    bool underwater_ = false;
    float waterYaw_ = 0.0f;
    float waterPitch_ = 0.0f;
    u8 waterLight_ = 0xFF;

    // Set by `setBurning`, read by `drawFireOverlay`. The geometry itself never
    // changes -- `fireOverlayBuf_` is written once, at init -- so this is the
    // only per-frame state the flames need.
    bool burning_ = false;

    // Set by `setInsideBlock`; the quad is rebuilt per frame (the tile changes),
    // into `insideBlockBuf_`.
    int insideBlockTile_ = -1;

    Scratch outlineBuf_, breakBuf_;

    // **The entity buffers.** One per pool, plus the four second passes that
    // are second *passes* rather than second pools -- a slime's jelly, a
    // spider's eyes, a cart's cargo block and TNT's white flash.
    Scratch itemBuf_, particleBuf_, fallingBuf_, tntBuf_, tntFlashBuf_, paintingBuf_;
    Scratch arrowBuf_, boatBuf_, cartBuf_, cartBlockBuf_, mobBuf_, mobShellBuf_, mobEyeBuf_;
    Scratch fireBuf_, signBuf_, heldBuf_, waterOverlayBuf_, fireOverlayBuf_, insideBlockBuf_;
    // What bodies wear (armour sheet) and carry (terrain and items sheets).
    Scratch bodyArmourBuf_, bodyHeldBuf_[2];

    // The spans inside the buffers that hold more than one sheet's geometry.
    // 3DAlpha builds both before either is drawn for a reason that holds here
    // too: a draw is a recorded command against an address, so building over a
    // span that has been submitted draws the wrong geometry with the wrong
    // sheet.
    int itemTerrainCount_ = 0;
    int itemSheetCount_ = 0;
    int particleSpan_[3] = {0, 0, 0};  // particles.png, terrain, items
    int signBoardCount_ = 0;
    int signTextCount_ = 0;
    // What `prepareEntities` built, all pools together. Held outside
    // `FrameStats` because that is reset between the build and the draws.
    int entityVertices_ = 0;

    // **One entry per flashing block of TNT**, built by `prepareEntities` and
    // drawn one at a time: the tint is a uniform, so the pass cannot be a single
    // call, and the geometry cannot be rebuilt between calls -- a draw is a
    // recorded command against an address the GPU reads later. Bounded by
    // `render::kPrimedTntFlashBudget`.
    int tntFlashes_ = 0;
    float tntFlashAlpha_[render::kPrimedTntFlashBudget] = {};
    int tntFlashFirst_[render::kPrimedTntFlashBudget] = {};
    int tntFlashCount_[render::kPrimedTntFlashBudget] = {};

    // The hand. `heldMesh_` is what the build answered, which includes *which*
    // of the three sheets the one draw has to be bound to.
    bool heldVisible_ = false;
    item::ItemId heldItem_ = 0;
    float heldEquipped_ = 0.0f;
    float heldSwing_ = 0.0f;
    u8 heldLight_ = 0;
    render::HeldItemMesh heldMesh_{};

    // The hurt lean and the walk's sway, which the hand is drawn under as well as the world.
    Mat4 handEffect_ = Mat4::identity();

    play::EntityScene scene_;
    double eyeX_ = 0.0, eyeY_ = 0.0, eyeZ_ = 0.0;
    float viewYaw_ = 0.0f;
    float viewPitch_ = 0.0f;  // `playerViewX`: the snowball sprite tips with it
    float partial_ = 0.0f;
    int frameParity_ = 0;
    bool hasSelection_ = false;
    AABB selection_{};
    block::BlockId breakBlock_ = block::BlockId(0);
    u8 breakMeta_ = 0;
    int breakStage_ = -1;
    i32 breakX_ = 0, breakZ_ = 0;
    int breakY_ = 0;

    FrameStats stats_;
};

}  // namespace mc::nx
