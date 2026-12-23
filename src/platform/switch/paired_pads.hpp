#pragma once

// **Other Switches as this one's controllers**: the host's end of
// core/net/pad_link.hpp on the console's own radio (ldn_radio.hpp). Each console
// that is in is a pad like any other (`kPadPaired` in input.hpp), so a slot, a
// user and the game itself need not know.
//
// **The radio is up while the pairing screen is open, and after it for as long
// as a console is connected.** With the last one gone it is let go of, and the
// Wi-Fi comes back: at once when it said goodbye, after a few seconds when it
// was only lost. A world hosted on the same radio keeps it up on its own account.
//
// **Each of them draws the game itself** (gamepad_mode.hpp) from what it is sent
// here: the world, as a viewer of the server a guest would be sent it by
// (`HostPlay::addViewer`); where this console's player looks, every frame; and the
// GUI's quads (gui_feed.hpp). This console plays, and they watch.
//
// Nothing of this exists until the screen is first opened.

#include "core/net/pad_link.hpp"
#include "core/net/pad_screen.hpp"
#include "core/play/host_play.hpp"
#include "core/play/map_service.hpp"
#include "core/play/player_slots.hpp"
#include "core/play/split_screen.hpp"
#include "platform/switch/gui_feed.hpp"
#include "platform/switch/input.hpp"
#include "platform/switch/ldn_radio.hpp"

#include <memory>
#include <string>

namespace mc::nx {

// Which build this is, as two consoles that are to draw the same game compare it.
std::string gamepadBuild();
// Another console as a picture among the controllers (controller_art.hpp).
play::PadInfo padInfoOf(net::pad::Model model, const u32 colour[2]);

class PairedPads {
public:
    static constexpr int kMax = net::pad::kMaxPads;
    static_assert(kMax == kPairedPads);

    // The screens there are for a gamepad, as `net::pad::styleBit`s.
    static constexpr u8 kStyles = net::pad::styleBit(net::pad::Style::DualScreen)
                                  | net::pad::styleBit(net::pad::Style::MirrorScreen)
                                  | net::pad::styleBit(net::pad::Style::GamepadOnly);

    // **The GUIs there are to show**, by the player and the style. Player 1's second
    // screen is bottom_screen.hpp's. A menu has a page of its own for a Dual Screen,
    // where there is something to say about its rows (menu_second.cpp). An extra player
    // who is in the game has one picture, from `kPlayerTwo` on: their second screen if
    // they play with one, or else what is on their part of the television. `kMapOnly`
    // is for a Dual Screen whose player has not joined yet.
    enum Picture { kTelevision, kSecondScreen, kMapOnly, kMenuPage, kPlayerTwo };
    static_assert(kPlayerTwo + play::kMaxPanes - 1 == GuiFeed::kPictures);

    explicit PairedPads(LdnRadio& radio) : radio_(radio) {}
    ~PairedPads() { shutdown(); }
    PairedPads(const PairedPads&) = delete;
    PairedPads& operator=(const PairedPads&) = delete;

    // The pairing screen: while it is up, consoles never seen before may come
    // in. Again after a failure is another try.
    void openScreen(const std::string& hostName);
    void closeScreen();
    bool screenOpen() const { return screenOpen_; }
    // Whether one of the gamepads asked for it to be closed, once: nobody need
    // be Player 1 while consoles are being paired.
    bool takeCloseRequest() { return host_ != nullptr && host_->takeCloseRequest(); }

    // **Whether the radio is up for this**, which is what keeps everything that
    // needs the internet away.
    bool holdsRadio() const { return holding_; }
    bool ready() const { return holding_ && radio_.state() == LdnRadio::State::Up; }
    // Why there is no radio, or empty.
    const std::string& message() const { return message_; }

    // Once a frame after `inputPoll`: what arrived, and who went. Gives the
    // frame's buttons to `inputSetPaired`, and lets the radio go.
    void pump(u32 nowMs);
    // ...and after the players are settled: who each of them is told it is, and
    // whose screen it is sent. `menuPage` says the menu that is up has a page for a
    // second screen; `pack` is the texture pack in use, by name. Bit `n` of `seated` is
    // set for an extra player who is here, and whom the menu is not up for.
    void tell(const play::PlayerSlots& slots, bool menuUp, bool menuPage,
              const std::string& pack, u32 seated);
    // Keeps the links alive through something that blocks the frame loop. What is
    // pressed meanwhile is dropped.
    void keepAlive(u32 nowMs);
    // This console is about to stop for up to `ms`.
    void announceAway(u32 nowMs, u32 ms);

