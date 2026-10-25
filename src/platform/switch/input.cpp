#include "platform/switch/input.hpp"

namespace mc::nx {
namespace {

PadState gPad;
bool gReady = false;

float axis(s32 raw)
{
    // libnx reports -32767..32767; the dead zone is the app's to apply.
    const float v = float(raw) / 32767.0f;
    return v < -1.0f ? -1.0f : (v > 1.0f ? 1.0f : v);
}

}  // namespace

void inputInit()
{
    if (gReady) {
        return;
    }
    padConfigureInput(1, HidNpadStyleSet_NpadStandard);
    padInitializeDefault(&gPad);
    hidInitializeTouchScreen();
    gReady = true;
}

void inputRead(PadStatus* out)
{
    *out = PadStatus{};
    if (!gReady) {
        return;
    }
    padUpdate(&gPad);
    out->hold = u32(padGetButtons(&gPad));
    out->trigger = u32(padGetButtonsDown(&gPad));
    out->release = u32(padGetButtonsUp(&gPad));
    const HidAnalogStickState left = padGetStickPos(&gPad, 0);
    const HidAnalogStickState right = padGetStickPos(&gPad, 1);
    out->leftStick = {axis(left.x), axis(left.y)};
    out->rightStick = {axis(right.x), axis(right.y)};

    HidTouchScreenState touch = {};
    if (hidGetTouchScreenStates(&touch, 1) > 0 && touch.count > 0) {
        out->touched = true;
        out->touchX = int(touch.touches[0].x);
        out->touchY = int(touch.touches[0].y);
    }
}

}  // namespace mc::nx
