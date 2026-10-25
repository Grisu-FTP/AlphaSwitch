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

}  // namespace mc::nx
