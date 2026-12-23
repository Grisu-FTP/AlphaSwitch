// The consoles connected as gamepads. See paired_pads.hpp.

#include "platform/switch/paired_pads.hpp"

#include "core/net/terrain_share.hpp"
#include "platform/switch/clock.hpp"
#include "platform/switch/log.hpp"

#include <switch.h>

#include <algorithm>

namespace mc::nx {

namespace {

constexpr LdnRadio::Use kUse = LdnRadio::Use::Gamepads;
constexpr u32 kReportActiveMs = 5000;
// The least a gamepad draws, as its settings row has it.
constexpr int kMinDistance = 2;

float axis(i16 raw)
{
    const float v = float(raw) / 32767.0f;
    return v < -1.0f ? -1.0f : v;
}

PadStatus statusOf(const net::pad::InputFold::Frame& frame)
{
    PadStatus out;
    out.hold = frame.hold;
    out.trigger = frame.trigger;
    out.release = frame.release;
    out.leftStick = {axis(frame.now.leftX), axis(frame.now.leftY)};
    out.rightStick = {axis(frame.now.rightX), axis(frame.now.rightY)};
    out.touched = frame.now.touched;
    out.touchX = int(frame.now.touchX);
    out.touchY = int(frame.now.touchY);
    return out;
}

}  // namespace

std::string gamepadBuild()
{
    return std::string(MC_APP_VERSION) + "/" + net::link::generatorVersion();
}

play::PadInfo padInfoOf(net::pad::Model model, const u32 colour[2])
{
    play::PadInfo info;
    info.kind = u8(model == net::pad::Model::Switch2 ? PadKind::Switch2 : PadKind::Switch1);
    info.colour[0] = colour[0];
    info.colour[1] = colour[1];
    return info;
}

void PairedPads::openScreen(const std::string& hostName)
{
    screenOpen_ = true;
    message_.clear();
    if (holding_ && radio_.state() != LdnRadio::State::Failed && !radio_.lost()) {
        host_->setOpen(true);
        radio_.setPairing(true);
        return;
    }
    if (host_ == nullptr) {
        host_ = std::make_unique<net::pad::PadHost>();
    }
    host_->reset();
    host_->setStyles(kStyles);
    // The game and the build: the blocks have to be the same ones, and so has
    // everything that is drawn from them.
    host_->setVersion(gamepadBuild());
    host_->setOpen(true);
    holding_ = true;
    wasUp_ = false;
    radio_.setPairing(true);
    radio_.host(kUse, hostName);
}

void PairedPads::closeScreen()
{
    if (!screenOpen_) {
        return;
    }
    screenOpen_ = false;
    message_.clear();
    radio_.setPairing(false);
    if (host_ != nullptr) {
        host_->setOpen(false);
    }
    // The radio goes with the next `pump`, if nobody came.
}

void PairedPads::letGo()
{
    for (int i = 0; i < kMax; ++i) {
        endScreen(i);
        inputSetPaired(i, nullptr, PadStatus{});
    }
    feed_.reset();
    screens_.reset();
    if (holding_) {
        holding_ = false;
        radio_.setPairing(false);
        radio_.release(kUse);
    }
    // A quarter of a megabyte a console of windows nobody writes to.
    host_.reset();
    wasUp_ = false;
}

void PairedPads::pump(u32 nowMs)
{
    if (!holding_) {
        return;
    }
    const LdnRadio::State state = radio_.state();
    if (state == LdnRadio::State::Failed || radio_.lost() || (wasUp_ && !radio_.usedBy(kUse))) {
        // Sleep takes the network down too; the consoles find it again by hand.
        message_ = state == LdnRadio::State::Failed ? radio_.message()
                                                    : std::string("The local network was lost.");
        logPrintf("pads: %s", message_.c_str());
        letGo();
        return;
    }
    if (state == LdnRadio::State::Up) {
        wasUp_ = true;
        host_->pump(nowMs, radio_.port(kUse));
        bool used = false;
        for (int i = 0; i < kMax; ++i) {
            if (!host_->connected(i)) {
                inputSetPaired(i, nullptr, PadStatus{});
                continue;
            }
            const play::PadInfo info = padInfoOf(host_->info(i).model, host_->info(i).colour);
            const PadStatus status = statusOf(host_->takeInput(i, nowMs));
            used = used || status.hold != 0 || status.touched;
            inputSetPaired(i, &info, status);
        }
        // **Nobody touches this console while they play on another**, and it
        // would dim and then sleep under them.
        if (used && u32(nowMs - activeMs_) >= kReportActiveMs) {
            activeMs_ = nowMs;
            appletReportUserIsActive();
        }
    }
    if (!screenOpen_ && !host_->needed(nowMs)) {
        logPrintf("pads: no console left, letting the radio go");
        letGo();
    }
}

void PairedPads::tell(const play::PlayerSlots& slots, bool anyMenu, bool menuPage,
                      const std::string& pack, u32 seated)
{
    if (!ready()) {
        return;
    }
    const bool startOver = feed_ != nullptr && feed_->worn();
    if (startOver) {
        for (int i = 0; i < kMax; ++i) {
            endScreen(i);
        }
        feed_.reset();
        screens_.reset();
    }
    for (int i = 0; i < kMax; ++i) {
        if (!host_->connected(i)) {
            endScreen(i);
            continue;
        }
        const play::PadPlace place = slots.placeOf(kPadPaired + i);
        const bool extra = place.player && place.index > 0 && (seated >> place.index & 1u) != 0;
        const bool menuUp = anyMenu && !extra;
        host_->setPlace(i, place.player ? place.index : -1, menuUp);
        Watch& watch = watch_[i];
        if (!place.player || (kStyles & net::pad::styleBit(host_->style(i))) == 0) {
            endScreen(i);
        } else if (watch.screen == 0 || watch.arrivals != host_->arrivals(i)) {
            beginScreen(i);
        }
        if (watch.screen != 0) {
            watch.player = extra ? place.index : 0;
            const Picture own = extra ? Picture(kPlayerTwo + place.index - 1) : kTelevision;
            // A menu is on both, but for the page that goes with one.
            // An extra player's own picture is either of their screens: they have the one
            // gamepad, and `App` fills it by `hasSecondScreen`.
            watch.picture = extra || host_->style(i) != net::pad::Style::DualScreen ? own
                            : menuUp           ? (menuPage ? kMenuPage : kTelevision)
                            : place.index == 0 ? kSecondScreen
                                               : kMapOnly;
            screens_->setPicture(i, watch.picture);
        }
        host_->setScreen(i, watch.screen, watch.world, u8(watch.distance), pack);
    }
}

void PairedPads::beginScreen(int index)
{
    endScreen(index);
    if (screens_ == nullptr) {
        screens_ = std::make_unique<net::pad::ScreenHost>();
        feed_ = std::make_unique<GuiFeed>();
    }
    Watch& watch = watch_[index];
    watch.screen = screens_->begin(index, host_->node(index));
    watch.arrivals = host_->arrivals(index);
}

void PairedPads::endScreen(int index)
{
    leaveWorld(index);
    if (watch_[index].screen != 0) {
        screens_->end(index);
        watch_[index] = Watch{};
    }
}

void PairedPads::leaveWorld(int index)
{
    Watch& watch = watch_[index];
    if (watch.world != 0) {
        world_->removeViewer(index);
        watch.world = 0;
        watch.distance = 0;
    }
}

bool PairedPads::watched() const
{
    for (const Watch& watch : watch_) {
        if (watch.screen != 0) {
            return true;
        }
    }
    return false;
}

bool PairedPads::sendWorld(void* self, int viewer, const u8* data, usize size)
{
    auto& screens = static_cast<PairedPads*>(self)->screens_;
    return screens != nullptr && screens->sendWorld(viewer, data, size);
}

void PairedPads::serveWorld(play::HostPlay* world, int distance, const u8* follows)
{
    if (world != world_) {
        for (int i = 0; i < kMax; ++i) {
            leaveWorld(i);
        }
        if (world_ != nullptr) {
            world_->setViewerSend(nullptr, nullptr);
        }
        world_ = world;
        if (world_ != nullptr) {
            world_->setViewerSend(&PairedPads::sendWorld, this);
        }
        if (screens_ != nullptr) {
            screens_->clearView();
        }
    }
    for (int i = 0; world_ != nullptr && i < kMax; ++i) {
        Watch& watch = watch_[i];
        if (watch.screen == 0) {
            continue;
        }
        const u8 whom = follows != nullptr ? follows[watch.player] : u8(0);
        if (watch.world != 0 && watch.follows != whom) {
            world_->setViewerFollows(i, whom);
        }
        watch.follows = whom;
        // **As far as it asks**, and not only as far as this console sees: the ground
        // past that is held for it, as a guest's is.
        const int wanted = std::max(
            kMinDistance, std::min({int(host_->info(i).distance), distance,
                                    net::WorldServer::kMaxViewerDistance}));
        if (watch.world != 0 && watch.distance == wanted) {
            continue;
        }
        // Another distance is another world to the console that draws it: its
        // grid is made for one.
        leaveWorld(i);
        watch.world = screens_->beginWorld(i);
        watch.distance = wanted;
        world_->addViewer(i, wanted, whom);
        logPrintf("pads: gamepad %d is sent the world, %d chunks far", i, wanted);
    }
}

void PairedPads::serveMaps(render::WorldStreamer& world)
{
    if (world_ != nullptr && screens_ != nullptr && ready()) {
        maps_.pump(world, *screens_);
    }
}

void PairedPads::show(const net::ViewState* const* views, u32 nowMs)
{
    if (screens_ != nullptr && ready()) {
        for (int i = 0; i < kMax; ++i) {
            const net::ViewState* own = views[watch_[i].player];
            screens_->setView(i, own != nullptr ? *own : *views[0]);
        }
        screens_->pump(nowMs, radio_.screenPort());
        pumpedMs_ = nowMs;
    }
}

bool PairedPads::shows(Picture picture) const
{
    for (const Watch& watch : watch_) {
        if (watch.screen != 0 && watch.picture == picture) {
            return true;
        }
    }
    return false;
}

void PairedPads::show(const GuiDraw& gui, const GuiPicture* pictures, u32 nowMs)
{
    if (screens_ == nullptr || !ready() || !watched()) {
        return;
    }
    feed_->offer(gui, pictures);
    feed_->deliver(*screens_, nowMs);
    // The bulk has gone out with the view, if there was one in this frame.
    const bool again = u32(nowMs - pumpedMs_) < 8;
    screens_->pump(nowMs, radio_.screenPort(), again ? 0 : net::pad::kBulkPerPump);
    if (!again) {
        pumpedMs_ = nowMs;
    }
}

void PairedPads::setPanorama(u16 id, const net::pad::FrameBytes* tiles)
{
    if (screens_ != nullptr) {
        screens_->setPanorama(kMenuPage, id, tiles);
    }
}

void PairedPads::setPack(u32 id, net::pad::FrameBytes blob)
{
    if (screens_ != nullptr) {
        screens_->setPack(id, std::move(blob));
    }
}

bool PairedPads::hasMenuPage(int pad) const
{
    const int index = pad - kPadPaired;
    return index >= 0 && index < kMax && connected(index) && watch_[index].screen != 0
           && watch_[index].picture == kMenuPage;
}

bool PairedPads::leavesScreen(int pad) const
{
    const int index = pad - kPadPaired;
    return index >= 0 && index < kMax && connected(index) && watch_[index].screen != 0
           && host_->style(index) == net::pad::Style::GamepadOnly;
}

bool PairedPads::hasSecondScreen(int pad) const
{
    const int index = pad - kPadPaired;
    return index >= 0 && index < kMax && connected(index) && watch_[index].screen != 0
           && (watch_[index].picture == kSecondScreen
               || (watch_[index].player > 0
                   && host_->style(index) == net::pad::Style::DualScreen));
}

void PairedPads::keepAlive(u32 nowMs)
{
    if (ready() && !radio_.lost()) {
        host_->pump(nowMs, radio_.port(kUse));
        for (int i = 0; i < kMax; ++i) {
            // Pressed while nothing could answer it: not a press for what comes
            // after.
            host_->takeInput(i, nowMs);
        }
    }
}

void PairedPads::announceAway(u32 nowMs, u32 ms)
{
    if (ready()) {
        host_->announceAway(nowMs, ms, radio_.port(kUse));
    }
}

void PairedPads::cycleStyle(int index)
{
    if (connected(index)) {
        host_->cycleStyle(index);
    }
}

void PairedPads::disconnect(int index, u32 nowMs)
{
    if (ready()) {
        host_->dismiss(index, "The other console disconnected this one.", nowMs, radio_.port(kUse));
    }
}

void PairedPads::disconnectAll(u32 nowMs)
{
    if (ready()) {
        host_->dismissAll("The other console disconnected this one.", nowMs, radio_.port(kUse));
    }
}

void PairedPads::shutdown()
{
    if (ready()) {
        host_->dismissAll("The game was closed on the other console.",
                          u32(monotonicNanos() / 1000000), radio_.port(kUse));
    }
    letGo();
}

}  // namespace mc::nx
