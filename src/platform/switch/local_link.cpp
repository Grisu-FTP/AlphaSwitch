// LDN and one UDP socket. See local_link.hpp.

#include "platform/switch/local_link.hpp"

#include "core/net/link.hpp"
#include "core/net/server_list.hpp"
#include "core/net/session.hpp"
#include "core/util/worker.hpp"
#include "platform/switch/log.hpp"
#include "platform/switch/network.hpp"
#include "version_config.hpp"

#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

#include <switch.h>

#include <atomic>
#include <cerrno>
#include <cstdio>
#include <cstring>

namespace mc::nx {

namespace {

// Tells this game's networks apart within a LocalCommunicationId; arbitrary.
constexpr u16 kSceneId = 0x3DA1;

// Where every console in a session listens. The network holds nobody else, so
// it only has to be a number both ends know.
constexpr u16 kPort = 49740;

// Not a secret: it keeps a build with another frame layout from connecting, so
// it changes with the link protocol. LDN wants 16 to 64 bytes.
constexpr char kPassphrase[] = "alphaswitch-local-2";
static_assert(sizeof(kPassphrase) - 1 >= 0x10 && sizeof(kPassphrase) - 1 <= 0x40,
              "LDN refuses a passphrase of any other length");

// 2203-0097: the LocalCommunicationId is not one the running title's NACP lists.
// switchbrew's Error codes page names it, and it is what hardware answered.
constexpr Result kWrongTitle = MAKERESULT(203, 97);

constexpr int kMaxNodes = 1 + net::link::kMaxGuests;
constexpr int kLdnNodes = 8;       // the size of LDN's own node array
constexpr int kMaxNetworks = 0x18; // the most one scan returns

// `LdnNodeLatestUpdate::state_change`: 1 arrived, 2 left, 3 left and arrived.
constexpr u8 kLeft = 2;

// How long a goodbye gets to leave the console before the network under it goes.
constexpr s64 kLingerNs = 50'000'000;

// "what (2203-0031)": the sentence, and the code in the form the console's own
// error screens use.
std::string radioError(const char* what, Result rc)
{
    char text[320];
    std::snprintf(text, sizeof(text), "%s (%04u-%04u)", what, 2000u + unsigned(R_MODULE(rc)),
                  unsigned(R_DESCRIPTION(rc)));
    return text;
}

// The title this process runs as: ours for an NSP, the one that was started
// instead for an NRO.
u64 runningTitle()
{
    u64 id = 0;
    svcGetInfo(&id, InfoType_ProgramId, CUR_PROCESS_HANDLE, 0);
    return id;
}

LdnSecurityConfig securityConfig()
{
    LdnSecurityConfig out = {};
    out.security_mode = LdnSecurityMode_Product;
    out.passphrase_size = sizeof(kPassphrase) - 1;
    std::memcpy(out.passphrase, kPassphrase, sizeof(kPassphrase) - 1);
    return out;
}

LdnUserConfig userConfig(const std::string& name)
{
    LdnUserConfig out = {};
    const std::string_view cut = net::clipUtf8(name, sizeof(out.user_name) - 1);
    std::memcpy(out.user_name, cut.data(), cut.size());
    return out;
}

}  // namespace

struct LocalLink::Radio {
    enum class Job { None, Search, Host, Join };

    State state = State::Off;
    std::string message;
    u32 overflows = 0;

    // ---- the worker. While `job` is not None everything below belongs to it,
    // and the main thread looks at nothing but `done`.
    Job job = Job::None;
    void* thread = nullptr;
    std::atomic<bool> done{false};
    bool ok = false;
    std::string error;

    bool ldnUp = false;
    bool stationOpen = false;
    bool accessPointOpen = false;
    bool eventOpen = false;
    Event event = {};
    int fd = -1;

    std::vector<LdnNetworkInfo> networks;       // beside `sessions`, index for index
    std::vector<net::LocalBeacon> sessions;
    net::LocalBeacon beacon;                    // what a host advertises
    std::string playerName;
    int joinIndex = -1;

