// The joining end of a pairing. See gamepad_mode.hpp.

#include "platform/switch/gamepad_mode.hpp"

#include "core/net/session.hpp"
#include "platform/switch/clock.hpp"
#include "platform/switch/controller_art.hpp"
#include "platform/switch/log.hpp"
#include "platform/switch/menu.hpp"
#include "platform/switch/menu_palette.hpp"
#include "platform/switch/network.hpp"
#include "platform/switch/paired_pads.hpp"

#include <switch.h>

namespace mc::nx {

namespace {

using net::pad::PadClient;
using net::pad::Style;

constexpr LdnRadio::Use kUse = LdnRadio::Use::Gamepads;
constexpr u16 kHost = net::link::kHostNode;

constexpr float kLeaveSeconds = 2.0f;
constexpr int kMaxRetries = 5;
constexpr u32 kReportMs = 5000;
// Connected this long and the retries are counted from the start again.
constexpr u32 kSettledMs = 10000;
// How long the way out is written over the screen.
constexpr u32 kHintMs = 5000;

// The ones that mean something to the other console from this one's own screen:
// together they make whoever holds it Player 1 there.
constexpr float kStickStep = 0.5f;
constexpr u32 kPanelSends = PAD_BUTTON_PLUS | PAD_BUTTON_MINUS;

s16 raw(float v)
{
    return s16(v * 32767.0f);
}

}  // namespace

void GamepadMode::search()
{
    if (stage_ == Stage::Connecting || stage_ == Stage::Here || stage_ == Stage::Searching) {
        return;
    }
    message_.clear();
    hosts_.clear();
    at_.clear();
    stage_ = Stage::Searching;
    radio_.release(kUse);  // whatever the last try left
    radio_.search(kUse);
}

void GamepadMode::connect(int host, const std::string& name, const play::PadInfo& pad, int distance)
{
    if (stage_ != Stage::Listed || host < 0 || usize(host) >= hosts_.size()) {
        return;
    }
    if (!tokenMade_) {
        tokenMade_ = randomBytes(nullptr, hello_.token, sizeof(hello_.token));
    }
#ifdef __SWITCH2__
    hello_.model = net::pad::Model::Switch2;
#else
    hello_.model = net::pad::Model::Switch1;
#endif
    hello_.colour[0] = pad.colour[0];
    hello_.colour[1] = pad.colour[1];
    hello_.distance = u8(distance);
    hello_.version = gamepadBuild();
    hello_.name = name;
    hostName_ = hosts_[usize(host)];
    message_.clear();
    started_ = false;
    retries_ = 0;
    stage_ = Stage::Connecting;
    radio_.join(kUse, at_[usize(host)], name);
}

void GamepadMode::stop()
{
    if (stage_ == Stage::Off) {
        return;
    }
    if (client_ != nullptr && started_ && radio_.state() == LdnRadio::State::Up) {
        client_->leave(nowMs_, radio_.port(kUse));
    }
    end(std::string());
}

void GamepadMode::end(std::string why)
{
    if (stage_ == Stage::Here) {
        appletSetAutoSleepDisabled(false);
    }
    if (!why.empty()) {
        logPrintf("gamepad: %s", why.c_str());
    }
    message_ = std::move(why);
    stage_ = Stage::Off;
    started_ = false;
    client_.reset();
    screen_.reset();
    sheets_.clear();
    sheetsOf_ = 0;
    screenShown_ = false;
    hosts_.clear();
    at_.clear();
    radio_.release(kUse);
}

void GamepadMode::startClient(u32 nowMs)
{
    if (client_ == nullptr) {
        client_ = std::make_unique<PadClient>();
    }
    client_->start(kHost, hello_, nowMs);
    started_ = true;
}

void GamepadMode::service(u32 nowMs)
{
    nowMs_ = nowMs;
    if (stage_ == Stage::Off || stage_ == Stage::Listed) {
        return;
    }
    const LdnRadio::State radio = radio_.state();
    if (radio == LdnRadio::State::Failed) {
        end(radio_.message());
        return;
    }
    if (stage_ == Stage::Searching) {
        if (radio != LdnRadio::State::Found) {
            return;
        }
        const std::vector<net::LocalBeacon>& all = radio_.networks();
        for (usize i = 0; i < all.size(); ++i) {
            // One that takes gamepads now, or the one this console was just on,
            // which knows it.
            if (all[i].pairing || radio_.lastJoined(int(i))) {
                hosts_.push_back(all[i].hostName);
                at_.push_back(int(i));
            }
        }
        stage_ = Stage::Listed;
        return;
    }
    if (radio != LdnRadio::State::Up) {
        return;
    }
    if (!started_) {
        startClient(nowMs);
    }
    u8 bytes[net::link::kMaxDatagram];
    usize size = 0;
    u16 node = 0;
    net::link::Datagrams& port = radio_.port(kUse);
    while (port.receive(bytes, sizeof(bytes), &size, &node)) {
        if (node == kHost) {
            client_->receive(bytes, size, nowMs);
        }
    }
    if (client_->phase() == PadClient::Phase::Here && stage_ == Stage::Connecting) {
        logPrintf("gamepad: connected to %s", hostName_.c_str());
        stage_ = Stage::Here;
        hereMs_ = nowMs;
        leaveHeld_ = 0.0f;
        touch_ = Touch::None;
        panel_.open();
        swallowed_ = 0;
        screen_ = std::make_unique<net::pad::ScreenClient>();
        // Nothing here moves by itself, and the console would sleep on a player
        // who is only watching.
        appletSetAutoSleepDisabled(true);
    }
    if (stage_ == Stage::Connecting) {
        client_->pump(nowMs, port);
    }
    if (client_->phase() == PadClient::Phase::Ended) {
        const bool again = stage_ == Stage::Here && client_->lost() && !radio_.lost()
                           && retries_ < kMaxRetries;
        if (!again) {
            end(client_->reason());
            return;
        }
        ++retries_;
        logPrintf("gamepad: lost, try %d", retries_);
        hereMs_ = nowMs;
        startClient(nowMs);
    } else if (radio_.lost()) {
        end("The other console ended the connection.");
        return;
    }
    if (u32(nowMs - hereMs_) >= kSettledMs) {
        retries_ = 0;
    }
    serviceScreen(nowMs);
}

void GamepadMode::serviceScreen(u32 nowMs)
{
    if (screen_ == nullptr) {
        return;
    }
    const net::pad::State* now = state();
    if (now != nullptr) {
        // Nothing, for a controller nobody plays on.
        screen_->follow(now->screen, now->world, nowMs);
    }
    u8 bytes[net::pad::kMaxScreenDatagram];
    usize size = 0;
    u16 node = 0;
    net::link::Datagrams& port = radio_.screenPort();
    const u32 nowUs = u32(monotonicNanos() / 1000);
    while (port.receive(bytes, sizeof(bytes), &size, &node)) {
        if (node == kHost) {
            screen_->receive(bytes, size, nowMs, nowUs);
            ++datagrams_;
            received_ += u32(size);
        }
    }
    screen_->pump(nowMs, port, kHost);
    if (guiSerial_ != screen_->uiSerial()) {
        guiSerial_ = screen_->uiSerial();
        ++guis_;
    }
    if (u32(nowMs - countedMs_) >= kReportMs) {
        if (datagrams_ > 0) {
            logPrintf("gamepad: %u datagrams, %u KB, %u GUIs in %.1f s, %u ms there and back",
                      unsigned(datagrams_), unsigned(received_ / 1024), unsigned(guis_),
                      double(u32(nowMs - countedMs_)) / 1000.0, unsigned(client_->rttMs()));
        }
        countedMs_ = nowMs;
        datagrams_ = received_ = guis_ = 0;
    }

    if (sheetsOf_ != screen_->screen()) {
        sheetsOf_ = screen_->screen();
        sheets_.clear();
    }
    u16 id = 0;
    const net::UiImage* image = nullptr;
    while (screen_->takeTexture(&id, &image)) {
        Sheet* sheet = nullptr;
        for (Sheet& s : sheets_) {
            sheet = s.id == id ? &s : sheet;
        }
        if (sheet == nullptr) {
            sheets_.push_back({id, std::make_unique<Texture>()});
            sheet = &sheets_.back();
        }
        Texture& texture = *sheet->texture;
        if ((texture.width() == image->width && texture.height() == image->height)
            || texture.create(image->width, image->height)) {
            texture.upload(image->rgba.data());
        }
    }
    screenShown_ = sheetsOf_ != 0 && !screen_->ui().batches.empty();
}

const net::pad::State* GamepadMode::state() const
{
    return stage_ == Stage::Here && client_->phase() == PadClient::Phase::Here
               ? &client_->state()
               : nullptr;
}

net::pad::ScreenClient* GamepadMode::screen()
{
    return screen_ != nullptr && screen_->screen() != 0 ? screen_.get() : nullptr;
}

const Texture* GamepadMode::textureOf(void* self, u16 id)
{
    for (const Sheet& sheet : static_cast<GamepadMode*>(self)->sheets_) {
        if (sheet.id == id) {
            return sheet.texture.get();
        }
    }
    return nullptr;
}

void GamepadMode::buildReceived(GuiDraw& gui, GuiDraw::List* under, GuiDraw::List* over)
{
    static const net::UiFrame kNothing;
    openReceived(gui, screenShown_ ? screen_->ui() : kNothing, &GamepadMode::textureOf, this,
                 under, over);
}

bool GamepadMode::ownScreen() const
{
    const net::pad::State* now = state();
    return now != nullptr && (now->pairing || now->player < 0);
}

gui::PadCorners GamepadMode::corners(int width, int height) const
{
    // **Never over the game, whatever the style**: once the screen shows something
    // they are there only while a menu is up.
    gui::PadCorners out = gui::padCorners(width, height);
    const net::pad::State& now = client_->state();
    const bool wanted = !ownScreen() && (!screenShown_ || now.menuUp);
    if (!wanted) {
        out.disconnect = {};
    }
    if (!wanted || now.styles == 0
        || net::pad::nextStyle(now.style, now.styles) == now.style) {
        out.style = {};
    }
    return out;
}

void GamepadMode::frame(const PadStatus& pad, u32 nowMs, float dt, const GuiDraw::List& list)
{
    if (stage_ != Stage::Here) {
        return;
    }
    // In GUI pixels, through the window's own.
    const int scale = list.scale > 0 ? list.scale : 1;
    const int x = (pad.touchX * gfx::width() / kTouchWidth - list.originX) / scale;
    const int y = (pad.touchY * gfx::height() / kTouchHeight - list.originY) / scale;
    const bool own = ownScreen();
    if (own) {
        const bool pairing = client_->state().pairing;
        gui::PadPanelInput in;
        const int stick = pad.leftStick.x > kStickStep ? 1 : pad.leftStick.x < -kStickStep ? -1 : 0;
        const bool tipped = stick != stickAt_;
        stickAt_ = stick;
        in.left = (pad.trigger & PAD_BUTTON_LEFT) != 0 || (tipped && stick < 0);
        in.right = (pad.trigger & PAD_BUTTON_RIGHT) != 0 || (tipped && stick > 0);
        in.up = (pad.trigger & PAD_BUTTON_UP) != 0;
        in.down = (pad.trigger & PAD_BUTTON_DOWN) != 0;
        in.accept = (pad.trigger & PAD_BUTTON_A) != 0;
        in.back = (pad.trigger & PAD_BUTTON_B) != 0;
        in.touched = pad.touched;
        in.x = x;
        in.y = y;
        switch (panel_.update(in, gui::padPanelLayout(list.width, list.height), pairing)) {
        case gui::PadPanel::Spot::ExitPairing:
            client_->requestClosePairing();
            break;
        case gui::PadPanel::Spot::Disconnect:
            stop();
            return;
        case gui::PadPanel::Spot::None:
            break;
        }
        touch_ = Touch::None;
        // With the pairing screen up everything here is this console's. Without
        // it a press is also how somebody answers for Player 1 over there.
        swallowed_ = pairing ? pad.hold & ~kPanelSends : swallowed_ & pad.hold;
    } else {
        swallowed_ &= pad.hold;
    }
    const gui::PadCorners corner = corners(list.width, list.height);
    if (own) {
        // The finger was the panel's.
    } else if (pad.touched) {
        if (touch_ == Touch::None) {
            touch_ = corner.style.contains(x, y)        ? Touch::Style
                     : corner.disconnect.contains(x, y) ? Touch::Leave
                                                        : Touch::Host;
        }
        touchX_ = x;
        touchY_ = y;
    } else {
        // On the lift, as every button of the menus.
        const Touch was = touch_;
        touch_ = Touch::None;
        if (was == Touch::Style && corner.style.contains(touchX_, touchY_)) {
            const net::pad::State& now = client_->state();
            client_->requestStyle(net::pad::nextStyle(now.style, now.styles));
        }
        if (was == Touch::Leave && corner.disconnect.contains(touchX_, touchY_)) {
            stop();
            return;
        }
    }

    constexpr u32 kLeave = PAD_BUTTON_PLUS | PAD_BUTTON_MINUS;
    leaveHeld_ = (pad.hold & kLeave) == kLeave ? leaveHeld_ + dt : 0.0f;
    if (leaveHeld_ >= kLeaveSeconds) {
        stop();
        return;
    }

    net::pad::Input in;
    in.buttons = pad.hold & ~swallowed_;
    if (!own) {
        in.leftX = raw(pad.leftStick.x);
        in.leftY = raw(pad.leftStick.y);
        in.rightX = raw(pad.rightStick.x);
        in.rightY = raw(pad.rightStick.y);
    }
    in.touched = pad.touched && touch_ == Touch::Host;
    in.touchX = u16(pad.touchX);
    in.touchY = u16(pad.touchY);
    client_->setInput(in);
    client_->pump(nowMs, radio_.port(kUse));
}

// Who it is over there, in a word or two.
std::string GamepadMode::standing() const
{
    if (client_->phase() != PadClient::Phase::Here) {
        return "Reconnecting...";
    }
    const int player = client_->state().player;
    return player < 0 ? std::string("Waiting for a player slot")
                      : "Player " + std::to_string(player + 1);
}

void GamepadMode::buildOwnScreen(GuiDraw& gui, GuiDraw::List* list, const GuiSheets& sheets) const
{
    const net::pad::State& now = client_->state();
    const gui::PadPanelLayout at = gui::padPanelLayout(list->width, list->height);
    const int middle = list->width / 2;
    gui.centredText(list, middle, at.titleY, "Connected to " + hostName_, kInk);
    gui.centredText(list, middle, at.statusY, standing(), kInkDim);

    const auto square = [&](const gui::MenuRect& r, bool raised, bool selected) {
        gui.fill(list, r.x - 2, r.y - 2, r.w + 4, r.h + 4, kOutline);
        gui.fill(list, r.x, r.y, r.w, r.h,
                 selected ? kFillSelected : raised ? kFill : kFillDisabled);
        gui.fill(list, r.x, r.y, r.w, 2, raised ? kBevelLight : kBevelDark);
        gui.fill(list, r.x, r.y + r.h - 2, r.w, 2, raised ? kBevelDark : kBevelLight);
    };
    const auto icon = [](const gui::MenuRect& r, int size, bool across) {
        return across ? r.x + (r.w - size) / 2 : r.y + (r.h - size) / 2;
    };
    const gui::PadPanel::Spot on = panel_.cursor();
    constexpr int kIcon = gui::kPadPanelIconEdge;
    const gui::MenuRect& exit = at.exitPairing;
    square(exit, now.pairing, on == gui::PadPanel::Spot::ExitPairing);
    drawExitIcon(gui, list, sheets.controllers, icon(exit, kIcon, true), icon(exit, kIcon, false));
    if (!now.pairing) {
        gui.fill(list, exit.x, exit.y, exit.w, exit.h, 0x90000000u);
    }
    const gui::MenuRect& leave = at.disconnect;
    square(leave, true, on == gui::PadPanel::Spot::Disconnect);
    drawDisconnectIcon(gui, list, sheets.controllers, icon(leave, kIcon, true),
                       icon(leave, kIcon, false));
    if (on == gui::PadPanel::Spot::ExitPairing) {
        gui.centredText(list, at.captionX, at.captionY, "Exit the pair menu", kInk);
        gui.centredText(list, at.captionX, at.captionY + 10, "on the other Switch", kInkDim);
    } else if (on == gui::PadPanel::Spot::Disconnect) {
        gui.centredText(list, at.captionX, at.captionY, "Disconnect", kInk);
        gui.centredText(list, at.captionX, at.captionY + 10, "this gamepad", kInkDim);
    }

    gui.fill(list, at.dividerX - 1, at.dividerTop, 1, at.dividerBottom - at.dividerTop,
             kBevelDark);
    gui.fill(list, at.dividerX, at.dividerTop, 1, at.dividerBottom - at.dividerTop, kBevelLight);

    for (int i = 0; i < gui::kPadPanelSeats; ++i) {
        const net::pad::Seat& seat = now.seats[i];
        const gui::MenuRect& r = at.seat[i];
        // This one's own stands out.
        square(r, seat.here, seat.here && i == int(now.seat));
        if (!seat.here) {
            continue;
        }
        drawPadArt(gui, list, sheets.controllers, icon(r, gui::kPadArtWidth, true),
                   icon(r, gui::kPadArtHeight, false) + 3, padInfoOf(seat.model, seat.colour));
        if (seat.player >= 0) {
            gui.text(list, r.x + 4, r.y + 4, "P" + std::to_string(int(seat.player) + 1), kInk);
        }
    }
    if (leaveHeld_ > 0.3f) {
        gui.centredText(list, middle, at.hintY, "Keep holding to disconnect...", kInkWarn);
    } else {
        // Any controller can, over there, on the Controllers screen and those
        // it leads to.
        gui.centredText(list, middle, at.hintY,
                        now.player == 0 ? "Hold + and -: Disconnect"
                        : now.pairing
                            ? "+ and -: Be Player 1   Hold: Disconnect"
                            : "On the Controllers screen there, + and -: Be Player 1",
                        kInkDim);
    }
}

void GamepadMode::build(GuiDraw& gui, GuiDraw::List* list, const GuiSheets& sheets,
                        const std::string& note) const
{
    if (stage_ != Stage::Here) {
        return;
    }
    if (ownScreen()) {
        buildOwnScreen(gui, list, sheets);
        return;
    }
    const int w = list->width, h = list->height, middle = w / 2;
    const net::pad::State& now = client_->state();
    const bool connected = client_->phase() == PadClient::Phase::Here;
    const std::string who = standing();
    if (!screenShown_) {
        gui.centredText(list, middle, h / 2 - 44, "Connected as a gamepad", kInk);
        gui.centredText(list, middle, h / 2 - 30, hostName_, kInkDim);
        gui.centredText(list, middle, h / 2 - 8, who, connected ? kInk : kInkWarn, true, 2);
    } else if (!connected) {
        gui.centredText(list, middle, 6, who, kInkWarn);
    } else if (!note.empty()) {
        gui.centredText(list, middle, h / 2 - 4, note, kInk);
    }
    if (leaveHeld_ > 0.3f) {
        gui.centredText(list, middle, 18, "Keep holding to disconnect...", kInkWarn);
    } else if (!screenShown_ || u32(nowMs_ - hereMs_) < kHintMs) {
        gui.centredText(list, middle, 18, "Hold + and - to disconnect", kInkDim);
    }
    const gui::PadCorners corner = corners(w, h);
    if (corner.style.w > 0) {
        drawMenuButton(gui, list, corner.style.x, corner.style.y, corner.style.w, corner.style.h,
                       styleName(now.style), touch_ == Touch::Style);
    }
    if (corner.disconnect.w > 0) {
        drawMenuButton(gui, list, corner.disconnect.x, corner.disconnect.y, corner.disconnect.w,
                       corner.disconnect.h, "Disconnect", touch_ == Touch::Leave);
    }
}

}  // namespace mc::nx
