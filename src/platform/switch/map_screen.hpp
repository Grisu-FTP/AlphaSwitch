#pragma once

// **The map of a paired Switch** (docs/switch-port.md, Consoles as gamepads): the
// gamepad draws it from its own copy of the world, so nothing of it is sent.
//
// Everything that decides a pixel is core's: `map::sampleChunk` reduces a column
// to what a map draws, `map::MapStore` remembers it, `map::refreshMapWindow`
// redraws what went stale and `map::renderMapWindow` copies the window. What is
// here is when to sample, when to redraw, the texture, and the column of numbers
// beside the picture. As in AlphaU's map_screen, which it comes from.
//
// **The picture is larger than what is seen of it** (core/map/map_scroll.hpp), and the
// player's arrow is not in it: walking, scrolling and turning move two quads, and the
// picture is drawn and uploaded again only when the view leaves it or the ground in it
// has changed.
//
// Ground is found in three ways: the world's own list of columns it wrote into, a
// walk outward from the player for what the map has never had, and, past where the
// world is sent to, a question to the other console, which has the rest of it on
// its card (`fetch`).
//
// **In GUI pixels, not device pixels**: one block is one of them, as large as
// everything else on the screen.

#include "core/map/map_fetch.hpp"
#include "core/map/map_palette.hpp"
#include "core/map/map_render.hpp"
#include "core/map/map_sample.hpp"
#include "core/map/map_scroll.hpp"
#include "core/map/map_store.hpp"
#include "core/net/pad_screen.hpp"
#include "core/render/world_streamer.hpp"
#include "core/texture/atlas_image.hpp"
#include "core/util/chunk_queue.hpp"
#include "core/play/camera.hpp"
#include "platform/switch/gpu.hpp"
#include "platform/switch/gui_draw.hpp"

#include <vector>

namespace mc::nx {

class MapScreen {
public:
    // What is drawn over the terrain: the 128-block grid says which of later
    // versions' maps this ground would be on, the 16-block one where the
    // chunks are. Off by default; the d-pad cycles it.
    enum class Grid { None, Tiles, ChunksAndTiles, Count };

    ~MapScreen() { shutdown(); }

    // Lays the page out on a GUI of this size and sizes the picture to what is
    // left of it. Does nothing when it already is.
    bool configure(int guiWidth, int guiHeight);
    void shutdown();

    // The whole page: the numbers and the picture. `focused` is whether the sticks
    // are the map's.
    void build(GuiDraw& gui, GuiDraw::List* list, const play::Camera& camera,
               bool focused) const;
    // A finger on the zoom or the grid row, which step it. False anywhere else.
    bool tap(int x, int y);
    // The left stick, up positive: half a window a second at every zoom.
    void scroll(float x, float y, float dt);

    // A different world: everything remembered belongs to the old one.
    void reset();

    // The colours, from the same atlas the world is drawn with. Called at
    // world open and again whenever the pack changes -- which is the whole
    // reason the store holds block ids rather than colours.
    void setPalette(const texture::AtlasImage& atlas);

    // The d-pad on the map's own page: left and right through the grids, up
    // and down through the zoom levels. The grid wraps (three named states
    // with no order between them); the zoom clamps (a line with two ends).
    void cycleGrid(int delta);
    Grid grid() const { return grid_; }
    const char* gridName() const;
    void cycleZoom(int delta);
    int zoom() const { return zoom_; }
    const char* zoomName() const;

    // **Scrolling the window off the player**, in blocks east and south.
    // A pan is an offset from the player rather than an anchor in the world:
    // the window still follows them, so a player who scrolls a screen north
    // and then walks keeps the same ground ahead of them rather than watching
    // the map drift back. Everything that asks where the map is looking goes
    // through `viewFor`, so this is one addition and not a flag threaded
    // through four callers.
    void pan(double blocksEast, double blocksSouth);
    // Back to the player. Letting the focus go calls this, because a map left
    // scrolled would be a map showing somewhere else with nothing on screen
    // saying why.
    void clearPan();
    bool panned() const { return panX_ != 0.0 || panZ_ != 0.0; }

