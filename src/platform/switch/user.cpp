#include "platform/switch/user.hpp"

#include "core/util/sha512.hpp"
#include "platform/switch/log.hpp"

#include <switch.h>

#include <sys/stat.h>

#include <cstring>

namespace mc::nx {
namespace {

constexpr char kUsersDir[] = "sdmc:/alpha/users";

User gUser;
bool gAccountUp = false;
bool gSaveMounted = false;

std::string hex(const u8* bytes, usize count)
{
    static const char kDigits[] = "0123456789abcdef";
    std::string out;
    for (usize i = 0; i < count; ++i) {
        out.push_back(kDigits[bytes[i] >> 4]);
        out.push_back(kDigits[bytes[i] & 0xF]);
    }
    return out;
}

u64 ownProgramId()
{
    u64 id = 0;
    svcGetInfo(&id, InfoType_ProgramId, CUR_PROCESS_HANDLE, 0);
    return id;
}

}  // namespace

bool userInit()
{
    userShutdown();
    if (R_FAILED(accountInitialize(AccountServiceType_Application))) {
        logPrintf("user: no account service; playing as a guest");
        gUser = User{};
        gUser.valid = true;
        gUser.name = "Player";
        gUser.idHex = "00000000000000000000000000000000";
        return false;
    }
    gAccountUp = true;

    AccountUid uid = {};
    bool have = R_SUCCEEDED(accountGetPreselectedUser(&uid)) && accountUidIsValid(&uid);
    if (!have) {
        have = R_SUCCEEDED(accountTrySelectUserWithoutInteraction(&uid, false))
               && accountUidIsValid(&uid);
    }
    if (!have) {
        // Launched from the Homebrew Menu with more than one user on the console:
        // ask, with the system's own selector.
        PselUserSelectionSettings settings = {};
        have = R_SUCCEEDED(pselShowUserSelector(&uid, &settings)) && accountUidIsValid(&uid);
    }
    if (!have) {
        logPrintf("user: no account chosen; playing as a guest");
        gUser = User{};
        gUser.valid = true;
        gUser.name = "Player";
        gUser.idHex = "00000000000000000000000000000000";
        return false;
    }

    gUser = User{};
    gUser.valid = true;
    AccountProfile profile;
    AccountProfileBase base = {};
    if (R_SUCCEEDED(accountGetProfile(&profile, uid))) {
        if (R_SUCCEEDED(accountProfileGet(&profile, nullptr, &base))) {
            base.nickname[sizeof(base.nickname) - 1] = '\0';
            gUser.name = base.nickname;
        }
        accountProfileClose(&profile);
    }

    // The 16 bytes the online identity is made from: the local account id,
    // hashed under a domain string so it cannot be confused with any other use
    // of the same number, and so the raw id is never what leaves the console.
    util::Sha512 pool;
    const char kDomain[] = "AlphaSwitch switch user id v1";
    pool.update(reinterpret_cast<const u8*>(kDomain), sizeof(kDomain) - 1);
    pool.update(reinterpret_cast<const u8*>(uid.uid), sizeof(uid.uid));
    u8 digest[util::kSha512DigestSize];
    pool.finish(digest);
    std::memcpy(gUser.deviceId, digest, sizeof(gUser.deviceId));
    gUser.idHex = hex(gUser.deviceId, sizeof(gUser.deviceId));

    // This user's own save, if this binary is a title with one to mount.
    gSaveMounted = R_SUCCEEDED(fsdevMountSaveData("save", ownProgramId(), uid));
    logPrintf("user: %s (%s), %s", gUser.name.c_str(), gUser.idHex.c_str(),
              gSaveMounted ? "save data mounted" : "no save data; options on the SD card");
    if (!gSaveMounted) {
        ::mkdir(kUsersDir, 0777);
        ::mkdir((std::string(kUsersDir) + "/" + gUser.idHex).c_str(), 0777);
    }
    return true;
}

void userShutdown()
{
    if (gSaveMounted) {
        fsdevCommitDevice("save");
        fsdevUnmountDevice("save");
        gSaveMounted = false;
    }
    if (gAccountUp) {
        accountExit();
        gAccountUp = false;
    }
}

const User& currentUser()
{
    return gUser;
}

bool userSaveMounted()
{
    return gSaveMounted;
}

std::string userSettingsPath()
{
    if (gSaveMounted) {
        return "save:/settings.ini";
    }
    return std::string(kUsersDir) + "/" + gUser.idHex + "/settings.ini";
}

std::string userIdentityKeyPath()
{
    if (gSaveMounted) {
        return "save:/identity.key";
    }
    return std::string(kUsersDir) + "/" + gUser.idHex + "/identity.key";
}

void userCommit()
{
    if (gSaveMounted) {
        fsdevCommitDevice("save");
    }
}

}  // namespace mc::nx
