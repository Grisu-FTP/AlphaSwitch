#pragma once

// **The second screen of the main menu's Skins, Texture Pack and World
// screens**: a row of players wearing the listed skins, a little scene in the
// pack under the cursor, and a turning diorama of the world under it.
//
// This is 3DAlpha's `platform/ctr/menu_preview` on OpenGL ES. There the bottom screen
// was libctru's text console everywhere except these three screens, where a
// render target was linked to it for as long as one was up; here both displays
// are always GPU targets and the whole of that plumbing is gone. What is left is
// the part that was never about the 3DS: **what is drawn, what is read for it,
// and when.**
//
// **The screen it lands on is the second one**, which on this console is a paired
// Switch in Dual Screen and nothing else: the television keeps the rows. The host
// reads; the gamepad draws, from the world's packed tiles (`setRemoteWorld`) or the
// skin sheet and pack terrain sent as GUI textures (`describe`, `drawRemote`). See
// `App::drawGamepad` and menu_second.cpp.
//
// **It is 3DAlpha's picture at 3DAlpha's scale, and the camera is widened to
// the panel.** A GamePad's scaled GUI is 427 x 240 -- the same height as a 3DS
// bottom screen and 107 pixels wider -- so every vertical measurement below is
// the 3DS's, scaled by the list's height over 240, and everything horizontal is
// centred in the list's own width with the labels at its own edges. Nothing is
// pillarboxed and nothing is stretched: the camera simply sees more to the sides,
// which on the skins row means two more characters and on the pack scene means
// air rather than a crop.
//
// **The diorama is the one that cannot also grow.** Its table is 384 blocks
// square, so turned corner on at a 30-degree pitch its top is twice as wide as
// it is tall: scaled up until it touched both side edges of a 427-pixel screen
// it would be 214 pixels tall on a 240-pixel one, through the name along the
// top and the controls along the foot. 3DAlpha's 0.55 pixels per block is what
// makes that composition fit a 240-line screen, and it fits this one for the
// same reason, with the extra width going to the dirt around it.
//
// **Nothing here reads the card in a frame.** A skin page, a pack's terrain and
// a world's chunks are read by `preview::PreviewWorker` on a thread of its own,
// for the rows around the cursor, nearest first; this class uploads what came
// back -- a bounded number of bytes a frame -- and draws whatever is ready. A
// row that is not ready yet draws what it can (the table without its world, the
// last pack's scene), so the cursor never waits.
//
//   * **Skins.** One 256 x 256 sheet of 64 x 32 pages, 32 of them, a page per
//     skin near the cursor. Every character is the player model drawn head-on
//     with an orthographic camera, which is a flat picture of it; the selected
//     one is the same model at the same place that starts to walk and turn, so
//     the swap cannot be seen.
//   * **Packs.** One 256 x 256 atlas per pack near the cursor. The scene's
//     vertices never change -- see core/preview/pack_scene.hpp -- so changing
//     pack is changing which texture is bound.
//   * **Worlds.** Nine tile buffers per world near the cursor, filled in as the
//     worker reads them, over a table that is always complete. The angle it
//     turns through belongs to this object and is never reset.
//
// **The 3DS's memory arithmetic did not come with it.** `linearSpaceFree`,
// `heapFreeBytes` and the New-3DS-only read-ahead were a 64 MB console deciding
// how many 1.8 MB grids it dared hold; this one has a gigabyte and the answer is
// a constant. The window radii are 3DAlpha's, because those are about how fast a
// cursor moves and not about how much RAM there is.

#include "core/io/posix_file_system.hpp"
#include "core/net/ui_stream.hpp"
#include "core/preview/diorama.hpp"
#include "core/preview/panorama_share.hpp"
#include "core/preview/preview_worker.hpp"
#include "core/texture/atlas_image.hpp"
#include "core/util/math.hpp"
#include "core/util/types.hpp"
#include "platform/switch/gpu.hpp"

#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace mc::nx {

enum class PreviewScreen : u8 {
    None,
    Skins,
    Packs,
    Worlds,
};

// One row of whichever list is up. The menu builds these; what a key means is
// this class's business and the worker's, and an empty one is a row with
// nothing behind it (the world list's "+ Create New World") that simply draws
// the bare table.
struct PreviewRow {
    std::string key;
    std::string path;
    bool fromPack = false;   // skins: the page lives inside the pack
    bool isDefault = false;  // skins: the active pack's own char.png
};