    // **Who is at which address.** `node` is the number the session layer knows
    // a console by: the host is `kHostNode`, and a guest gets the next number
    // nobody has had yet each time it connects. LDN hands a departed console's
    // slot to the next arrival, and the session would take the newcomer for the
    // one it has not timed out yet.
    struct Peer {
        u32 address = 0;  // host byte order; 0 is an empty slot
        u16 node = 0;
    };
    Peer peers[kLdnNodes];
    u16 nextNode = net::link::kHostNode + 1;
    bool hosting = false;
    bool lost = false;  // LDN says this console is no longer on the network

    // ---- jobs, on the worker ------------------------------------------------

    static void entry(void* arg)
    {
        Radio* self = static_cast<Radio*>(arg);
        switch (self->job) {
        case Job::Search: self->ok = self->runSearch(); break;
        case Job::Host:   self->ok = self->runHost(); break;
        case Job::Join:   self->ok = self->runJoin(); break;
        case Job::None:   break;
        }
        self->done.store(true, std::memory_order_release);
    }

    bool fail(const char* what, const char* call, Result rc)
    {
        error = radioError(what, rc);
        logPrintf("local: %s failed: 0x%x", call, unsigned(rc));
        return false;
    }

    bool startLdn()
    {
        if (ldnUp) {
            return true;
        }
        // libnx asks for the NX protocol here on both consoles, which is the one
        // a Switch and a Switch 2 have in common.
        const Result rc = ldnInitialize(LdnServiceType_User);
        if (R_FAILED(rc)) {
            return fail("Local wireless could not start.", "ldnInitialize", rc);
        }
        ldnUp = true;
        return true;
    }

    bool runSearch()
    {
        if (!startLdn()) {
            return false;
        }
        if (!stationOpen) {
            const Result rc = ldnOpenStation();
            if (R_FAILED(rc)) {
                return fail("Local wireless could not start. Is airplane mode on?",
                            "ldnOpenStation", rc);
            }
            stationOpen = true;
        }
        // **By scene and not by LocalCommunicationId.** An NRO runs inside
        // another title and may have had to host under that title's ID; our own
        // beacon is what says whose network it is.
        LdnScanFilter filter = {};
        filter.network_id.intent_id.scene_id = kSceneId;
        filter.flags = LdnScanFilterFlag_SceneId;
        std::vector<LdnNetworkInfo> found(kMaxNetworks);
        s32 count = 0;
        const Result rc = ldnScan(0, &filter, found.data(), kMaxNetworks, &count);
        if (R_FAILED(rc)) {
            return fail("Could not search for sessions.", "ldnScan", rc);
        }
        for (int i = 0; i < count && i < kMaxNetworks; ++i) {
            const LdnNetworkInfo& info = found[usize(i)];
            net::LocalBeacon session;
            const usize size = info.advertise_data_size <= sizeof(info.advertise_data)
                                   ? info.advertise_data_size : 0;
            if (!net::decodeLocalBeacon(info.advertise_data, size, &session)
                || session.kind != net::LocalKind::Session) {
                continue;
            }
            if (session.worldName.empty()) {
                session.worldName = "a world";
            }
            if (session.hostName.empty()) {
                session.hostName = net::kFallbackUsername;
            }
            // The network's own count is the authority on how full it is.
            if (info.node_count != 0 && info.node_count_max > 0) {
                session.players = info.node_count;
                session.maxPlayers = u8(info.node_count_max);
            }
            networks.push_back(info);
            sessions.push_back(std::move(session));
        }
        logPrintf("local: %d networks, %d of them sessions", int(count), int(sessions.size()));
        return true;
    }

