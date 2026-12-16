// The tabs of a paired Switch's second screen. See bottom_screen.hpp.

#include "platform/switch/bottom_screen.hpp"

namespace mc::nx {

namespace {

constexpr u32 kInk = 0xFFF0F0F0u;
constexpr u32 kInkDim = 0xFFA0A0A0u;
constexpr u32 kOutline = 0xFF141414u;
constexpr u32 kTabFill = 0xFF4A4A4Au;
constexpr u32 kTabSelected = 0xFF7A85A3u;
// a1.1.2's own selected-text yellow: the pad is this screen's.
constexpr u32 kFocusInk = 0xFFFFFF55u;
constexpr u32 kBevelLight = 0x30FFFFFFu;
constexpr u32 kBevelDark = 0x40000000u;

constexpr int kTabsLeft = 4, kTabGap = 2;

const char* const kPageName[] = {"Map", "Inventory", "Creative"};

}  // namespace

void BottomScreen::reset()
{
    page_ = Page::Map;
    focused_ = false;
}

void BottomScreen::setGamemode(settings::Gamemode mode)
{
    hasInventory_ = mode != settings::Gamemode::Spectator;
    hasPalette_ = mode == settings::Gamemode::Creative;
    setPage(page_);
}

void BottomScreen::setPage(Page page)
{
    const bool there = page == Page::Map || (page == Page::Inventory && hasInventory_)
                       || (page == Page::Creative && hasPalette_);
    page_ = there ? page : Page::Map;
}

BottomScreen::Page BottomScreen::pageStep(int delta) const
{
    const int count = pageCount();
    return Page(((int(page_) + delta) % count + count) % count);
}

int BottomScreen::tabAt(int x, int y) const
{
    const int at = x - kTabsLeft;
    if (y < 0 || y >= kTabHeight || at < 0 || at % (kTabWidth + kTabGap) >= kTabWidth) {
        return -1;
    }
    const int tab = at / (kTabWidth + kTabGap);
    return tab < pageCount() ? tab : -1;
}

void BottomScreen::origin(const GuiDraw::List& list, int width, int height, int* x, int* y)
{
    *x = (list.width - width) / 2;
    *y = pageTop() + (pageBottom(list.height) - pageTop() - height) / 2;
    if (*y < pageTop()) {
        *y = pageTop();
    }
}

void BottomScreen::build(GuiDraw& gui, GuiDraw::List* list) const
{
    const int w = list->width, h = list->height;
    gui.fill(list, -list->bleedX(), -list->bleedY(), w + 2 * list->bleedX(),
             h + 2 * list->bleedY(), kOutline);
    for (int i = 0; i < pageCount(); ++i) {
        const int left = kTabsLeft + i * (kTabWidth + kTabGap);
        const bool selected = int(page_) == i;
        gui.fill(list, left, 1, kTabWidth, kTabHeight - 1, selected ? kTabSelected : kTabFill);
        gui.fill(list, left, 1, kTabWidth, 1, kBevelLight);
        gui.fill(list, left, kTabHeight - 1, kTabWidth, 1, kBevelDark);
        gui.centredText(list, left + kTabWidth / 2, 5, kPageName[i],
                        !selected ? kInkDim : focused_ ? kFocusInk : kInk);
    }
    // What the buttons do, in the room the tabs left: the longest that fits.
    const int left = kTabsLeft + pageCount() * (kTabWidth + kTabGap) + 8;
    // A spectator has the one page, and no pages to turn.
    const char* const focusedHints[] = {"L R: Pages   -: Back to the game", "L R: Pages   -: Back",
                                        "-: Back to the game", "-: Back"};
    // The palette has pages of its own, so these are tabs there.
    const char* const paletteHints[] = {
        "L R: Tabs   Right stick: Slot, page   -: Back to the game",
        "L R: Tabs   R stick: Slot   -: Back", "R stick: Slot   -: Back", "-: Back"};
    const char* const freeHints[] = {"-: Use the buttons here", "-: Use buttons"};
    const char* const* hints = !focused_                 ? freeHints
                               : page_ == Page::Creative ? paletteHints
                                                         : focusedHints;
    const int count = touchOnly_ ? 0 : focused_ ? 4 : 2;
    for (int i = focused_ && pageCount() < 2 ? 2 : 0; i < count; ++i) {
        if (left + gui.textWidth(hints[i]) <= w - 4) {
            gui.text(list, left, 5, hints[i], focused_ ? kFocusInk : kInkDim);
            break;
        }
    }
    if (focused_) {
        gui.fill(list, 0, 0, w, 1, kFocusInk);
        gui.fill(list, 0, h - 1, w, 1, kFocusInk);
        gui.fill(list, 0, 0, 1, h, kFocusInk);
        gui.fill(list, w - 1, 0, 1, h, kFocusInk);
    }
}

void drawGamepadHint(GuiDraw& gui, GuiDraw::List* list)
{
    // Above the hotbar and the hearts, and clear of the crosshair.
    constexpr int kWidth = 100, kHeight = 56;
    const int left = (list->width - kWidth) / 2;
    const int top = list->height - 32 - 8 - kHeight;
    const int middle = left + kWidth / 2;
    gui.fill(list, left, top, kWidth, kHeight, 0xC0101010u);
    gui.fill(list, left, top, kWidth, 1, kBevelLight);
    gui.fill(list, left, top + kHeight - 1, kWidth, 1, kBevelDark);

    // The arrow, a row at a time, and a console with a stick either side.
    for (int row = 0; row < 5; ++row) {
        gui.fill(list, middle - (5 - row), top + 5 + row, (5 - row) * 2, 1, kFocusInk);
    }
    constexpr int kPadW = 44, kPadH = 24;
    const int padX = middle - kPadW / 2, padY = top + 14;
    gui.fill(list, padX, padY, kPadW, kPadH, kInk);
    gui.fill(list, padX + 8, padY + 2, kPadW - 16, kPadH - 4, kTabSelected);
    gui.fill(list, padX + 2, padY + 5, 4, 4, kOutline);
    gui.fill(list, padX + kPadW - 6, padY + 13, 4, 4, kOutline);
    gui.centredText(list, middle, top + kHeight - 12, "Gamepad", kFocusInk);
}

}  // namespace mc::nx