// Where the picture goes. `App` fills this from the `GuiDraw::List` of whichever
// screen is carrying the preview, so a television border and the GUI scale are
// already accounted for, and from that screen's own buffers, which the depth
// clear in front of the pass needs.
struct PreviewView {
    int width = 0, height = 0;  // scaled GUI pixels -- 427 x 240 on a GamePad
    int scale = 1;
    int originX = 0, originY = 0;  // where GUI pixel 0, 0 lands on the panel
    int deviceWidth = 0, deviceHeight = 0;
    // The window it is really drawn over, when that is another size: a GUI laid
    // out on another console. 0 for the same.
    int windowWidth = 0, windowHeight = 0;
    // **A part of a split screen**: `windowWidth` by `windowHeight` is then that part's
    // size, this its corner, and `wholeHeight` the height of the window it is in.
    int windowX = 0, windowY = 0, wholeHeight = 0;
};

class MenuPreview {
public:
    ~MenuPreview() { shutdown(); }

    MenuPreview(const MenuPreview&) = delete;
    MenuPreview& operator=(const MenuPreview&) = delete;
    MenuPreview() = default;

    // The shader, the shared geometry and the worker. False when any of it
    // would not load, in which case the menu draws its rows on both screens as
    // it did before this existed.
    bool init();
    void shutdown();

    // Which list is up. Switching stops every read for the one that is not.
    void setScreen(PreviewScreen screen);
    PreviewScreen screen() const { return screen_; }

    // What the active pack is: the atlas the table's slab and the Default skin
    // come from. Cheap when `revision` has not changed.
    void setActivePack(const texture::AtlasImage& atlas, u32 revision);

    // The rows of the screen that is up, and where the cursor is in them. The
    // list is handed over when it changes; the cursor every frame.
    void setRows(std::vector<PreviewRow> rows);
    void setCursor(int row);
    int cursor() const { return cursor_; }

    // **A world of another console's list**, for a console that is its gamepad: the
    // tiles there are of world `id` (`preview::kPanoramaTiles` of them, null where
    // there is none yet, or null altogether), meshed here and drawn as `Worlds`.
    // 0 is the table with nothing on it. Every frame while it is shown; `clearRemote`
    // when there is no such console any more, whose numbers mean nothing to the
    // next one.
    void setRemoteWorld(u16 id, const preview::PackedTile* tiles);
    void clearRemote();

    // **The Skins and Texture Packs pictures go to a gamepad as their images**:
    // the host's skin sheet or the pack's terrain, sent as one of the page's GUI
    // textures (gui_feed.hpp), and what that page shows of it (`net::UiPreview`).
    // The gamepad stands the characters up and walks them, or lays the pack's
    // scene out, itself.
    //
    // The host's end: what is ready of the screen that is up, and the texture it is
    // in; null with nothing to show yet. Every frame while it is shown.
    const Texture* describe(net::UiPreview* out);
    // The gamepad's end: another console's list is up, as `screen`, with its cursor
    // on `cursor` (Skins). Every frame while it is shown, before `update`.
    void showRemote(PreviewScreen screen, int cursor);
    // ...and drawn out of `sheet`, a GUI texture the host sent; nothing while null.
    void drawRemote(const PreviewView& view, const Texture* sheet, const net::UiPreview& what);

    // Stops every read of this key and waits for one in flight to notice. What
    // the menu calls before a world is opened, deleted or copied.
    void quiesce(const std::string& key);

    // The same, and then throws away everything remembered about the world: its
    // grid, its tile meshes and its slot. The next pass reads it again from
    // scratch -- **including its `alpha.ini`**, which is how a panorama moved in
    // World Settings would take effect without leaving the screen.
    void forgetWorld(const std::string& worldPath);

    // Once a frame, before drawing: picks up finished work within this frame's
    // upload allowance and moves the animations on by `seconds`.
    void update(float seconds);

    // The 3D half, into `view`'s screen. The caller has already drawn that
    // screen's backdrop and draws its labels afterwards.
    void draw(const PreviewView& view);

