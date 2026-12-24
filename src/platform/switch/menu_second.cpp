// The menus' page on a gamepad in Dual Screen: 3DAlpha's bottom screen.
//
// There it is the half of the menu that explains: the row's name along the top, a
// tooltip under it and the buttons along the foot, over the dirt; and on the world
// list the world under the cursor, as a table that turns. The rows are on the
// television, as they were on the top screen, and the page holds nothing that can
// only be done on it.
//
// **The table is not drawn here.** Its tiles are read off the card and packed
// (core/preview/panorama_share.hpp), and the gamepad meshes and turns them, with
// `MenuPreview`. **Nor are the skins and packs**: on their screens, outside a
// world, the host's `MenuPreview` reads them and the gamepad is sent the skin sheet
// or the pack's terrain as a GUI texture, and walks the characters or lays the
// scene out itself (`MenuPreview::describe`, `drawRemote`).

#include "core/texture/font.hpp"
#include "platform/switch/menu.hpp"
#include "platform/switch/menu_palette.hpp"

#include <algorithm>

namespace mc::nx {

namespace {

// 3DAlpha's tooltip, which is the dark face and violet edge of a later version's.
constexpr u32 kTooltipFace = 0xFF100010u;
constexpr u32 kTooltipEdge = 0xFF2C0A5Eu;
constexpr int kTooltipWidth = 320;
constexpr int kTooltipPad = 6;
constexpr int kLineHeight = 10;
// Clear of the gamepad's own two buttons in the corners (core/gui/pad_panel.hpp).
constexpr int kHeadingY = 12;
constexpr int kTooltipY = 32;
constexpr int kFoot = 14;

}  // namespace

bool Menu::hasSecondPage() const
{
    if (overlay_ != Overlay::None) {
        return false;
    }
    switch (screen_) {
    case Screen::Loading:
    case Screen::Info:
    case Screen::GameOver:
    case Screen::ConfirmDelete:
    case Screen::ConfirmConvert:
    case Screen::DeleteProfile:
    case Screen::VersionWarning:
    case Screen::Disconnected:
        return false;
    default:
        return true;
    }
}

void Menu::updatePanorama(bool shown)
{
    secondShown_ = shown;
    const bool wanted = shown && screen_ == Screen::Worlds && overlay_ == Overlay::None;
    if (!wanted) {
        if (panorama_ != nullptr) {
            panorama_->pause();
        }
        panoramaRowsDirty_ = true;
        return;
    }
    if (panorama_ == nullptr) {
        panorama_ = std::make_unique<preview::PanoramaSource>();
        panorama_->start(panoramaFs_, WorkerRole::Generation);
    }
    if (panoramaRowsDirty_) {
        panoramaRowsDirty_ = false;
        std::vector<preview::PanoramaRow> list(1);  // "Create New World": the bare table
        for (const world::WorldEntry& world : worldMenu_.worlds()) {
            list.push_back({world.path, world.lastPlayed});
        }
        panorama_->setRows(list);
    }
    const int row = previewCursor();
    if (row >= 0) {
        panorama_->setCursor(row);
    }
    panorama_->update();
}

net::UiKind Menu::buildSecondPage(GuiDraw& gui, GuiDraw::List* under, GuiDraw::List* over,
                                  const GuiSheets& sheets) const
{
    drawBackdrop(gui, under, sheets);
    if (screen_ == Screen::Worlds) {
        buildPreviewLabels(gui, over);
        return net::UiKind::Panorama;
    }
    // The skins as a row of characters, the pack as a little scene: drawn by the
    // gamepad between the two lists, out of what `previewPicture` gives.
    switch (previewScreen()) {
    case PreviewScreen::Skins:
        buildPreviewLabels(gui, over);
        return net::UiKind::Skins;
    case PreviewScreen::Packs:
        buildPreviewLabels(gui, over);
        return net::UiKind::Packs;
    default:
        break;
    }
    // Nothing goes in between here.
    over = under;
    const int w = over->width, h = over->height;
    std::vector<Row> list;
    rows(screen_, &list);
    const int index = cursorIndex(list);
    if (index < 0) {
        return net::UiKind::Page;
    }
    const Row& row = list[usize(index)];
    const int room = w - 2 * 100;  // between the corners
    gui.clippedText(over, (w - std::min(gui.textWidth(row.name), room)) / 2, kHeadingY, row.name,
                    room, kInk);

    const std::string text = explainLong(row.id);
    if (!text.empty()) {
        const int width = std::min(kTooltipWidth, w - 24);
        std::vector<std::string> lines;
        gui.wrap(text, width - 2 * kTooltipPad, &lines);
        const int most = (h - kFoot - 10 - kTooltipY - 2 * kTooltipPad) / kLineHeight;
        const int shown = std::min(int(lines.size()), most);
        const int left = (w - width) / 2;
        const int height = shown * kLineHeight - 2 + 2 * kTooltipPad;
        gui.fill(over, left, kTooltipY, width, height, kTooltipFace);
        gui.fill(over, left + 1, kTooltipY + 1, width - 2, 1, kTooltipEdge);
        gui.fill(over, left + 1, kTooltipY + height - 2, width - 2, 1, kTooltipEdge);
        gui.fill(over, left + 1, kTooltipY + 1, 1, height - 2, kTooltipEdge);
        gui.fill(over, left + width - 2, kTooltipY + 1, 1, height - 2, kTooltipEdge);
        for (int i = 0; i < shown; ++i) {
            gui.text(over, left + kTooltipPad, kTooltipY + kTooltipPad + i * kLineHeight,
                     lines[usize(i)], kInk);
        }
    }
    const char* back = screen_ == Screen::Title ? "" : "   B: Back";
    gui.centredText(over, w / 2, h - kFoot,
                    std::string(!row.enabled         ? ""
                                : stepsValue(row.id) ? "Left/Right: Change"
                                                     : "A: Select")
                        + back,
                    kInkDim);
    return net::UiKind::Page;
}

}  // namespace mc::nx
