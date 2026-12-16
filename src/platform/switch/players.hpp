#pragma once

// **The people at this console**: which controller is whose
// (`play::PlayerSlots`), who each of them is, and their pictures.
//
// The first player is the account the game was started for, and stays that:
// the options, the save and the login are all theirs by the time there is a
// menu. Anybody else is a guest until an account is picked for their controller
// on the Controllers screen, and only then are that account's files opened.

#include "core/io/file_system.hpp"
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
    // Guests that can be picked by name.
    static constexpr int kGuests = 4;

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

    // Gives a controller to somebody, opening their files the first time.
    void choose(int pad, const play::UserRef& who);

    // Everything known about somebody who was picked. Null for nobody, and for
    // a guest, whose profile is `play::guestProfile`. The first player's has no
    // settings in it: theirs are the game's.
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

    io::FileSystem* fs_ = nullptr;
    play::PlayerSlots slots_;
    std::vector<std::unique_ptr<Known>> known_;
    std::vector<User> accounts_;
    int claimedPad_ = -1;  // see `activePad`
};

}  // namespace mc::nx
