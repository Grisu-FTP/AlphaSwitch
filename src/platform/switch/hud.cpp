#include "platform/switch/hud.hpp"

#include "core/gui/item_icon.hpp"
#include "core/item/registry.hpp"
#include "core/texture/atlas_image.hpp"
#include "core/gui/paint.hpp"
#include "core/render/hud_mesh.hpp"

#include <cmath>
#include <cstdio>

namespace mc::nx {

namespace {

// **The icons are rasterised at the TV's own scale, not at a1.1.2's 16 x 16.**
// core/gui/item_icon draws a block as three parallelograms by inverse-mapping
// each destination pixel, because the 3DS bottom screen has no GPU behind it --
// and at sixteen pixels across, upscaled four times by the GUI, a cube's edges
// become four-pixel stairs and that is what a hotbar on a 1080p TV looked like.
// Asking for the icon at `16 * scale` costs one raster per inventory change and
// lands every one of those pixels on a screen pixel. The tiles are still 16 x 16
// texels, so the *art* is as blocky as a1.1.2's; the silhouette no longer is.
constexpr int kIconUnits = 16;  // what a slot is in GUI units, which is a1.1.2's
constexpr int kMaxIconScale = 4;
int iconCell(int scale) { return kIconUnits * scale; }

// What drawItemIcon leaves alone reads as transparent: the Surface is RGB565
// with no alpha, so an untouched colour no icon uses stands in for it.
constexpr gui::Pixel kKey = gui::rgb565(255, 0, 255);

}  // namespace

bool Hud::init(const GuiSheets& sheets, const std::vector<u8>& terrainRgba,
               const std::vector<u8>& itemsRgba)
{
    shutdown();
    sheets_ = &sheets;
    terrain_ = terrainRgba;
    items_ = itemsRgba;
    for (Texture& t : hotbar_) {
        if (!t.create(item::kHotbarSlots * iconCell(kMaxIconScale), iconCell(kMaxIconScale))) {
            return false;
        }
    }
    hotbarSerial_ = 0;
    return true;
}

void Hud::setSheets(const std::vector<u8>& terrainRgba, const std::vector<u8>& itemsRgba)
{
    terrain_ = terrainRgba;
    items_ = itemsRgba;
    hotbarSerial_ = 0;  // the icons are redrawn on the next update()
}

void Hud::setAnimatedItemsTile(int tile, const u8* texels)
{
    if (items_.size() != texture::kAtlasBytes) {
        return;
    }
    texture::blitTile(items_.data(), tile, texels);
    hotbarSerial_ = 0;  // the icons are redrawn on the next update()
}

void Hud::setIconScale(int scale)
{
    const int clamped = scale < 1 ? 1 : (scale > kMaxIconScale ? kMaxIconScale : scale);
    if (clamped == iconScale_) {
        return;
    }
    iconScale_ = clamped;
    hotbarSerial_ = 0;
}

void Hud::shutdown()
{
    for (Texture& t : hotbar_) {
        t.destroy();
    }
    sheets_ = nullptr;
}

void Hud::redrawHotbar(const item::Inventory& inventory)
{
    const int cell = iconCell(iconScale_);
    const int width = item::kHotbarSlots * cell;
    std::vector<gui::Pixel> pixels(usize(width) * usize(cell), kKey);
    gui::Surface surface;
    surface.pixels = pixels.data();
    surface.strideX = 1;
    surface.strideY = width;
    surface.width = width;
    surface.height = cell;
    gui::IconSheets sheets;
    sheets.terrain = terrain_.data();
    sheets.items = items_.data();
    for (int slot = 0; slot < item::kHotbarSlots; ++slot) {
        const item::ItemStack& stack = inventory.main[slot];
        if (stack.empty()) {
            continue;
        }
        gui::drawItemIcon(surface, slot * cell, 0, cell, sheets, item::ItemId(stack.id));
        // **The wear bar, over the icon.** `renderItemOverlayIntoGUI` draws it
        // after the sprite and in the slot's own space, so a worn pickaxe in
        // the hotbar reads as worn without the player opening anything. Items
        // that do not wear have a durability of zero and draw nothing. See
        // `gui::drawWearBar`.
        gui::drawWearBar(surface, slot * cell, 0, cell, int(stack.damage),
                         int(item::def(item::ItemId(stack.id)).durability));
    }

    hotbarCurrent_ ^= 1;
    Texture& t = hotbar_[hotbarCurrent_];
    for (int y = 0; y < cell; ++y) {
        u8* row = t.row(y);
        for (int x = 0; x < width; ++x) {
            const gui::Pixel p = pixels[usize(y) * usize(width) + usize(x)];
            u8* out = row + x * 4;
            if (p == kKey) {
                out[0] = out[1] = out[2] = out[3] = 0;
                continue;
            }
            const int r = (p >> 11) & 0x1F, g = (p >> 5) & 0x3F, b = p & 0x1F;
            out[0] = u8((r << 3) | (r >> 2));
            out[1] = u8((g << 2) | (g >> 4));
            out[2] = u8((b << 3) | (b >> 2));
            out[3] = 255;
        }
    }
    t.flush();
}

void Hud::update(const HudState& state)
{
    if (state.inventory != nullptr && state.inventorySerial != hotbarSerial_) {
        redrawHotbar(*state.inventory);
        hotbarSerial_ = state.inventorySerial;
    }
}

void Hud::build(GuiDraw& gui, GuiDraw::List* list, const HudState& state) const
{
    if (sheets_ == nullptr) {
        return;
    }
    const int w = list->width, h = list->height;
    const int centre = w / 2;
    const Texture* sheet = &sheets_->gui;
    const Texture* icons = &sheets_->icons;

    if (state.vignette >= 0.0f && sheets_->hasVignette) {
        const u32 c = u32(state.vignette * 255.0f + 0.5f);
        gui.quad(list, &sheets_->vignette, GuiDraw::Blend::Vignette, 0, 0, w, h, 0, 0,
                 kGuiSheetEdge, kGuiSheetEdge, kGuiSheetEdge, kGuiSheetEdge,
                 0xFF000000u | (c << 16) | (c << 8) | c);
    }

    // `GuiIngame`'s method, in its order: hotbar, selection, crosshair, then the rows.
    gui.quad(list, sheet, GuiDraw::Blend::Alpha, centre - 91, h - 22, 182, 22, 0, 0, 182, 22,
             kGuiSheetEdge, kGuiSheetEdge);
    const int selected = state.inventory != nullptr ? state.inventory->selected : 0;
    gui.quad(list, sheet, GuiDraw::Blend::Alpha, centre - 91 - 1 + selected * 20, h - 22 - 1, 24,
             22, 0, 22, 24, 22, kGuiSheetEdge, kGuiSheetEdge);
    if (state.showCrosshair) {
        gui.quad(list, icons, GuiDraw::Blend::Invert, centre - 7, h / 2 - 7, 16, 16, 0, 0, 16,
                 16, kGuiSheetEdge, kGuiSheetEdge);
    }

    // The hearts, the armour and the bubbles -- Survival's, and not built at
    // all rather than built and drawn empty. **Scoped rather than an early
    // return**: the hotbar's nine item icons are drawn below this, and they are
    // every mode's. See `HudState::showVitals`.
    if (state.showVitals) {
        render::HudInput in;
        in.originalPlacement = true;
        in.screenWidth = w;
        in.screenHeight = h;
        in.health = state.health;
        in.prevHealth = state.prevHealth;
        in.hurtResistant = state.hurtResistant;
        in.armour = state.armour;
        in.air = state.air;
        in.eyeInWater = state.eyeInWater;
        in.updateCounter = state.ticks;
        mesh::DetailVertex rows[render::kHudMaxVertices];
        const int count = render::buildHud(in, rows, render::kHudMaxVertices);
        if (count > 0) {
            gui.raw(list, icons, GuiDraw::Blend::Alpha, rows, count);
        }
    }

    // The nine icons, each its own cell of the hotbar texture, and the stack
    // count over it. **The count is the font's, not a bitmap of our own**: it
    // is `RenderItem.renderItemOverlayIntoGUI`'s, at `x + 19 - 2 - width` and
    // `y + 6 + 3` with its shadow, and above one only.
    // **The sheet is measured by the texture and not by the cell arithmetic.**
    // It is allocated once at `kMaxIconScale` and the icons are rasterised into
    // the top-left of it at whatever scale is current, so `kHotbarSlots * cell`
    // is its real width on a 1080p television and on no other. On a 720p one --
    // scale 3, and the mode most of these consoles are in -- every slot sampled
    // a 64-texel window of a 48-texel grid: each icon at three quarters of its
    // size with a slice of the next one beside it. That was "the block icon is
    // wrong and stretched", and normalising by the texture's own size is the
    // whole of the fix: the two cannot disagree again.
    const Texture* iconsTexture = &hotbar_[hotbarCurrent_];
    const int cell = iconCell(iconScale_);
    for (int slot = 0; slot < item::kHotbarSlots; ++slot) {
        if (state.inventory == nullptr) {
            break;
        }
        const item::ItemStack& stack = state.inventory->main[slot];
        if (stack.empty()) {
            continue;
        }
        const int x = centre - 90 + slot * 20 + 2;
        const int y = h - 16 - 3;
        // **The pickup pop**: `GuiIngame.renderSlot` scales the icon by
        // (1/f, (f+1)/2) about (x+8, y+12), f = 1 + (animationsToGo - partial)/5.
        int qx = x, qy = y, qw = kIconUnits, qh = kIconUnits;
        const float pop = float(stack.animationsToGo) - state.partial;
        if (pop > 0.0f) {
            const float f = 1.0f + pop / 5.0f;
            const float sx = 1.0f / f, sy = (f + 1.0f) * 0.5f;
            qx = int(std::lround(float(x + 8) - 8.0f * sx));
            qy = int(std::lround(float(y + 12) - 12.0f * sy));
            qw = int(std::lround(float(kIconUnits) * sx));
            qh = int(std::lround(float(kIconUnits) * sy));
        }
        gui.quad(list, iconsTexture, GuiDraw::Blend::Alpha, qx, qy, qw, qh,
                 slot * cell, 0, cell, cell, iconsTexture->width(), iconsTexture->height());
        if (stack.count > 1) {
            char text[8];
            std::snprintf(text, sizeof(text), "%d", int(stack.count));
            gui.text(list, x + 17 - gui.textWidth(text), y + 9, text, 0xFFFFFFFFu);
        }
    }

    // **"Now playing: C418 - 13"**: `GuiIngame`'s record message, 60 ticks, at
    // (w/2, h-48) with the text's y at -4. Fades over its last 20/256 of a
    // second's worth (alpha = f * 256 / 20, capped at 255) and cycles hue with
    // f / 50 at saturation 0.7, brightness 0.6 (`Color.HSBtoRGB`).
    if (state.recordTicksLeft > 0 && state.recordMessage != nullptr
        && state.recordMessage[0] != '\0') {
        const float f = float(state.recordTicksLeft) - state.partial;
        int alpha = int(f * 256.0f / 20.0f);
        alpha = alpha > 255 ? 255 : alpha;
        if (alpha > 0) {
            const float hue = f / 50.0f - std::floor(f / 50.0f);
            const float s = 0.7f, v = 0.6f;
            const float hh = (hue - std::floor(hue)) * 6.0f;
            const float fr = hh - std::floor(hh);
            const float p = v * (1.0f - s), q = v * (1.0f - s * fr), t = v * (1.0f - s * (1.0f - fr));
            float r = v, g = t, b = p;
            switch (int(hh)) {
            case 0: r = v; g = t; b = p; break;
            case 1: r = q; g = v; b = p; break;
            case 2: r = p; g = v; b = t; break;
            case 3: r = p; g = q; b = v; break;
            case 4: r = t; g = p; b = v; break;
            default: r = v; g = p; b = q; break;
            }
            const u32 rgb = (u32(r * 255.0f + 0.5f) << 16) | (u32(g * 255.0f + 0.5f) << 8)
                            | u32(b * 255.0f + 0.5f);
            // `kd.b` -- the jar's unshadowed draw -- not `kd.a`.
            gui.centredText(list, centre, h - 48 - 4, state.recordMessage,
                            rgb | (u32(alpha) << 24), /*shadow=*/false);
        }
    }
}

void drawChat(GuiDraw& gui, GuiDraw::List* list, const gui::ChatLog& chat)
{
    for (int i = 0; i < chat.count(); ++i) {
        const gui::ChatLine& line = chat[i];
        const int alpha = gui::chatOpacity(line.age);
        if (alpha <= 0 || line.text[0] == '\0') {
            continue;
        }
        const int y = list->height - gui::kChatBottomOffset - i * gui::kChatLineSpacing;
        // `drawRect(2, y - 1, 322, y + 8)` in black at half the text's alpha.
        gui.fill(list, gui::kChatLeft, y - 1, gui::kChatStripWidth, 9,
                 u32(alpha / 2) << 24);
        gui.text(list, gui::kChatLeft, y, line.text, 0x00FFFFFFu | (u32(alpha) << 24));
    }
}

}  // namespace mc::nx
