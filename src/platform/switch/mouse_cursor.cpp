#include "platform/switch/mouse_cursor.hpp"

namespace mc::nx {
namespace {

// One row a line, the tip at the top left. B outline, W body, G shade, `.`
// nothing. 11 x 17 GUI pixels: at the handheld's usual scale of 3 that is the
// size of a desktop pointer.
constexpr const char* kArrow[] = {
    "B..........",
    "BB.........",
    "BWB........",
    "BWWB.......",
    "BWWWB......",
    "BWWWWB.....",
    "BWWWWWB....",
    "BWWWWWWB...",
    "BWWWWWWGB..",
    "BWWWWWWWGB.",
    "BWWWWWBBBBB",
    "BWWBWWB....",
    "BWB.BWGB...",
    "BB..BWWB...",
    "B....BWGB..",
    ".....BWWB..",
    "......BB...",
};
constexpr int kRows = int(sizeof(kArrow) / sizeof(kArrow[0]));

constexpr u32 kShadow = 0x80000000u;

u32 colourOf(char c)
{
    switch (c) {
    case 'B':
        return 0xFF000000u;
    case 'W':
        return 0xFFFFFFFFu;
    case 'G':
        return 0xFFC6C6C6u;
    default:
        return 0;
    }
}

// Every run of one colour on a row as one rectangle: `shadow` draws every
// pixel of the arrow in the shadow's colour instead.
void drawRuns(GuiDraw& gui, GuiDraw::List* list, int x, int y, bool shadow)
{
    for (int row = 0; row < kRows; ++row) {
        const char* line = kArrow[row];
        int col = 0;
        while (line[col] != '\0') {
            const char c = line[col];
            int end = col + 1;
            if (shadow) {
                while (c != '.' && line[end] != '\0' && line[end] != '.') {
                    ++end;
                }
            } else {
                while (line[end] == c) {
                    ++end;
                }
            }
            if (c != '.') {
                gui.fill(list, x + col, y + row, end - col, 1, shadow ? kShadow : colourOf(c));
            }
            col = end;
        }
    }
}

}  // namespace

void drawMouseCursor(GuiDraw& gui, GuiDraw::List* list, int x, int y)
{
    drawRuns(gui, list, x + 1, y + 1, true);
    drawRuns(gui, list, x, y, false);
}

}  // namespace mc::nx
