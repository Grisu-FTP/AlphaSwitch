#pragma once

// The images every 2D screen draws from, uploaded once: a field of another original class (hotbar,
// selection, buttons), `icons.png` (crosshair, hearts, armour, air), the dirt
// backdrop, and the font.
//
// **Until texture packs load (step 5) they are stand-ins, laid out on the real
// sheets' coordinates** so a pack's sheet drops in with no change to anything
// that draws: a field of another original class's hotbar at (0, 0), selection at (0, 22) and the three
// button rows at v = 46, 66, 86 (disabled, normal, hovered -- `fk`'s
// `46 + 20 * state`); `icons.png`'s crosshair at (0, 0) beside core's heart,
// armour and bubble cells. The art is this project's own: plain dark boxes, a
// bevel, a thin plus. The backdrop is a1.1.2's rule applied to whatever dirt
// the atlas has (core/texture/background), and the font is libctru's console
// font through core/gui/text (data/fonts/README.md).

#include "core/gui/container_art.hpp"
#include "core/texture/font.hpp"
#include "core/util/types.hpp"
#include "platform/switch/gpu.hpp"

#include <vector>

namespace mc::nx {

inline constexpr int kGuiSheetEdge = 256;

// The four container windows a pack carries -- `gui/inventory.png`,
// `gui/crafting.png`, `gui/container.png` and `gui/furnace.png` -- in
// `gui::ArtSheet`'s own order, so a sheet is indexed by the enum and there is
// no second table to keep in step.
inline constexpr int kWindowSheetCount = 4;
extern const char* const kWindowSheetPaths[kWindowSheetCount];

// `fk`'s sprite rows, by state.
inline constexpr int kButtonDisabledV = 46;
inline constexpr int kButtonNormalV = 66;
inline constexpr int kButtonHoveredV = 86;
inline constexpr int kButtonSheetWidth = 200;
inline constexpr int kButtonHeight = 20;

struct GuiSheets {
    Texture gui;
    Texture icons;
    Texture background;  // one 32 x 32 tile, darkened -- texture::kBackgroundEdge
    // The controllers and their icons, our own -- controller_art.hpp.
    Texture controllers;
    texture::FontImage font;

    // **A pack's container windows, and nothing when it has none.** Unlike
    // a field of another original class and `icons.png` these have no stand-in: a1.1.2's window art is
    // a picture of a panel with sockets punched in it, and the screen that
    // draws it already knows where every socket is (`gui::ContainerArt`), so
    // a pack with no `inventory.png` gets the same panel drawn as fills rather
    // than a second, worse copy of the picture. See container.cpp.
    // `misc/vignette.png`, scaled to 256 x 256. No stand-in: a pack without it
    // has no vignette, and the jar's file is never shipped.
    Texture vignette;
    bool hasVignette = false;
    void setVignette(const std::vector<u8>& rgba);

    Texture window[kWindowSheetCount];
    bool hasWindow[kWindowSheetCount] = {};

    const Texture* windowFor(gui::ArtSheet sheet) const
    {
        const int i = int(sheet);
        return hasWindow[i] ? &window[i] : nullptr;
    }


    // `terrainRgba` is the 256 x 256 terrain atlas the dirt backdrop is cut
    // from when there is no dirt.png.
    bool init(const std::vector<u8>& terrainRgba);
    void shutdown();

    // A texture pack's own `icons.png` and dirt backdrop, or the stand-ins
    // again when it has none. `iconsRgba` is 256 x 256; `tile` is one
    // kBackgroundEdge square.
    void setIcons(const std::vector<u8>& iconsRgba);
    // A pack's own a field of another original class -- the hotbar, its selection box and the buttons.
    // Empty puts the stand-in back. The sheet is scaled to 256 x 256, as the
    // atlases are, so an HD pack lands on the same coordinates.
    void setGui(const std::vector<u8>& guiRgba);
    // One of the four container windows, scaled to 256 x 256 the same way.
    // Empty means the pack has none and the screen draws its own panel.
    void setWindow(gui::ArtSheet sheet, const std::vector<u8>& rgba);
    void setBackground(const std::vector<u8>& tile);
    // The font drawn when a pack supplies none -- libctru's, built once.
    const texture::FontImage& fallbackFont() const { return fallbackFont_; }

private:
    texture::FontImage fallbackFont_;
};

}  // namespace mc::nx
