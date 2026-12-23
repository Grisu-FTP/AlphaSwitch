#pragma once

// **The GUI on its way to a gamepad**: the finished lists of a frame and the
// textures they use, packed for core/net/pad_screen.hpp. Sent as quads, it is as
// sharp on the other console as on this one, and no screen of it has to exist
// twice.
//
// **Main thread, but for the packing**, which a worker does. A frame that looks
// like the last one is dropped before it gets there, and one that comes while the
// worker is busy waits in the only place there is, for the next to replace it.

#include "core/net/pad_screen.hpp"
#include "core/util/types.hpp"
#include "platform/switch/gui_draw.hpp"

#include <memory>

namespace mc::nx {

// One GUI: lists that are one picture, drawn in this order and laid out alike.
// With more than one, the inventory's figure comes after the first.
struct GuiPicture {
    const GuiDraw::List* lists[2] = {nullptr, nullptr};
    int count = 0;  // 0 is none
    net::UiKind kind = net::UiKind::Overlay;
    u16 panorama = 0;  // `UiFrame::panorama`; the table comes after the first list too
    // `Skins` and `Packs`: the image their picture is drawn from, sent as one of the
    // frame's textures, and `UiFrame::preview` but for `sheet`, which is filled in.
    const Texture* sheet = nullptr;
    const net::UiPreview* preview = nullptr;
};

class GuiFeed {
public:
    static constexpr int kPictures = net::pad::ScreenHost::kPictures;

    GuiFeed();
    ~GuiFeed();
    GuiFeed(const GuiFeed&) = delete;
    GuiFeed& operator=(const GuiFeed&) = delete;

    // `pictures` are `kPictures`; one that is none is forgotten, so that it does not
    // come back as it was. Between `GuiDraw::end` and the next `begin`.
    void offer(const GuiDraw& gui, const GuiPicture* pictures);

    // Hands over what is packed.
    void deliver(net::pad::ScreenHost& screens, u32 nowMs);

    // **So many textures have come and gone that everybody should start over**,
    // with a new `GuiFeed` and a new screen for each.
    bool worn() const;

private:
    void offer(const GuiDraw& gui, int at, const GuiPicture& picture);

    struct Impl;
    std::unique_ptr<Impl> impl_;
};

// A received picture as two lists for `gui`: what lies under the figure, and what
// over it. `texture` finds a texture by its id, or null.
void openReceived(GuiDraw& gui, const net::UiFrame& frame,
                  const Texture* (*texture)(void* ctx, u16 id), void* ctx,
                  GuiDraw::List* under, GuiDraw::List* over);

}  // namespace mc::nx
