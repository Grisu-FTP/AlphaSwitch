#include "platform/switch/players.hpp"

#include "platform/switch/input.hpp"
#include "platform/switch/log.hpp"
#include "platform/switch/network.hpp"

#include <algorithm>

namespace mc::nx {

play::UserRef Players::refOf(const User& user)
{
    return play::UserRef::fromAccount(user.deviceId);
}

void Players::init(io::FileSystem& fs)
{
    fs_ = &fs;
    auto first = std::make_unique<Known>();
    first->user = currentUser();
    first->profile.user = refOf(first->user);
    first->profile.name = first->user.name.empty() ? std::string("Player 1") : first->user.name;
    first->profile.identity = identityName();
    first->profile.identityKeyPath = userIdentityKeyPath();
    slots_.setPrimaryUser(first->profile.user);
    known_.push_back(std::move(first));
    const bool kept = profiles_.load(fs, userProfilesPath());
    logPrintf("players: %d local profiles (%s)", int(profiles_.list().size()),
              kept ? "kept" : "the first ones");
    applyProfiles();
}

void Players::applyProfiles()
{
    guests_.clear();
    std::vector<play::UserRef> refs;
    for (const play::LocalProfile& profile : profiles_.list()) {
        guests_.push_back(
            play::guestProfile(profile.number, profile.name, known_.front()->profile));
        refs.push_back(guests_.back().user);
    }
    slots_.setGuests(refs);
}

Players::ProfileChange Players::keepProfiles(play::LocalProfiles::Refusal refusal)
{
    ProfileChange change;
    change.refusal = refusal;
    change.done = refusal == play::LocalProfiles::Refusal::None;
    if (change.done) {
        applyProfiles();
        change.saved = profiles_.save(*fs_, userProfilesPath());
        userCommit();
        if (!change.saved) {
            logPrintf("players: the profiles could not be written");
        }
    }
    return change;
}

Players::ProfileChange Players::addProfile(const std::string& name, int* number)
{
    return keepProfiles(profiles_.add(name, number));
}

Players::ProfileChange Players::renameProfile(int number, const std::string& name)
{
    return keepProfiles(profiles_.rename(number, name));
}

Players::ProfileChange Players::removeProfile(int number)
{
    if (inWorld(play::UserRef::guest(number)) || !profiles_.remove(number)) {
        return ProfileChange{};
    }
    return keepProfiles(play::LocalProfiles::Refusal::None);
}

bool Players::inWorld(const play::UserRef& who) const
{
    return std::find(inWorld_.begin(), inWorld_.end(), who) != inWorld_.end();
}

bool Players::exists(const play::UserRef& who) const
{
    return !who.isGuest() || profiles_.find(who.number) != nullptr;
}

void Players::update(int playerCount, u32 playing)
{
    slots_.setPlayerCount(playerCount);
    play::PadInfo pads[kPadCount];
    const int count = inputPads(pads);
    if (slots_.sync(pads, count)) {
        logPrintf("players: %d pads, player 1 on %d", count, slots_.padFor(0));
    }
    for (int i = 0; i < count; ++i) {
        const int id = pads[i].id;
        if ((playing >> id & 1u) == 0 && inputPressed(id) && slots_.pressed(id)) {
            logPrintf("players: pad %d is player 1 now", id);
            claimedPad_ = id;
        }
    }
    if (claimedPad_ >= 0 && !inputHeld(claimedPad_)) {
        claimedPad_ = -1;
    }
}

void Players::takeOverOnCombo()
{
    for (int id = 0; id < kPadCount; ++id) {
        if (inputCombo(id, PAD_BUTTON_PLUS | PAD_BUTTON_MINUS) && slots_.takeOver(id)) {
            logPrintf("players: pad %d took player 1 over", id);
            claimedPad_ = id;  // the press is spent
            return;
        }
    }
}

int Players::activePad()
{
    const int pad = slots_.menuPad();
    return pad == claimedPad_ ? -1 : pad;
}

Players::Known* Players::find(const play::UserRef& who) const
{
    for (const std::unique_ptr<Known>& known : known_) {
        if (known->profile.user == who) {
            return known.get();
        }
    }
    return nullptr;
}

void Players::choose(int pad, const play::UserRef& who)
{
    if (who.kind == play::UserRef::Kind::Account && find(who) == nullptr) {
        for (const User& user : accounts_) {
            if (refOf(user) != who) {
                continue;
            }
            auto known = std::make_unique<Known>();
            known->user = user;
            known->profile.user = who;
            known->profile.name = user.name;
            UserFiles files;
            if (openUserFiles(user, &files)) {
                known->profile.identity = identityNameOf(user);
                known->profile.identityKeyPath = files.identityKeyPath;
                if (!play::loadPlayerSettings(*fs_, files.settingsPath, &known->profile)) {
                    logPrintf("players: no options yet for %s, using defaults", user.name.c_str());
                }
            }
            known_.push_back(std::move(known));
            break;
        }
    }
    slots_.chooseUser(pad, who);
}

const play::PlayerProfile* Players::profileOf(const play::UserRef& who) const
{
    for (const play::PlayerProfile& guest : guests_) {
        if (guest.user == who) {
            return &guest;
        }
    }
    const Known* known = find(who);
    return known != nullptr ? &known->profile : nullptr;
}

std::string Players::nameOf(const play::UserRef& who) const
{
    const play::PlayerProfile* profile = profileOf(who);
    return profile != nullptr ? profile->name : std::string();
}

void Players::preparePictures(int scale)
{
    for (const std::unique_ptr<Known>& known : known_) {
        if (!known->pictureTried) {
            known->pictureTried = true;
            std::vector<u8> jpeg;
            if (userPictureJpeg(known->user, &jpeg)) {
                known->picture.decode(jpeg);
            }
        }
        known->picture.prepare(scale);
    }
}

const ProfilePicture* Players::pictureOf(const play::UserRef& who) const
{
    const Known* known = find(who);
    return known != nullptr && known->picture.valid() ? &known->picture : nullptr;
}

}  // namespace mc::nx
