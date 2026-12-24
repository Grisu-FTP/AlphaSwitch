#pragma once

// **An extra player of a split screen**, 2 to 4: who they are, what they see and the
// few screens of their own.
//
// To the world they are a guest, whoever's it is: the packets come over a stream that
// `App` gets them -- in memory from this console's own server, through its link to
// another one, or from a Java server -- and everything above it is what the first
// player has (`PlayerView`). So nothing here knows which kind of world it is.
//
// `App` says when: it lets them in, reads their controller, and takes them out again.

#include "core/audio/sound_engine.hpp"
#include "core/net/client_session.hpp"
#include "core/net/packet_channel.hpp"
#include "core/play/session_pump.hpp"
#include "core/util/memory_plan.hpp"
#include "platform/switch/menu.hpp"
#include "platform/switch/player_view.hpp"
#include "platform/switch/players.hpp"

#include <memory>
#include <string>
#include <vector>

namespace mc::nx {

class Seat {
public:
    // The players beside the first.
    static constexpr int kMax = play::kMaxPanes - 1;

    enum class State {
        Choosing,  // who they are
        Loading,   // the ground they stand on is on its way
        Playing,
        Menu,      // +: back to the game, the world's gamemode, or out of it
        Dead,
        Message,   // it did not work, or it is over: why, until they have read it
    };
    // What `App` is to do after a frame's buttons.
    enum class Want { Nothing, Enter, Leave, NextGamemode };

    // `player` counts from 0, so the first of these is 1. `view` is the renderer's.
    Seat(int player, int view, Players& players, audio::SoundEngine* sound)
        : player_(player), players_(players), sound_(sound)
    {
        view_.view = view;
    }
    Seat(const Seat&) = delete;
    Seat& operator=(const Seat&) = delete;

    bool init(const PlayerView::Shared& with, const settings::WorldSettings& rules,
              const std::vector<u8>& terrain, const std::vector<u8>& items)
    {
        view_.rules = &rules;
        return view_.init(with, terrain, items);
    }

    // ---- Who and with what -----------------------------------------------------

    int player() const { return player_; }
    void setPlayer(int player) { player_ = player; }
    int pad() const { return pad_; }
    void setPad(int pad) { pad_ = pad; }
    const play::UserRef& user() const { return user_; }
    // Without asking, when the controller has somebody already.
    void setUser(const play::UserRef& who) { user_ = who; }
    // How long their controller has been gone. 0 while it is there.
    float lostFor = 0.0f;

    // Puts the list of people up, or says that there is nobody left to be.
    void chooseUser();

    // ---- The world -------------------------------------------------------------

    // Where the packets come from, kept by `App`: at most one of these is set.
    u8 hostId = 0;          // `HostPlay::addSeat`
    int guestSeat = -1;     // `GuestPlay::addSeat`
    std::unique_ptr<net::ClientSession> session;
    std::string serverName;  // ...and who they are on it
    // The world is this console's, and its gamemode anybody's here to change. Another host's
    // or a server's is not.
    bool ownWorld = false;

    // Into the world behind `channel`, `distance` chunks far. `own` is this port at the
    // other end, which knows the packets protocol 2 has not. `skin` is a page, or empty.
    // False when there is no memory for it, and nothing is open then.
    bool enter(net::PacketChannel& channel, const MemoryPlan& plan, int distance,
               bool snowHidesFloor, bool own, const std::vector<u8>& skin);
    // Out of it. The stream is still `App`'s to end, and has their last words in it.
    void leave();
    bool inWorld() const { return view_.game != nullptr; }
    void setDistance(int distance, const MemoryPlan& plan);
    int distance() const { return distance_; }
    // The settings of the world, or of the player, are others now.
    void applyRules();
    void applyLook();

    // ---- A frame ---------------------------------------------------------------

    // What has come. False once the stream has ended: `leave` then, and `explain`.
    bool pump();
    void explain(const std::string& title, const std::string& detail);
    Want input(const PadStatus& pad, float dt, i64 tickCount, float partial);
    void tick(int ticks);
    // The world around them, after the ticks.
    void stream(u32 frame, int views, float dt, float partial, bool paused);
    // Their part of the screen, into `view().list`, and whether a window is open in it,
    // whose `cursorList` goes over the figure. `menu` has the backdrop.
    PlayerView::Screens build(const Menu& menu, i64 tickCount, float partial);
    // There is ground to look at.
    bool worldShown() const;

    State state() const { return state_; }
    // Their `+` menu is up. The world stands still once everybody has theirs.
    bool paused() const { return state_ == State::Menu; }
    PlayerView& view() { return view_; }
    const PlayerView& view() const { return view_; }

private:
    struct Row {
        Row(std::string text) : label(std::move(text)) {}
        std::string label;
        bool enabled = true;
        play::UserRef who;
    };

    void show(State state);
    void listPeople();
    std::string gamemodeRow() const;
    // The rows' places on their part, `first` the topmost there is room for.
    gui::MenuRect rowRect(int row) const;
    int rowsShown() const;
    int firstRow() const;
    Want accept();
    void click(float volume, float pitch);

    int player_;
    PadStatus status_;  // this frame's buttons, for the ticks in it
    int pad_ = -1;
    play::UserRef user_;
    Players& players_;
    audio::SoundEngine* sound_;
    PlayerView view_;
    State state_ = State::Choosing;
    int distance_ = 0;
    play::JoinWait joinWait_;
    int loadingFrames_ = 0;

    std::vector<Row> rows_;
    int cursor_ = 0;
    int held_ = 0;  // the way the stick or the d-pad is held, and until it counts again
    float repeat_ = 0.0f;
    bool touched_ = false;
    std::string title_, detail_;
};

}  // namespace mc::nx
