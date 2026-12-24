// The map on a paired Switch. See map_screen.hpp.

#include "platform/switch/map_screen.hpp"

#include "platform/switch/bottom_screen.hpp"
#include "platform/switch/clock.hpp"
#include "platform/switch/log.hpp"

#include <cmath>
#include <cstdio>

namespace mc::nx {

namespace {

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

u64 micros()
{
    return u64(monotonicNanos()) / 1000u;
}

map::MapModel::At at(const play::Camera& camera)
{
    return map::MapModel::At{camera.x, camera.z, camera.yaw};
}

}  // namespace

MapScreen::MapScreen() : model_(&micros) {}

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
    if (!model_.configure(width, height)) {
        return true;
    }
    bool made = marker_.create(map::MapModel::kMarkerEdge, map::MapModel::kMarkerEdge);
    for (Texture& page : pages_) {
        made = made && page.create(model_.pictureWidth(), model_.pictureHeight());
    }
    if (!made) {
        logPrintf("map: no texture for %d x %d", model_.pictureWidth(), model_.pictureHeight());
        shutdown();
    }
    return made;
}

void MapScreen::shutdown()
{
    model_.shutdown();
    for (Texture& page : pages_) {
        page.destroy();
    }
    marker_.destroy();
}

void MapScreen::update(render::WorldStreamer& world, const play::Camera& camera)
{
    model_.update(world, at(camera));
}

void MapScreen::fetch(net::pad::ScreenClient& screen, const render::WorldStreamer& world,
                      const play::Camera& camera, int distance, u32 nowMs)
{
    model_.fetch(screen, world, at(camera), distance, nowMs);
}

void MapScreen::refresh(const play::Camera& camera)
{
    const map::MapModel::Changed changed = model_.refresh(at(camera));
    if (changed.marker) {
        for (int y = 0; y < marker_.height(); ++y) {
            model_.markerRow(y, marker_.row(y));
        }
        marker_.flush();
    }
    if (changed.picture) {
        current_ ^= 1;
        Texture& page = pages_[current_];
        for (int y = 0; y < page.height(); ++y) {
            model_.pictureRow(y, page.row(y));
        }
        page.flush();
    }
}

bool MapScreen::tap(int x, int y)
{
    if (x < kColumnLeft || x >= kColumnLeft + kColumnWidth) {
        return false;
    }
    const int row = y - BottomScreen::pageTop() + 3;  // a row is wider than its letters
    if (row >= kZoomRow && row < kZoomRow + kRow) {
        model_.controls().nextZoom();
        return true;
    }
    if (row >= kGridRow && row < kGridRow + kRow) {
        model_.controls().cycleGrid(1);
        return true;
    }
    return false;
}

void MapScreen::build(GuiDraw& gui, GuiDraw::List* list, const play::Camera& camera,
                      bool focused) const
{
    const map::MapControls& controls = model_.controls();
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
    model_.centre(at(camera), &centreX, &centreZ);
    char text[16];
    const char* const axes[3] = {"x", "y", "z"};
    const i32 values[3] = {centreX, i32(std::floor(camera.y)), centreZ};
    for (int i = 0; i < 3; ++i) {
        std::snprintf(text, sizeof(text), "%d", int(values[i]));
        row(kFirstRow + i * kRow, axes[i], text);
    }
    row(kZoomRow, "zoom", controls.zoomName());
    row(kGridRow, "grid", controls.gridName());
    if (controls.panned()) {
        gui.text(list, kTextLeft, top + kGridRow + kRow, "scrolled", kFocusInk);
    } else if (focused) {
        row(kGridRow + kRow, "stick", "scroll");
    }

    const Texture& picture = pages_[current_];
    gui.fill(list, left_ - 1, top_ - 1, model_.width() + 2, model_.height() + 2, kOutline);
    map::MapModel::Quad q;
    if (picture.valid() && model_.pictureQuad(&q)) {
        gui.quad(list, &picture, GuiDraw::Blend::Alpha, left_ + q.x, top_ + q.y, q.width, q.height,
                 q.u, q.v, q.width, q.height, picture.width(), picture.height());
    }
    if (marker_.valid() && model_.markerQuad(&q)) {
        gui.quad(list, &marker_, GuiDraw::Blend::Alpha, left_ + q.x, top_ + q.y, q.width, q.height,
                 q.u, q.v, q.width, q.height, marker_.width(), marker_.height());
    }
}

}  // namespace mc::nx
