// The Local Profiles screens, off Options: the names there are for the players beside
// the first in a split screen, one of them, and the question before it is deleted.
//
// The list and its rules are core's (core/play/local_profiles.hpp); `Players` keeps it
// and writes it. A profile somebody is in the world as cannot be deleted from under
// them. A new name is theirs from the next time they join.

#include "platform/switch/menu.hpp"
#include "platform/switch/menu_palette.hpp"

namespace mc::nx {

namespace {

// Row ids, clear of menu.cpp's and of menu_controllers.cpp's.
enum : int {
    kLpAdd = 1950,
    kLpBack,
    kLpName,
    kLpDelete,
    kLpEditBack,
    kLpYes,
    kLpNo,
    kLpFirst = 1960,  // ..., `LocalProfiles::kMax` of them, in the list's order
};

const char* refusalText(play::LocalProfiles::Refusal refusal)
{
    switch (refusal) {
    case play::LocalProfiles::Refusal::Empty:
        return "A profile needs a name.";
    case play::LocalProfiles::Refusal::Taken:
        return "There is a profile with that name.";
    case play::LocalProfiles::Refusal::Full:
        return "There is no room for another profile.";
    case play::LocalProfiles::Refusal::Unknown:
        return "That profile is gone.";
    case play::LocalProfiles::Refusal::None:
        break;
    }
    return "";
}

constexpr char kNotSaved[] = "The profiles could not be written.";

}  // namespace

std::string Menu::profileName() const
{
    const play::LocalProfile* profile = players_->profiles().find(editingProfile_);
    return profile != nullptr ? profile->name : std::string();
}

void Menu::profileRows(Screen screen, std::vector<Row>* out) const
{
    const auto button = [&](int id, const std::string& name, bool enabled, u8 group) {
        out->push_back(Row{id, name, std::string(), enabled, group, false});
    };
    const play::LocalProfiles& profiles = players_->profiles();
    switch (screen) {
    case Screen::LocalProfiles:
        button(kLpAdd, "+ Add Profile", !profiles.full(), 0);
        for (usize i = 0; i < profiles.list().size(); ++i) {
            button(kLpFirst + int(i), profiles.list()[i].name, true, 1);
        }
        button(kLpBack, "Back", true, 2);
        break;
    case Screen::EditProfile: {
        out->push_back(Row{kLpName, "Name", profileName(), true, 0, false});
        const bool playing = players_->inWorld(play::UserRef::guest(editingProfile_));
        out->push_back(Row{kLpDelete, "Delete Profile...",
                           playing ? std::string("playing now") : std::string(), !playing, 1,
                           playing});
        button(kLpEditBack, "Back", true, 2);
        break;
    }
    case Screen::DeleteProfile:
        button(kLpYes, "Delete", true, 0);
        button(kLpNo, "Cancel", true, 0);
        break;
    default:
        break;
    }
}

MenuResult Menu::activateProfile(int id)
{
    const std::vector<play::LocalProfile>& list = players_->profiles().list();
    switch (id) {
    case kLpAdd:
        editingProfile_ = 0;
        message_.clear();
        edit_ = Edit::ProfileName;
        return MenuResult::EditText;
    case kLpName:
        message_.clear();
        edit_ = Edit::ProfileName;
        return MenuResult::EditText;
    case kLpDelete:
        open(Screen::DeleteProfile);
        return MenuResult::None;
    case kLpYes: {
        // Somebody may have joined as them while the question was up.
        const Players::ProfileChange change = players_->removeProfile(editingProfile_);
        open(Screen::LocalProfiles);
        if (!change.done) {
            message_ = "Somebody is playing as that profile.";
        } else if (!change.saved) {
            message_ = kNotSaved;
        }
        return MenuResult::None;
    }
    case kLpBack:
    case kLpNo:
    case kLpEditBack:
        backFromProfile();
        return MenuResult::None;
    default:
        break;
    }
    if (id >= kLpFirst && usize(id - kLpFirst) < list.size()) {
        editingProfile_ = list[usize(id - kLpFirst)].number;
        open(Screen::EditProfile);
    }
    return MenuResult::None;
}

void Menu::backFromProfile()
{
    switch (screen_) {
    case Screen::DeleteProfile:
        open(Screen::EditProfile);
        break;
    case Screen::EditProfile:
        open(Screen::LocalProfiles);
        showProfileRow(editingProfile_);
        break;
    default:
        open(Screen::Options);
        break;
    }
}

// The cursor on one of them, and the list scrolled to it.
void Menu::showProfileRow(int number)
{
    const std::vector<play::LocalProfile>& list = players_->profiles().list();
    for (usize i = 0; i < list.size(); ++i) {
        if (list[i].number == number) {
            cursor_ = kLpFirst + int(i);
            scroll_ = int(i);  // `layoutRows` leaves no blank room under the last
        }
    }
}

void Menu::applyProfileName(const std::string& text)
{
    Players::ProfileChange change;
    if (editingProfile_ == 0) {
        int number = 0;
        change = players_->addProfile(text, &number);
        showProfileRow(number);
    } else {
        change = players_->renameProfile(editingProfile_, text);
    }
    message_ = !change.done ? refusalText(change.refusal) : change.saved ? "" : kNotSaved;
}

std::string Menu::explainProfile(int id) const
{
    const std::string grey = "\xC2\xA7\x37", red = "\xC2\xA7\x63";
    switch (id) {
    case kLpAdd:
        return "Makes a profile for somebody to play as.\n" + grey
               + "They pick it when they join with +.";
    case kLpName:
        return "What the others see them as.\n" + grey
               + "Somebody who is playing keeps the old name\n" + grey
               + "until they join again.";
    case kLpDelete:
    case kLpYes:
        return "Takes the profile away.\n" + red
               + "What it carries in your worlds cannot be\n" + red + "reached any more.";
    case kLpNo:
        return "Keeps the profile.";
    case kLpBack:
        return "Return to Options.";
    case kLpEditBack:
        return "Return to the list of profiles.";
    default:
        return "Press A to rename or delete this profile.\n" + grey
               + "It plays under Player 1's identity, as a guest.";
    }
}

void Menu::buildProfileText(GuiDraw& gui, GuiDraw::List* list) const
{
    const int middle = list->width / 2;
    switch (screen_) {
    case Screen::EditProfile:
        gui.centredText(list, middle, 16, "Edit Profile", kInk);
        break;
    case Screen::DeleteProfile:
        gui.centredText(list, middle, 16, "Delete Profile", kInk);
        gui.centredText(list, middle, list->height / 2 - 52, "Delete '" + profileName() + "'?",
                        kInkWarn);
        gui.centredText(list, middle, list->height / 2 - 40,
                        "Its items and places in your worlds go with it.", kInkDim);
        break;
    default:
        gui.centredText(list, middle, 16, "Local Profiles", kInk);
        break;
    }
}

}  // namespace mc::nx
