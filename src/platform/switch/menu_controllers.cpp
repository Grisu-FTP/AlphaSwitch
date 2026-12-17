// The Controllers screen and the list of users behind it: which controller is
// which player, and who plays on it.
//
// What the squares hold is `play::PlayerSlots` and where they are is
// `gui::ControllerMenu`, both core's and tested there; this draws them, and
// keeps the list of people a controller can be given to. It is put over
// whatever the menu had up -- see `Menu::openControllers`.

#include "core/texture/font.hpp"
#include "platform/switch/controller_art.hpp"
#include "platform/switch/menu.hpp"
#include "platform/switch/menu_palette.hpp"
#include "platform/switch/paired_pads.hpp"

namespace mc::nx {

namespace {

// Row ids of the list, clear of menu.cpp's (which numbers Extra Settings from
// 500).
enum : int {
    kUserBack = 530,
    kUserAccount = 540,  // ..., one per account on the console
    kUserProfile = 1900,  // ..., `LocalProfiles::kMax` of them, in the list's order
};

constexpr int kIconsLeft = 6;
constexpr int kIconsFoot = 6;  // clear of the bottom
constexpr int kIconsTouch = 6;  // a finger may miss them by this much

// A player's square, or the space for an unassigned one, sunk instead of raised.
void drawSquare(GuiDraw& gui, GuiDraw::List* list, const gui::MenuRect& r, bool filled,
                bool selected)
{
    gui.fill(list, r.x, r.y, r.w, r.h, kOutline);
    gui.fill(list, r.x + 1, r.y + 1, r.w - 2, r.h - 2,
             selected ? kFillSelected : filled ? kFill : kFillDisabled);
    gui.fill(list, r.x + 1, r.y + 1, r.w - 2, 1, filled || selected ? kBevelLight : kBevelDark);
    gui.fill(list, r.x + 1, r.y + r.h - 2, r.w - 2, 1,
             filled || selected ? kBevelDark : kBevelLight);
}

std::string initialOf(const std::string& name)
{
    usize end = 0;
    if (!name.empty()) {
        texture::nextCodepoint(name, &end);
    }
    return name.substr(0, end);
}

}  // namespace

void Menu::openControllers()
{
    if (players_ == nullptr || overlay_ != Overlay::None) {
        return;
    }
    overlay_ = Overlay::Controllers;
    controllerMenu_.open();
    controllerNote_.clear();
    iconsPressed_ = false;
    pressedRow_ = -1;
}

void Menu::closeControllers()
{
    if (overlay_ == Overlay::None) {
        return;
    }
    leavePairingScreens();
    overlay_ = Overlay::None;
    // However it was closed: nothing stays in the hand.
    players_->slots().finish();
}

bool Menu::controllersOffered() const
{
    return players_ != nullptr && (shown() == Screen::Title || shown() == Screen::Pause);
}

void Menu::buildControllersIcons(GuiDraw& gui, GuiDraw::List* list, const GuiSheets& sheets) const
{
    drawControllersIcons(gui, list, sheets.controllers, kIconsLeft,
                         list->height - kIconsFoot - kControllersIconsHeight);
}

bool Menu::updateControllersIcons(const MenuInput& input, int scale, int h, int originX,
                                  int originY)
{
    if (!controllersOffered() || (!input.touchHeld && !input.touchUp)) {
        iconsPressed_ = false;
        return false;
    }
    const gui::MenuRect icons = {
        kIconsLeft - kIconsTouch, h - kIconsFoot - kControllersIconsHeight - kIconsTouch,
        kControllersIconsWidth + 2 * kIconsTouch, kControllersIconsHeight + 2 * kIconsTouch};
    const bool on = icons.contains((input.touchX - originX) / scale,
                                   (input.touchY - originY) / scale);
    if (input.touchHeld) {
        iconsPressed_ = on;
        return on;
    }
    // Entered when the finger lifts, as a row is.
    const bool entered = on && iconsPressed_;
    iconsPressed_ = false;
    if (entered) {
        playClick();
        openControllers();
    }
    return entered;
}

void Menu::updateControllers(const MenuInput& input, int scale, int w, int h, int originX,
                             int originY)
{
    play::PlayerSlots& slots = players_->slots();
    players_->preparePictures(scale);

    gui::ControllerMenuInput in;
    in.up = input.up;
    in.down = input.down;
    in.left = input.left;
    in.right = input.right;
    in.accept = input.accept;
    in.back = input.back;
    in.user = input.settings;
    in.pair = input.pair;
    in.connect = input.connect;
    in.style = input.style;
    in.unlock = input.controllers;
    in.pointed = input.pointerMoved;
    in.touchHeld = input.touchHeld;
    in.touchUp = input.touchUp;
    const bool finger = input.touchHeld || input.touchUp;
    in.x = ((finger ? input.touchX : input.pointerX) - originX) / scale;
    in.y = ((finger ? input.touchY : input.pointerY) - originY) / scale;

    const gui::ControllerMenuLayout layout =
        gui::controllerMenuLayout(w, h, slots.playerCount(), slots.benchCount());
    switch (controllerMenu_.update(in, layout, slots, controllerOffer())) {
    case gui::ControllerMenu::Action::None:
        return;
    case gui::ControllerMenu::Action::Moved:
        playMoveClick();
        break;
    case gui::ControllerMenu::Action::Changed:
        playClick();
        break;
    case gui::ControllerMenu::Action::FixedUser:
        playMoveClick();
        controllerNote_ = "Player 1 is always the user who started the game.";
        return;
    case gui::ControllerMenu::Action::Locked:
        playMoveClick();
        controllerNote_ = "Only in handheld mode. Press - three times to do it anyway.";
        return;
    case gui::ControllerMenu::Action::Unlocked:
        playClick();
        controllerNote_ = "Unlocked: R connects this console in its dock, too.";
        return;
    case gui::ControllerMenu::Action::Pair:
        playClick();
        controllerNote_.clear();
        openPairing();
        return;
    case gui::ControllerMenu::Action::Connect:
        playClick();
        openConnecting();
        break;
    case gui::ControllerMenu::Action::ChangeStyle:
        playClick();
        paired_->cycleStyle(pairedIndexOf(controllerMenu_.chosenPad()));
        break;
    case gui::ControllerMenu::Action::ChooseUser: {
        playClick();
        players_->refreshAccounts();
        overlay_ = Overlay::User;
        overlayScroll_ = 0;
        overlayCursor_ = kUserBack;
        pressedRow_ = -1;
        std::vector<Row> list;
        userRows(&list);
        for (const Row& row : list) {
            if (row.enabled) {
                overlayCursor_ = row.id;
                break;
            }
        }
        break;
    }
    case gui::ControllerMenu::Action::Close:
        playLeverOff();
        closeControllers();
        break;
    }
    controllerNote_.clear();
}

std::string Menu::controllersHint(bool sideButtons) const
{
    const play::PlayerSlots& slots = players_->slots();
    if (slots.held() >= 0) {
        return "A: Put down   B: Put back";
    }
    const int pad = controllerMenu_.onBack() ? -1 : slots.padAt(controllerMenu_.cursor());
    if (pad < 0) {
        if (!sideButtons && controllerOffer().pair) {
            // No room for the two buttons; the shoulders still do it.
            return "L: Pair Switches   R: Be a gamepad   B: Back";
        }
        return "+ and -: Be Player 1   B: Back";
    }
    if ((controllerOffer().styled >> pad & 1u) != 0) {
        // Which screen it shows now, beside the button that changes it.
        const std::string style =
            std::string("Y: ") + net::pad::styleName(paired_->style(pairedIndexOf(pad)));
        return controllerMenu_.cursor() == play::PadPlace{true, 0}
                   ? "A: Pick up   " + style + "   B: Back"
                   : "A: Pick up   X: User   " + style + "   B: Back";
    }
    return controllerMenu_.cursor() == play::PadPlace{true, 0}
               ? "A: Pick up   + and -: Be Player 1   B: Back"
               : "A: Pick up   X: User   + and -: Be Player 1   B: Back";
}

void Menu::buildControllers(GuiDraw& gui, GuiDraw::List* list, const GuiSheets& sheets) const
{
    const play::PlayerSlots& slots = players_->slots();
    const gui::ControllerMenuLayout layout = gui::controllerMenuLayout(
        list->width, list->height, slots.playerCount(), slots.benchCount());
    const int middle = list->width / 2;
    gui.centredText(list, middle, layout.titleY, "Controllers", kInk);

    const auto square = [&](const play::PadPlace& place) {
        const gui::MenuRect& r = layout.square(place);
        const gui::PadSquareLayout in = gui::padSquareLayout(r, place.player);
        const int pad = slots.padAt(place);
        const bool selected = !controllerMenu_.onBack() && controllerMenu_.cursor() == place;
        drawSquare(gui, list, r, pad >= 0, selected);
        if (pad >= 0) {
            drawPadArt(gui, list, sheets.controllers, in.artX, in.artY, slots.pad(pad));
            drawPadLights(gui, list, in.lightsX, in.lightsY, pad);
            const play::UserRef who = slots.userOf(pad);
            if (who.kind != play::UserRef::Kind::None) {
                const ProfilePicture* picture = players_->pictureOf(who);
                if (picture != nullptr) {
                    picture->draw(gui, list, in.pictureX, in.pictureY, in.pictureEdge);
                } else {
                    drawNobody(gui, list, sheets.controllers, in.pictureX, in.pictureY,
                               in.pictureEdge);
                    // "Guest 2" has its number on its chest. Where there is no
                    // room for a chest, the number alone, or a name's first letter.
                    const std::string name = players_->nameOf(who);
                    const bool numbered =
                        who.isGuest() && name == play::guestName(who.number);
                    const std::string mark = numbered       ? std::to_string(who.number)
                                             : place.player ? std::string()
                                                            : initialOf(name);
                    gui.centredText(list, in.pictureX + in.pictureEdge / 2,
                                    in.pictureY + (place.player ? in.pictureEdge - 8
                                                                : (in.pictureEdge - 8) / 2),
                                    mark, kInk);
                }
                if (place.player) {
                    std::string name = players_->nameOf(who);
                    name.resize(texture::fitBytes(gui.fontWidths(), name, r.w - 6));
                    gui.centredText(list, in.nameX, in.nameY, name, kInk);
                }
            }
        }
        if (place.player) {
            // Last, so a Joy-Con's corner never covers it.
            gui.text(list, r.x + 3, r.y + 3, "P" + std::to_string(place.index + 1),
                     pad >= 0 ? kInk : kInkDim);
        }
    };
    for (int i = 0; i < layout.players; ++i) {
        square(play::PadPlace{true, i});
    }
    if (layout.bench > 0) {
        // There is no room for names down here, so the cursor brings its own up.
        std::string label = "Unassigned";
        const int pad = controllerMenu_.onBack() || controllerMenu_.cursor().player
                            ? -1
                            : slots.padAt(controllerMenu_.cursor());
        if (pad >= 0 && slots.userOf(pad).kind != play::UserRef::Kind::None) {
            label += ": " + players_->nameOf(slots.userOf(pad));
        } else if (pairedIndexOf(pad) >= 0) {
            label += ": " + paired_->info(pairedIndexOf(pad)).name + "'s Switch";
        }
        gui.centredText(list, middle, layout.benchLabelY, label, kInkDim);
    }
    for (int i = 0; i < layout.bench; ++i) {
        square(play::PadPlace{false, i});
    }

    if (slots.playerOneLost()) {
        gui.centredText(list, middle, layout.hintY,
                        "Player 1's controller disconnected. Press any button.", kInkWarn);
    } else if (!controllerNote_.empty()) {
        gui.centredText(list, middle, layout.hintY, controllerNote_, kInkWarn);
    } else {
        gui.centredText(list, middle, layout.hintY, controllersHint(layout.pair.w > 0),
                        kInkDim);
    }
    drawMenuButton(gui, list, layout.back.x, layout.back.y, layout.back.w, layout.back.h, "Back",
                   controllerMenu_.onBack());
    const gui::ControllerMenuOffer offer = controllerOffer();
    const auto side = [&](const gui::MenuRect& r, const char* label, const char* shorter,
                          bool on) {
        if (r.w == 0 || !(offer.pair || offer.connect)) {
            return;
        }
        const bool fits = gui.textWidth(label) <= r.w - 6;
        drawMenuButton(gui, list, r.x, r.y, r.w, r.h, fits ? label : shorter, false);
        if (!on) {
            gui.fill(list, r.x, r.y, r.w, r.h, 0x90000000u);
        }
    };
    side(layout.pair, "L: Pair Switch Consoles", "L: Pair Consoles",
         offer.pair && pairRefusal().empty());
    side(layout.connect, "R: Connect as Gamepad", "R: Be a Gamepad",
         offer.connect && (!offer.connectLocked || controllerMenu_.unlocked()));

    // **What is held hangs over the cursor**, a little up and to the right, as a
    // stack hangs from the inventory's pointer.
    if (slots.held() >= 0) {
        const gui::MenuRect& at = controllerMenu_.onBack() ? layout.back
                                                          : layout.square(controllerMenu_.cursor());
        drawPadArt(gui, list, sheets.controllers, at.x + (at.w - gui::kPadArtWidth) / 2 + 6,
                   at.y - 6, slots.pad(slots.held()));
    }
}

void Menu::userRows(std::vector<Row>* out) const
{
    const play::PlayerSlots& slots = players_->slots();
    const int pad = controllerMenu_.chosenPad();
    const play::UserRef now = slots.userOf(pad);
    const auto person = [&](int id, const std::string& name, const play::UserRef& who, u8 group) {
        const bool taken = slots.taken(who, pad);
        Row row{id, name, taken ? "in use" : who == now ? "this one" : " ", !taken, group, true};
        out->push_back(std::move(row));
    };
    const std::vector<play::LocalProfile>& profiles = players_->profiles().list();
    for (usize i = 0; i < profiles.size(); ++i) {
        person(kUserProfile + int(i), profiles[i].name, play::UserRef::guest(profiles[i].number),
               0);
    }
    const std::vector<User>& accounts = players_->accounts();
    for (usize i = 0; i < accounts.size(); ++i) {
        person(kUserAccount + int(i), accounts[i].name, Players::refOf(accounts[i]), 1);
    }
    Row back;
    back.id = kUserBack;
    back.name = "Back";
    back.group = 2;
    out->push_back(std::move(back));
}

bool Menu::updateUserPicker()
{
    // It went, or the console made it Player 1's, whose user is not chosen here.
    const play::PlayerSlots& slots = players_->slots();
    const int pad = controllerMenu_.chosenPad();
    if (slots.connected(pad) && slots.padFor(0) != pad && !slots.playerOneLost()) {
        return true;
    }
    overlay_ = Overlay::Controllers;
    return false;
}

void Menu::chooseUserRow(int id)
{
    const int pad = controllerMenu_.chosenPad();
    const std::vector<play::LocalProfile>& profiles = players_->profiles().list();
    const int profile = id - kUserProfile;
    const int account = id - kUserAccount;
    if (profile >= 0 && usize(profile) < profiles.size()) {
        players_->choose(pad, play::UserRef::guest(profiles[usize(profile)].number));
    } else if (account >= 0 && usize(account) < players_->accounts().size()) {
        players_->choose(pad, Players::refOf(players_->accounts()[usize(account)]));
    }
    overlay_ = Overlay::Controllers;
}

}  // namespace mc::nx
