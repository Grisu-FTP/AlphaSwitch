#pragma once

// **The map of a paired Switch** (docs/switch-port.md, Consoles as gamepads): the
// gamepad draws it from its own copy of the world, so nothing of it is sent.
//
// What decides a pixel, when to sample and when to draw again are core's
// (core/map/map_model.hpp). What is here is the textures and the column of numbers
// beside the picture.

#include "core/map/map_model.hpp"
#include "core/net/pad_screen.hpp"
#include "core/play/camera.hpp"
#include "core/render/world_streamer.hpp"
#include "core/texture/atlas_image.hpp"
#include "platform/switch/gpu.hpp"
#include "platform/switch/gui_draw.hpp"

namespace mc::nx {

class MapScreen {
public:
    MapScreen();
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
    // The left stick, up positive.
    void scroll(float x, float y, float dt)
    {
        model_.controls().scroll(x, y, dt, model_.width(), model_.height());
    }
    map::MapControls& controls() { return model_.controls(); }

    // The model's, with a camera: see there.
    void reset() { model_.reset(); }
    void setPalette(const texture::AtlasImage& atlas) { model_.setPalette(atlas); }
    void update(render::WorldStreamer& world, const play::Camera& camera);
    void fetch(net::pad::ScreenClient& screen, const render::WorldStreamer& world,
               const play::Camera& camera, int distance, u32 nowMs);
    // ...and uploads what it drew.
    void refresh(const play::Camera& camera);

private:
    map::MapModel model_;
    int left_ = 0, top_ = 0;     // the picture's corner on the page
    int bottom_ = 0;             // ...and where the page ends
    Texture pages_[2];  // alternated, so a redraw never lands under the GPU
    int current_ = 0;
    Texture marker_;
};

}  // namespace mc::nx
