// The version warning: what comes up instead of a world that was last saved by
// another version of the game, and the copy it offers to make first.
//
// The words, the layout and the pictures are core/gui/version_warning.hpp's.
// **Every button does its own thing and there is no cursor**, so that going on
// is a decision and not the row that happened to be highlighted. A finger and
// the mouse press the buttons that are drawn.

#include "core/gui/button_art.hpp"
#include "core/gui/version_warning.hpp"
#include "core/io/volume_info.hpp"
#include "core/world/any_storage.hpp"
#include "core/world/world_list.hpp"
#include "platform/switch/menu.hpp"
#include "platform/switch/menu_palette.hpp"

#include <cerrno>
#include <cstring>

namespace mc::nx {

namespace {

// `§f` is this white, so the words around a red one are the same colour before
// and after it.
constexpr u32 kTextInk = 0xFFFFFFFFu;

void drawArt(GuiDraw& gui, GuiDraw::List* list, int x, int y, const gui::PixelArt& art,
             u32 (*palette)(char))
{
    gui::paintPixelArt(art, palette, [&](int px, int py, int w, u32 argb) {
        gui.fill(list, x + px, y + py, w, 1, argb);
    });
}

}  // namespace

void Menu::showVersionWarning(const world::WorldEntry& entry)
{
    versionChange_ = gui::versionChange(entry.savedIn);
    versionFrom_ = entry.savedIn;
    {
        // The list has a packed world's version out of four bytes, which turn
        // "a1.2.0" into "a1.2". The level has it as it was written.
        world::LevelData level;
        if (world::AnyStorage(*fs_).readLevel(entry.path, &level) && !level.savedIn.empty()) {
            versionFrom_ = level.savedIn;
        }
    }
    versionRow_ = cursor_;
    versionScroll_ = scroll_;
    versionHot_ = versionPressed_ = gui::VersionAction::None;
    // What Extra Settings edits when the fixes are opened from here.
    editingLive_ = false;
    selectedDir_ = entry.path;
    selectedName_ = entry.name;
    chosenFormat_ = entry.format;
    selected_ = settings::WorldSettings{};
    settings::loadWorldSettings(*fs_, selectedDir_, &selected_);
    open(Screen::VersionWarning);
}

MenuResult Menu::activateVersion(gui::VersionAction action)
{
    switch (action) {
    case gui::VersionAction::Continue:
        playClick();
        message_.clear();
        return openChosen();
    case gui::VersionAction::Back:
        playLeverOff();
        open(Screen::Worlds);
        cursor_ = versionRow_;
        scroll_ = versionScroll_;
        return MenuResult::None;
    case gui::VersionAction::Fixes:
        playClick();
        versionHot_ = gui::VersionAction::None;
        extrasBack_ = Screen::VersionWarning;
        open(Screen::ExtraSettings);
        return MenuResult::None;
    case gui::VersionAction::Copy:
        playClick();
        return MenuResult::BackupWorld;
    case gui::VersionAction::None:
        break;
    }
    return MenuResult::None;
}

MenuResult Menu::updateVersionWarning(const MenuInput& input, int scale, int w, int h, int originX,
                                      int originY)
{
    const bool fixes = versionChange_ == gui::VersionChange::Upgrade
                       && gui::availableFixes(selected_) > 0;
    const gui::VersionButtons buttons = gui::versionButtons(w, h, fixes);

    if (input.pointerMoved && !input.touchHeld) {
        versionHot_ = buttons.at((input.pointerX - originX) / scale,
                                 (input.pointerY - originY) / scale);
    }
    // Pressed when the finger lifts on the button it is over, as a row is.
    if (input.touchHeld || input.touchUp) {
        const gui::VersionAction on = buttons.at((input.touchX - originX) / scale,
                                                 (input.touchY - originY) / scale);
        versionHot_ = on;
        if (input.touchHeld) {
            versionPressed_ = on;
            return MenuResult::None;
        }
        const gui::VersionAction pressed = versionPressed_;
        versionPressed_ = gui::VersionAction::None;
        return activateVersion(pressed == on ? on : gui::VersionAction::None);
    }

    // Back first: of two buttons in one frame, the one that does nothing wins.
    if (input.back) {
        return activateVersion(gui::VersionAction::Back);
    }
    if (input.settings && fixes) {
        return activateVersion(gui::VersionAction::Fixes);
    }
    if (input.style) {
        return activateVersion(gui::VersionAction::Copy);
    }
    if (input.accept) {
        return activateVersion(gui::VersionAction::Continue);
    }
    return MenuResult::None;
}

void Menu::buildVersionWarning(GuiDraw& gui, GuiDraw::List* list) const
{
    const int w = list->width, h = list->height;
    const int fixes = versionChange_ == gui::VersionChange::Upgrade
                          ? gui::availableFixes(selected_) : 0;

    const gui::VersionText text = gui::layoutVersionText(
        gui.fontWidths(), gui::versionWarningText(versionChange_, versionFrom_, fixes), message_,
        w, h);
    if (text.heading) {
        gui.centredText(list, w / 2, text.headingY,
                        versionChange_ == gui::VersionChange::Downgrade ? "Downgrade World"
                                                                        : "Upgrade World",
                        kInk);
    }
    for (const gui::VersionTextLine& line : text.lines) {
        gui.centredText(list, w / 2, line.y, line.text, kTextInk);
    }

    const gui::VersionButtons buttons = gui::versionButtons(w, h, fixes > 0);
    for (int i = 0; i < buttons.count; ++i) {
        const gui::VersionAction action = buttons.list[i].action;
        const gui::MenuRect& r = buttons.list[i].rect;
        gui.fill(list, r.x - 2, r.y - 2, r.w + 4, r.h + 4, kOutline);
        gui.fill(list, r.x, r.y, r.w, r.h, action == versionHot_ ? kFillSelected : kFill);
        gui.fill(list, r.x, r.y, r.w, 2, kBevelLight);
        gui.fill(list, r.x, r.y + r.h - 2, r.w, 2, kBevelDark);

        const gui::VersionButtonParts parts =
            gui::versionButtonParts(r, gui.textWidth(gui::versionActionLabel(action)));
        drawArt(gui, list, parts.buttonX, r.y + (r.h - gui::kButtonArtEdge) / 2,
                gui::versionActionButton(action), gui::buttonArtPalette);
        if (parts.picture) {
            drawArt(gui, list, parts.pictureX, r.y + (r.h - gui::kActionArtEdge) / 2,
                    gui::versionActionPicture(action), gui::actionArtPalette);
        }
        gui.text(list, parts.labelX, r.y + (r.h - 8) / 2, gui::versionActionLabel(action), kInk);
    }
}

MenuResult Menu::runBackup(ConvertFrame frame, void* context)
{
    struct Pump {
        ConvertFrame frame;
        void* context;
        u32 total;

        static void copied(void* self, u32 filesDone)
        {
            const Pump* pump = static_cast<const Pump*>(self);
            // A folder world is thousands of small files, and a frame for each
            // would be most of the wait; a packed one is a few large ones.
            const u32 every = pump->total > 64 ? 8 : 1;
            if (pump->frame != nullptr
                && (filesDone % every == 0 || filesDone >= pump->total)) {
                pump->frame(pump->context, "Copying", filesDone, pump->total);
            }
        }
    };

    // Nothing may be writing it or holding it open; see `beginConvert`.
    sizeScan_.cancel();
    quiescePreview(chosenPath_);

    std::string problem;
    world::WorldSize size;
    io::VolumeInfo volume;
    if (!world::worldSize(*fs_, chosenPath_, &size)) {
        problem = "The world could not be read, so it was not copied.";
    } else if (io::queryVolumeInfo(savesDir_.c_str(), &volume)
               && volume.freeBytes < size.onDiskBytes) {
        problem = "Not enough room on the card for a copy.";
    } else {
        Pump pump{frame, context, size.fileCount};
        const std::string target = world::worldPath(
            savesDir_, world::backupWorldName(*fs_, savesDir_, chosenName_));
        errno = 0;
        if (!world::copyWorld(*fs_, chosenPath_, target, &pump, &Pump::copied)) {
            problem = "The world could not be copied";
            if (errno != 0) {
                problem += std::string(": ") + std::strerror(errno);
            }
        }
    }

    // Under the loading screen either way: a world that then will not open says
    // so on this screen.
    open(Screen::VersionWarning);
    if (!problem.empty()) {
        message_ = problem;
        return MenuResult::None;
    }
    return openChosen();
}

}  // namespace mc::nx
