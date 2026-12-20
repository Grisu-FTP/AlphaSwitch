// An extra player of a split screen. See seat.hpp.

#include "platform/switch/seat.hpp"

#include "core/entity/player_vitals.hpp"
#include "core/item/use.hpp"
#include "core/net/world_server.hpp"
#include "core/settings/sensitivity.hpp"
#include "core/texture/font.hpp"
#include "core/tick/tick_world.hpp"
#include "platform/switch/clock.hpp"
#include "platform/switch/log.hpp"
#include "platform/switch/menu_palette.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace mc::nx {

namespace {

constexpr int kRowWidth = 160;
constexpr int kRowHeight = 18;
constexpr int kRowPitch = 22;
constexpr int kTitleRoom = 34;  // over the rows
constexpr int kHintRoom = 18;   // and under them

constexpr float kRepeatDelay = 0.35f;
constexpr float kRepeatInterval = 0.12f;

// As `App`'s for the first player: the world is entered without the ground under
// their feet rather than waited for without end.
constexpr int kGroundGraceFrames = 300;

constexpr int kMenuBack = 0;  // the first row of `State::Menu` and `State::Dead`
constexpr int kMenuGamemode = 1;  // of `State::Menu`, in a world of this console's

}  // namespace

void Seat::show(State state)
{
    state_ = state;
    rows_.clear();
    cursor_ = 0;
    held_ = 0;
    switch (state) {
    case State::Choosing:
        listPeople();
        break;
    case State::Menu:
        rows_ = {Row("Back to Game"), Row("Leave")};
        if (ownWorld) {
            rows_.insert(rows_.begin() + kMenuGamemode, Row(gamemodeRow()));
        }
        break;
    case State::Dead:
        rows_ = {Row("Respawn"), Row("Leave")};
        break;
    case State::Message:
        rows_ = {Row("Back")};
        break;
    case State::Loading:
    case State::Playing:
        break;
    }
}

std::string Seat::gamemodeRow() const
{
    return std::string("Gamemode: ") + settings::gamemodeLabel(view_.rules->gamemode);
}

void Seat::chooseUser()
{
    players_.refreshAccounts();
    show(State::Choosing);
    for (const Row& row : rows_) {
        if (row.enabled) {
            return;
        }
    }
    explain("There is no free profile",
            "Player 1 can add one in Options, under Local Profiles.");
}

// Everybody there is, and who is playing already is there to be seen and not chosen.
void Seat::listPeople()
{
    const auto person = [this](const std::string& name, const play::UserRef& who) {
        Row row(name);
        row.enabled = !players_.slots().taken(who, pad_);
        row.who = who;
        rows_.push_back(std::move(row));
    };
    for (const User& user : players_.accounts()) {
        person(user.name, Players::refOf(user));
    }
    for (const play::LocalProfile& profile : players_.profiles().list()) {
        person(profile.name, play::UserRef::guest(profile.number));
    }
    while (cursor_ + 1 < int(rows_.size()) && !rows_[usize(cursor_)].enabled) {
        ++cursor_;
    }
}

void Seat::explain(const std::string& title, const std::string& detail)
{
    title_ = title;
    detail_ = detail;
    show(State::Message);
}

void Seat::click(float volume, float pitch)
{
    if (sound_ != nullptr) {
        sound_->playSoundFX("random.click", volume, pitch);
    }
}

// ---- the world ---------------------------------------------------------------

bool Seat::enter(net::PacketChannel& channel, const MemoryPlan& plan, int distance,
                 bool snowHidesFloor, bool own, const std::vector<u8>& skin)
{
    WorldView& world = view_.world;
    world.prepare(plan, distance, snowHidesFloor);
    world.streamer->setGenerateMissing(false);
    world.streamer->setAutosaveSeconds(0);
    if (own) {
        // What a console sends until `wantDistance` is answered; a Java server sends
        // its ten.
        world.streamer->setServerViewRadius(net::WorldServer::kViewDistance);
    }
    if (!world.streamer->openRemote(distance)) {
        world.drop();
        return false;
    }
    distance_ = distance;
    view_.net = std::make_unique<play::NetPlay>(channel);
    if (own) {
        view_.net->allowExtensions(true);
        view_.net->wantDistance(distance);
        view_.net->setOwnSkin(skin.data(), skin.size());
    }
    view_.chat.clear();
    view_.game = std::make_unique<play::Game>(*world.streamer, *world.chunks, nowMillis());
    view_.game->setMeshDistance(distance);
    view_.game->setNet(view_.net.get());
    // The world around them is the first player's to be heard.
    view_.game->setSound(sound_, play::Game::SoundScope::Own);
    view_.game->begin();
    applyRules();
    applyLook();
    placedFrames_ = 0;
    loadingFrames_ = 0;
    show(State::Loading);
    return true;
}

