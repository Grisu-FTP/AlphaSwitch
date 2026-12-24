#pragma once

// **The Switch's own local wireless (LDN), and everybody who needs it.** A host
// makes a network, the others connect to it, and LDN hands each console an IPv4
// address on it, so what crosses is plain UDP: unordered, unacknowledged and
// never retried, which is what core/net/link.hpp is written against.
//
// **There is one radio and it has one network**, so a world hosted for the room
// (local_link.hpp) and the consoles used as gamepads (paired_pads.hpp) share it:
// the first that asks brings it up, the second finds it there, and it goes when
// the last one lets go. Each has a port of its own and hears nothing of the
// other's.
//
// While it is up the console is off its access point: no AlphaComputer login
// and no Java server. Letting go of it hands the wireless back.
//
// **LDN's calls block** -- a scan for about a second, a connection for longer --
// so each one runs on a worker and `service` collects it. Everything here is
// called from the main thread, but for what says otherwise.

#include "core/net/link.hpp"
#include "core/net/local_beacon.hpp"
#include "core/util/types.hpp"

#include <memory>
#include <string>
#include <vector>

namespace mc::nx {

class LdnRadio {
public:
    enum class Use : u8 {
        Session,   // a world: local_link.hpp
        Gamepads,  // paired_pads.hpp, or gamepad_mode.hpp at the other end
    };
    static constexpr int kUses = 2;
    // The gamepads' screens have a port beside the gamepads' own, so that a burst
    // of world never queues ahead of a button.
    static constexpr int kScreenPort = 2;
    static constexpr int kPorts = 3;

    enum class State {
        Off,
        Searching,  // a scan is running
        Found,      // it finished; `networks` is the answer, which may be nobody
        Opening,    // a network is being made or joined
        Up,         // frames can cross
        Failed,     // `message` says why
    };

    LdnRadio();
    ~LdnRadio();
    LdnRadio(const LdnRadio&) = delete;
    LdnRadio& operator=(const LdnRadio&) = delete;

    // Looks for networks in the room. Ignored while something is running or up.
    void search(Use use);
    // What the last search found, of every kind.
    const std::vector<net::LocalBeacon>& networks() const;
    // Goes up with every answer, for a list made from `networks`.
    u32 searchSerial() const;
    // Whether this is the network this console was last on.
    bool lastJoined(int network) const;

    // Makes the network, or takes a share in the one this console already has.
    void host(Use use, const std::string& hostName);
    // Joins one of `networks`, by its index.
    void join(Use use, int network, const std::string& name);

    // Lets go. The network goes with the last one, after a moment for whatever
    // was just said on it.
    void release(Use use);
    bool usedBy(Use use) const;

    State state() const;
    // In words a player can act on; empty unless `Failed`.
    const std::string& message() const;
    bool hosting() const;
    // LDN has said that this console is off the network: the host went, or the
    // console slept. It stays `Up` until it is released.
    bool lost() const;

    // What the beacon says: the world that is hosted here and the people in it,
    // and whether a console may come in as a gamepad right now.
    void setWorld(const std::string& name);
    void setPlayers(int players);
    void setPairing(bool open);
    // The world is handed over as a copy, not played: `LocalKind::WorldOffer`.
    void setOffering(bool offering);

    // Once a frame: collects a finished job and hears who came and went.
    void service();

    // The frames of one use. `send` is false once LDN has said that the console
    // at the other end is gone.
    net::link::Datagrams& port(Use use);
    // What a gamepad shows (core/net/pad_screen.hpp). Part of `Use::Gamepads`.
    net::link::Datagrams& screenPort();
    u32 sendOverflows() const;

private:
    // libnx's types stay out of the menu's headers.
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace mc::nx
