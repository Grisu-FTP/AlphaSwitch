// A session on the local radio. See local_link.hpp.

#include "platform/switch/local_link.hpp"

namespace mc::nx {

namespace {

constexpr LdnRadio::Use kUse = LdnRadio::Use::Session;

}  // namespace

LocalLink::~LocalLink()
{
    leave();
}

void LocalLink::search(net::LocalKind kind)
{
    wanted_ = kind;
    radio_.search(kUse);
}

const std::vector<net::LocalBeacon>& LocalLink::sessions() const
{
    static const std::vector<net::LocalBeacon> kNone;
    if (state() != State::Found) {
        return kNone;
    }
    if (serial_ != radio_.searchSerial()) {
        serial_ = radio_.searchSerial();
        sessions_.clear();
        at_.clear();
        const std::vector<net::LocalBeacon>& all = radio_.networks();
        for (usize i = 0; i < all.size(); ++i) {
            if (all[i].kind == wanted_) {
                sessions_.push_back(all[i]);
                at_.push_back(int(i));
            }
        }
    }
    return sessions_;
}

void LocalLink::host(const std::string& worldName, const std::string& hostName,
                     net::LocalKind kind)
{
    leave();
    radio_.setWorld(worldName);
    radio_.setPlayers(1);
    radio_.setOffering(kind == net::LocalKind::WorldOffer);
    radio_.host(kUse, hostName);
}

void LocalLink::join(int index, const std::string& playerName)
{
    if (index >= 0 && usize(index) < sessions().size()) {
        radio_.join(kUse, at_[usize(index)], playerName);
    }
}

LocalLink::State LocalLink::state() const
{
    return ours() ? radio_.state() : State::Off;
}

const std::string& LocalLink::message() const
{
    return radio_.message();
}

void LocalLink::leave()
{
    radio_.release(kUse);
}

bool LocalLink::active() const
{
    return state() == State::Up;
}

void LocalLink::advertise(int players)
{
    radio_.setPlayers(1 + (players < 0 ? 0 : players));
}

void LocalLink::service(u32 nowMs)
{
    (void)nowMs;
    radio_.service();
}

u32 LocalLink::sendOverflows() const
{
    return radio_.sendOverflows();
}

bool LocalLink::send(u16 node, const u8* data, usize size)
{
    return ours() && radio_.port(kUse).send(node, data, size);
}

bool LocalLink::receive(u8* buffer, usize capacity, usize* size, u16* node)
{
    return ours() && radio_.port(kUse).receive(buffer, capacity, size, node);
}

}  // namespace mc::nx
