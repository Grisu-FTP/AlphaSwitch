// nifm, bsd and the account name. See network.hpp.

#include "platform/switch/network.hpp"

#include "core/net/ac_identity.hpp"
#include "core/net/dns.hpp"
#include "core/net/server_list.hpp"
#include "core/play/online.hpp"
#include "platform/switch/log.hpp"
#include "platform/switch/user.hpp"

#include <arpa/inet.h>
#include <switch.h>

#include <chrono>
#include <thread>

namespace mc::nx {

namespace {

// **The console's own DNS servers**, for the last step of `core/net/dns`: the
// resolver libnx's `getaddrinfo` goes through is the system's and answers
// first; this is for the day it does not. `nifm` reports the two servers of the
// current connection as `in_addr`s.
int nameServerSource(void*, u32* out, int max)
{
    u32 address = 0, mask = 0, gateway = 0, primary = 0, secondary = 0;
    if (max <= 0 || R_FAILED(nifmGetCurrentIpConfigInfo(&address, &mask, &gateway, &primary,
                                                         &secondary))) {
        return 0;
    }
    int written = 0;
    for (const u32 server : {primary, secondary}) {
        // `struct in_addr`, network order; the list is host order.
        const u32 host = ntohl(server);
        if (host != 0 && written < max) {
            out[written++] = host;
        }
    }
    return written;
}

bool gSockets = false;
bool gNifm = false;
bool gReady = false;

}  // namespace

bool startNetwork(std::string* error, u32 waitMs)
{
    if (gReady) {
        return true;
    }
    if (!gNifm) {
        gNifm = R_SUCCEEDED(nifmInitialize(NifmServiceType_User));
        if (gNifm) {
            net::setNameServerSource(&nameServerSource, nullptr);
        }
    }
    if (!gSockets) {
        // Default buffers, with a deeper transfer window than the stock 128 KB so
        // a chunk burst from a server is not throttled by the bsd service.
        SocketInitConfig config = *socketGetDefaultInitConfig();
        config.tcp_rx_buf_size = 0x20000;
        config.tcp_rx_buf_max_size = 0x40000;
        // **A picture for a gamepad is a burst of fifty datagrams**, and the
        // stock 9 KB out and 42 KB in hold seven of them and thirty. See
        // core/net/frame_stream.hpp.
        config.udp_tx_buf_size = 0x10000;
        config.udp_rx_buf_size = 0x20000;
        gSockets = R_SUCCEEDED(socketInitialize(&config));
        if (!gSockets) {
            if (error != nullptr) {
                *error = "The socket service would not start.";
            }
            logPrintf("net: bsd would not start");
            return false;
        }
    }

    // Five seconds is longer than an association and a DHCP lease take on a
    // console that is already on its access point, and short enough that a
    // console with its Wi-Fi off says so rather than appearing to hang.
    const u32 kConnectMs = waitMs;
    const bool addressed = waitForAddress(kConnectMs);
    gReady = true;
    const u32 address = localAddress();
    if (addressed) {
        logPrintf("net: ready at %u.%u.%u.%u", (address >> 24) & 0xFF, (address >> 16) & 0xFF,
                  (address >> 8) & 0xFF, address & 0xFF);
    } else {
        logPrintf("net: no address after %u ms; connecting anyway", unsigned(kConnectMs));
    }
    return true;
}

void stopNetwork()
{
    if (gSockets) {
        socketExit();
        gSockets = false;
    }
    if (gNifm) {
        nifmExit();
        gNifm = false;
    }
    gReady = false;
}

bool haveAddress()
{
    return localAddress() != 0;
}

u32 localAddress()
{
    if (!gNifm) {
        return 0;
    }
    u32 address = 0;
    if (R_FAILED(nifmGetCurrentIpAddress(&address))) {
        return 0;
    }
    // `struct in_addr`: network byte order, which on this little-endian CPU is
    // the bytes of the address in memory order.
    return ntohl(address);
}

bool waitForAddress(u32 timeoutMs)
{
    u32 waited = 0;
    while (localAddress() == 0) {
        if (waited >= timeoutMs) {
            return false;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
        waited += 100;
    }
    return true;
}

std::string loginName()
{
    return net::usernameFrom(accountName());
}

std::string accountName()
{
    return currentUser().name;
}

std::string identityName()
{
    return identityNameOf(currentUser());
}

std::string identityNameOf(const User& user)
{
    if (!user.valid) {
        return std::string();
    }
    // **Nothing to hash means nothing to claim.** A guest (no account service)
    // has an all-zero id, and every such console would otherwise share one
    // identity, the first to log in owning it for ever.
    bool anything = false;
    for (u8 byte : user.deviceId) {
        anything = anything || byte != 0;
    }
    if (!anything) {
        return std::string();
    }
    return net::ac::switchDeviceIdentity(user.deviceId);
}

const char* portTag()
{
#ifdef __SWITCH2__
    return net::ac::kPortAlphaSwitch2;
#else
    return net::ac::kPortAlphaSwitch;
#endif
}

std::string identityKeyPath()
{
    if (identityName().empty()) {
        return std::string();
    }
    return userIdentityKeyPath();
}

bool randomBytes(void* context, u8* out, usize size)
{
    (void)context;
    if (out == nullptr || size == 0) {
        return false;
    }
    randomGet(out, size);
    return true;
}

namespace {

class SwitchOnline final : public play::OnlinePlatform {
public:
    bool startNetwork(std::string* error) override { return nx::startNetwork(error, 0); }
    u32 localAddress() override { return nx::localAddress(); }
    std::string identityName() override { return nx::identityName(); }
    std::string identityKeyPath() override { return nx::identityKeyPath(); }
    // A key made just now lives in the user's save data, which is not durable
    // until it is committed.
    void identityCreated() override { userCommit(); }
    std::string accountName() override { return nx::accountName(); }
    const char* portTag() override { return nx::portTag(); }
    bool randomBytes(u8* out, usize size) override { return nx::randomBytes(nullptr, out, size); }
    const char* noAddressMessage() override
    {
        return "This console has no network address. Check its internet connection in System "
               "Settings.";
    }
    const char* noAccountMessage() override
    {
        return "This console has no account to play under. Make a user account in System "
               "Settings.";
    }
};

SwitchOnline gOnlinePlatform;

}  // namespace

play::OnlinePlatform& onlinePlatform()
{
    return gOnlinePlatform;
}

}  // namespace mc::nx
