// LDN and its UDP sockets. See ldn_radio.hpp.

#include "platform/switch/ldn_radio.hpp"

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

// Where every console listens, by `LdnRadio::Use` and then the screens. The
// network holds nobody else, so they only have to be numbers both ends know.
constexpr u16 kPortNumbers[LdnRadio::kPorts] = {49740, 49741, 49742};

// Not a secret: it keeps a build with another frame layout from connecting, so
// it changes with the link protocol. LDN wants 16 to 64 bytes.
constexpr char kPassphrase[] = "alphaswitch-local-2";
static_assert(sizeof(kPassphrase) - 1 >= 0x10 && sizeof(kPassphrase) - 1 <= 0x40,
              "LDN refuses a passphrase of any other length");

// 2203-0097: the LocalCommunicationId is not one the running title's NACP lists.
// switchbrew's Error codes page names it, and it is what hardware answered.
constexpr Result kWrongTitle = MAKERESULT(203, 97);

// **As many as LDN takes**, which is a host, its three guests and four
// gamepads. Who may be what is each use's own business, above this.
constexpr int kLdnNodes = 8;
constexpr int kMaxPlayers = 1 + net::link::kMaxGuests;
// What the console is sure to allow beside a local network (seen on hardware).
constexpr int kControllersBesideRadio = 2;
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