    bool runHost()
    {
        if (!startLdn()) {
            return false;
        }
        Result rc = ldnOpenAccessPoint();
        if (R_FAILED(rc)) {
            return fail("Local wireless could not start. Is airplane mode on?",
                        "ldnOpenAccessPoint", rc);
        }
        accessPointOpen = true;

        // Before the network, so that no scan ever sees it without a name.
        putBeacon();

        const LdnSecurityConfig security = securityConfig();
        const LdnUserConfig user = userConfig(beacon.hostName);
        LdnNetworkConfig config = {};
        config.intent_id.local_communication_id = s64(mcver::kLocalCommunicationId);
        config.intent_id.scene_id = kSceneId;
        config.node_count_max = s8(kMaxNodes);
        rc = ldnCreateNetwork(&security, &user, &config);
        if (R_FAILED(rc)) {
            // An NRO started over another title has that title's NACP, and LDN
            // only takes an ID out of it. -1 is "whatever is in there".
            logPrintf("local: ldnCreateNetwork under our own ID: 0x%x", unsigned(rc));
            config.intent_id.local_communication_id = -1;
            rc = ldnCreateNetwork(&security, &user, &config);
        }
        if (R_FAILED(rc)) {
            return fail("Could not open a local session.", "ldnCreateNetwork", rc);
        }
        logPrintf("local: network up as title %016llx, under %s", (unsigned long long)runningTitle(),
                  config.intent_id.local_communication_id == -1 ? "that title's own ID" : "ours");
        hosting = true;
        return openSocket();
    }

    bool runJoin()
    {
        const LdnSecurityConfig security = securityConfig();
        const LdnUserConfig user = userConfig(playerName);
        const LdnNetworkInfo& target = networks[usize(joinIndex)];
        const u64 hostTitle = u64(target.network_id.intent_id.local_communication_id);
        logPrintf("local: joining a network of title %016llx, running as %016llx",
                  (unsigned long long)hostTitle, (unsigned long long)runningTitle());
        const Result rc = ldnConnect(&security, &user, 0, 0, &target);
        if (rc == kWrongTitle) {
            // **Nothing here can talk LDN out of this.** The ID is in the frame a
            // station logs in with and in the key the network's own announcement
            // is encrypted under, so it cannot be swapped for one this title has.
            char what[256];
            std::snprintf(what, sizeof(what),
                          "The consoles run AlphaSwitch from different titles: the host from "
                          "%016llX, this one from %016llX. Start it from the same one on both.",
                          (unsigned long long)hostTitle, (unsigned long long)runningTitle());
            return fail(what, "ldnConnect", rc);
        }
        if (R_FAILED(rc)) {
            return fail("Could not reach that session. Move closer and try again.", "ldnConnect",
                        rc);
        }
        hosting = false;
        return openSocket();
    }

    // What both ends do once they are on a network.
    bool openSocket()
    {
        Result rc = ldnGetStateChangeEvent(&event);
        if (R_FAILED(rc)) {
            return fail("The local session could not be watched.", "ldnGetStateChangeEvent", rc);
        }
        eventOpen = true;
        LdnNetworkInfo info = {};
        rc = ldnGetNetworkInfo(&info);
        if (R_FAILED(rc)) {
            return fail("The local session has no addresses.", "ldnGetNetworkInfo", rc);
        }
        // The access point is the first node.
        peers[0].address = info.nodes[0].ip_addr.addr;
        peers[0].node = net::link::kHostNode;

        fd = ::socket(AF_INET, SOCK_DGRAM, 0);
        sockaddr_in local = {};
        local.sin_family = AF_INET;
        local.sin_addr.s_addr = htonl(INADDR_ANY);
        local.sin_port = htons(kPort);
        const int flags = fd >= 0 ? ::fcntl(fd, F_GETFL, 0) : -1;
        if (fd < 0 || flags < 0 || ::fcntl(fd, F_SETFL, flags | O_NONBLOCK) != 0
            || ::bind(fd, reinterpret_cast<const sockaddr*>(&local), sizeof(local)) != 0) {
            error = std::string("Could not open a network port: ") + std::strerror(errno);
            logPrintf("local: %s", error.c_str());
            return false;
        }
        // Room for a burst; asked for and not insisted on, as `UdpSocket` does.
        const int wanted = 64 * 1024;
        ::setsockopt(fd, SOL_SOCKET, SO_RCVBUF, &wanted, sizeof(wanted));
        logPrintf("local: %s, host at %08x", hosting ? "hosting" : "joined",
                  unsigned(peers[0].address));
        return true;
    }

    // ---- the main thread, or a job ------------------------------------------

    void putBeacon()
    {
        std::vector<u8> bytes;
        net::encodeLocalBeacon(beacon, &bytes);
        const Result rc = ldnSetAdvertiseData(bytes.data(), bytes.size());
        if (R_FAILED(rc)) {
            logPrintf("local: ldnSetAdvertiseData: 0x%x", unsigned(rc));
        }
    }

