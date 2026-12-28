#pragma once

// Who is playing: the Switch account this run belongs to, and the save data that
// account owns.
//
// **A Switch identity is a user, not a console** -- the system's own grain. A
// title launched from the home menu is handed the user who launched it
// (`accountGetPreselectedUser`); one launched from the Homebrew Menu is not, and
// asks with the system's user selector instead. Either way the rest of the game
// sees one `User`.
//
// **Each player's options live in that player's own save data.** When the
// binary is installed as a title (the .nsp), `fsdevMountSaveData` mounts the
// per-user save its NACP asked for at `save:/`, and `settings.ini` and the
// identity key go there -- so two people sharing a console have their own
// render distance, controls and online identity, and neither can read the
// other's. An NRO has no save of its own -- under title override it runs as the
// host game, and the save it could mount is that game's -- so the same files
// live under `sdmc:/alpha/users/<id>/` instead, whatever it was started over.
// Worlds, texture packs and skins are not per-user: they are shared, big, and
// the SD card's.

#include "core/util/types.hpp"

#include <string>
#include <vector>

namespace mc::nx {

struct User {
    bool valid = false;
    std::string name;   // the account's nickname, UTF-8
    std::string idHex;  // 32 hex characters naming the local account
    // The 16 bytes the online identity is made from. See `identityName`.
    u8 deviceId[16] = {};
    u64 uid[2] = {};  // the AccountUid itself; never leaves the console
};

// Selects the user and mounts their save. Safe to call once, early; false when
// there is no account service at all, which leaves a valid-but-nameless guest so
// the game still runs.
bool userInit();
void userShutdown();

const User& currentUser();

// True when the user's own save data is mounted at `save:/`.
bool userSaveMounted();

// Where this user's `settings.ini` lives.
std::string userSettingsPath();
// Where this user's online identity key lives.
std::string userIdentityKeyPath();
// Where the profiles they made for the players beside them live.
std::string userProfilesPath();

// **The console's accounts**, for giving one to a player beside the first.
void listUsers(std::vector<User>* out);

// Where another account keeps the files the two calls above name for the first
// player's. An installed title mounts that account's own save to get at them, on
// first asking, and keeps it mounted until exit; so this is for an account that
// somebody picked, never for all of them. False when there is nowhere.
struct UserFiles {
    std::string settingsPath;
    std::string identityKeyPath;
};
bool openUserFiles(const User& user, UserFiles* out);

// The account's picture, as the JPEG the system keeps. False when it has none.
bool userPictureJpeg(const User& user, std::vector<u8>* out);

// Makes what has been written to the saves durable. A no-op when none is
// mounted. Must follow any write to `save:/`; the system does not do it at exit.
void userCommit();
// For a write whose caller does not commit at once: `userCommitTouched`, called every half
// minute, then does, and does nothing when no such write was made.
void userTouched();
void userCommitTouched();

}  // namespace mc::nx