    // **One player, drawn into a rectangle of the screen** -- the picture in a
    // survival inventory's black square, where a1.1.2's `lo` draws `RenderPlayer`
    // at (51, 75) of the window at 30 pixels to the block. The skin is the
    // `pageX, pageY` page of `sheet` (the entity sheet, so its Player page),
    // `footX, footY` is where the feet land in the list's GUI pixels, and
    // nothing is drawn outside `clip` (x, y, w, h, the same pixels). The body
    // turns by `bodyYaw` and the head follows `headYaw` and `headPitch`.
    // `ageTicks` runs the arms' idle sway.
    //
    // **Not the menu's picture** and independent of which screen the menu has
    // up: it clears the depth of whatever screen it is drawn to, so it goes
    // after that screen's GUI and before nothing that needs depth. Inert when
    // the preview would not initialise.
    struct PlayerPose {
        // Degrees, and all four as `gui::DollPose` has them: see
        // `gui::poseTowards`.
        float bodyYaw = 0.0f;
        float headYaw = 0.0f;
        float headPitch = 0.0f;
        // The whole figure tipped about the feet's X axis (`lo`'s `glRotatef(.., 1, 0, 0)`).
        float tilt = 0.0f;
        float ageTicks = 0.0f;
        // `ItemArmor.renderIndex` per worn slot, helmet first; -1 for none.
        int armour[4] = {-1, -1, -1, -1};
    };
    void drawPlayer(const PreviewView& view, const Texture& sheet, const Texture& armourSheet, int pageX, int pageY,
                    float footX, float footY, float pixelsPerBlock, int clipX, int clipY,
                    int clipW, int clipH, const PlayerPose& pose);

private:
    struct SkinPage {
        std::string key;
        bool ready = false;
    };
    struct PackTexture {
        std::string key;
        Texture texture;
        bool ready = false;
        bool failed = false;
    };

    // A GPU-visible vertex buffer that grows to whatever was posted into it.
    struct TileBuffer {
        void* data = nullptr;
        usize capacity = 0;
        u32 coloured = 0;
        u32 textured = 0;
        // How `coloured` splits into facing groups, in `kDioramaFaceOrder`: the
        // draw issues only the ones the camera can be looking at.
        u32 run[mesh::kFaceCount] = {};
        bool ready = false;
    };
    struct WorldMeshes {
        std::string key;
        u32 revision = 0;
        bool complete = false;
        int applied = 0;  // of a remote world's tiles
        TileBuffer tiles[preview::kDioramaTiles * preview::kDioramaTiles];
    };

    // Worker side.
    static void handleJob(void* context, preview::PreviewWorker& worker,
                          const preview::PreviewJob& job);
    void runSkinJob(preview::PreviewWorker& worker, const preview::PreviewJob& job);
    void runPackJob(preview::PreviewWorker& worker, const preview::PreviewJob& job);
    void runWorldJob(preview::PreviewWorker& worker, const preview::PreviewJob& job);
    void runRemoteJob(preview::PreviewWorker& worker, const preview::PreviewJob& job,
                      const preview::DioramaColours& colours, u32 revision);
    // The whole table once more against the air as it really is, and the word that
    // it is done.
    void finishWorld(preview::PreviewWorker& worker, const preview::PreviewJob& job,
                     preview::DioramaGrid* grid, const preview::DioramaColours& colours,
                     u32 revision);
    void postTile(preview::PreviewWorker& worker, const preview::PreviewJob& job,
                  const preview::DioramaGrid& grid, int tile,
                  const preview::DioramaColours& colours, u32 revision);
    // `readDioramaTiles`' per-tile hand-over: meshes and posts the tile whose
    // last chunk just landed, without waiting for the rest of the batch.
    static void postReadyTile(void* context, int tileX, int tileZ);
    void keepGrid(const std::string& key);

    // Main side.
    void apply(preview::PreviewResult& result);
    // A GPU-visible buffer grown to whatever was posted into it, and given back.
    static bool fillBuffer(TileBuffer* buffer, const u8* bytes, usize size);
    static void freeBuffer(TileBuffer* buffer);
    void refreshWanted();
    int skinPageFor(const std::string& key, bool claim);
    int packTextureFor(const std::string& key, bool claim);
    int worldSlotFor(const std::string& key, bool claim);
    void writeDefaultSkin();
    void writeSkinPage(int page, const u8* rgba);