    int connectedCount() const { return host_ != nullptr ? host_->connectedCount() : 0; }
    bool connected(int index) const { return host_ != nullptr && host_->connected(index); }
    const net::pad::Hello& info(int index) const { return host_->info(index); }
    u16 node(int index) const { return host_->node(index); }
    u32 rttMs(int index) const { return host_->rttMs(index); }
    net::pad::Style style(int index) const { return host_->style(index); }
    u8 styles() const { return kStyles; }
    void cycleStyle(int index);

    // Sends one away, and all of them.
    void disconnect(int index, u32 nowMs);
    void disconnectAll(u32 nowMs);
    void shutdown();

    // ---- their screens -------------------------------------------------------

    // Somebody is sent one.
    bool watched() const;
    // **The world they are sent**, once a frame: `distance` is the furthest any of
    // them may see. Null for none, and before it goes away.
    // `follows` is who they watch, by the player they are: the id the world has for that
    // player, and 0 for Player 1. `play::kMaxPanes` of them, or null for nobody else.
    void serveWorld(play::HostPlay* world, int distance, const u8* follows = nullptr);
    // ...and its map past that, as they ask for it: after `serveWorld`, with the
    // same world. `worldClosed` is for when the streamer has closed it.
    void serveMaps(render::WorldStreamer& world);
    void worldClosed() { maps_.worldClosed(); }
    // This frame's cameras and what goes with them, sent at once: `play::kMaxPanes` of
    // them by the player, null for one who sees what Player 1 does.
    void show(const net::ViewState* const* views, u32 nowMs);
    // Whether anybody is shown `picture`, as of this frame's `tell`.
    bool shows(Picture picture) const;
    // This frame's GUIs, `GuiFeed::kPictures` of them by `Picture`, and whatever else
    // is due; without a world the only call there is.
    void show(const GuiDraw& gui, const GuiPicture* pictures, u32 nowMs);
    // The world on `kMenuPage`, by `preview::PanoramaSource`'s number, and its tiles.
    void setPanorama(u16 id, const net::pad::FrameBytes* tiles);
    // This console's texture pack for every gamepad (`ScreenHost::setPack`): `id`
    // another for each, null for none to send. Every frame while one is watched.
    void setPack(u32 id, net::pad::FrameBytes blob);
    // Whether the gamepad `pad` is shown the menus' page, where a finger is on
    // nothing of the menu.
    bool hasMenuPage(int pad) const;
    // **Whether the player on controller `pad` left the television to the
    // others**, and has a screen of their own to play on.
    bool leavesScreen(int pad) const;
    // Whether the player on controller `pad` has the second screen in their hands.
    bool hasSecondScreen(int pad) const;

private:
    // One gamepad's screen.
    struct Watch {
        u16 screen = 0;     // 0 while it has none
        u32 arrivals = 0;   // `PadHost::arrivals` when it began
        u8 world = 0;       // the world it is being sent, 0 for none
        int distance = 0;   // ...and how far of it
        Picture picture = kTelevision;
        int player = 0;     // who plays on it
        u8 follows = 0;     // whom its world is sent for
    };

    static bool sendWorld(void* self, int viewer, const u8* data, usize size);
    void letGo();
    void beginScreen(int index);
    void endScreen(int index);
    void leaveWorld(int index);

    LdnRadio& radio_;
    std::unique_ptr<net::pad::PadHost> host_;
    std::unique_ptr<net::pad::ScreenHost> screens_;
    std::unique_ptr<GuiFeed> feed_;
    Watch watch_[kMax];
    play::HostPlay* world_ = nullptr;
    play::MapService maps_;
    u32 pumpedMs_ = 0;  // when the screens last sent their bulk
    bool screenOpen_ = false;
    bool holding_ = false;
    bool wasUp_ = false;
    u32 activeMs_ = 0;  // when the console was last told somebody is playing
    std::string message_;
};

}  // namespace mc::nx
