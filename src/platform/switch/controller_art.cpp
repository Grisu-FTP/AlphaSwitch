// The controllers' pictures. See controller_art.hpp.
//
// One character a pixel: `#` the outline, `L` `B` `D` the body lit, flat and
// shaded, `S` `s` a stick and its light, `o` a button, `R` the first Joy-Con's
// rail, `M` the second one's magnet edge, `G` a grip and `N` what is behind a
// person.

#include "platform/switch/controller_art.hpp"

#include "core/gui/controller_menu.hpp"
#include "core/gui/pixel_art.hpp"
#include "platform/switch/input.hpp"

#include <vector>

namespace mc::nx {

namespace {

constexpr const char* kJoyConLeft[] = {
    "....#######.",
    "..##LLLLLB#.",
    ".#LLBBB##B#R",
    ".#LBBBBBBB#R",
    "#LBB####BB#R",
    "#LB#ssSS#B#R",
    "#LB#sSSS#B#R",
    "#LB#SSSS#B#R",
    "#LB#SSSS#B#R",
    "#LBB####BD#R",
    "#LBBBBBBBD#R",
    "#LBBBooBBD#R",
    "#LBBBooBBD#R",
    "#LBooBBooD#R",
    "#LBooBBooD#R",
    "#LBBBooBBD#R",
    "#LBBBooBBD#R",
    "#LBBBBBBBD#R",
    "#LBBBBBBBD#R",
    "#LBBBBB##D#R",
    "#LBBBBB##D#R",
    "#LBBBBBBDD#R",
    ".#BBBBBDDD#R",
    ".#DBBDDDDD#R",
    "..##DDDDDD#.",
    "....#######.",
};

constexpr const char* kJoyConRight[] = {
    ".#######....",
    ".#LLLLLL##..",
    "R#LB#BBBBB#.",
    "R#L###BBBB#.",
    "R#LB#ooBBBD#",
    "R#LBBooBBBD#",
    "R#LooBBooBD#",
    "R#LooBBooBD#",
    "R#LBBooBBBD#",
    "R#LBBooBBBD#",
    "R#LBBBBBBBD#",
    "R#LBB####BD#",
    "R#LB#ssSS#D#",
    "R#LB#sSSS#D#",
    "R#LB#SSSS#D#",
    "R#LB#SSSS#D#",
    "R#LBB####BD#",
    "R#LBBBBBBBD#",
    "R#LB##BBBBD#",
    "R#LB##BBBBD#",
    "R#LBBBBBBBD#",
    "R#LBBBBBBDD#",
    "R#LBBBBBDD#.",
    "R#LBBBDDDD#.",
    ".#DDDDDD##..",
    ".#######....",
};

constexpr const char* kJoyCon2Left[] = {
    "...########.",
    ".##LLLLLBB#.",
    ".#LBBBBooB#.",
    "#LBBBBBBBBM#",
    "#LBooooBBBM#",
    "#LooSSooBBM#",
    "#LoSssSoBBM#",
    "#LoSsSSoBBM#",
    "#LooSSooBBM#",
    "#LBooooBBDM#",
    "#LBBBBBBBDM#",
    "#LBBBooBBDM#",
    "#LBBBooBBDM#",
    "#LBooBBooDM#",
    "#LBooBBooDM#",
    "#LBBBooBBDM#",
    "#LBBBooBBDM#",
    "#LBBBBBBBDM#",
    "#LBBBBBBBDM#",
    "#LBBBBBBooM#",
    "#LBBBBBBooM#",
    "#LBBBBBBBDM#",
    "#LBBBBBBDDM#",
    ".#BBBBBDDD#.",
    ".##DDDDDDD#.",
    "...########.",
};

constexpr const char* kJoyCon2Right[] = {
    ".########...",
    ".#LLLLLLB##.",
    ".#LooBBBBB#.",
    "#MLBBooBBBD#",
    "#MLBBooBBBD#",
    "#MLooBBooBD#",
    "#MLooBBooBD#",
    "#MLBBooBBBD#",
    "#MLBBooBBBD#",
    "#MLBBBBBBBD#",
    "#MLBBooooBD#",
    "#MLBooSSooD#",
    "#MLBoSssSoD#",
    "#MLBoSsSSoD#",
    "#MLBooSSooD#",
    "#MLBBooooBD#",
    "#MLBBBBBBBD#",
    "#MLBBBBBBBD#",
    "#MLooBBBBBD#",
    "#MLooBBBBBD#",
    "#MLBBBBBBBD#",
    "#MLooBBBBBD#",
    "#MLooBBBBDD#",
    ".#LBBBBDDD#.",
    ".#DDDDDDD##.",
    ".########...",
};

constexpr const char* kProController[] = {
    ".........################.........",
    "......###LLLLLLLLLLLLLLLL###......",
    "....##LLLBBBBBBBBBBBBBBBBLLL##....",
    "...#LLBBBBBBBBBBBBBBBBBBooBBLL#...",
    "...#BBB####BB##BBBB##BBBooBBBB#...",
    "..#LBB#ssSS#BBBBBBBBBBooBBooBBL#..",
    "..#BBB#sSSS#BBBBBBBBBBooBBooBBB#..",
    "..#BBB#SSSS#BBBBBBBBBBBBooBBBBB#..",
    ".#LBBB#SSSS#BBBBBBBBBBBBooBBBBBL#.",
    ".#GBBBB####B##BBBBBB####BBBBBBBG#.",
    ".#GBBBBBBBBB##BBBBB#ssSS#BBBBBBG#.",
    ".#GGBBBBBB######BBB#sSSS#BBBBBGG#.",
    "#LGGBBBBBB######BBB#SSSS#BBBBBGGL#",
    "#GGGGBBBBBBB##BBBBB#SSSS#BBBBGGGG#",
    "#GGGGGBBBBBB##BDDDDB####BBBBGGGGG#",
    "#GGGGGBBBBBBBDD####DDBBBBBBBGGGGG#",
    "#GGGGGGBBBBBD##....##DBBBBBGGGGGG#",
    "#GGGGGGBBBBD#........#DBBBBGGGGGG#",
    "#GGGGGGGBBD#..........#DBBGGGGGGG#",
    ".#GGGGGGGD#............#DGGGGGGG#.",
    ".#GGGGGGG#..............#GGGGGGG#.",
    "..#GGGGGG#..............#GGGGGG#..",
    "...##GGG#................#GGG##...",
    ".....###..................###.....",
};

// A whole console, both Joy-Cons on, as flat as the real ones (both are some 2.3
// times as wide as they are high) and with a wide screen. `G` is the screen, `g`
// the light on it; the second kind's reaches the edges, between slimmer Joy-Cons.
constexpr const char* kSwitchOne[] = {
    ".################################.",
    "#LLLLL######################LLLLL#",
    "#LsSSB##GGGGGGGGGGGGGGGGGG##BBoBD#",
    "#LSSSB##GGGGGGgGgGGGGGGGGG##BoBoD#",
    "#LSSSB##GGGGGgGgGGGGGGGGGG##BBoBD#",
    "#LBBBB##GGGGgGgGGGGGGGGGGG##BBBBD#",
    "#LBoBB##GGGGGGGGGGGGGGGGGG##BsSSD#",
    "#LoBoB##GGGGGGGGGGGGGGGGGG##BSSSD#",
    "#LBoBB##GGGGGGGGGGGGGGGGGG##BSSSD#",
    "#LBBBB##GGGGGGGGGGGGGGGGGG##BBBBD#",
    "#LBBBB##GGGGGGGGGGGGGGGGGG##BBBBD#",
    "#LBBBB##GGGGGGGGGGGGGGGGGG##BBBBD#",
    "#LBBBB##GGGGGGGGGGGGGGGGGG##BBBBD#",
    "#DDDDD######################DDDDD#",
    ".################################.",
};

constexpr const char* kSwitchTwo[] = {
    ".################################.",
    "#LLLL#GGGGGGGGGGGGGGGGGGGGGG#LLLL#",
    "#LsSS#GGGGGGGGGGGGGGGGGGGGGG#BoBD#",
    "#LSSS#GGGGGGgGgGGGGGGGGGGGGG#oBoD#",
    "#LSSS#GGGGGgGgGGGGGGGGGGGGGG#BoBD#",
    "#LBBB#GGGGgGgGGGGGGGGGGGGGGG#BBBD#",
    "#LBoB#GGGGGGGGGGGGGGGGGGGGGG#sSSD#",
    "#LoBo#GGGGGGGGGGGGGGGGGGGGGG#SSSD#",
    "#LBoB#GGGGGGGGGGGGGGGGGGGGGG#SSSD#",
    "#LBBB#GGGGGGGGGGGGGGGGGGGGGG#BBBD#",
    "#LBBB#GGGGGGGGGGGGGGGGGGGGGG#BBBD#",
    "#LBBB#GGGGGGGGGGGGGGGGGGGGGG#BBBD#",
    "#LBBB#GGGGGGGGGGGGGGGGGGGGGG#BBBD#",
    "#DDDD#GGGGGGGGGGGGGGGGGGGGGG#DDDD#",
    ".################################.",
};

constexpr const char* kControllerIcon[] = {
    "...####....####...",
    "..#LLLL####LLLL#..",
    ".#LBBBBBBBBBBBBB#.",
    ".#BBBBBBBBBBBBBB#.",
    "#LBBBoBBBBBBoBBBB#",
    "#BBBoooBBBBoBoBBB#",
    "#BBBBoBBBBBBoBBBB#",
    "#BBBBBBBBBBBBBBBB#",
    "#BBBBD######DBBBD#",
    "#BBBD#......#BBBD#",
    "#BBD#........#DBD#",
    ".###..........###.",
};

constexpr const char* kMinusIcon[] = {
    "...######...",
    "..#LLLLLL#..",
    ".#LBBBBBBB#.",
    "#LBBBBBBBBD#",
    "#LBBBBBBBBD#",
    "#LBooooooBD#",
    "#LBooooooBD#",
    "#LBBBBBBBBD#",
    "#BBBBBBBBBD#",
    ".#BBBBBBBD#.",
    "..#DDDDDD#..",
    "...######...",
};

constexpr const char* kPerson[] = {
    ".......######.......",
    ".....##NNNNNN##.....",
    "...##NNNNNNNNNN##...",
    "..#NNNN######NNNN#..",
    "..#NNN#LLLLBB#NNN#..",
    ".#NNNN#LBBBBB#NNNN#.",
    ".#NNNN#BBBBBB#NNNN#.",
    "#NNNNN#BBBBBB#NNNNN#",
    "#NNNNN#BBBBBD#NNNNN#",
    "#NNNNN#BBBBDD#NNNNN#",
    "#NNNNNN######NNNNNN#",
    "#NNNN##########NNNN#",
    "#NNN#LLLLLLLLLB#NNN#",
    ".#N#LBBBBBBBBBBD#N#.",
    ".#N#BBBBBBBBBBBD#N#.",
    "..##BBBBBBBBBBBD##..",
    "..##BBBBBBBBBBBD##..",
    "...##BBBBBBBBBB##...",
    ".....##BBBBBB##.....",
    ".......######.......",
};

constexpr const char* kBlank[] = {
    "....####....",
    "..##NNNN##..",
    ".#NNNNNNNN#.",
    ".#NNNNNNNN#.",
    "#NNNNNNNNNN#",
    "#NNNNNNNNNN#",
    "#NNNNNNNNNN#",
    "#NNNNNNNNNN#",
    ".#NNNNNNNN#.",
    ".#NNNNNNNN#.",
    "..##NNNN##..",
    "....####....",
};

// The way out of a menu, and a console that goes: `x` is the cross over it.
constexpr const char* kExitIcon[] = {
    "........................",
    "..#############.........",
    "..#LLLLLLLLLLL#.........",
    "..#LDDDDDDDDDD#.........",
    "..#LDNNNNNNNDD#.........",
    "..#LDNNNNNNNDD#.........",
    "..#LDNNNNNNNDD#.###.....",
    "..#LDNNNNNNNDD#.#o##....",
    "..#LDNNNNNNNDD#.#oo##...",
    "..#LDNNN#########ooo##..",
    "..#LDNNN#oooooooooooo##.",
    "..#LDNNN#ooooooooooooo#.",
    "..#LDNNN#ooooooooooooo#.",
    "..#LDNNN#oooooooooooo##.",
    "..#LDNNN#########ooo##..",
    "..#LDNNNNNNNDD#.#oo##...",
    "..#LDNNNNNNNDD#.#o##....",
    "..#LDNNNNNNNDD#.###.....",
    "..#LDNNNNNNNDD#.........",
    "..#LDNNNNNNNDD#.........",
    "..#LDDDDDDDDDD#.........",
    "..#LDDDDDDDDDD#.........",
    "..#############.........",
    "........................",
};

constexpr const char* kDisconnectIcon[] = {
    "........................",
    "........................",
    "........................",
    "########################",
    "#LLL#NNNNNNNNNNNNNN#LLL#",
    "#BoB#NNNNNNNNNNNNNN#BBB#",
    "#BoB#NNNNNNNNNNNNNN#BBB#",
    "#BBB#NNNNNNNNNNNNNN#BBB#",
    "#BBB#NNNNNNNNNNNNNN#BBB#",
    "#BBB#NNNNNNNNNNNNNN#BoB#",
    "#BBB#NNNNNN#####NNN#####",
    "#DDD#NNNNNN#xxx##N##xxx#",
    "#############xxx###xxx##",
    "............##xxx#xxx##.",
    ".............##xxxxx##..",
    "..............##xxx##...",
    ".............##xxxxx##..",
    "............##xxx#xxx##.",
    "...........##xxx###xxx##",
    "...........#xxx##.##xxx#",
    "...........#####...#####",
    "........................",
    "........................",
    "........................",
};

// The first Joy-Con: mid grey, so the dot carries the colour.
u32 firstPalette(char c)
{
    switch (c) {
    case '#':
        return 0xFF141414u;
    case 'L':
        return 0xFFB4B4BAu;
    case 'B':
        return 0xFF8C8C92u;
    case 'D':
        return 0xFF66666Cu;
    case 'S':
        return 0xFF2C2C30u;
    case 's':
        return 0xFF5A5A60u;
    case 'o':
        return 0xFFE4E4E8u;
    case 'R':
        return 0xFF3C3C40u;
    default:
        return 0u;
    }
}

// The second: black, as they all are.
u32 secondPalette(char c)
{
    switch (c) {
    case '#':
        return 0xFF141414u;
    case 'L':
        return 0xFF6A6A72u;
    case 'B':
        return 0xFF46464Eu;
    case 'D':
        return 0xFF303036u;
    case 'S':
        return 0xFF1C1C20u;
    case 's':
        return 0xFF4C4C54u;
    case 'o':
        return 0xFFD2D2D8u;
    case 'M':
        return 0xFF8E8E98u;
    default:
        return 0u;
    }
}

// A Pro Controller, and whatever else has every button.
u32 proPalette(char c)
{
    switch (c) {
    case '#':
        return 0xFF141414u;
    case 'L':
        return 0xFF9A9AA2u;
    case 'B':
        return 0xFF6E6E76u;
    case 'D':
        return 0xFF54545Au;
    case 'G':
        return 0xFF44444Au;
    case 'S':
        return 0xFF2C2C30u;
    case 's':
        return 0xFF5A5A60u;
    case 'o':
        return 0xFFE4E4E8u;
    case 'K':
        return 0xFF3C3C42u;
    default:
        return 0u;
    }
}

// The two consoles: their Joy-Cons', and a screen.
u32 screenColour(char c)
{
    return c == 'G' ? 0xFF22343Eu : c == 'g' ? 0xFF4E6E7Eu : 0u;
}
u32 consoleOnePalette(char c)
{
    const u32 screen = screenColour(c);
    return screen != 0 ? screen : firstPalette(c);
}
u32 consoleTwoPalette(char c)
{
    const u32 screen = screenColour(c);
    return screen != 0 ? screen : secondPalette(c);
}

// The menus' own greys.
u32 iconPalette(char c)
{
    switch (c) {
    case 'N':
        return 0xFF3E3E46u;
    case '#':
        return 0xFF141414u;
    case 'L':
        return 0xFFA8A8A8u;
    case 'B':
        return 0xFF7A7A7Au;
    case 'D':
        return 0xFF565656u;
    case 'o':
        return 0xFFF0F0F0u;
    case 'x':
        return 0xFFE0483Cu;
    default:
        return 0u;
    }
}

// **All of it on one small sheet**: drawn pixel by pixel a pair of Joy-Cons is
// some three hundred rectangles, and the GUI has room for four thousand.
constexpr int kSheetWidth = 128, kSheetHeight = 64;

struct Piece {
    gui::PixelArt art;
    u32 (*palette)(char);
    int x, y;  // on the sheet
};
constexpr Piece kFirstLeft = {gui::pixelArt(kJoyConLeft), firstPalette, 0, 0};
constexpr Piece kFirstRight = {gui::pixelArt(kJoyConRight), firstPalette, 12, 0};
constexpr Piece kSecondLeft = {gui::pixelArt(kJoyCon2Left), secondPalette, 24, 0};
constexpr Piece kSecondRight = {gui::pixelArt(kJoyCon2Right), secondPalette, 36, 0};
constexpr Piece kPro = {gui::pixelArt(kProController), proPalette, 48, 0};
constexpr Piece kSomebody = {gui::pixelArt(kPerson), iconPalette, 84, 0};
constexpr Piece kPadIcon = {gui::pixelArt(kControllerIcon), iconPalette, 104, 0};
constexpr Piece kMinus = {gui::pixelArt(kMinusIcon), iconPalette, 104, 14};
constexpr Piece kConsoleOne = {gui::pixelArt(kSwitchOne), consoleOnePalette, 0, 32};
constexpr Piece kConsoleTwo = {gui::pixelArt(kSwitchTwo), consoleTwoPalette, 36, 32};
constexpr Piece kExit = {gui::pixelArt(kExitIcon), iconPalette, 72, 32};
constexpr Piece kDisconnect = {gui::pixelArt(kDisconnectIcon), iconPalette, 98, 32};
constexpr Piece kEmpty = {gui::pixelArt(kBlank), iconPalette, 116, 14};

void paint(GuiDraw& gui, GuiDraw::List* list, const Texture& sheet, int x, int y,
           const Piece& piece)
{
    gui.quad(list, &sheet, GuiDraw::Blend::Alpha, x, y, piece.art.width, piece.art.height, piece.x,
             piece.y, piece.art.width, piece.art.height, kSheetWidth, kSheetHeight);
}

u32 litOf(u32 rgb)
{
    const u32 r = (rgb >> 16) & 0xFFu, g = (rgb >> 8) & 0xFFu, b = rgb & 0xFFu;
    return 0xFF000000u | ((r + 255u) / 2u) << 16 | ((g + 255u) / 2u) << 8 | (b + 255u) / 2u;
}

u32 shadeOf(u32 rgb)
{
    const u32 r = (rgb >> 16) & 0xFFu, g = (rgb >> 8) & 0xFFu, b = rgb & 0xFFu;
    return 0xFF000000u | (r * 3u / 5u) << 16 | (g * 3u / 5u) << 8 | b * 3u / 5u;
}

// **The Joy-Con's own colour**, four pixels across with its corners off. None
// where the console has not said one yet.
void paintDot(GuiDraw& gui, GuiDraw::List* list, int x, int y, u32 rgb)
{
    if (rgb == 0) {
        return;
    }
    const u32 flat = 0xFF000000u | rgb;
    gui.fill(list, x + 1, y, 2, 4, flat);
    gui.fill(list, x, y + 1, 4, 2, flat);
    gui.fill(list, x + 1, y + 1, 1, 1, litOf(rgb));
    gui.fill(list, x + 3, y + 2, 1, 1, shadeOf(rgb));
    gui.fill(list, x + 2, y + 3, 1, 1, shadeOf(rgb));
}

// The same on a whole console, whose Joy-Cons have room for three pixels: with
// its corners off that would be one more directional pad.
void paintMark(GuiDraw& gui, GuiDraw::List* list, int x, int y, u32 rgb)
{
    if (rgb == 0) {
        return;
    }
    gui.fill(list, x, y, 3, 3, 0xFF000000u | rgb);
    gui.fill(list, x, y, 1, 1, litOf(rgb));
    gui.fill(list, x + 2, y + 2, 1, 1, shadeOf(rgb));
}

}  // namespace

bool buildControllerArt(Texture* sheet)
{
    std::vector<u8> rgba(usize(kSheetWidth) * kSheetHeight * 4);
    for (const Piece* piece : {&kFirstLeft, &kFirstRight, &kSecondLeft, &kSecondRight, &kPro,
                               &kSomebody, &kPadIcon, &kMinus, &kEmpty, &kConsoleOne,
                               &kConsoleTwo, &kExit, &kDisconnect}) {
        gui::paintPixelArt(piece->art, piece->palette, [&](int x, int y, int w, u32 argb) {
            u8* out = &rgba[usize((piece->y + y) * kSheetWidth + piece->x + x) * 4];
            for (int i = 0; i < w; ++i, out += 4) {
                out[0] = u8(argb >> 16);
                out[1] = u8(argb >> 8);
                out[2] = u8(argb);
                out[3] = u8(argb >> 24);
            }
        });
    }
    if (!sheet->create(kSheetWidth, kSheetHeight)) {
        return false;
    }
    sheet->upload(rgba.data());
    return true;
}

void drawPadArt(GuiDraw& gui, GuiDraw::List* list, const Texture& sheet, int x, int y,
                const play::PadInfo& pad)
{
    // Where the pieces go in the 34 x 28 box: a Joy-Con is 12 wide and has its dot
    // in the bottom corner on the outside.
    constexpr int kLeftX = 3, kRightX = 19, kAloneX = 11, kTop = 1, kDotTop = kTop + 20;
    constexpr int kDotLeft = 2, kDotRight = 6;
    const PadKind kind = PadKind(pad.kind);
    const bool second = kind == PadKind::JoyCon2Pair || kind == PadKind::JoyCon2Left
                        || kind == PadKind::JoyCon2Right || kind == PadKind::Switch2;
    // The attached pair is this console in somebody's hands. Its kind stays the
    // Joy-Cons', which is what the mouse asks about.
    if (pad.id == kPadHandheld || kind == PadKind::Switch1 || kind == PadKind::Switch2) {
        const Piece& console = second ? kConsoleTwo : kConsoleOne;
        const int top = y + (gui::kPadArtHeight - console.art.height) / 2;
        paint(gui, list, sheet, x, top, console);
        // Its Joy-Cons' colours, in the free end of each, under the stick.
        const int markTop = top + console.art.height - 4;
        paintMark(gui, list, x + 2, markTop, pad.colour[0]);
        paintMark(gui, list, x + console.art.width - 5, markTop, pad.colour[1]);
        return;
    }
    const bool left = padHasJoyCon(pad, false), right = padHasJoyCon(pad, true);
    if (!left && !right) {
        paint(gui, list, sheet, x, y + (gui::kPadArtHeight - kPro.art.height) / 2, kPro);
        return;
    }
    if (left) {
        const int at = x + (right ? kLeftX : kAloneX);
        paint(gui, list, sheet, at, y + kTop, second ? kSecondLeft : kFirstLeft);
        paintDot(gui, list, at + kDotLeft, y + kDotTop, pad.colour[0]);
    }
    if (right) {
        const int at = x + (left ? kRightX : kAloneX);
        paint(gui, list, sheet, at, y + kTop, second ? kSecondRight : kFirstRight);
        paintDot(gui, list, at + kDotRight, y + kDotTop, pad.colour[1]);
    }
}

void drawControllersIcons(GuiDraw& gui, GuiDraw::List* list, const Texture& sheet, int x, int y)
{
    paint(gui, list, sheet, x, y, kPadIcon);
    paint(gui, list, sheet, x + kPadIcon.art.width + kControllersIconsGap, y, kMinus);
}

void drawExitIcon(GuiDraw& gui, GuiDraw::List* list, const Texture& sheet, int x, int y)
{
    paint(gui, list, sheet, x, y, kExit);
}

void drawDisconnectIcon(GuiDraw& gui, GuiDraw::List* list, const Texture& sheet, int x, int y)
{
    paint(gui, list, sheet, x, y, kDisconnect);
}

void drawPadLights(GuiDraw& gui, GuiDraw::List* list, int x, int y, int pad)
{
    if (pad >= kPadPaired) {
        return;  // a console has none: its screen says who it is
    }
    // Bit 0 is the first light. The same on every console; the attached pair has
    // none on.
    constexpr u8 kLights[kConsolePads] = {0b0000, 0b0001, 0b0011, 0b0111, 0b1111,
                                       0b1001, 0b0101, 0b1101, 0b0110};
    const u8 lights = pad >= 0 && pad < kConsolePads ? kLights[pad] : u8(0);
    for (int i = 0; i < 4; ++i) {
        gui.fill(list, x + i * 4, y, 2, 2, (lights >> i & 1) != 0 ? 0xFF8CFF50u : 0xFF2C2C30u);
    }
}

void drawNobody(GuiDraw& gui, GuiDraw::List* list, const Texture& sheet, int x, int y, int edge)
{
    paint(gui, list, sheet, x, y, edge >= kSomebody.art.width ? kSomebody : kEmpty);
}

}  // namespace mc::nx
