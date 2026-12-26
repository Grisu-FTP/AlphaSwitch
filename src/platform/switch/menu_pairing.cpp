// Pair Switch Consoles and Connect as Gamepad: the two screens behind the
// Controllers screen's L and R.
//
// The first lets other consoles in as controllers of this one
// (paired_pads.hpp), the second makes this one a controller of another
// (gamepad_mode.hpp). Both are lists of buttons over whatever the menu had up,
// as the list of users is; the work is done in the two classes, which go on
// without the screen.
//
// **Both need the local radio, and the radio and the internet exclude each
// other.** So neither is offered where a login or a server is in use, and while
// consoles are paired the rows that would need one are off.

#include "platform/switch/clock.hpp"
#include "platform/switch/gamepad_mode.hpp"
#include "platform/switch/menu.hpp"
#include "platform/switch/menu_palette.hpp"
#include "platform/switch/paired_pads.hpp"

#include <algorithm>

namespace mc::nx {

namespace {

// Row ids, clear of menu.cpp's and of menu_controllers.cpp's.
enum : int {
    kPairBack = 560,
    kPairAll = 561,
    kPairFirst = 562,  // ..., `PairedPads::kMax` of them
    kConnBack = 570,
    kConnSearch = 571,
    kConnFirst = 572,  // ..., `kMaxConnRows` of them
};
constexpr int kMaxConnRows = 16;

u32 nowMs()
{
    return u32(monotonicNanos() / 1000000);
}

}  // namespace

void Menu::setPairing(LdnRadio* radio, PairedPads* paired, GamepadMode* gamepad)
{
    radio_ = radio;
    paired_ = paired;
    gamepad_ = gamepad;
}

bool Menu::padsHoldRadio() const
{
    return paired_ != nullptr && paired_->holdsRadio();
}

std::string Menu::pairRefusal() const
{
    const bool session = multiplayer_ || lobby_.live() || arrangingSession(screen_);
    if (!session || (local_ != nullptr && local_->hosting())) {
        return std::string();
    }
    return local_ != nullptr ? "Only the console that hosts the world can pair others."
                             : "Not during an internet session: both need the wireless.";
}

gui::ControllerMenuOffer Menu::controllerOffer() const
{
    gui::ControllerMenuOffer offer;
    if (paired_ == nullptr || gamepad_ == nullptr) {
        return offer;
    }
    offer.pair = screen_ == Screen::Title || screen_ == Screen::Pause;
    offer.connect = screen_ == Screen::Title && !paired_->holdsRadio();
    // A console in its dock is in nobody's hand, and its screen is dark.
    offer.connectLocked = gfx::docked();
    if (net::pad::nextStyle(net::pad::Style::DualScreen, paired_->styles())
        != net::pad::Style::DualScreen) {
        for (int i = 0; i < PairedPads::kMax; ++i) {
            if (paired_->connected(i)) {
                offer.styled |= 1u << (kPadPaired + i);
            }
        }
    }
    return offer;
}

int Menu::pairedIndexOf(int pad) const
{
    const int index = pad - kPadPaired;
    return paired_ != nullptr && index >= 0 && index < PairedPads::kMax && paired_->connected(index)
               ? index
               : -1;
}

void Menu::openPairing()
{
    const std::string refusal = pairRefusal();
    if (!refusal.empty()) {
        controllerNote_ = refusal;
        return;
    }
    // Whatever login a screen underneath still had: the radio takes the Wi-Fi.
    lobby_.stopLogin();
    paired_->openScreen(username());
    overlay_ = Overlay::Pair;
    overlayScroll_ = 0;
    overlayCursor_ = kPairBack;
    pressedRow_ = -1;
}

void Menu::openConnecting()
{
    lobby_.stopLogin();
    overlay_ = Overlay::Connect;
    overlayScroll_ = 0;
    overlayCursor_ = kConnBack;
    pressedRow_ = -1;
    connectAnswered_ = false;
    gamepad_->search();
}

void Menu::leavePairingScreens()
{
    if (overlay_ == Overlay::Pair) {
        paired_->closeScreen();
    } else if (overlay_ == Overlay::Connect) {
        gamepad_->stop();
    }
}

void Menu::pairingRows(Screen screen, std::vector<Row>* out) const
{
    if (screen == Screen::PairConsoles) {
        const play::PlayerSlots& slots = players_->slots();
        for (int i = 0; i < PairedPads::kMax; ++i) {
            if (!paired_->connected(i)) {
                continue;
            }
            const play::PadPlace place = slots.placeOf(kPadPaired + i);
            const std::string where =
                place.valid() && place.player ? "Player " + std::to_string(place.index + 1)
                                              : std::string("Unassigned");
            const std::string& name = paired_->info(i).name;
            out->push_back(Row{kPairFirst + i, name.empty() ? std::string("Switch") : name, where,
                               true, 0, true});
        }
        if (!paired_->message().empty()) {
            out->push_back(Row{kPairAll, "Try Again", std::string(), true, 1});
        } else if (paired_->connectedCount() > 1) {
            out->push_back(Row{kPairAll, "Disconnect All", std::string(), true, 1});
        }
        out->push_back(Row{kPairBack, "Back", std::string(), true, 2});
        return;
    }
    const GamepadMode::Stage stage = gamepad_->stage();
    const bool busy = stage == GamepadMode::Stage::Searching
                      || stage == GamepadMode::Stage::Connecting;
    const std::vector<std::string>& hosts = gamepad_->hosts();
    for (usize i = 0; i < hosts.size() && i < usize(kMaxConnRows); ++i) {
        out->push_back(Row{kConnFirst + int(i), hosts[i].empty() ? std::string("Switch") : hosts[i],
                           std::string(), !busy, 0});
    }
    out->push_back(Row{kConnSearch, "Search Again", std::string(), !busy, 1});
    out->push_back(Row{kConnBack, "Back", std::string(), true, 1});
}

void Menu::updatePairing()
{
    if (shown() == Screen::PairConsoles && paired_->takeCloseRequest()) {
        playLeverOff();
        activatePairing(kPairBack);
        return;
    }
    std::vector<Row> list;
    pairingRows(shown(), &list);
    if (shown() == Screen::ConnectGamepad) {
        const GamepadMode::Stage stage = gamepad_->stage();
        const bool answered = stage == GamepadMode::Stage::Listed || stage == GamepadMode::Stage::Off;
        if (answered && !connectAnswered_) {
            // Onto the first console, or the button that looks again.
            overlayCursor_ = gamepad_->hosts().empty() ? int(kConnSearch) : int(kConnFirst);
        }
        connectAnswered_ = answered;
    }
    // The console under the cursor went, or the button did.
    for (const Row& row : list) {
        if (row.id == overlayCursor_ && row.enabled) {
            return;
        }
    }
    overlayCursor_ = shown() == Screen::PairConsoles ? int(kPairBack) : int(kConnBack);
}

void Menu::activatePairing(int id)
{
    if (id == kPairBack || id == kConnBack) {
        leavePairingScreens();
        overlay_ = Overlay::Controllers;
    } else if (id == kPairAll) {
        if (paired_->message().empty()) {
            paired_->disconnectAll(nowMs());
        } else {
            paired_->openScreen(username());
        }
    } else if (id >= kPairFirst && id < kPairFirst + PairedPads::kMax) {
        paired_->disconnect(id - kPairFirst, nowMs());
    } else if (id == kConnSearch) {
        connectAnswered_ = false;
        gamepad_->search();
    } else if (id >= kConnFirst && id < kConnFirst + kMaxConnRows) {
        // Its colours are those of the controller in the hand.
        const int pad = players_->slots().menuPad();
        gamepad_->connect(id - kConnFirst, username(),
                          pad >= 0 ? players_->slots().pad(pad) : play::PadInfo{},
                          gamepadDistance(*settings_));
    }
}

bool Menu::pairingShortcut(const MenuInput& input)
{
    // X is every console at once.
    if (shown() == Screen::PairConsoles && input.settings && paired_->connectedCount() > 0) {
        playClick();
        paired_->disconnectAll(nowMs());
        return true;
    }
    return false;
}

void Menu::buildPairingText(GuiDraw& gui, GuiDraw::List* list) const
{
    const int middle = list->width / 2, foot = list->height;
    if (shown() == Screen::PairConsoles) {
        gui.centredText(list, middle, 16, "Pair Switch Consoles", kInk);
        std::string line;
        u32 colour = kInkDim;
        if (!paired_->message().empty()) {
            line = paired_->message();
            colour = kInkWarn;
        } else if (!paired_->ready()) {
            line = "Starting local wireless...";
        } else if (paired_->connectedCount() == 0) {
            line = "Waiting for a Switch...";
        } else {
            line = std::to_string(paired_->connectedCount()) + " of "
                   + std::to_string(PairedPads::kMax) + " connected   A: Disconnect   X: All";
        }
        if (drawNote(gui, list, line, colour)
            && (paired_->connectedCount() == 0 || foot >= 230)) {  // clear of the rows
            gui.centredText(list, middle, foot - 34,
                            "On the other Switch: Controllers screen, then R.", kInkDim);
            gui.centredText(list, middle, foot - 24,
                            "Wi-Fi is off until every console has been disconnected.", kInkDim);
            keepFoot(38);
        }
        return;
    }
    gui.centredText(list, middle, 16, "Connect as Gamepad", kInk);
    std::string line = gamepad_->message();
    u32 colour = kInkWarn;
    if (line.empty()) {
        colour = kInkDim;
        switch (gamepad_->stage()) {
        case GamepadMode::Stage::Searching:
            line = "Searching for consoles nearby...";
            break;
        case GamepadMode::Stage::Connecting:
            line = "Connecting...";
            break;
        case GamepadMode::Stage::Listed:
            line = gamepad_->hosts().empty() ? "Nobody nearby is pairing consoles."
                                             : "Which console should this one control?";
            break;
        case GamepadMode::Stage::Off:
        case GamepadMode::Stage::Here:
            break;
        }
    }
    if (drawNote(gui, list, line, colour)) {
        gui.centredText(list, middle, foot - 24,
                        "On the other Switch: Controllers screen, then L.", kInkDim);
        keepFoot(28);
    }
}

// Under the heading, or wrapped at the foot where one line will not hold it, as
// `build` does with its own: the rows start right under that line.
bool Menu::drawNote(GuiDraw& gui, GuiDraw::List* list, const std::string& text, u32 colour) const
{
    if (gui.textWidth(text) <= list->width - 20) {
        gui.centredText(list, list->width / 2, 26, text, colour);
        return true;
    }
    drawFootNote(gui, list, text, list->width - 20, 5, colour);
    return false;
}

void Menu::drawFootNote(GuiDraw& gui, GuiDraw::List* list, const std::string& text, int width,
                        int maxLines, u32 colour) const
{
    std::vector<std::string> lines;
    gui.wrap(text, width, &lines);
    const int shown = std::min(int(lines.size()), maxLines);
    for (int i = 0; i < shown; ++i) {
        gui.centredText(list, list->width / 2, list->height - 14 - (shown - 1 - i) * 10,
                        lines[usize(i)], colour);
    }
    keepFoot(14 + (shown - 1) * 10 + 4);
}

}  // namespace mc::nx