// **How many wireless controllers are on**, as the console counts them: a pair of
// Joy-Cons is two, and those on its rails are none. One on a cable is counted too,
// which a "may" in the sentence below allows for.
int wirelessControllers()
{
    int count = 0;
    for (int id = HidNpadIdType_No1; id <= HidNpadIdType_No8; ++id) {
        const u32 style = hidGetNpadStyleSet(HidNpadIdType(id));
        count += (style & HidNpadStyleTag_NpadJoyDual) != 0 ? 2 : style != 0 ? 1 : 0;
    }
    return count;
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

struct LdnRadio::Impl {
    enum class Job { None, Search, Host, Join };

    State state = State::Off;
    std::string message;
    u32 overflows = 0;
    u8 uses = 0;  // a bit for each `Use`
    u32 serial = 0;

    // What the beacon is made of.
    std::string worldName;
    std::string hostName;
    int players = 0;
    bool pairing = false;
    bool offering = false;
    bool beaconDirty = false;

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
    int fds[kPorts] = {-1, -1, -1};

    std::vector<LdnNetworkInfo> networks;  // beside `beacons`, index for index
    std::vector<net::LocalBeacon> beacons;
    net::LocalBeacon firstBeacon;          // what a new network starts with
    std::string playerName;
    int joinIndex = -1;
    // The network last joined, kept past its end: how it is known again.
    LdnSessionId lastSession = {};
    bool hasLast = false;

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
        Impl* self = static_cast<Impl*>(arg);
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
        const int controllers = wirelessControllers();
        if (controllers > kControllersBesideRadio && rc != kWrongTitle) {
            // Bluetooth and the local network share the antenna.
            error += " Too many wireless controllers may be on: leave two, and a pair of "
                     "Joy-Cons is two.";
        }
        logPrintf("local: %s failed: 0x%x, with %d wireless controllers", call, unsigned(rc),
                  controllers);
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
        // **More than two controllers beside the network.** LDN picks the mode Bluetooth
        // runs in from this, and only before anything is opened. Both ends ask: each has
        // its own controllers. Without it (before 5.0.0) the network still works.
        const Result free =
            ldnSetWirelessControllerRestriction(LdnWirelessControllerRestriction_Disabled);
        logPrintf("local: wireless controller restriction off: 0x%x, %d controllers on",
                  unsigned(free), wirelessControllers());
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
            return fail("Could not search for other consoles.", "ldnScan", rc);
        }
        for (int i = 0; i < count && i < kMaxNetworks; ++i) {
            const LdnNetworkInfo& info = found[usize(i)];
            net::LocalBeacon session;
            const usize size = info.advertise_data_size <= sizeof(info.advertise_data)
                                   ? info.advertise_data_size : 0;
            if (!net::decodeLocalBeacon(info.advertise_data, size, &session)) {
                continue;
            }
            if (session.worldName.empty()) {
                session.worldName = "a world";
            }
            if (session.hostName.empty()) {
                session.hostName = net::kFallbackUsername;
            }
            // **Who plays is the beacon's to say**, not LDN's node count, which
            // has the gamepads in it.
            networks.push_back(info);
            beacons.push_back(std::move(session));
        }
        logPrintf("local: %d networks, %d of them ours", int(count), int(beacons.size()));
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
        putBeacon(firstBeacon);

        const LdnSecurityConfig security = securityConfig();
        const LdnUserConfig user = userConfig(firstBeacon.hostName);
        LdnNetworkConfig config = {};
        config.intent_id.local_communication_id = s64(mcver::kLocalCommunicationId);
        config.intent_id.scene_id = kSceneId;
        config.node_count_max = s8(kLdnNodes);
        rc = ldnCreateNetwork(&security, &user, &config);
        if (R_FAILED(rc)) {
            // An NRO started over another title has that title's NACP, and LDN
            // only takes an ID out of it. -1 is "whatever is in there".
            logPrintf("local: ldnCreateNetwork under our own ID: 0x%x", unsigned(rc));
            config.intent_id.local_communication_id = -1;
            rc = ldnCreateNetwork(&security, &user, &config);
        }
        if (R_FAILED(rc)) {
            return fail("Could not open a local network.", "ldnCreateNetwork", rc);
        }
        logPrintf("local: network up as title %016llx, under %s", (unsigned long long)runningTitle(),
                  config.intent_id.local_communication_id == -1 ? "that title's own ID" : "ours");
        hosting = true;
        return openSockets();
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
            return fail("Could not reach that console. Move closer and try again.", "ldnConnect",
                        rc);
        }
        hosting = false;
        lastSession = target.network_id.session_id;
        hasLast = true;
        return openSockets();
    }

    // What both ends do once they are on a network.
    bool openSockets()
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

        for (int port = 0; port < kPorts; ++port) {
            if (!openSocket(&fds[port], kPortNumbers[port])) {
                return false;
            }
        }
        logPrintf("local: %s, host at %08x", hosting ? "hosting" : "joined",
                  unsigned(peers[0].address));
        return true;
    }

    bool openSocket(int* out, u16 port)
    {
        const int fd = ::socket(AF_INET, SOCK_DGRAM, 0);
        *out = fd;
        sockaddr_in local = {};
        local.sin_family = AF_INET;
        local.sin_addr.s_addr = htonl(INADDR_ANY);
        local.sin_port = htons(port);
        const int flags = fd >= 0 ? ::fcntl(fd, F_GETFL, 0) : -1;
        if (fd < 0 || flags < 0 || ::fcntl(fd, F_SETFL, flags | O_NONBLOCK) != 0
            || ::bind(fd, reinterpret_cast<const sockaddr*>(&local), sizeof(local)) != 0) {
            error = std::string("Could not open a network port: ") + std::strerror(errno);
            logPrintf("local: %s", error.c_str());
            return false;
        }
        // Room for a burst; asked for and not insisted on, as `UdpSocket` does.
        // A world on its way to a gamepad is one, and leaves from here too.
        const int in = 128 * 1024, away = 64 * 1024;
        ::setsockopt(fd, SOL_SOCKET, SO_RCVBUF, &in, sizeof(in));
        ::setsockopt(fd, SOL_SOCKET, SO_SNDBUF, &away, sizeof(away));
        return true;
    }

    // ---- the main thread, or a job ------------------------------------------

    net::LocalBeacon composeBeacon() const
    {
        net::LocalBeacon beacon;
        const bool world = uses >> int(Use::Session) & 1;
        beacon.kind = !world     ? net::LocalKind::Pairing
                      : offering ? net::LocalKind::WorldOffer
                                 : net::LocalKind::Session;
        beacon.worldName = world ? worldName : std::string();
        beacon.hostName = hostName;
        beacon.players = u8(world ? players : 1);
        // A copy goes to one console at a time.
        beacon.maxPlayers = u8(world && offering ? 2 : kMaxPlayers);
        beacon.pairing = pairing;
        return beacon;
    }

    void putBeacon(const net::LocalBeacon& beacon)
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
            thread = spawn(&Impl::entry, this, WorkerRole::Net);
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

    // Puts the beacon up again where it says something else now. Not while a job
    // runs: the network is the worker's until then.
    void refreshBeacon()
    {
        if (beaconDirty && job == Job::None && state == State::Up) {
            beaconDirty = false;
            if (hosting && !lost) {
                putBeacon(composeBeacon());
            }
        }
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
            ++serial;
            if (state == State::Up) {
                // Whoever arrived before the event existed.
                refresh();
            }
            return;
        }
        const std::string why = error;
        const u8 still = uses;  // who is waiting to hear why
        shutDown();
        uses = still;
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

    u32 addressOf(u16 node) const
    {
        for (const Peer& peer : peers) {
            if (peer.address != 0 && peer.node == node) {
                return peer.address;
            }
        }
        return 0;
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
        for (int& fd : fds) {
            if (fd >= 0) {
                ::close(fd);
                fd = -1;
            }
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
        uses = 0;
        pairing = false;
        offering = false;
        players = 0;
        worldName.clear();
        networks.clear();
        beacons.clear();
        state = State::Off;
        message.clear();
    }

    // One use's frames.
    struct Port : net::link::Datagrams {
        Impl* radio = nullptr;
        int index = 0;  // into `fds` and `kPortNumbers`

        bool send(u16 node, const u8* data, usize size) override;
        bool receive(u8* buffer, usize capacity, usize* size, u16* node) override;
    };
    Port ports[kPorts];
};