void Seat::leave()
{
    if (view_.game == nullptr) {
        return;
    }
    view_.closeScreens();
    view_.setSecondUp(false);
    if (view_.net->placed() && !view_.net->closed()) {
        // What the screens held is on the ground now, and the world is told with the
        // tick: that, and where they stand. What they carry goes only every twentieth
        // one, so it is said besides.
        view_.game->tick(play::GameInput{}, 1);
        view_.net->reportInventory(view_.game->inventory());
    }
    view_.game->end();
    view_.pendingTile = PlayerView::PendingTile{};
    view_.scene = play::EntityScene{};
    view_.game.reset();
    view_.net.reset();
    view_.world.streamer->close(nowMillis(), nullptr, nullptr);
    view_.world.drop();
    view_.chat.clear();
}

void Seat::setDistance(int distance, const MemoryPlan& plan)
{
    if (view_.game == nullptr || distance == distance_) {
        return;
    }
    distance_ = distance;
    view_.world.resize(distance, [&plan](usize) { return plan; });
    view_.game->setMeshDistance(distance);
    view_.net->wantDistance(distance);
}

void Seat::applyRules()
{
    if (view_.game == nullptr) {
        return;
    }
    // Somebody else may have changed it: a window that is open here goes while there
    // is still a body for what it holds to fall from.
    if (view_.rules->gamemode == settings::Gamemode::Spectator) {
        view_.closeScreens();
    }
    view_.game->setRules(view_.rules->gamemode, view_.rules->difficulty);
    if (state_ == State::Menu && ownWorld) {
        rows_[kMenuGamemode].label = gamemodeRow();
    }
    if (tick::TickWorld* tick = view_.world.streamer->worldTick()) {
        tick->setImprovedFencePlacement(view_.rules->improvedFencePlacement);
        tick->setImprovedSlabPlacement(view_.rules->improvedSlabPlacement);
        tick->setBedrockBridging(view_.rules->bedrockBridging);
    }
    if (view_.rules->gamemode != settings::Gamemode::Creative) {
        view_.closeCreative();
    }
}

void Seat::applyLook()
{
    if (view_.game == nullptr) {
        return;
    }
    const play::PlayerProfile* profile = players_.profileOf(user_);
    view_.controls = profile != nullptr ? profile->settings : play::PlayerSettings{};
    const int percent = view_.controls.lookSensitivity < 0 ? settings::kDefaultSensitivity
                                                           : view_.controls.lookSensitivity;
    view_.game->setLook(settings::sensitivityGain(percent), view_.controls.invertLook);
    view_.game->setViewBobbing(view_.shared->settings->viewBobbing);
}

bool Seat::pump()
{
    if (view_.game == nullptr) {
        return true;
    }
    view_.net->pump(*view_.world.streamer, *view_.world.chunks, *view_.game, view_.chat,
                    view_.shared->gui->fontWidths());
    return !view_.net->closed();
}

void Seat::tick(int ticks)
{
    if (view_.game == nullptr) {
        return;
    }
    // Not before they have been put somewhere: see `App::frame`.
    if (view_.net->placed()) {
        view_.game->tick(state_ == State::Playing && pad_ >= 0 && lostFor == 0.0f
                             ? view_.gameInput(status_)
                             : play::GameInput{},
                         ticks);
    }
    view_.chat.tick(ticks);

    if (state_ == State::Loading) {
        const tick::TickWorld* ground = view_.world.streamer->worldTick();
        const entity::PlayerBody& body = view_.game->body();
        const bool standing =
            ground != nullptr
            && ground->chunkResident(i32(std::floor(body.x / 16.0)),
                                     i32(std::floor(body.z / 16.0)));
        placedFrames_ = view_.net->placed() ? placedFrames_ + 1 : 0;
        if (++loadingFrames_ > 10 && view_.net->placed()
            && (standing || placedFrames_ > kGroundGraceFrames)) {
            show(State::Playing);
        }
    }
    if (view_.game->dead() && (state_ == State::Playing || state_ == State::Menu)) {
        view_.closeScreens();
        if (view_.game->vitals().deathTime >= entity::kPlayerDeathTicks) {
            show(State::Dead);
        }
    }
}

void Seat::stream(u32 frame, int views, float dt, float partial, bool paused)
{
    if (view_.game == nullptr) {
        return;
    }
    view_.game->syncSelfBody(partial);
    net::ViewState seen;
    view_.describeView(partial, state_ == State::Playing, paused, &seen);
    view_.describeDoll(&seen);
    view_.stream(seen, view_.game->scene(), frame, worldShown(), views, dt, partial);
}

