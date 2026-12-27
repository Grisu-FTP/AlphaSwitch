// A world given to another console as a copy: Export World and Import World.
//
// Both ask **Local or Internet** first, on the screen Host Game and Join ask it on.
// Internet goes through AlphaComputer with a code (core/play/online_lobby.hpp); Local
// goes straight to a console in the room (core/play/local_transfer.hpp) over the radio
// a local session uses. The export makes the network and waits; the import lists what
// is on offer, asks what the world shall be called here, and only then connects.
//
// **The Transfer screen is text and a bar, not rows**: what it says is sentences, and a
// row's value has room for a few words.

#include "platform/switch/menu.hpp"
#include "platform/switch/menu_palette.hpp"

#include <algorithm>

namespace mc::nx {

namespace {

constexpr usize kMaxWorldName = 24;  // `editMaxLength`'s, for a name nobody typed

constexpr int kTextTop = 46;     // under the heading and its second line
constexpr int kTextFoot = 54;    // the button, and a little air over it
constexpr int kLine = 10;
constexpr int kBarWidth = 240;
constexpr int kBarHeight = 8;
constexpr u32 kBarFill = 0xFF80FF80u;  // the loading screen's

}  // namespace

// ---------------------------------------------------------------------------
// The question.

void Menu::askRoad(NetPurpose purpose)
{
    netPurpose_ = purpose;
    open(Screen::NetMode);
}

void Menu::leaveRoadQuestion()
{
    switch (netPurpose_) {
    case NetPurpose::Host:
    case NetPurpose::Join:
        open(Screen::Multiplayer);
        break;
    case NetPurpose::Export:
        open(Screen::WorldSettings);
        cursor_ = gui::world_row::kWsExport;
        break;
    case NetPurpose::Import:
        open(Screen::Worlds);
        break;
    }
}

const char* Menu::roadHeading() const
{
    switch (netPurpose_) {
    case NetPurpose::Host:   return "Host a Session";
    case NetPurpose::Join:   return "Join a Session";
    case NetPurpose::Export: return "Export World";
    case NetPurpose::Import: return "Import World";
    }
    return "";
}

const char* Menu::roadQuestion() const
{
    switch (netPurpose_) {
    case NetPurpose::Host:   return "Who should be able to reach this world?";
    case NetPurpose::Join:   return "Where should this console look?";
    case NetPurpose::Export: return "Where is the console that gets the copy?";
    case NetPurpose::Import: return "Where is the console that has the world?";
    }
    return "";
}

MenuResult Menu::pickSharingRoad(bool local)
{
    if (netPurpose_ == NetPurpose::Export) {
        if (local) {
            startLocalExport();
        } else {
            startOnlineExport();
        }
        return MenuResult::None;
    }
    importLocal_ = local;
    if (local) {
        open(Screen::LocalJoin);
    } else {
        importName_ = worldMenu_.freeName();
        importCode_.clear();
        open(Screen::ImportWorld);
    }
    return MenuResult::None;
}

// ---------------------------------------------------------------------------
// Over local wireless.

void Menu::startLocalExport()
{
    if (worldMenu_.editedDir().empty()) {
        return;
    }
    // One reader of the card at a time, as for an upload.
    quiescePreview(worldMenu_.editedDir());
    worldMenu_.stopMeasuring();

    // Its goodbye needs the Wi-Fi the radio is about to take.
    lobby_.stopLogin();
    local_ = std::make_unique<LocalLink>(*radio_);
    transfer_ = std::make_unique<play::LocalTransfer>(*fs_, *local_);
    transfer_->offer(worldMenu_.editedDir(), worldMenu_.editedName());
    // The network comes once the world has been read: `pumpLocalTransfer`.
    open(Screen::Transfer);
}

void Menu::pickOffer(int index)
{
    const std::vector<net::LocalBeacon>& found = local_->sessions();
    if (index < 0 || usize(index) >= found.size()) {
        return;
    }
    const net::LocalBeacon& offer = found[usize(index)];
    if (!offer.compatible) {
        message_ = "That console is running a different version.";
        return;
    }
    if (offer.players >= offer.maxPlayers) {
        message_ = "Somebody else is getting that world. Search again later.";
        return;
    }
    offerIndex_ = index;
    offerName_ = offer.worldName;

    // Its own name if this card has none like it, else with a number behind it.
    std::string base = gui::worldFolderName(offerName_).substr(0, kMaxWorldName);
    if (base.empty()) {
        base = worldMenu_.freeName();
    }
    importName_ = base;
    for (int n = 2; worldMenu_.has(importName_); ++n) {
        const std::string tail = " " + std::to_string(n);
        importName_ = base.substr(0, kMaxWorldName - tail.size()) + tail;
    }
    open(Screen::ImportWorld);
}

void Menu::leaveImport()
{
    open(importLocal_ ? Screen::LocalJoin : Screen::NetMode);
}

bool Menu::importNameFree()
{
    if (!worldMenu_.has(importName_)) {
        return true;
    }
    message_ = "A world called \"" + importName_ + "\" is already on the card.";
    return false;
}

void Menu::startLocalImport()
{
    if (local_ == nullptr || !importNameFree()) {
        return;
    }
    transfer_ = std::make_unique<play::LocalTransfer>(*fs_, *local_);
    transfer_->accept(savesDir_, importName_);
    local_->join(offerIndex_, username());
    open(Screen::Transfer);
}

void Menu::pumpLocalTransfer(u32 nowMs)
{
    transfer_->pump(nowMs);
    if (transfer_->finished()) {
        return;
    }
    if (local_->state() == LocalLink::State::Failed) {
        transfer_->fail(local_->message());
    } else if (transfer_->sending() && !transfer_->reading()
               && local_->state() == LocalLink::State::Off) {
        local_->host(worldMenu_.editedName(), username(), net::LocalKind::WorldOffer);
    }
}

// The button, or B: stops it, or leaves once it is over.
void Menu::endLocalTransfer()
{
    const bool sending = transfer_->sending();
    const bool arrived = transfer_->succeeded();
    transfer_->cancel();
    // The link is borrowed, and lets the radio go.
    transfer_.reset();
    local_.reset();
    if (!sending && arrived) {
        worldMenu_.imported(importName_);
    }
    // An import that did not arrive goes back to look again: the other console may
    // still be offering it.
    open(sending ? Screen::WorldSettings : arrived ? Screen::Worlds : Screen::LocalJoin);
}

// ---------------------------------------------------------------------------
// The screen.

Menu::TransferView Menu::transferView() const
{
    TransferView view;
    if (transfer_ != nullptr) {
        const net::copy::Progress progress = transfer_->progress();
        view.sending = transfer_->sending();
        view.failed = transfer_->finished() && !transfer_->succeeded();
        view.world = view.sending ? worldMenu_.editedName() : offerName_;
        view.status = transfer_->statusText();
        view.action = transfer_->finished() ? "Done" : "Cancel";
        view.bytesDone = progress.bytesDone;
        view.bytesTotal = progress.bytesTotal;
        view.filesDone = progress.filesDone;
        view.filesTotal = progress.filesTotal;
        return view;
    }
    const play::OnlineShare* share = lobby_.share();
    view.sending = lobby_.exporting();
    view.leaving = lobby_.shareLeaving();
    view.status = lobby_.transferText();
    view.action = lobby_.transferAction();
    if (view.sending) {
        view.world = worldMenu_.editedName();
    }
    if (share == nullptr) {
        return view;
    }
    using Stage = net::share::Stage;
    const Stage stage = share->stage();
    view.failed = lobby_.transferClosable() && stage != Stage::Done && stage != Stage::Shared
                  && stage != Stage::Stopped;
    // The code is there to be typed from the moment the upload has begun.
    if (view.sending
        && (stage == Stage::Sending || stage == Stage::Finishing || stage == Stage::Shared)) {
        view.code = share->code();
    }
    const net::share::Progress progress = share->progress();
    view.bytesDone = progress.bytesDone;
    view.bytesTotal = progress.bytesTotal;
    view.filesDone = progress.filesDone;
    view.filesTotal = progress.filesTotal;
    return view;
}

void Menu::buildTransfer(GuiDraw& gui, GuiDraw::List* list) const
{
    const TransferView view = transferView();
    const int w = list->width;
    const int foot = list->height - kTextFoot;
    const int room = std::min(w - 40, 320);

    gui.centredText(list, w / 2, 16, view.sending ? "Export World" : "Import World", kInk);
    gui.centredText(list, w / 2, 28,
                    transfer_ != nullptr ? "over local wireless" : "over the Internet", kInkDim);

    int y = kTextTop;
    const auto line = [&](const std::string& text, u32 colour) {
        gui.clippedText(list, (w - std::min(gui.textWidth(text), room)) / 2, y, text, room, colour);
        y += kLine + 2;
    };
    if (!view.world.empty()) {
        line(view.world, kInk);
    }
    if (!view.sending && view.world != importName_) {
        line("saved here as \"" + importName_ + "\"", kInkDim);
    }
    if (!view.code.empty()) {
        // Read out across a room or typed off this screen, so twice the size.
        y += 2;
        gui.centredText(list, w / 2, y, "Code: " + view.code, kInk, true, 2);
        y += 22;
    }

    y += 4;
    const int bar = std::min(kBarWidth, room);
    const int left = (w - bar) / 2;
    gui.fill(list, left - 1, y - 1, bar + 2, kBarHeight + 2, kOutline);
    gui.fill(list, left, y, bar, kBarHeight, kFillDisabled);
    if (view.bytesTotal > 0) {
        const u64 done = std::min(view.bytesDone, view.bytesTotal);
        gui.fill(list, left, y, int(u64(bar) * done / view.bytesTotal), kBarHeight, kBarFill);
    }
    y += kBarHeight + 4;
    if (view.bytesTotal > 0) {
        gui.centredText(list, w / 2, y,
                        gui::formatBytes(view.bytesDone) + " of "
                            + gui::formatBytes(view.bytesTotal) + ", "
                            + std::to_string(view.filesDone) + "/"
                            + std::to_string(view.filesTotal) + " files",
                        kInkDim);
    }
    y += kLine + 4;

    // Last, because it is the one that can be any length.
    std::vector<std::string> lines;
    gui.wrap(view.status, room, &lines);
    for (const std::string& text : lines) {
        if (y + 8 > foot) {
            break;
        }
        gui.centredText(list, w / 2, y, text, view.failed ? kInkWarn : kInk);
        y += kLine;
    }
}

}  // namespace mc::nx