namespace {

bool sendDatagram(int fd, u16 port, u32 address, const u8* data, usize size)
{
    sockaddr_in to = {};
    to.sin_family = AF_INET;
    to.sin_addr.s_addr = htonl(address);
    to.sin_port = htons(port);
    return ::sendto(fd, data, size, 0, reinterpret_cast<const sockaddr*>(&to), sizeof(to)) >= 0;
}

}  // namespace

bool LdnRadio::Impl::Port::send(u16 node, const u8* data, usize size)
{
    if (radio->state != State::Up || radio->lost) {
        return false;
    }
    const u32 address = radio->addressOf(node);
    if (address == 0) {
        return false;  // LDN has seen this one leave
    }
    // **A frame the socket would not take is a lost frame**, not a broken link:
    // the link layer sends it again. Who is really gone comes from `refresh`.
    if (!sendDatagram(radio->fds[index], kPortNumbers[index], address, data, size)) {
        ++radio->overflows;
    }
    return true;
}

bool LdnRadio::Impl::Port::receive(u8* buffer, usize capacity, usize* size, u16* node)
{
    if (radio->state != State::Up) {
        return false;
    }
    for (;;) {
        sockaddr_in from = {};
        socklen_t length = sizeof(from);
        const ssize_t got = ::recvfrom(radio->fds[index], buffer, capacity, 0,
                                       reinterpret_cast<sockaddr*>(&from), &length);
        if (got <= 0) {
            return false;
        }
        // Somebody LDN has not told us about yet, or has already forgotten. The
        // frame is dropped; a newcomer's Hello is sent again until answered.
        const u16 at = radio->nodeAt(ntohl(from.sin_addr.s_addr));
        if (at != 0) {
            *size = usize(got);
            *node = at;
            return true;
        }
    }
}

LdnRadio::LdnRadio() : impl_(std::make_unique<Impl>())
{
    for (int i = 0; i < kPorts; ++i) {
        impl_->ports[i].radio = impl_.get();
        impl_->ports[i].index = i;
    }
}

LdnRadio::~LdnRadio()
{
    impl_->shutDown();
}

void LdnRadio::search(Use use)
{
    Impl& radio = *impl_;
    if (radio.job != Impl::Job::None || radio.state == State::Up) {
        return;
    }
    radio.uses = u8(radio.uses | 1u << int(use));
    radio.networks.clear();
    radio.beacons.clear();
    radio.state = State::Searching;
    radio.start(Impl::Job::Search);
}

const std::vector<net::LocalBeacon>& LdnRadio::networks() const
{
    static const std::vector<net::LocalBeacon> kNone;
    return impl_->state == State::Found ? impl_->beacons : kNone;
}

u32 LdnRadio::searchSerial() const
{
    return impl_->serial;
}

bool LdnRadio::lastJoined(int network) const
{
    const Impl& radio = *impl_;
    return radio.state == State::Found && radio.hasLast && network >= 0
           && usize(network) < radio.networks.size()
           && std::memcmp(&radio.networks[usize(network)].network_id.session_id,
                          &radio.lastSession, sizeof(radio.lastSession)) == 0;
}

