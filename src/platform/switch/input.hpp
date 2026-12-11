#pragma once

// The controls, as the rest of the platform layer reads them: one snapshot per
// frame of the buttons, the sticks and the touch screen. What `VPADStatus` was
// on the Wii U.
//
// **Whatever the player is holding is the one pad.** libnx's `PadState` merges
// player 1 and the handheld controls (`padInitializeDefault`), so a Joy-Con grip,
// a Pro Controller and the console's own buttons all arrive here as the same
// layout -- and the layout is Nintendo's own on every one, which is why the Wii
// U's A/B/X/Y and ZL/ZR carry over without a table.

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
};

inline constexpr int kTouchWidth = 1280;
inline constexpr int kTouchHeight = 720;

// Brings up the pad and the touch screen. Cheap, and safe to call once.
void inputInit();
// Samples both into `*out`.
void inputRead(PadStatus* out);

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
