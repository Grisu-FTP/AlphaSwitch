#pragma once

// **This console as another one's controller**: the other end of
// paired_pads.hpp. It finds the consoles in the room that take gamepads,
// connects to one, and from then on sends what is held on it and draws what it is
// sent: the GUI here, as the quads and textures it arrives as, and the world in
// `App`, which has the renderer. Nothing is played here.
//
// A connection that breaks -- a dropout, the HOME Menu -- is taken up again by
// itself for as long as the network is there; the other console knows this one
// and gives it its place back.

#include "core/gui/pad_panel.hpp"
#include "core/net/pad_link.hpp"
#include "core/net/pad_screen.hpp"
#include "core/play/player_slots.hpp"
#include "platform/switch/gui_draw.hpp"
#include "platform/switch/gui_sheets.hpp"
#include "platform/switch/input.hpp"
#include "platform/switch/ldn_radio.hpp"

#include <memory>
#include <string>
#include <vector>

namespace mc::nx {

class GamepadMode {
public:
    enum class Stage {
        Off,         // `message` may say why it ended
        Searching,
        Listed,      // `hosts` is the answer
        Connecting,
        Here,        // a gamepad now: `frame` and `build` have the console
    };

    explicit GamepadMode(LdnRadio& radio) : radio_(radio) {}
    ~GamepadMode() { stop(); }
    GamepadMode(const GamepadMode&) = delete;
    GamepadMode& operator=(const GamepadMode&) = delete;

    void search();
    // The consoles that would take this one, by name.
    const std::vector<std::string>& hosts() const { return hosts_; }
    // `pad` is the controller in the hand, for its colours.
    // `distance` is how many chunks of the world it wants.
    void connect(int host, const std::string& name, const play::PadInfo& pad, int distance);
    // Says goodbye if there is anybody to say it to, and lets the radio go.
    void stop();

    Stage stage() const { return stage_; }
    const std::string& message() const { return message_; }

    // Once a frame: the search, the connection, and the datagrams.
    void service(u32 nowMs);

    // ---- while `Here` --------------------------------------------------------

    // This frame's buttons and finger, for a GUI laid out as `list`. Sends them,
    // but for what was meant for this console itself.
    void frame(const PadStatus& pad, u32 nowMs, float dt, const GuiDraw::List& list);

    // The other console's word on this one, or null while there is none.
    const net::pad::State* state() const;
    // **The screen it is sent**, or null: the camera of every frame, and the
    // world's bytes for whoever draws it.
    net::pad::ScreenClient* screen();
    bool hasGui() const { return screenShown_; }
    // **Its own screen instead** (core/gui/pad_panel.hpp): the other console's
    // pairing screen is up, or nobody plays on this one yet. Nothing of what it
    // is sent is then drawn.
    bool ownScreen() const;
    // What it is a GUI of; `Page` and up leave no room for the world.
    net::UiKind guiKind() const
    {
        return screenShown_ ? screen_->ui().kind : net::UiKind::Overlay;
    }
    // Lays the received GUI into `gui`, in two parts: the inventory's figure
    // belongs between them.
    void buildReceived(GuiDraw& gui, GuiDraw::List* under, GuiDraw::List* over);
    // A texture the host sent, by its id; null for one that is not here.
    const Texture* texture(u16 id) { return textureOf(this, id); }
    // This console's own words over it, or instead of it. `note` is what the
    // world is being waited for with, or empty.
    void build(GuiDraw& gui, GuiDraw::List* list, const GuiSheets& sheets,
               const std::string& note) const;

private:
    // The buttons in the corners that are there now; no width for one that is not.
    gui::PadCorners corners(int width, int height) const;
    std::string standing() const;
    void buildOwnScreen(GuiDraw& gui, GuiDraw::List* list, const GuiSheets& sheets) const;
    void serviceScreen(u32 nowMs);
    static const Texture* textureOf(void* self, u16 id);
    void end(std::string why);
    void startClient(u32 nowMs);

    LdnRadio& radio_;
    Stage stage_ = Stage::Off;
    std::string message_;
    std::vector<std::string> hosts_;
    std::vector<int> at_;  // where each is in the radio's list
    std::string hostName_;
    net::pad::Hello hello_;
    bool tokenMade_ = false;
    std::unique_ptr<net::pad::PadClient> client_;
    bool started_ = false;
    int retries_ = 0;
    u32 hereMs_ = 0;   // since when it has been `Here`
    u32 nowMs_ = 0;
    float leaveHeld_ = 0.0f;  // + and -, in seconds
    // A finger that came down on one of this console's own buttons.
    enum class Touch : u8 { None, Host, Style, Leave } touch_ = Touch::None;
    int touchX_ = 0, touchY_ = 0;
    gui::PadPanel panel_;
    // **A press belongs to the screen it was made on**: what is held when the
    // own screen goes is not sent until it is let go of.
    u32 swallowed_ = 0;
    int stickAt_ = 0;  // which way the stick was tipped on it

    // A texture of the received GUI.
    struct Sheet {
        u16 id = 0;
        std::unique_ptr<Texture> texture;
    };
    std::unique_ptr<net::pad::ScreenClient> screen_;
    std::vector<Sheet> sheets_;
    u16 sheetsOf_ = 0;          // the screen they belong to
    bool screenShown_ = false;  // there is a GUI to draw
    // For the log, since `countedMs_`.
    u32 countedMs_ = 0;
    u32 datagrams_ = 0, received_ = 0, guis_ = 0, guiSerial_ = 0;
};

}  // namespace mc::nx
