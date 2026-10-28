#pragma once

// What one item looks like in a slot: a flat sprite for most things, and a
// **cube seen from the corner** for anything that is a plain block.
//
// **The cube is why a hotbar full of stone stopped looking like a hotbar full
// of wallpaper.** a1.1.2 draws inventory blocks in 3D -- `RenderItem` puts the
// block through `RenderBlocks` with the GUI's own transform, so a slot shows a
// top face and two sides at three different brightnesses -- and drawing one
// tile flat instead makes every cube in the game a featureless square. The
// three faces are what tell grass from dirt, a log's end from its bark, and a
// furnace's mouth from its back -- and *which* three is worked out from the
// original's own transform rather than picked, because the mouth is on one
// particular face and a quarter turn hides it. See `project` in the .cpp.
//
// **It is rasterised here rather than rendered.** The bottom screen has no GPU
// behind it (core/gui/paint.hpp says why), so the cube is three parallelograms
// filled by inverse-mapping each destination pixel back into its face's tile.
// The projection is the flat 2:1 one every isometric sprite uses, not the
// original's 30-degree matrix: at sixteen pixels across, the difference between
// the two is under half a pixel and the 2:1 version lands its edges exactly on
// pixel boundaries, so the silhouette has no stair-stepping to dither away.
//
// The shades **are** the original's, and are the same table the world mesher
// uses -- `mesh::kFaceShadeFloat`. A slot lit differently from the world would
// be the kind of small wrongness that is felt rather than seen.
//
// **Which sheet an icon comes from is a1.1.2's rule and not a choice here**:
// ids below 256 index terrain.png and ids at or above it index gui/items.png.
// That is the whole reason the door in the hand used to be the *bottom half of
// a door* -- block 64's terrain tile is the lower panel, and the door you carry
// is item 324, tile 43 of items.png. See core/item/item_def.hpp.
//
// A pack with no items.png is not an error: the icon falls back to the terrain
// tile of whatever block the item places, which is exactly what this drew
// before there was a second sheet.

#include "core/gui/paint.hpp"
#include "core/item/item_def.hpp"
#include "core/util/types.hpp"

namespace mc::gui {

// The two 256x256 RGBA sheets, borrowed rather than owned. Either may be null;
// a null terrain sheet draws nothing at all, which is the state before a pack
// has been handed over.
struct IconSheets {
    const u8* terrain = nullptr;
    const u8* items = nullptr;

    // **One tile of the items sheet, replaced live** -- which is the whole of
    // how a compass works. See core/texture/compass_fx.hpp: a1.1.2's compass is
    // not an item behaviour but a `TextureFX` rewriting 256 texels every tick,
    // and a slot holding one has to draw the current face rather than the
    // pack's still one.
    //
    // **An override rather than a write into the sheet.** The original really
    // does overwrite `gui/items.png` in place, and this could too -- the sheet
    // is a decoded copy. It does not, because that buffer belongs to the Menu
    // and outlives the world: a compass would leave its last needle baked into
    // the pack, visible on the pack screen and inherited by the next session.
    // One pointer and one compare in the blit is the cheaper of the two.
    //
    // `animatedItems` is 16 x 16 RGBA, the same layout as one tile of a sheet,
    // or null when nothing is animating. `animatedItemsTile` is which tile it
    // stands in for, and -1 matches nothing.
    const u8* animatedItems = nullptr;
    int animatedItemsTile = -1;
};

// Draws item `id` as a `size` x `size` icon with its top-left at (x, y).
// Clips against the surface. Id 0 -- an empty slot -- draws nothing.
void drawItemIcon(const Surface& surface, int x, int y, int size, const IconSheets& sheets,
                  item::ItemId id);

// One tile of a 256x256 sheet as a `size` x `size` icon, for pictures that are
// not an item: the empty-armour outline in an armour slot.
void drawSheetTile(const Surface& surface, int x, int y, int size, const u8* sheet, int tile);

// Whether this item is drawn as a cube. Exposed because the layout wants to
// know: a cube fills its box corner to corner and a flat sprite does not, so a
// row of mixed icons reads better when the flat ones are inset by a pixel.
bool itemDrawsAsCube(item::ItemId id);

// **The wear bar under a damaged item** -- `RenderItem`'s method,
// RenderItem.renderItemOverlayIntoGUI, and the one part of that method no
// screen in this port had ever drawn. A tool that has been used was otherwise
// indistinguishable from a new one until it broke in the player's hand.
//
// The jar's arithmetic exactly, and it is integer arithmetic rather than the
// `Math.round` of later versions:
//
//     int j = 13 - damage * 13 / maxDamage;     // how much bar is left
//     int k = 255 - damage * 255 / maxDamage;   // how green it still is
//
// then three quads over a 16-texel icon, all at (x + 2, y + 13): a black one 13
// wide and 2 tall, a dark one 12 wide and 1 tall in `(255 - k) / 4 << 16 |
// 16128`, and the bar itself `j` wide and 1 tall in `(255 - k) << 16 | k << 8`.
// So the empty part is a quarter-bright dark green and the full part runs green
// to red as the tool wears -- and the black quad's second row is what gives the
// whole thing an edge underneath.
//
// Icons here are drawn larger than sixteen pixels (the hotbar rasterises at the
// television's own scale), so every number above is scaled by the icon's own
// size. A bar row can round to nothing on a small cell, which is why each row
// floors at one pixel. `damage` 0 or a `maxDamage` of 0 -- anything that does
// not wear -- draws nothing, which is what makes this safe to call for every
// slot.
void drawWearBar(const Surface& surface, int iconX, int iconY, int iconSize, int damage,
                 int maxDamage);

}  // namespace mc::gui
