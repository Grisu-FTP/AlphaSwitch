#pragma once

// A local session's share of the radio (ldn_radio.hpp): the world's beacon, the
// list of them in the room, and the frames the link layer talks through. A world
// handed over as a copy (core/play/local_transfer.hpp) goes the same way, under a
// beacon of its own kind, and neither search shows the other's.
//
// This is 3DAlpha's `LocalLink` over a different radio. There it is UDS; here it
// is LDN. The two cannot hear each other: local play is Switch to Switch, 1 and
// 2 mixed, and a 3DS is reached over the internet.
//
// Destroying this lets go of the radio, which goes with it unless consoles are
// connected as gamepads. Everything here is called from the main thread.

#include "core/net/local_beacon.hpp"
#include "core/play/session_link.hpp"
#include "core/util/types.hpp"
#include "platform/switch/ldn_radio.hpp"

#include <string>
#include <vector>

namespace mc::nx {

class LocalLink : public play::SessionLink {
public:
    using State = LdnRadio::State;

    explicit LocalLink(LdnRadio& radio) : radio_(radio) {}
    ~LocalLink() override;

    LocalLink(const LocalLink&) = delete;
    LocalLink& operator=(const LocalLink&) = delete;

    // Looks for sessions in the room, or for worlds on offer. Ignored while
    // something is running.
    void search(net::LocalKind kind = net::LocalKind::Session);
    // What the last search found, of its kind only.
    const std::vector<net::LocalBeacon>& sessions() const;

    // Makes the network and puts its beacon up.
    void host(const std::string& worldName, const std::string& hostName,
              net::LocalKind kind = net::LocalKind::Session);
    // Joins one of `sessions`, by its index.
    void join(int index, const std::string& playerName);

    // `Off` when the radio is up for somebody else alone.
    State state() const;
    // Whether the network is this console's own.
    bool hosting() const { return radio_.hosting(); }
    // In words a player can act on; empty unless `Failed`.
    const std::string& message() const;

    void leave() override;
    // True from `Up` until `leave`, **even after the radio has dropped**: what
    // ends a session is the session noticing, and a link that answered false
    // here would stop it from being pumped at all. See `send`.
    bool active() const override;
    void advertise(int players) override;
    void service(u32 nowMs) override;
    u32 sendOverflows() const override;

    // False once LDN has said that the console at the other end is gone, which
    // ends that guest's session (or this one's) without waiting out a timeout.
    bool send(u16 node, const u8* data, usize size) override;
    bool receive(u8* buffer, usize capacity, usize* size, u16* node) override;

private:
    bool ours() const { return radio_.usedBy(LdnRadio::Use::Session); }

    LdnRadio& radio_;
    net::LocalKind wanted_ = net::LocalKind::Session;  // what `search` was for
    // The radio's answer with the worlds picked out of it, and where each is in
    // that.
    mutable std::vector<net::LocalBeacon> sessions_;
    mutable std::vector<int> at_;
    mutable u32 serial_ = 0;
};

}  // namespace mc::nx