bool Seat::worldShown() const
{
    return view_.game != nullptr && state_ != State::Loading;
}

// ---- their buttons -----------------------------------------------------------

int Seat::rowsShown() const
{
    const int room = (view_.list.height - kTitleRoom - kHintRoom) / kRowPitch;
    return std::min(std::max(room, 1), int(rows_.size()));
}

int Seat::firstRow() const
{
    const int most = int(rows_.size()) - rowsShown();
    return std::min(std::max(cursor_ - rowsShown() / 2, 0), most);
}

gui::MenuRect Seat::rowRect(int row) const
{
    const int width = std::min(kRowWidth, view_.list.width - 16);
    const int free = view_.list.height - kTitleRoom - kHintRoom - rowsShown() * kRowPitch;
    gui::MenuRect r;
    r.x = (view_.list.width - width) / 2;
    r.y = kTitleRoom + std::max(0, free / 2) + (row - firstRow()) * kRowPitch;
    r.w = width;
    r.h = kRowHeight;
    return r;
}

Seat::Want Seat::accept()
{
    const Row row = rows_[usize(cursor_)];
    if (!row.enabled) {
        click(0.3f, 0.5f);
        return Want::Nothing;
    }
    click(1.0f, 1.0f);
    switch (state_) {
    case State::Choosing:
        if (players_.slots().taken(row.who, pad_) || !players_.exists(row.who)) {
            chooseUser();  // somebody else was quicker, or Player 1 deleted them
            return Want::Nothing;
        }
        players_.choose(pad_, row.who);
        user_ = row.who;
        return Want::Enter;
    case State::Menu:
        if (ownWorld && cursor_ == kMenuGamemode) {
            return Want::NextGamemode;
        }
        if (cursor_ != kMenuBack) {
            return Want::Leave;
        }
        show(State::Playing);
        return Want::Nothing;
    case State::Dead:
        if (cursor_ != kMenuBack) {
            return Want::Leave;
        }
        view_.game->respawn();
        show(State::Playing);
        return Want::Nothing;
    default:
        return Want::Leave;
    }
}

Seat::Want Seat::input(const PadStatus& pad, float dt, i64 tickCount, float partial)
{
    status_ = pad;
    view_.triggerTaken = 0;
    if ((pad.hold & PAD_BUTTON_B) == 0) {
        view_.jumpLocked = false;
    }
    // The finger on a console they play on.
    const bool finger = pad.touched && pad.ownTouch;
    view_.touchNew = finger && !touched_;
    view_.touchTaken = false;
    view_.touchHeld = finger;
    view_.touchUp = !finger && touched_;
    if (finger && view_.secondUp) {
        view_.touchX = pad.touchX * PlayerView::kSecondWidth / kTouchWidth;
        view_.touchY = pad.touchY * PlayerView::kSecondHeight / kTouchHeight;
    } else if (finger) {
        view_.touchFromPad(pad.touchX, pad.touchY);
    }
    touched_ = finger;

    if (state_ == State::Loading) {
        return (pad.trigger & (PAD_BUTTON_B | PAD_BUTTON_PLUS)) != 0 ? Want::Leave
                                                                      : Want::Nothing;
    }
    if (state_ == State::Playing) {
        if (view_.rules->gamemode == settings::Gamemode::Creative) {
            view_.creative->warm(2);
        }
        if ((pad.trigger & PAD_BUTTON_PLUS) != 0) {
            view_.closeScreens();
            click(1.0f, 1.0f);
            show(State::Menu);
            return Want::Nothing;
        }
        if (view_.secondUp && !view_.signEditor.isOpen()) {
            view_.secondInput(pad, (pad.trigger & PAD_BUTTON_MINUS) != 0);
        }
        view_.play(pad, dt, tickCount, partial);
        if (const char* refused = item::limitMessage(view_.game->takeRefusal())) {
            view_.chat.post(view_.shared->gui->fontWidths(), refused);
        }
        return Want::Nothing;
    }

    // A screen of rows. The press that answers it is not the game's as well.
    view_.triggerTaken = pad.trigger;
    const int way = (pad.hold & PAD_BUTTON_UP) != 0 || pad.leftStick.y > 0.5f      ? -1
                    : (pad.hold & PAD_BUTTON_DOWN) != 0 || pad.leftStick.y < -0.5f ? 1
                                                                                   : 0;
    bool step = way != 0 && way != held_;
    if (step) {
        repeat_ = kRepeatDelay;
    } else if (way != 0 && (repeat_ -= dt) <= 0.0f) {
        repeat_ = kRepeatInterval;
        step = true;
    }
    held_ = way;
    if (step && rows_.size() > 1) {
        const int count = int(rows_.size());
        cursor_ = (cursor_ + way + count) % count;
        click(0.3f, 0.5f);
    }
    if (view_.touchNew) {
        const int x = (view_.touchX - view_.list.originX) / view_.list.scale;
        const int y = (view_.touchY - view_.list.originY) / view_.list.scale;
        for (int i = firstRow(), end = i + rowsShown(); i < end; ++i) {
            if (rowRect(i).contains(x, y)) {
                cursor_ = i;
                return accept();
            }
        }
    }
    if ((pad.trigger & PAD_BUTTON_A) != 0) {
        return accept();
    }
    const bool plus = (pad.trigger & PAD_BUTTON_PLUS) != 0;
    if (state_ == State::Menu && (plus || (pad.trigger & PAD_BUTTON_B) != 0)) {
        click(0.3f, 0.5f);
        view_.jumpLocked = true;  // B is the jump, and still held
        show(State::Playing);
    } else if ((state_ == State::Choosing || state_ == State::Message)
               && (pad.trigger & PAD_BUTTON_B) != 0) {
        click(0.3f, 0.5f);
        return Want::Leave;
    }
    return Want::Nothing;
}

