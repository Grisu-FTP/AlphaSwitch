#pragma once

// The console's half of multiplayer: its socket service, the name it logs in
// with, and the number it plays under online.
//
// Everything else about a session is core -- see core/net/client_session.hpp --
// because the BSD socket calls it makes are the same on every target. What is
// not the same is *when* those calls start working, and who the console says it
// is.
//
// **libnx does not bring the sockets up on its own.** `socketInitializeDefault`
// opens the `bsd:u` service and installs the socket devoptab, and `nifm` is the
// service that knows whether the console is on a network at all. `startNetwork`
// does both, once, and then waits a few seconds for an address: a console that
// has just woken has a socket layer before it has a lease, and a `connect()`
// into that gap fails for no reason the player did anything about.

#include "core/util/types.hpp"

#include <string>

namespace mc::play {
class OnlinePlatform;
}  // namespace mc::play

namespace mc::nx {

struct User;

// Starts the socket service and waits for the connection, up to a few seconds,
// and returns. **It does not refuse**: an address that never turns up is logged
// rather than made into a failure, because `nifm` can say "not yet" on a console
// that is perfectly able to connect, and a refusal built on that tells a player
// who *could* have played that they cannot. The connection is attempted either
// way and the socket's own failure is what gets reported; `haveAddress` then
// explains it afterwards. Cheap and idempotent after the first success.
//
// `waitMs` is how long to wait for the address (`kDefaultConnectWaitMs` by
// default); pass 0 from the menu thread, which must not stop drawing, and watch
// `localAddress` instead.
constexpr u32 kDefaultConnectWaitMs = 5000;
bool startNetwork(std::string* error, u32 waitMs = kDefaultConnectWaitMs);

// At process exit.
void stopNetwork();

// Whether the console has a network address. Only worth asking when something
// has already failed.
bool haveAddress();

// **This console's own address**, in host byte order, or 0 when it has none.
u32 localAddress();

// Waits up to `timeoutMs` for `localAddress` to be non-zero, and says whether it
// got there. **Blocks**, in 100 ms steps, so it is for the moments that have
// nothing to draw.
bool waitForAddress(u32 timeoutMs);

// The current user's name, made into something a1.1.2 accepts as a player name
// -- see `net::usernameFrom` -- and "Player" when the account service cannot
// say.
std::string loginName();

// **The account's nickname as it actually is**, unmapped, for AlphaComputer's
// `platform_name`. Empty when the account service has none, which the server
// has its own answer for (`Player#A1B2`).
std::string accountName();

// **Who is playing, as AlphaComputer names them** -- `switch:u-<32 hex>`. Empty
// when there is no user at all, which is the one case with no identity.
//
// **A Switch identity is a user and not a console**, which is the system's own
// grain: two people sharing a Switch are two identities, each with a key of
// their own in their own save data (`userIdentityKeyPath`).
//
// **And it is deliberately not a friend code** -- not because it should not be,
// but because a title cannot read one: libnx has no call for the friend code or
// for the network service account id it comes from. See docs/switch-identity.md,
// which is the contract AlphaComputer implements.
std::string identityName();
// The same for any account: a player beside the first has their own.
std::string identityNameOf(const User& user);

// **Which build this is, as AlphaComputer files it**: AlphaSwitch or
// AlphaSwitch². Both send a `switch:` `identityName()`, so the server tells them
// apart by this alone. Each build runs on one console only (AlphaSwitch crashes
// on a Switch 2, AlphaSwitch² does not run on a Switch 1), so it names the
// hardware too.
const char* portTag();

// Where that identity's key lives.
std::string identityKeyPath();

// Entropy for the one key this user ever makes, in the shape
// core/net/ac_identity.hpp asks for: the console's own random number service
// (`csrng`), which the Switch -- unlike the 3DS and the Wii U -- has.
bool randomBytes(void* context, u8* out, usize size);

// **All of the above, as core/play/online.hpp asks for it**: what `play::Online`
// is constructed with. One for the process; the network starts without waiting
// (`Online` polls `localAddress` from the menu thread), the key is committed to
// the user's save as soon as it is made.
play::OnlinePlatform& onlinePlatform();

}  // namespace mc::nx
