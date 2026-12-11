#pragma once

// The console's half of a local session: the Switch's own local wireless (LDN),
// the beacon a host puts on the air, and the frames the link layer talks through.
//
// This is 3DAlpha's `LocalLink` over a different radio. There it is UDS; here a
// host makes an LDN network, everybody else connects to it, and LDN hands each
// console an IPv4 address on it -- so the frames are plain UDP on one port.
// Unordered, unacknowledged and never retried, which is what core/net/link.hpp
// is written against. The two radios cannot hear each other: local play is
// Switch to Switch, 1 and 2 mixed, and a 3DS is reached over the internet.
//
// **The radio has one job at a time.** While it is up the console is off its
// access point, so there is no AlphaComputer login and no Java server. The menu
// drops its login before it makes one of these, and destroying this hands the
// wireless back.
//
// **LDN's calls block** -- a scan for about a second, a connection for longer --
// so each one runs on a worker and `service` collects it. Everything here is
// called from the main thread.

#include "core/net/local_beacon.hpp"
#include "core/play/session_link.hpp"
#include "core/util/types.hpp"

#include <memory>
#include <string>
#include <vector>

namespace mc::nx {

class LocalLink : public play::SessionLink {
public:
    enum class State {
        Off,
        Searching,  // a scan is running
        Found,      // it finished; `sessions` is the answer, which may be nobody
        Opening,    // a network is being made or joined
        Up,         // frames can cross: `active`
        Failed,     // `message` says why
    };

    LocalLink();
    ~LocalLink() override;

    LocalLink(const LocalLink&) = delete;
    LocalLink& operator=(const LocalLink&) = delete;

    // Looks for sessions in the room. Ignored while something is running.
    void search();
    // What the last search found, games only.
    const std::vector<net::LocalBeacon>& sessions() const;

    // Makes the network and puts its beacon up.
    void host(const std::string& worldName, const std::string& hostName);
    // Joins one of `sessions`, by its index.
    void join(int index, const std::string& playerName);

    State state() const;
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
    // libnx's types stay out of the menu's headers.
    struct Radio;
    std::unique_ptr<Radio> radio_;
};

}  // namespace mc::nx