    void start(Job next)
    {
        job = next;
        ok = false;
        error.clear();
        message.clear();
        done.store(false, std::memory_order_relaxed);
        if (const WorkerSpawn spawn = workerSpawn()) {
            thread = spawn(&Radio::entry, this, WorkerRole::Net);
        }
        if (thread == nullptr) {
            entry(this);  // slow rather than broken
        }
    }

    // Waits for a running job, however long it has left.
    void joinThread()
    {
        if (thread != nullptr) {
            workerJoin()(thread);
            thread = nullptr;
        }
        job = Job::None;
    }

    void collect()
    {
        if (job == Job::None || !done.load(std::memory_order_acquire)) {
            return;
        }
        const Job finished = job;
        joinThread();
        if (ok) {
            state = finished == Job::Search ? State::Found : State::Up;
            if (state == State::Up) {
                // Whoever arrived before the event existed.
                refresh();
            }
            return;
        }
        const std::string why = error;
        shutDown();
        state = State::Failed;
        message = why;
    }

    // Reads what LDN has noticed: who came, who went, and whether this console
    // is still on the network itself.
    void refresh()
    {
        LdnState ldn = LdnState_None;
        const LdnState wanted = hosting ? LdnState_AccessPointCreated : LdnState_StationConnected;
        if (R_SUCCEEDED(ldnGetState(&ldn)) && ldn != wanted && !lost) {
            lost = true;
            LdnDisconnectReason reason = LdnDisconnectReason_None;
            ldnGetDisconnectReason(&reason);
            logPrintf("local: off the network, state %d, reason %d", int(ldn), int(reason));
        }
        if (!hosting || lost) {
            return;  // a guest talks to the host and to nobody else
        }
        LdnNetworkInfo info = {};
        LdnNodeLatestUpdate updates[kLdnNodes] = {};
        if (R_FAILED(ldnGetNetworkInfoAndHistory(&info, updates, kLdnNodes))) {
            return;
        }
        for (int i = 1; i < kLdnNodes; ++i) {
            Peer& peer = peers[i];
            const LdnNodeInfo& node = info.nodes[i];
            if (node.is_connected == 0) {
                peer = Peer{};
                continue;
            }
            // A slot that changed hands between two looks was never seen empty,
            // and its address is the slot's own; the history says it was left.
            if (peer.address != node.ip_addr.addr
                || (updates[i].state_change & kLeft) != 0) {
                peer.address = node.ip_addr.addr;
                peer.node = nextNode++;
                logPrintf("local: node %u at %08x", unsigned(peer.node), unsigned(peer.address));
            }
        }
    }

    u16 nodeAt(u32 address) const
    {
        for (const Peer& peer : peers) {
            if (peer.address != 0 && peer.address == address) {
                return peer.node;
            }
        }
        return 0;
    }