    // Once a frame, after the world tick and before the draw. Nothing in the
    // game waits for it: it takes what the world changed, puts what that owes
    // on a queue, and spends a slice of the frame working the queue down.
    void update(render::WorldStreamer& world, const play::Camera& camera);

    // **The ground that is not coming with the world**: takes in what the other
    // console answered and asks for what the window still lacks. `distance` is how
    // far around `camera` the world is sent, in chunks. After `update`.
    void fetch(net::pad::ScreenClient& screen, const render::WorldStreamer& world,
               const play::Camera& camera, int distance, u32 nowMs);

    // Redraws the texture when anything that decides a pixel has moved, and
    // returns true when it did. Most frames it does not, and ground that changed
    // waits for a few others to change with it (`kContentNanos`).
    bool refresh(const play::Camera& camera);

    // The middle of the picture in blocks, which is the player unless the map
    // is panned. What the coordinate column prints.
    void centre(const play::Camera& camera, i32* blockX, i32* blockZ) const;

private:
    // What the last redraw was of. A redraw happens when this changes.
    struct Signature {
        i32 originX = 0;
        i32 originZ = 0;
        u32 stored = 0;
        Grid grid = Grid::None;
        int zoom = 0;
        u32 stamp = 0;
        bool valid = false;

        // All but the ground itself.
        bool samePlace(const Signature& other) const
        {
            return valid && other.valid && originX == other.originX && originZ == other.originZ
                   && grid == other.grid && zoom == other.zoom && stamp == other.stamp;
        }
    };
    // ...and of the arrow: which way, and where in its pixel.
    struct Marker {
        int yawStep = -1;
        int partX = 0;
        int partZ = 0;

        bool operator==(const Marker& other) const
        {
            return yawStep == other.yawStep && partX == other.partX && partZ == other.partZ;
        }
    };

    map::MapView viewFor(const play::Camera& camera) const;
    // Makes `picture_` one that has the view in it.
    void follow(const play::Camera& camera);
    // The arrow, at its pixel of the view.
    void refreshMarker(const play::Camera& camera);
    // One chunk, if the streamer can answer for it and the store's sample is
    // out of date. True when a sample was taken.
    bool sampleOne(render::WorldStreamer& world, i32 chunkX, i32 chunkZ,
                   map::MapChunkSample* scratch);
    void upload();

    map::MapStore store_;
    map::MapPalette palette_;
    ChunkQueue pending_;
    map::MapFetch fetch_;
    Signature shown_;
    i64 drawnAt_ = 0;

    // What the picture is of. Everything that asks for ground asks for all of it, so
    // the margin is there before it is scrolled to.
    map::MapWindow picture_;
    bool placed_ = false;

    std::vector<map::MapPixel> pixels_;
    int left_ = 0, top_ = 0;     // the picture's corner on the page
    int bottom_ = 0;             // ...and where the page ends
    Texture pages_[2];  // alternated, so a redraw never lands under the GPU
    int current_ = 0;
    Texture marker_;
    Marker markerShown_;
    int markerX_ = 0, markerY_ = 0;  // the pixel of the view its centre is in
    // What is seen of the picture.
    int width_ = 0;
    int height_ = 0;

    Grid grid_ = Grid::None;
    int zoom_ = 0;
    // Doubles rather than ints because the stick is analogue: a pan quantised
    // to whole blocks per frame could not be pushed slowly.
    double panX_ = 0.0;
    double panZ_ = 0.0;
    u32 stamp_ = 1;
    bool primed_ = false;
    bool resync_ = false;
    // The chunks the picture was last looked through for.
    bool touched_ = false;
    map::ChunkAt touchedMin_, touchedMax_;
};

}  // namespace mc::nx