// ---- their part of the screen --------------------------------------------------

PlayerView::Screens Seat::build(const Menu& menu, i64 tickCount, float partial)
{
    GuiDraw& gui = *view_.shared->gui;
    GuiDraw::List* list = &view_.list;
    view_.openList(list);
    const int middle = list->width / 2;
    const std::string who = "Player " + std::to_string(player_ + 1);
    PlayerView::Screens up;
    if (worldShown()) {
        up = view_.buildScreens(tickCount, partial);
    } else {
        menu.drawBackdrop(gui, list, *view_.shared->sheets);
    }
    if (lostFor > 0.0f) {
        gui.fill(list, 0, list->height / 2 - 14, list->width, 28, 0xA0000000u);
        gui.centredText(list, middle, list->height / 2 - 4, who + ": Controller disconnected",
                        kInkWarn);
        return up;
    }
    if (state_ == State::Playing) {
        if (view_.secondUp && view_.second.focused() && !up.sign) {
            drawGamepadHint(gui, list);
        }
        return up;
    }
    if (state_ == State::Loading) {
        gui.centredText(list, middle, list->height / 2 - 14, "Joining the world", kInk);
        gui.centredText(list, middle, list->height / 2 + 2, view_.net->stage(), kInkDim);
        return up;
    }
    if (worldShown()) {
        // Dark behind the rows, or the game-over screen's red, over the border too.
        const int bx = list->bleedX(), by = list->bleedY();
        gui.fill(list, -bx, -by, list->width + 2 * bx, list->height + 2 * by,
                 state_ == State::Dead ? 0x80500000u : 0xA0101010u);
    }
    std::string title, under;
    const char* hint = "A: Select";
    switch (state_) {
    case State::Choosing:
        title = who + ": Who is playing?";
        hint = "A: Select   B: Cancel";
        break;
    case State::Menu:
        title = players_.nameOf(user_);
        hint = "A: Select   B: Back to Game";
        break;
    case State::Dead: {
        title = "Game over!";
        char score[32];
        std::snprintf(score, sizeof(score), "Score: %d", view_.game->score());
        under = score;
        break;
    }
    default:
        title = title_;
        under = detail_;
        break;
    }
    const auto line = [&](int y, std::string text, u32 ink) {
        text.resize(texture::fitBytes(gui.fontWidths(), text, list->width - 8));
        gui.centredText(list, middle, y, text, ink);
    };
    line(under.empty() ? 14 : 8, title, kInk);
    if (!under.empty()) {
        // A reason is a sentence, and there is nothing else on that screen.
        std::vector<std::string> lines;
        gui.wrap(under, list->width - 24, &lines);
        int y = 22;
        for (const std::string& text : lines) {
            line(y, text, kInkDim);
            y += 10;
            if (state_ != State::Message || y > rowRect(firstRow()).y - 10) {
                break;
            }
        }
    }
    for (int i = firstRow(), end = i + rowsShown(); i < end; ++i) {
        const gui::MenuRect r = rowRect(i);
        // The cursor may rest on a row that is off, so that one stays lit, under a shade.
        const bool enabled = rows_[usize(i)].enabled, here = i == cursor_;
        drawMenuButton(gui, list, r.x, r.y, r.w, r.h, rows_[usize(i)].label, here,
                       enabled || here);
        if (here && !enabled) {
            gui.fill(list, r.x, r.y, r.w, r.h, 0x90000000u);
        }
    }
    gui.centredText(list, middle, list->height - 12, hint, kInkDim);
    return up;
}

}  // namespace mc::nx
