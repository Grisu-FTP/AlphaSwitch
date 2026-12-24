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
// **What is read, kept, moved and drawn is core/preview/list_preview.hpp's.** Here are the
// textures, the shader and the draws.

#include "core/preview/list_preview.hpp"
#include "core/util/types.hpp"
#include "platform/switch/gpu.hpp"

namespace mc::nx {

using preview::PreviewRow;
using preview::PreviewScreen;

// Where the picture goes. `App` fills this from the `GuiDraw::List` of whichever
// screen is carrying the preview, so a television border and the GUI scale are
// already accounted for, and from that screen's own buffers, which the depth
// clear in front of the pass needs.
struct PreviewView : preview::PreviewFrame {
    // The window it is really drawn over, when that is another size: a GUI laid
    // out on another console. 0 for the same.
    int windowWidth = 0, windowHeight = 0;
    // **A part of a split screen**: `windowWidth` by `windowHeight` is then that part's
    // size, this its corner, and `wholeHeight` the height of the window it is in.
    int windowX = 0, windowY = 0, wholeHeight = 0;
};

class MenuPreview final : public preview::ListPreview {
public:
    MenuPreview() = default;
    ~MenuPreview() override { shutdown(); }

    // The shader, the shared geometry and the worker. False when any of it would not
    // load, in which case the menu draws its rows on both screens as it did before this
    // existed.
    bool init();
    void shutdown();

    // The 3D half, into `view`'s screen. The caller has already drawn that screen's
    // backdrop and draws its labels afterwards.
    void draw(const PreviewView& view);

    // **The Skins and Texture Packs pictures go to a gamepad as their images**: the host's
    // skin sheet or the pack's terrain, sent as one of the page's GUI textures
    // (gui_feed.hpp), and what that page shows of it (`net::UiPreview`). The gamepad stands
    // the characters up and walks them, or lays the pack's scene out, itself.
    //
    // The host's end: what is ready of the screen that is up, and the texture it is in;
    // null with nothing to show yet. Every frame while it is shown.
    const Texture* describe(net::UiPreview* out);
    // The gamepad's end, after `showRemote`: drawn out of `sheet`, a GUI texture the host
    // sent; nothing while null.
    void drawRemote(const PreviewView& view, const Texture* sheet, const net::UiPreview& what);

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
    void drawPlayer(const PreviewView& view, const Texture& sheet, const Texture& armourSheet,
                    int pageX, int pageY, float footX, float footY, float pixelsPerBlock,
                    int clipX, int clipY, int clipW, int clipH, const PlayerPose& pose);

private:
    void* allocVertices(usize bytes) override;
    void freeVertices(void* block) override;
    void flushVertices(void* block, usize offset, usize bytes) override;
    bool storeSkinPage(int page, const u8* rgba) override;
    bool storePack(int index, const u8* rgba) override;
    bool storeAtlas(const u8* rgba) override;
    void setView(const preview::PreviewCamera& camera) override;
    void drawVertices(const void* block, u32 first, u32 count,
                      preview::PreviewSheet sheet) override;

    const Texture& textureOf(preview::PreviewSheet sheet) const;
    // Keeps `view` for the draws that follow.
    void bindPipeline(const PreviewView& view);

    PreviewView view_;
    const Texture* given_ = nullptr;  // `PreviewSheet::Given`

    Program program_;
    bool loaded_ = false;
    GLint uViewProj_ = -1, uOrigin_ = -1, uFog_ = -1, uFogColour_ = -1, uAlphaRef_ = -1;
    int sAtlas_ = -1, sLightmap_ = -1;

    Texture white_;
    // The world's own lightmap, held at noon: the diorama's vertices carry the light their
    // chunks were saved with, and everything else here is 0xFF.
    Texture lightmap_;
    Texture skinSheet_;
    Texture packs_[kPackTextures];
    Texture atlas_;
};

}  // namespace mc::nx
