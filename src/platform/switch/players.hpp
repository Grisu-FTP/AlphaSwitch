#pragma once

// **The people at this console**: which controller is whose
// (`play::PlayerSlots`), who each of them is, and their pictures.
//
// The first player is the account the game was started for, and stays that:
// the options, the save and the login are all theirs by the time there is a
// menu. Anybody else is a guest -- one of the local profiles, which the first player
// keeps in Options -- until an account is picked for their controller, and only then
// are that account's files opened.

#include "core/io/file_system.hpp"
#include "core/play/local_profiles.hpp"
#include "core/play/player_profile.hpp"
#include "core/play/player_slots.hpp"
#include "platform/switch/profile_picture.hpp"
#include "platform/switch/user.hpp"

#include <memory>
#include <string>
#include <vector>

namespace mc::nx {

class Players {
public:
    // After `userInit`.
    void init(io::FileSystem& fs);
    // Lets the pictures go, while there is still a GPU to let them go from.
    void shutdown() { known_.clear(); }

    // Once a frame, after `inputPoll`: what is connected, and how many can play. Bit
    // `id` of `playing` is set for a controller somebody beside Player 1 is in a world
    // with: their presses are the game's, and never an answer to a Player 1 who has
    // none.
    void update(int playerCount, u32 playing = 0);

    // **+ and - together on any controller make it Player 1's**, for while the
    // Controllers screen is up. Joy-Cons touched on their way to the table are Player 1's
    // for it, and the screen would listen to nobody else. After `update`.
    void takeOverOnCombo();

    play::PlayerSlots& slots() { return slots_; }
    const play::PlayerSlots& slots() const { return slots_; }

    // **The controller the game listens to**, or -1: none, or one whose press
    // just made it Player 1's and that has not been let go of since.
    int activePad();

    // The console's accounts, as `refreshAccounts` last read them.
    void refreshAccounts() { listUsers(&accounts_); }
    const std::vector<User>& accounts() const { return accounts_; }
    static play::UserRef refOf(const User& user);

    // ---- The local profiles ----------------------------------------------------

    const play::LocalProfiles& profiles() const { return profiles_; }
    // What became of a change: `refusal` says why one was not `done`, and one that was
    // and is not `saved` is gone with the next start.
    struct ProfileChange {
        play::LocalProfiles::Refusal refusal = play::LocalProfiles::Refusal::None;
        bool done = false;
        bool saved = false;
    };
    ProfileChange addProfile(const std::string& name, int* number);
    ProfileChange renameProfile(int number, const std::string& name);
    // Not while somebody is in the world as them.
    ProfileChange removeProfile(int number);

    // Who the players beside the first are in the world as, every frame.
    void setInWorld(const play::UserRef* who, int count) { inWorld_.assign(who, who + count); }
    bool inWorld(const play::UserRef& who) const;
    // False for a profile that has been deleted.
    bool exists(const play::UserRef& who) const;

    // Gives a controller to somebody, opening their files the first time.
    void choose(int pad, const play::UserRef& who);

    // Everything known about somebody who was picked, until the profiles change. Null
    // for nobody. A guest's has the first player's identity (`isGuest` tells them
    // apart), and the first player's no settings in it: theirs are the game's.
    const play::PlayerProfile* profileOf(const play::UserRef& who) const;
    std::string nameOf(const play::UserRef& who) const;

    // Reads the pictures the Controllers screen is about to draw, for a GUI of
    // `scale` pixels a pixel. Cheap when it has them.
    void preparePictures(int scale);
    // Null when there is none.
    const ProfilePicture* pictureOf(const play::UserRef& who) const;

private:
    // An account somebody plays as, kept from the first time on.
    struct Known {
        User user;
        play::PlayerProfile profile;
        ProfilePicture picture;
        bool pictureTried = false;
    };
    Known* find(const play::UserRef& who) const;
    void applyProfiles();
    ProfileChange keepProfiles(play::LocalProfiles::Refusal refusal);

    io::FileSystem* fs_ = nullptr;
    play::PlayerSlots slots_;
    std::vector<std::unique_ptr<Known>> known_;
    std::vector<User> accounts_;
    play::LocalProfiles profiles_;
    std::vector<play::PlayerProfile> guests_;  // out of `profiles_`
    std::vector<play::UserRef> inWorld_;
    int claimedPad_ = -1;  // see `activePad`
};

}  // namespace mc::nx
