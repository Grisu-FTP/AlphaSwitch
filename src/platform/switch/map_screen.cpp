// The map on a paired Switch. See map_screen.hpp.

#include "platform/switch/map_screen.hpp"

#include "core/diag/section_timer.hpp"
#include "core/util/math.hpp"
#include "platform/switch/bottom_screen.hpp"
#include "platform/switch/clock.hpp"
#include "platform/switch/log.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <iterator>

namespace mc::nx {

namespace {

// Ground nobody has looked at. a1.1.2's GUI panel shadow, so the unexplored
// part of the map reads as the page it is drawn on rather than as a hole.
constexpr map::MapPixel kUnexplored = map::rgb565(58, 58, 62);
// The 128-block grid, which is the claim "this lines up with later versions'
// maps" made visible.
constexpr map::MapPixel kTileGrid = map::rgb565(120, 60, 60);
constexpr map::MapPixel kMarkerFill = map::rgb565(255, 255, 255);
constexpr map::MapPixel kMarkerOutline = map::rgb565(0, 0, 0);
constexpr float kMarkerLength = 11.0f;
// The arrow's own little picture: room for it and its outline at any angle about the
// middle, and a colour nothing in it has for where there is none.
constexpr int kMarkerEdge = 28;
constexpr int kMarkerCentre = kMarkerEdge / 2;
constexpr map::MapPixel kMarkerNone = map::rgb565(255, 0, 255);
// How finely the arrow is placed inside a pixel.
constexpr int kMarkerParts = 4;

// How much further than the view the picture reaches, in its own pixels. At a walk that
// is seven seconds, and at the stick's fastest scroll a fifth of one.
constexpr int kMargin = 32;
// **Ground that came in, or was dug up, waits this long for more of it**: while a map
// fills there is something new every frame, and each of those would be the whole
// picture again.
constexpr i64 kContentNanos = 100000000;

// How long a frame may spend sampling, and the larger allowance a cold map
// gets until it has caught up once. The clock is read *after* each chunk, so a
// frame always samples at least one: the queue can fall behind, it cannot
// stall.
constexpr u32 kSampleMicros = 1200;
constexpr u32 kPrimeMicros = 6000;

i32 chunkOf(double block)
{
    return floorDiv(i32(std::floor(block)), map::kChunkPixels);
}

// The window reaches further than the render distance at the smaller settings,
// and at zoom -1 it covers four times the ground. A store that cannot hold the
// window thrashes rather than degrading -- the ring walk touches the centre
// first, so the least-recently-used entry would be the ground under the
// player. At zoom -1 the picture and its margin are some 1,850 chunks; 4,096 is
// 6 MB, on a console with 1 GB.
constexpr int kStoreChunks = 4096;

u32 microsSince(i64 began)
{
    return u32((monotonicNanos() - began) / 1000);
}

// The page's colours, as the menus have them.
constexpr u32 kInk = 0xFFF0F0F0u;
constexpr u32 kInkDim = 0xFFA0A0A0u;
constexpr u32 kOutline = 0xFF141414u;
constexpr u32 kPanel = 0xFF2A2A2Au;
constexpr u32 kFocusInk = 0xFFFFFF55u;
constexpr u32 kBevelLight = 0x30FFFFFFu;
constexpr u32 kBevelDark = 0x40000000u;

// The column of numbers, and where its two rows that can be touched are.
constexpr int kColumnLeft = 2, kColumnWidth = 84;
constexpr int kTextLeft = 8, kRow = 14;
constexpr int kFirstRow = 8;                       // below the top of the page
constexpr int kZoomRow = kFirstRow + 3 * kRow + 6;
constexpr int kGridRow = kZoomRow + kRow;

}  // namespace

bool MapScreen::configure(int guiWidth, int guiHeight)
{
    left_ = kColumnLeft + kColumnWidth + 4;
    top_ = BottomScreen::pageTop() + 2;
    bottom_ = BottomScreen::pageBottom(guiHeight);
    const int width = guiWidth - left_ - 4;
    const int height = bottom_ - top_ - 2;
    // A size that came over the air is not to be believed.
    if (width <= 0 || height <= 0 || guiWidth > 1920 || guiHeight > 1080) {
        return false;
    }
    if (width == width_ && height == height_ && pages_[0].valid()) {
        return true;
    }
    shutdown();
    width_ = width;
    height_ = height;
    const int wide = width + 2 * kMargin, tall = height + 2 * kMargin;
    pixels_.assign(usize(wide) * usize(tall), kUnexplored);
    placed_ = false;
    markerShown_ = Marker{};
    bool made = marker_.create(kMarkerEdge, kMarkerEdge);
    for (Texture& page : pages_) {
        made = made && page.create(wide, tall);
    }
    if (!made) {
        logPrintf("map: no texture for %d x %d", wide, tall);
        shutdown();
        return false;
    }
    store_.setCapacity(kStoreChunks);
    // The queue holds a whole cold window with room to spare; an overflow is
    // recovered from by a resync rather than being a lost chunk for ever.
    pending_.setCapacity(kStoreChunks);
    shown_ = Signature{};
    return true;
}

void MapScreen::shutdown()
{
    for (Texture& page : pages_) {
        page.destroy();
    }
    marker_.destroy();
}

void MapScreen::reset()
{
    store_.clear();
    pending_.clear();
    fetch_.reset();
    shown_ = Signature{};
    primed_ = false;
    resync_ = false;
    touched_ = false;
    placed_ = false;
    clearPan();
}

void MapScreen::pan(double blocksEast, double blocksSouth)
{
    // A guard on the `i32` floor in `viewFor` rather than a limit on where
    // the map may look: a million blocks is past the Far Lands and further
    // than a focused stick can be pushed in an afternoon.
    constexpr double kLimit = 1048576.0;
    panX_ += blocksEast;
    panZ_ += blocksSouth;
    panX_ = panX_ < -kLimit ? -kLimit : (panX_ > kLimit ? kLimit : panX_);
    panZ_ = panZ_ < -kLimit ? -kLimit : (panZ_ > kLimit ? kLimit : panZ_);
}

void MapScreen::clearPan()
{
    panX_ = 0.0;
    panZ_ = 0.0;
}

void MapScreen::setPalette(const texture::AtlasImage& atlas)
{
    map::buildMapPalette(atlas, &palette_);
    // Every patch in the store was drawn in the old pack's colours, and
    // nothing about the player has moved to say so.
    ++stamp_;
    shown_ = Signature{};
}

void MapScreen::cycleGrid(int delta)
{
    if (delta == 0) {
        return;
    }
    const int count = int(Grid::Count);
    int next = (int(grid_) + delta) % count;
    if (next < 0) {
        next += count;
    }
    grid_ = Grid(next);
    // **Every patch drawn so far has the old grid in its pixels**, so the stamp
    // moves with it: without this only chunks that had never been drawn took
    // the new setting, and the rest kept the old lines until they were resampled.
    ++stamp_;
    shown_ = Signature{};
}

const char* MapScreen::gridName() const
{
    switch (grid_) {
    case Grid::Tiles:
        return "128";
    case Grid::ChunksAndTiles:
        return "16+128";
    default:
        return "off";
    }
}

void MapScreen::cycleZoom(int delta)
{
    const int next = zoom_ + delta;
    // A step that would leave the range does nothing at all: coming out of the
    // far end of a magnified map is a jump a player has to undo.
    if (next >= map::kZoomMin && next <= map::kZoomMax) {
        zoom_ = next;
    }
}

const char* MapScreen::zoomName() const
{
    switch (zoom_) {
    case -1:
        return "1/2";
    case 1:
        return "x2";
    case 2:
        return "x4";
    default:
        return "1:1";
    }
}

// Centred on where the player is, so the marker sits in the middle and the ground
// scrolls under it, a pixel at a time.
//
// **Everything that asks where the map is looking comes through here** -- the picture
// and what is sampled for it, the part of it that is shown and the marker -- which is
// what makes the pan one addition rather than a flag threaded through four callers. See
// the header.
map::MapView MapScreen::viewFor(const play::Camera& camera) const
{
    return map::mapViewAround(camera.x + panX_, camera.z + panZ_, width_, height_, zoom_);
}

void MapScreen::follow(const play::Camera& camera)
{
    const map::MapView view = viewFor(camera);
    int x = 0, y = 0;
    if (!placed_ || !map::mapViewIn(picture_, view, &x, &y)) {
        picture_ = map::mapPictureFor(view, kMargin);
        placed_ = true;
    }
}

void MapScreen::centre(const play::Camera& camera, i32* blockX, i32* blockZ) const
{
    *blockX = i32(std::floor(camera.x + panX_));
    *blockZ = i32(std::floor(camera.z + panZ_));
}

bool MapScreen::sampleOne(render::WorldStreamer& world, i32 chunkX, i32 chunkZ,
                          map::MapChunkSample* scratch)
{
    // Zero is a column the streamer does not hold. A held sample of ground
    // that is no longer resident stays exactly as it was: it is the last true
    // thing anyone knew about that chunk, and there is nothing to replace it
    // with.
    const u32 serial = world.columnBlockSerial(chunkX, chunkZ);
    if (serial == 0) {
        return false;
    }
    if (store_.find(chunkX, chunkZ) != nullptr && serial == store_.sampleSerial(chunkX, chunkZ)) {
        return false;
    }
    const world::ChunkColumn* column = world.residentColumn(chunkX, chunkZ);
    if (column == nullptr) {
        return false;
    }
    map::sampleChunk(*column, scratch);
    store_.store(chunkX, chunkZ, *scratch, serial);
    return true;
}

void MapScreen::update(render::WorldStreamer& world, const play::Camera& camera)
{
    if (width_ <= 0) {
        return;
    }
    const i64 began = monotonicNanos();
    follow(camera);
    const map::MapWindow window = picture_;

    i32 minChunkX = 0, minChunkZ = 0, maxChunkX = 0, maxChunkZ = 0;
    map::windowChunkRange(window, &minChunkX, &minChunkZ, &maxChunkX, &maxChunkZ);

    // Keeping what is on screen alive costs a lookup per chunk of the picture, so it
    // happens when that has others in it rather than every frame.
    const bool moved = !touched_ || minChunkX != touchedMin_.x || minChunkZ != touchedMin_.z
                       || maxChunkX != touchedMax_.x || maxChunkZ != touchedMax_.z;
    touchedMin_ = {minChunkX, minChunkZ};
    touchedMax_ = {maxChunkX, maxChunkZ};
    touched_ = true;

    // **The world's own list of what it wrote into.** This is the whole of
    // "the map follows the world", and it is a pop per changed chunk rather
    // than a lookup per visible chunk: a lake draining for a minute puts two
    // coordinates here.
    resync_ = resync_ || world.changedColumnsOverflowed();
    i32 changedX = 0, changedZ = 0;
    while (world.takeChangedColumn(&changedX, &changedZ)) {
        const bool inWindow = changedX >= minChunkX && changedX <= maxChunkX
                              && changedZ >= minChunkZ && changedZ <= maxChunkZ;
        if (inWindow || store_.find(changedX, changedZ) != nullptr) {
            pending_.push(changedX, changedZ);
        }
    }

    // **And the ground the map has never had**, nearest the player first in
    // square rings. The order is the difference between a map that fills in
    // and one that looks broken: a raster walk with a budget smaller than the
    // window reaches the ground under the marker about halfway through, and
    // everything before that is picture arriving in a corner.
    if (moved || resync_) {
        const i32 centreChunkX = floorDiv(
            window.originBlockX + map::mapWindowBlocks(window.width, window.zoom) / 2,
            map::kChunkPixels);
        const i32 centreChunkZ = floorDiv(
            window.originBlockZ + map::mapWindowBlocks(window.height, window.zoom) / 2,
            map::kChunkPixels);
        const i32 reach = std::max(std::max(centreChunkX - minChunkX, maxChunkX - centreChunkX),
                                   std::max(centreChunkZ - minChunkZ, maxChunkZ - centreChunkZ));

        for (i32 ring = 0; ring <= reach; ++ring) {
            for (i32 chunkZ = centreChunkZ - ring; chunkZ <= centreChunkZ + ring; ++chunkZ) {
                if (chunkZ < minChunkZ || chunkZ > maxChunkZ) {
                    continue;
                }
                const bool edgeRow = chunkZ == centreChunkZ - ring
                                     || chunkZ == centreChunkZ + ring;
                for (i32 chunkX = centreChunkX - ring; chunkX <= centreChunkX + ring; ++chunkX) {
                    // Only the ring itself: everything inside it was visited
                    // by a smaller `ring`, and revisiting would make this
                    // quartic.
                    if (!edgeRow && chunkX != centreChunkX - ring
                        && chunkX != centreChunkX + ring) {
                        continue;
                    }
                    if (chunkX < minChunkX || chunkX > maxChunkX) {
                        continue;
                    }
                    if (store_.find(chunkX, chunkZ) == nullptr) {
                        pending_.push(chunkX, chunkZ);
                        continue;
                    }
                    if (moved) {
                        store_.touch(chunkX, chunkZ);
                    }
                    // The fallback, and only ever the fallback: asking the
                    // streamer about a chunk the map already holds is the pass
                    // the change list exists to make unnecessary.
                    if (resync_
                        && world.columnBlockSerial(chunkX, chunkZ)
                               != store_.sampleSerial(chunkX, chunkZ)) {
                        pending_.push(chunkX, chunkZ);
                    }
                }
            }
        }
    }
    resync_ = pending_.overflowed();

    // Whatever is on the queue, for as long as the frame can spare.
    const u32 allowance = primed_ ? kSampleMicros : kPrimeMicros;
    map::MapChunkSample scratch;
    bool tookAny = false;
    i32 chunkX = 0, chunkZ = 0;
    while (pending_.pop(&chunkX, &chunkZ)) {
        MC_SECTION("map.sampleChunk");
        tookAny = sampleOne(world, chunkX, chunkZ, &scratch) || tookAny;
        if (microsSince(began) >= allowance) {
            break;
        }
    }
    // **The cold start ends when a frame finds nothing to take**, not when the
    // window is full: the map reaches further than the render distance does at
    // the smaller settings, so waiting for every chunk would leave the burst
    // allowance on for ever.
    if (!tookAny) {
        primed_ = true;
    }
}

void MapScreen::fetch(net::pad::ScreenClient& screen, const render::WorldStreamer& world,
                      const play::Camera& camera, int distance, u32 nowMs)
{
    if (width_ <= 0) {
        return;
    }
    follow(camera);
    for (const net::pad::MapChunk& chunk : screen.mapChunks()) {
        fetch_.answered(chunk.at, chunk.found);
        // **Serial 0, which no column has**: should the world come this way after
        // all, what is in it takes this one's place (`sampleOne`).
        if (chunk.found && world.columnBlockSerial(chunk.at.x, chunk.at.z) == 0) {
            store_.store(chunk.at.x, chunk.at.z, chunk.sample, 0);
        }
    }
    screen.mapChunks().clear();

    struct Coming {
        const render::WorldStreamer& world;
        i32 x, z;
        int distance;
    } coming{world, chunkOf(camera.x), chunkOf(camera.z), distance};
    map::ChunkAt wanted[map::MapFetch::kOutstanding];
    const int count = fetch_.pick(
        picture_, store_,
        [](void* ctx, i32 x, i32 z) {
            const Coming& c = *static_cast<const Coming*>(ctx);
            return (std::abs(x - c.x) <= c.distance && std::abs(z - c.z) <= c.distance)
                   || c.world.columnBlockSerial(x, z) != 0;
        },
        &coming, nowMs, wanted);
    if (count > 0) {
        screen.askMap(wanted, count);
    }
}

bool MapScreen::refresh(const play::Camera& camera)
{
    if (width_ <= 0 || !pages_[0].valid()) {
        return false;
    }
    follow(camera);
    refreshMarker(camera);

    Signature now;
    now.originX = picture_.originBlockX;
    now.originZ = picture_.originBlockZ;
    now.stored = store_.stats().stored;
    now.grid = grid_;
    now.zoom = zoom_;
    now.stamp = stamp_;
    now.valid = true;
    const i64 nanos = monotonicNanos();
    if (now.samePlace(shown_)
        && (now.stored == shown_.stored || nanos - drawnAt_ < kContentNanos)) {
        return false;
    }
    shown_ = now;
    drawnAt_ = nanos;

    map::MapStyle style;
    style.unexplored = kUnexplored;
    style.chunkGrid = grid_ == Grid::ChunksAndTiles;
    style.tileGrid = grid_ != Grid::None;
    style.tileGridColour = kTileGrid;

    map::MapSurface target;
    target.pixels = pixels_.data();
    target.strideX = 1;
    target.strideZ = picture_.width;

    // Two steps, and the second is what a redraw costs most of the time:
    // refreshing draws the patches that went stale, and the copy is the rest.
    {
        MC_SECTION("map.refreshPatches");
        map::refreshMapWindow(store_, palette_, picture_, style, stamp_);
    }
    {
        MC_SECTION("map.render");
        map::renderMapWindow(store_, picture_, style, target);
    }

    MC_SECTION("map.upload");
    upload();
    return true;
}

// **The arrow is a picture of its own**, drawn again when it turns a step or has moved
// a part of a pixel: three kilobytes, where it used to be the whole map.
void MapScreen::refreshMarker(const play::Camera& camera)
{
    const map::MapView view = viewFor(camera);
    const double x = map::mapPixelOf(camera.x, zoom_) - double(view.left);
    const double y = map::mapPixelOf(camera.z, zoom_) - double(view.top);
    markerX_ = int(std::floor(x));
    markerY_ = int(std::floor(y));
    Marker now;
    now.yawStep = map::yawStep(camera.yaw);
    now.partX = int((x - double(markerX_)) * kMarkerParts);
    now.partZ = int((y - double(markerY_)) * kMarkerParts);
    if (now == markerShown_) {
        return;
    }
    markerShown_ = now;

    map::MapPixel pixels[kMarkerEdge * kMarkerEdge];
    std::fill(std::begin(pixels), std::end(pixels), kMarkerNone);
    map::MapWindow window;
    window.width = kMarkerEdge;
    window.height = kMarkerEdge;
    map::drawMarker(map::MapSurface{pixels, 1, kMarkerEdge}, window,
                    kMarkerCentre + double(now.partX) / kMarkerParts,
                    kMarkerCentre + double(now.partZ) / kMarkerParts,
                    map::yawFromStep(now.yawStep), kMarkerLength, kMarkerFill, kMarkerOutline);
    for (int row = 0; row < kMarkerEdge; ++row) {
        u8* out = marker_.row(row);
        for (int column = 0; column < kMarkerEdge; ++column) {
            const map::MapPixel p = pixels[row * kMarkerEdge + column];
            const u8 level = p == kMarkerFill ? 255 : 0;
            out[column * 4 + 0] = out[column * 4 + 1] = out[column * 4 + 2] = level;
            out[column * 4 + 3] = p == kMarkerNone ? 0 : 255;
        }
    }
    marker_.flush();
}

void MapScreen::upload()
{
    current_ ^= 1;
    Texture& page = pages_[current_];
    const int wide = page.width(), tall = page.height();
    for (int y = 0; y < tall; ++y) {
        u8* out = page.row(y);
        const map::MapPixel* in = &pixels_[usize(y) * usize(wide)];
        for (int x = 0; x < wide; ++x) {
            const map::MapPixel p = in[x];
            // RGB565 to RGBA8, the top bits repeated into the low ones so
            // white stays white. The map is opaque everywhere: unexplored
            // ground is a colour, not a hole.
            const int r = (p >> 11) & 0x1F, g = (p >> 5) & 0x3F, b = p & 0x1F;
            u8* texel = out + x * 4;
            texel[0] = u8((r << 3) | (r >> 2));
            texel[1] = u8((g << 2) | (g >> 4));
            texel[2] = u8((b << 3) | (b >> 2));
            texel[3] = 255;
        }
    }
    page.flush();
}

void MapScreen::scroll(float x, float y, float dt)
{
    constexpr double kWindowsPerSecond = 0.5;
    // Up is north, which is -z.
    pan(double(x) * double(map::mapWindowBlocks(width_, zoom_)) * kWindowsPerSecond * double(dt),
        double(-y) * double(map::mapWindowBlocks(height_, zoom_)) * kWindowsPerSecond
            * double(dt));
}

bool MapScreen::tap(int x, int y)
{
    if (x < kColumnLeft || x >= kColumnLeft + kColumnWidth) {
        return false;
    }
    const int row = y - BottomScreen::pageTop() + 3;  // a row is wider than its letters
    if (row >= kZoomRow && row < kZoomRow + kRow) {
        // Round, for a finger has only the one direction.
        zoom_ = zoom_ < map::kZoomMax ? zoom_ + 1 : map::kZoomMin;
        return true;
    }
    if (row >= kGridRow && row < kGridRow + kRow) {
        cycleGrid(1);
        return true;
    }
    return false;
}

void MapScreen::build(GuiDraw& gui, GuiDraw::List* list, const play::Camera& camera,
                      bool focused) const
{
    const int top = BottomScreen::pageTop();
    gui.fill(list, kColumnLeft, top, kColumnWidth, bottom_ - top, kPanel);
    gui.fill(list, kColumnLeft, top, kColumnWidth, 1, kBevelLight);
    gui.fill(list, kColumnLeft, bottom_ - 1, kColumnWidth, 1, kBevelDark);

    const int right = kColumnLeft + kColumnWidth - 6;
    const auto row = [&](int y, const char* label, const char* value) {
        gui.text(list, kTextLeft, top + y, label, kInkDim);
        gui.text(list, right - gui.textWidth(value), top + y, value, kInk);
    };
    // **The middle of the picture**, which is the player until it is scrolled.
    i32 centreX = 0, centreZ = 0;
    centre(camera, &centreX, &centreZ);
    char text[16];
    const char* const axes[3] = {"x", "y", "z"};
    const i32 values[3] = {centreX, i32(std::floor(camera.y)), centreZ};
    for (int i = 0; i < 3; ++i) {
        std::snprintf(text, sizeof(text), "%d", int(values[i]));
        row(kFirstRow + i * kRow, axes[i], text);
    }
    row(kZoomRow, "zoom", zoomName());
    row(kGridRow, "grid", gridName());
    if (panned()) {
        gui.text(list, kTextLeft, top + kGridRow + kRow, "scrolled", kFocusInk);
    } else if (focused) {
        row(kGridRow + kRow, "stick", "scroll");
    }

    const Texture& picture = pages_[current_];
    gui.fill(list, left_ - 1, top_ - 1, width_ + 2, height_ + 2, kOutline);
    int x = 0, y = 0;
    if (!picture.valid() || !map::mapViewIn(picture_, viewFor(camera), &x, &y)) {
        return;
    }
    gui.quad(list, &picture, GuiDraw::Blend::Alpha, left_, top_, width_, height_, x, y, width_,
             height_, picture.width(), picture.height());
    // The arrow, cut off where the map ends: scrolled, the player may be past it.
    const int left = std::max(markerX_ - kMarkerCentre, 0);
    const int upper = std::max(markerY_ - kMarkerCentre, 0);
    const int east = std::min(markerX_ - kMarkerCentre + kMarkerEdge, width_);
    const int lower = std::min(markerY_ - kMarkerCentre + kMarkerEdge, height_);
    if (left < east && upper < lower) {
        gui.quad(list, &marker_, GuiDraw::Blend::Alpha, left_ + left, top_ + upper, east - left,
                 lower - upper, left - (markerX_ - kMarkerCentre),
                 upper - (markerY_ - kMarkerCentre), east - left, lower - upper, kMarkerEdge,
                 kMarkerEdge);
    }
}

}  // namespace mc::nx