    void shutDown()
    {
        joinThread();
        if (fd >= 0) {
            ::close(fd);
            fd = -1;
        }
        if (eventOpen) {
            eventClose(&event);
            eventOpen = false;
        }
        if (accessPointOpen) {
            ldnCloseAccessPoint();  // takes the network with it
            accessPointOpen = false;
        }
        if (stationOpen) {
            ldnCloseStation();
            stationOpen = false;
        }
        if (ldnUp) {
            // The console goes back to its access point from here on.
            ldnExit();
            ldnUp = false;
        }
        for (Peer& peer : peers) {
            peer = Peer{};
        }
        nextNode = net::link::kHostNode + 1;
        hosting = false;
        lost = false;
        networks.clear();
        sessions.clear();
        state = State::Off;
        message.clear();
    }
};

LocalLink::LocalLink() : radio_(std::make_unique<Radio>()) {}

LocalLink::~LocalLink()
{
    leave();
}

void LocalLink::search()
{
    Radio& radio = *radio_;
    if (radio.job != Radio::Job::None || radio.state == State::Up) {
        return;
    }
    radio.networks.clear();
    radio.sessions.clear();
    radio.state = State::Searching;
    radio.start(Radio::Job::Search);
}

const std::vector<net::LocalBeacon>& LocalLink::sessions() const
{
    static const std::vector<net::LocalBeacon> kNone;
    return radio_->state == State::Found ? radio_->sessions : kNone;
}

void LocalLink::host(const std::string& worldName, const std::string& hostName)
{
    leave();
    Radio& radio = *radio_;
    // The socket service, which nothing has needed yet if the player has not
    // been online. Not a wait for an address: LDN brings its own.
    if (!startNetwork(&radio.message, 0)) {
        radio.state = State::Failed;
        return;
    }
    radio.beacon.kind = net::LocalKind::Session;
    radio.beacon.worldName = worldName;
    radio.beacon.hostName = hostName;
    radio.beacon.players = 1;
    radio.beacon.maxPlayers = u8(kMaxNodes);
    radio.state = State::Opening;
    radio.start(Radio::Job::Host);
}

void LocalLink::join(int index, const std::string& playerName)
{
    Radio& radio = *radio_;
    if (radio.state != State::Found || index < 0 || usize(index) >= radio.networks.size()) {
        return;
    }
    if (!startNetwork(&radio.message, 0)) {
        radio.state = State::Failed;
        return;
    }
    radio.joinIndex = index;
    radio.playerName = playerName;
    radio.state = State::Opening;
    radio.start(Radio::Job::Join);
}

LocalLink::State LocalLink::state() const
{
    return radio_->state;
}

const std::string& LocalLink::message() const
{
    return radio_->message;
}

void LocalLink::leave()
{
    if (radio_->state == State::Up) {
        // The session has just said goodbye on this link, and closing the
        // network in the same instant would take that off the air with it.
        svcSleepThread(kLingerNs);
    }
    radio_->shutDown();
}

bool LocalLink::active() const
{
    return radio_->state == State::Up;
}

void LocalLink::advertise(int players)
{
    Radio& radio = *radio_;
    if (radio.state != State::Up || !radio.hosting || radio.lost) {
        return;
    }
    radio.beacon.players = u8(1 + (players < 0 ? 0 : players));
    radio.putBeacon();
}

void LocalLink::service(u32 nowMs)
{
    (void)nowMs;
    Radio& radio = *radio_;
    radio.collect();
    if (radio.state == State::Up && R_SUCCEEDED(eventWait(&radio.event, 0))) {
        radio.refresh();
    }
}

u32 LocalLink::sendOverflows() const
{
    return radio_->overflows;
}

bool LocalLink::send(u16 node, const u8* data, usize size)
{
    Radio& radio = *radio_;
    if (radio.state != State::Up || radio.lost) {
        return false;
    }
    u32 address = 0;
    for (const Radio::Peer& peer : radio.peers) {
        if (peer.address != 0 && peer.node == node) {
            address = peer.address;
            break;
        }
    }
    if (address == 0) {
        return false;  // LDN has seen this one leave
    }
    sockaddr_in to = {};
    to.sin_family = AF_INET;
    to.sin_addr.s_addr = htonl(address);
    to.sin_port = htons(kPort);
    // **A frame the socket would not take is a lost frame**, not a broken link:
    // the link layer sends it again. Who is really gone comes from `refresh`.
    if (::sendto(radio.fd, data, size, 0, reinterpret_cast<const sockaddr*>(&to), sizeof(to)) < 0) {
        ++radio.overflows;
    }
    return true;
}

bool LocalLink::receive(u8* buffer, usize capacity, usize* size, u16* node)
{
    Radio& radio = *radio_;
    if (radio.state != State::Up) {
        return false;
    }
    for (;;) {
        sockaddr_in from = {};
        socklen_t length = sizeof(from);
        const ssize_t got = ::recvfrom(radio.fd, buffer, capacity, 0,
                                       reinterpret_cast<sockaddr*>(&from), &length);
        if (got <= 0) {
            return false;
        }
        // Somebody LDN has not told us about yet, or has already forgotten. The
        // frame is dropped; a newcomer's Hello is sent again until answered.
        const u16 at = radio.nodeAt(ntohl(from.sin_addr.s_addr));
        if (at != 0) {
            *size = usize(got);
            *node = at;
            return true;
        }
    }
}

}  // namespace mc::nx
