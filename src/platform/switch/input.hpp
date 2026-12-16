#pragma once

// The controls, as the rest of the platform layer reads them: one snapshot per
// frame of the buttons, the sticks and the touch screen. What `VPADStatus` was
// on the Wii U.
//
// **Every controller is read on its own**, and `core/play/player_slots` says which
// one is whose: the console's eight numbers and the handheld controls are nine
// pads here. A Joy-Con grip, a Pro Controller and the console's own buttons all
// arrive as the same layout -- Nintendo's own on every one, which is why the Wii
// U's A/B/X/Y and ZL/ZR carry over without a table.

#include "core/play/player_slots.hpp"
#include "core/settings/settings_file.hpp"
#include "core/util/types.hpp"

#include <switch.h>

namespace mc::nx {

// The bits of `PadStatus::hold` and `trigger`. libnx's own, so a snapshot can
// be tested without a translation.
inline constexpr u32 PAD_BUTTON_A = HidNpadButton_A;
inline constexpr u32 PAD_BUTTON_B = HidNpadButton_B;
inline constexpr u32 PAD_BUTTON_X = HidNpadButton_X;
inline constexpr u32 PAD_BUTTON_Y = HidNpadButton_Y;
inline constexpr u32 PAD_BUTTON_STICK_L = HidNpadButton_StickL;
inline constexpr u32 PAD_BUTTON_STICK_R = HidNpadButton_StickR;
inline constexpr u32 PAD_BUTTON_L = HidNpadButton_L;
inline constexpr u32 PAD_BUTTON_R = HidNpadButton_R;
inline constexpr u32 PAD_BUTTON_ZL = HidNpadButton_ZL;
inline constexpr u32 PAD_BUTTON_ZR = HidNpadButton_ZR;
inline constexpr u32 PAD_BUTTON_PLUS = HidNpadButton_Plus;
inline constexpr u32 PAD_BUTTON_MINUS = HidNpadButton_Minus;
inline constexpr u32 PAD_BUTTON_LEFT = HidNpadButton_Left;
inline constexpr u32 PAD_BUTTON_UP = HidNpadButton_Up;
inline constexpr u32 PAD_BUTTON_RIGHT = HidNpadButton_Right;
inline constexpr u32 PAD_BUTTON_DOWN = HidNpadButton_Down;

struct PadVec2 {
    float x = 0.0f;
    float y = 0.0f;  // +1 is up, as it was on the GamePad
};

struct PadStatus {
    u32 hold = 0;     // buttons down this frame
    u32 trigger = 0;  // ...that were not down last frame
    u32 release = 0;  // ...that were down last frame and are not now
    PadVec2 leftStick;
    PadVec2 rightStick;
    // The touch screen, in its own 1280 x 720 pixels. Only the handheld console
    // has one; docked, `touched` is simply never true.
    bool touched = false;
    int touchX = 0;
    int touchY = 0;
    // ...and it is that of the console this pad is (paired_pads.hpp), not of this one.
    bool ownTouch = false;
};

inline constexpr int kTouchWidth = 1280;
inline constexpr int kTouchHeight = 720;

// **The pads' ids**: the handheld controls first, because in the hand they are
// Player 1's unless somebody says otherwise, then the console's No. 1 to No. 8,
// then the consoles that are connected as gamepads (paired_pads.hpp).
inline constexpr int kPadHandheld = 0;
inline constexpr int kConsolePads = 9;
inline constexpr int kPadPaired = kConsolePads;
inline constexpr int kPairedPads = 4;
inline constexpr int kPadCount = kConsolePads + kPairedPads;
static_assert(kPadCount <= play::kMaxPads);

// What a pad is, for its picture: `play::PadInfo::kind`.
enum class PadKind : u8 {
    JoyConPair,
    JoyConLeft,  // a pair whose other half is off
    JoyConRight,
    JoyCon2Pair,
    JoyCon2Left,
    JoyCon2Right,
    Pro,  // and anything else with a full set of buttons
    Switch1,  // a whole console, as a gamepad
    Switch2,
};

// Whether the pad has a Joy-Con of that side, of either kind.
bool padHasJoyCon(const play::PadInfo& pad, bool right);

// Brings up the pads and the touch screen. Cheap, and safe to call once.
void inputInit();
// Reads every pad. Once a frame, before any of the below.
void inputPoll();
// **What a paired console holds down this frame**, or null once it is gone.
// `index` counts them from zero. After `inputPoll`, once a frame.
void inputSetPaired(int index, const play::PadInfo* info, const PadStatus& status);
// The pads connected, into `out` (room for `kPadCount`), and how many there are.
int inputPads(play::PadInfo* out);
// Whether `pad` pressed any button or pushed a stick this frame.
bool inputPressed(int pad);
// Whether `pad` holds all of `buttons`, since this frame: together, whichever
// came down last.
bool inputCombo(int pad, u32 buttons);
// Whether it is still holding one.
bool inputHeld(int pad);
// One pad's state into `*out` -- nothing held for -1 -- and the touch screen's,
// which is the console's and not a pad's, unless the pad is a console and has a
// finger on its own.
void inputRead(int pad, PadStatus* out);

// **The mouse**, one frame of it: a USB mouse on either console, whatever the
// settings say, and on a Switch 2 also a Joy-Con 2 slid along a surface.
//
// On a Switch 2 it is the console's Nmouse service (libounce
// `hidInitializeNmouse`) and the pointer is the service's **merged** one, fed by
// a standard mouse and by the **one Joy-Con the setting names**, if it names
// one. A Joy-Con's buttons are not read here at all: they are the pad's, and
// the app gives the chosen side's ZR / ZL and R / L their pointer meanings
// itself. A Switch 1 has the older `hidGetMouseStates` and a USB mouse alone.
// `mouseButtons` and `wheel` are a standard mouse's on both.
struct MouseStatus {
    // A pointer to read. A Joy-Con held in the air is one, and reports no
    // movement: the sensor only tracks against a surface.
    bool present = false;
    // Where the pointer is, 0..1 across and down the screen.
    float x = 0.5f, y = 0.5f;
    // How far it moved since the last read, in the service's counts (which are
    // not known to be the same size on the two consoles): +X right,
    // +Y **down** (the screen's axes).
    float dx = 0.0f, dy = 0.0f;
    u32 mouseButtons = 0;   // a standard mouse's, HidMouseButton bits held
    int wheel = 0;          // a standard mouse's wheel this frame, + is up
};

// The bits of `MouseStatus::mouseButtons`.
inline constexpr u32 MOUSE_BUTTON_LEFT = HidMouseButton_Left;
inline constexpr u32 MOUSE_BUTTON_RIGHT = HidMouseButton_Right;

// Brings the mouse up, with a standard mouse and the named hand's Joy-Con (none
// for Off) as the pointer's sources. Cheap when nothing changed, so it is called
// every frame; a failure is logged once and leaves the mouse off for the run. A
// Switch 1 has no Joy-Con mouse and ignores the hand.
void mouseEnable(settings::MouseMode hand);
// The Joy-Con that is pointing, which is the hand asked for only where there is
// one: always Off on a Switch 1, whose settings file may still name a hand.
settings::MouseMode mouseHand();
// Gives the service back, before exit.
void mouseShutdown();
// One frame of it, or a `MouseStatus` with nothing present when there is no
// mouse to read.
void mouseRead(MouseStatus* out);
// Puts the pointer in the middle of the screen. True when the next read's
// movement may be that jump rather than the hand, and is not to be used.
bool mouseCentre();

}  // namespace mc::nx
