#pragma once

// **An account's picture, ready to draw**, round: the JPEG the system keeps for it,
// decoded once (libjpeg-turbo) and scaled to the exact pixels of the two sizes
// the Controllers screen has. The GUI samples its textures unfiltered, so a
// picture shrunk by the GPU would be a picture with pixels missing.
//
// A build without libjpeg-turbo (`MC_HAVE_JPEG` 0) decodes nothing, and its
// caller draws the placeholder: the same thing that happens to an account with
// no picture.

#include "core/util/types.hpp"
#include "platform/switch/gpu.hpp"
#include "platform/switch/gui_draw.hpp"

#include <vector>

namespace mc::nx {

class ProfilePicture {
public:
    // False for something that is not a JPEG, or is unreasonably big.
    bool decode(const std::vector<u8>& jpeg);
    bool valid() const { return !pixels_.empty(); }

    // Scales it for a GUI of `scale` device pixels a pixel. A no-op while that
    // stays the same; not from inside a list that already draws it.
    void prepare(int scale);

    // At (x, y), `edge` GUI pixels: `gui::kPlayerPictureEdge` or
    // `gui::kBenchPictureEdge`.
    void draw(GuiDraw& gui, GuiDraw::List* list, int x, int y, int edge) const;

private:
    std::vector<u8> pixels_;  // RGBA, as decoded
    int width_ = 0, height_ = 0;
    int scale_ = 0;
    Texture texture_;  // both sizes side by side, 32 GUI pixels square
};

}  // namespace mc::nx
