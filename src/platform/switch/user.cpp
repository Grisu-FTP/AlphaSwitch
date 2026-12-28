#include "platform/switch/user.hpp"

#include "core/util/sha512.hpp"
#include "platform/switch/log.hpp"

#include <switch.h>

#include <sys/stat.h>

#include <cstdio>
#include <cstring>

namespace mc::nx {
namespace {

constexpr char kUsersDir[] = "sdmc:/alpha/users";

User gUser;
bool gAccountUp = false;
bool gSaveMounted = false;

// The saves of the accounts other players picked: `save1:/`, `save2:/`, ...
struct OtherSave {
    std::string idHex;
    std::string device;
};
std::vector<OtherSave> gOtherSaves;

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

std::string folderOf(const User& user)
{
    return std::string(kUsersDir) + "/" + user.idHex;
}

UserFiles filesIn(const std::string& where)
{
    return UserFiles{where + "/settings.ini", where + "/identity.key"};
}

AccountUid uidOf(const User& user)
{
    AccountUid uid = {};
    uid.uid[0] = user.uid[0];
    uid.uid[1] = user.uid[1];
    return uid;
}

// Copies one small file, never over one that is already there.
void importFile(const std::string& from, const std::string& to)
{
    struct stat st;
    if (::stat(to.c_str(), &st) == 0) {
        return;
    }
    std::FILE* in = std::fopen(from.c_str(), "rb");
    if (in == nullptr) {
        return;
    }
    std::FILE* out = std::fopen(to.c_str(), "wb");
    bool ok = out != nullptr;
    char buffer[512];
    usize got = 0;
    while (ok && (got = std::fread(buffer, 1, sizeof(buffer), in)) > 0) {
        ok = std::fwrite(buffer, 1, got, out) == got;
    }
    ok = ok && std::ferror(in) == 0;
    std::fclose(in);
    if (out != nullptr) {
        ok = std::fclose(out) == 0 && ok;
        if (!ok) {
            // Half a key is worse than none: it would be read as the key.
            std::remove(to.c_str());
        }
    }
    logPrintf("user: %s %s", ok ? "imported" : "could not import", from.c_str());
}

// Builds before 2026-12-11 mounted the host game's save when started by title
// override, and left the player's files in it. The key matters: the server has
// bound this identity to it. Read-only, because the save is another game's.
void importFromHostTitle(const AccountUid& uid, const UserFiles& files)
{
    struct stat st;
    if (::stat(files.settingsPath.c_str(), &st) == 0
        && ::stat(files.identityKeyPath.c_str(), &st) == 0) {
        return;
    }
    if (R_FAILED(fsdevMountSaveDataReadOnly("hostsave", ownProgramId(), uid))) {
        return;
    }
    importFile("hostsave:/settings.ini", files.settingsPath);
    importFile("hostsave:/identity.key", files.identityKeyPath);
    fsdevUnmountDevice("hostsave");
}

// Mounts a user's save of our own title at `device`, making it first if this is
// their first run. Only for an installed title: see `userInit`.
bool mountOwnSave(const char* device, const AccountUid& uid)
{
    const u64 program = ownProgramId();
    Result mounted = fsdevMountSaveData(device, program, uid);
    if (R_FAILED(mounted)) {
        // **The system does not make a user's save for the title; the title
        // does** (nn::fs::EnsureSaveData). Sizes come from the NACP's
        // `user_account_save_data_size`, and the owner is the title itself.
        FsSaveDataAttribute attribute = {};
        attribute.application_id = 0;  // the running title
        attribute.uid = uid;
        attribute.save_data_type = FsSaveDataType_Account;
        FsSaveDataCreationInfo info = {};
        info.save_data_size = 0x100000;
        info.journal_size = 0x80000;
        info.available_size = 0x4000;
        info.owner_id = program;
        info.save_data_space_id = FsSaveDataSpaceId_User;
        FsSaveDataMetaInfo meta = {};
        const Result created = fsCreateSaveDataFileSystem(&attribute, &info, &meta);
        logPrintf("user: mount 0x%x; create 0x%x", unsigned(mounted), unsigned(created));
        mounted = fsdevMountSaveData(device, program, uid);
        if (R_FAILED(mounted)) {
            logPrintf("user: mount after create 0x%x (program %016llx)", unsigned(mounted),
                      (unsigned long long)program);
        }
    }
    return R_SUCCEEDED(mounted);
}

// The folder on the card an NRO keeps a user's files in, ready to write to.
UserFiles openFolder(const User& user, bool installed)
{
    ::mkdir(kUsersDir, 0777);
    ::mkdir(folderOf(user).c_str(), 0777);
    const UserFiles files = filesIn(folderOf(user));
    if (!installed) {
        importFromHostTitle(uidOf(user), files);
    }
    return files;
}

User describe(const AccountUid& uid)
{
    User user;
    user.valid = true;
    user.uid[0] = uid.uid[0];
    user.uid[1] = uid.uid[1];
    AccountProfile profile;
    AccountProfileBase base = {};
    if (R_SUCCEEDED(accountGetProfile(&profile, uid))) {
        if (R_SUCCEEDED(accountProfileGet(&profile, nullptr, &base))) {
            base.nickname[sizeof(base.nickname) - 1] = '\0';
            user.name = base.nickname;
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
    std::memcpy(user.deviceId, digest, sizeof(user.deviceId));
    user.idHex = hex(user.deviceId, sizeof(user.deviceId));
    return user;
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
    const Result preselected = accountGetPreselectedUser(&uid);
    bool have = R_SUCCEEDED(preselected) && accountUidIsValid(&uid);
    // Which way the user was found says whether the system opened them for us
    // (launched from HOME, so the profile shows on the running title and the
    // play time is theirs) or an applet had to ask.
    logPrintf("user: preselected 0x%x (%s)", unsigned(preselected), have ? "used" : "none");
    if (!have) {
        // Only when there is nothing to choose between: with several users the
        // system's selector must be shown, or the first one plays as everyone.
        s32 users = 0;
        if (R_SUCCEEDED(accountGetUserCount(&users)) && users == 1) {
            have = R_SUCCEEDED(accountTrySelectUserWithoutInteraction(&uid, false))
                   && accountUidIsValid(&uid);
        }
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

    gUser = describe(uid);

    // **Only an installed title has a save of its own.** An NRO runs as whatever
    // title the Homebrew Menu was opened over, so under title override the mount
    // succeeds -- on that game's save, with different options and another key
    // per host game. `envIsNso` is false for every NRO, however it was started.
    const bool installed = envIsNso();
    gSaveMounted = installed && mountOwnSave("save", uid);
    logPrintf("user: %s (%s), %s as title %016llx, %s", gUser.name.c_str(), gUser.idHex.c_str(),
              installed ? "installed" : "NRO", (unsigned long long)ownProgramId(),
              gSaveMounted ? "save data mounted" : "options on the SD card");
    if (!gSaveMounted) {
        openFolder(gUser, installed);
    }
    return true;
}

void userShutdown()
{
    for (const OtherSave& save : gOtherSaves) {
        fsdevCommitDevice(save.device.c_str());
        fsdevUnmountDevice(save.device.c_str());
    }
    gOtherSaves.clear();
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
    return filesIn(folderOf(gUser)).settingsPath;
}

std::string userIdentityKeyPath()
{
    if (gSaveMounted) {
        return "save:/identity.key";
    }
    return filesIn(folderOf(gUser)).identityKeyPath;
}

std::string userProfilesPath()
{
    return (gSaveMounted ? std::string("save:") : folderOf(gUser)) + "/profiles.ini";
}

void listUsers(std::vector<User>* out)
{
    out->clear();
    AccountUid uids[ACC_USER_LIST_SIZE] = {};
    s32 total = 0;
    if (!gAccountUp || R_FAILED(accountListAllUsers(uids, ACC_USER_LIST_SIZE, &total))) {
        return;
    }
    for (s32 i = 0; i < total && i < ACC_USER_LIST_SIZE; ++i) {
        if (accountUidIsValid(&uids[i])) {
            out->push_back(describe(uids[i]));
        }
    }
}

bool openUserFiles(const User& user, UserFiles* out)
{
    if (user.idHex == gUser.idHex) {
        *out = UserFiles{userSettingsPath(), userIdentityKeyPath()};
        return true;
    }
    const AccountUid uid = uidOf(user);
    if (!accountUidIsValid(&uid)) {
        return false;
    }
    const bool installed = envIsNso();
    if (installed) {
        for (const OtherSave& save : gOtherSaves) {
            if (save.idHex == user.idHex) {
                *out = filesIn(save.device + ":");
                return true;
            }
        }
        const std::string device = "save" + std::to_string(gOtherSaves.size() + 1);
        if (mountOwnSave(device.c_str(), uid)) {
            gOtherSaves.push_back(OtherSave{user.idHex, device});
            *out = filesIn(device + ":");
            logPrintf("user: %s also plays, save data at %s:/", user.name.c_str(), device.c_str());
            return true;
        }
    }
    *out = openFolder(user, installed);
    logPrintf("user: %s also plays, options at %s", user.name.c_str(), out->settingsPath.c_str());
    return true;
}

bool userPictureJpeg(const User& user, std::vector<u8>* out)
{
    out->clear();
    const AccountUid uid = uidOf(user);
    AccountProfile profile;
    if (!gAccountUp || !accountUidIsValid(&uid) || R_FAILED(accountGetProfile(&profile, uid))) {
        return false;
    }
    u32 size = 0;
    // The system's own are about 30 KB; the bound is against a nonsense answer.
    bool ok = R_SUCCEEDED(accountProfileGetImageSize(&profile, &size)) && size > 0 && size <= 0x100000;
    if (ok) {
        out->resize(size);
        u32 got = 0;
        ok = R_SUCCEEDED(accountProfileLoadImage(&profile, out->data(), out->size(), &got));
        out->resize(ok && got < size ? got : size);
    }
    accountProfileClose(&profile);
    return ok;
}

namespace {
bool gTouched = false;  // main thread only, like every write to the saves
}

void userTouched()
{
    gTouched = true;
}

void userCommitTouched()
{
    if (gTouched) {
        userCommit();
    }
}

void userCommit()
{
    gTouched = false;
    for (const OtherSave& save : gOtherSaves) {
        fsdevCommitDevice(save.device.c_str());
    }
    if (gSaveMounted) {
        fsdevCommitDevice("save");
    }
}

}  // namespace mc::nx