    // Drawing.
    void bindPipeline(const PreviewView& view);
    // An orthographic camera turned by `yaw` about the vertical and tipped down
    // by `pitch`, in the list's own GUI pixels: x right, y down, and a depth
    // that grows away from the viewer. `origin` is the point in blocks the
    // picture is centred on, `unitsPerBlock` the mesh's own scale.
    void setView(const PreviewView& view, float yaw, float pitch, float pixelsPerBlock,
                 float centreX, float centreY, float originX, float originY, float originZ,
                 float depthRadius, float unitsPerBlock);
    void drawVertices(const void* vertices, u32 first, u32 count, const Texture& texture);
    void drawSkins(const PreviewView& view);
    // The characters of rows `first` on, `pages[i]` the page of `sheet` row
    // `first + i` wears, or -1 for one not there yet; only those near the cursor.
    void drawSkinRow(const PreviewView& view, const Texture& sheet, int first, const int* pages,
                     int count);
    void drawPacks(const PreviewView& view);
    // The pack under the cursor once it is here, else the last one shown, else the
    // active pack; null for none.
    const Texture* packShown();
    void drawPackScene(const PreviewView& view, const Texture& texture);
    void drawWorlds(const PreviewView& view);

    bool ready_ = false;
    PreviewScreen screen_ = PreviewScreen::None;

    Program program_;
    bool loaded_ = false;
    GLint uViewProj_ = -1, uOrigin_ = -1, uFog_ = -1, uFogColour_ = -1, uAlphaRef_ = -1;
    int sAtlas_ = -1, sLightmap_ = -1;

    Texture white_;
    // The world's own lightmap, held at noon: the diorama's vertices carry the
    // light their chunks were saved with, and everything else here is 0xFF.
    Texture lightmap_;

    // Skins.
    Texture skinSheet_;
    static constexpr int kSkinPages = 32;
    SkinPage skinPages_[kSkinPages];
    std::vector<u8> defaultSkin_;
    float skinScroll_ = 0.0f;
    float walkSeconds_ = 0.0f;
    float limbSwing_ = 0.0f;
    // Two rows of models in one allocation; `parity_` says which half this
    // frame writes. The other one may still be being read by the GPU.
    void* playerVertices_ = nullptr;
    int parity_ = 0;
    // Which half of `playerVertices_` `drawPlayer` wrote last, flipped per call.
    int playerParity_ = 0;

    // Packs.
    static constexpr int kPackTextures = 7;
    PackTexture packTextures_[kPackTextures];
    int lastPackTexture_ = -1;
    void* sceneVertices_ = nullptr;
    u32 sceneCount_ = 0;

    // Worlds. A world already read keeps its mesh and costs nothing to come
    // back to, so there are far more slots than the read-ahead window asks for.
    static constexpr int kWorldSlots = 16;
    WorldMeshes worldSlots_[kWorldSlots];
    float dioramaAngle_ = 0.0f;
    TileBuffer emptyTiles_[preview::kDioramaTiles * preview::kDioramaTiles];
    TileBuffer sides_;

    // The list that is up, whichever screen that is.
    std::vector<PreviewRow> rows_;
    int cursor_ = 0;

    // The active pack.
    Texture atlas_;
    bool atlasReady_ = false;
    u32 packRevision_ = 0;
    bool havePack_ = false;

    // Shared with the worker: what the diorama is painted with.
    std::mutex coloursLock_;
    std::shared_ptr<const preview::DioramaColours> colours_;
    u32 coloursRevision_ = 0;

    // A remote world's tiles, for the worker to unpack. Only the last few: the
    // console's own `ScreenClient` keeps them too.
    struct Remote {
        std::string key;
        int have = 0;
        preview::PackedTile tiles[preview::kPanoramaTiles];
    };
    static constexpr usize kRemotes = 4;
    std::mutex remoteLock_;
    std::vector<Remote> remotes_;
    u16 remoteId_ = 0;
    u32 remoteConsole_ = 0;  // in the keys: another console's numbers begin again
    static constexpr int kRemoteRetryFrames = 90;
    int remoteWait_ = 0;
    bool remoteShown_ = false;
    std::vector<u8> unpackScratch_;  // the worker's

    // Worker only: the worlds read most recently, whole or in part, oldest
    // first in `gridOrder_`.
    std::map<std::string, std::unique_ptr<preview::DioramaGrid>> grids_;
    std::vector<std::string> gridOrder_;
    io::PosixFileSystem workerFs_;

    preview::PreviewWorker worker_;
    bool wantedDirty_ = false;
    preview::PreviewResult pending_;
    bool havePending_ = false;
};

}  // namespace mc::nx