void LdnRadio::host(Use use, const std::string& hostName)
{
    Impl& radio = *impl_;
    const u8 bit = u8(1u << int(use));
    const bool ours = (radio.state == State::Up && radio.hosting && !radio.lost)
                      || (radio.state == State::Opening && radio.job == Impl::Job::Host);
    if (ours) {
        // It is there already, or about to be.
        if (radio.state == State::Up && (radio.uses & bit) == 0) {
            // Whatever came in while nobody read this port was for nobody.
            u8 nothing[16];
            while (::recvfrom(radio.fds[int(use)], nothing, sizeof(nothing), 0, nullptr, nullptr)
                   >= 0) {
            }
        }
        radio.uses = u8(radio.uses | bit);
        radio.beaconDirty = true;
        return;
    }
    const std::string world = radio.worldName;
    const int players = radio.players;
    const bool pairing = radio.pairing;
    const bool offering = radio.offering;
    radio.shutDown();
    radio.uses = bit;
    radio.worldName = world;
    radio.players = players;
    radio.pairing = pairing;
    radio.offering = offering;
    radio.hostName = hostName;
    // The socket service, which nothing has needed yet if the player has not
    // been online. Not a wait for an address: LDN brings its own.
    if (!startNetwork(&radio.message, 0)) {
        radio.state = State::Failed;
        return;
    }
    radio.firstBeacon = radio.composeBeacon();
    radio.beaconDirty = true;  // it may have changed by the time the job is done
    radio.state = State::Opening;
    radio.start(Impl::Job::Host);
}

void LdnRadio::join(Use use, int network, const std::string& name)
{
    Impl& radio = *impl_;
    if (radio.state != State::Found || network < 0 || usize(network) >= radio.networks.size()) {
        return;
    }
    radio.uses = u8(radio.uses | 1u << int(use));
    if (!startNetwork(&radio.message, 0)) {
        radio.state = State::Failed;
        return;
    }
    radio.joinIndex = network;
    radio.playerName = name;
    radio.state = State::Opening;
    radio.start(Impl::Job::Join);
}

void LdnRadio::release(Use use)
{
    Impl& radio = *impl_;
    if (!usedBy(use)) {
        return;
    }
    radio.uses = u8(radio.uses & ~(1u << int(use)));
    if (radio.uses != 0) {
        radio.beaconDirty = true;
        return;
    }
    if (radio.state == State::Up) {
        // Whoever it was has just said goodbye, and closing the network in the
        // same instant would take that off the air with it.
        svcSleepThread(kLingerNs);
    }
    radio.shutDown();
    logPrintf("local: radio off");
}

bool LdnRadio::usedBy(Use use) const
{
    return (impl_->uses >> int(use) & 1) != 0;
}

LdnRadio::State LdnRadio::state() const
{
    return impl_->state;
}

const std::string& LdnRadio::message() const
{
    return impl_->message;
}

bool LdnRadio::hosting() const
{
    return impl_->state == State::Up && impl_->hosting;
}

bool LdnRadio::lost() const
{
    return impl_->state == State::Up && impl_->lost;
}

void LdnRadio::setWorld(const std::string& name)
{
    impl_->worldName = name;
    impl_->beaconDirty = true;
}

void LdnRadio::setPlayers(int players)
{
    if (impl_->players != players) {
        impl_->players = players;
        impl_->beaconDirty = true;
    }
}

void LdnRadio::setPairing(bool open)
{
    if (impl_->pairing != open) {
        impl_->pairing = open;
        impl_->beaconDirty = true;
    }
}

void LdnRadio::setOffering(bool offering)
{
    if (impl_->offering != offering) {
        impl_->offering = offering;
        impl_->beaconDirty = true;
    }
}

void LdnRadio::service()
{
    Impl& radio = *impl_;
    radio.collect();
    if (radio.state == State::Up && R_SUCCEEDED(eventWait(&radio.event, 0))) {
        radio.refresh();
    }
    radio.refreshBeacon();
}

net::link::Datagrams& LdnRadio::port(Use use)
{
    return impl_->ports[int(use)];
}

net::link::Datagrams& LdnRadio::screenPort()
{
    return impl_->ports[kScreenPort];
}

u32 LdnRadio::sendOverflows() const
{
    return impl_->overflows;
}

}  // namespace mc::nx
