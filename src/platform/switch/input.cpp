#include "platform/switch/input.hpp"

#include "platform/switch/log.hpp"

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

// ---------------------------------------------------------------------------
// The Switch 2's Nmouse. See `MouseStatus`.

namespace mc::nx {

#ifdef __SWITCH2__
namespace {

// **The pointer area the service scales its samples to.** Fixed rather than the
// window's, so a dock or an undock does not have to re-register it, and the
// app divides by it: `MouseStatus::x`/`y` are fractions of the screen.
constexpr s32 kAreaWidth = 1920;
constexpr s32 kAreaHeight = 1080;
// The service keeps 16 samples a device; a frame at 30 fps has seen fewer.
constexpr size_t kSamples = 16;
// Frames between asking the service again which devices there are: a Joy-Con
// or a mouse plugged in mid-game shows up within half a second.
constexpr int kHandleRefreshFrames = 30;

struct Device {
    HidNmouseHandle handle{};
    bool valid = false;
    u64 lastSample = 0;  // the newest sampling number already counted
    bool primed = false; // lastSample means something
};

bool gMouseOn = false;
settings::MouseMode gMouseSide = settings::MouseMode::Off;
Device gMerged;
Device gStandard;
int gRefresh = 0;
HidNmouseStateWithDelta gStates[kSamples];

void refreshHandle(Device* device, Result (*query)(HidNmouseHandle*))
{
    HidNmouseHandle handle{};
    if (R_FAILED(query(&handle))) {
        device->valid = false;
        device->primed = false;
        return;
    }
    if (!device->valid || handle.handle != device->handle.handle) {
        device->handle = handle;
        device->valid = true;
        device->primed = false;
    }
}

// Reads a device's samples into `gStates`, newest first, and returns how many
// there are; `*fresh` is how many of them (from the front) arrived since the
// last call, which is what a frame sums its movement and wheel over.
size_t readDevice(Device* device, size_t* fresh)
{
    *fresh = 0;
    if (!device->valid) {
        return 0;
    }
    size_t total = 0;
    if (R_FAILED(hidGetNmouseStatesWithDelta(device->handle, gStates, kSamples, &total))) {
        // A device that went away; asked about again at the next refresh.
        device->valid = false;
        device->primed = false;
        return 0;
    }
    if (total == 0) {
        return 0;
    }
    if (!device->primed) {
        // **The first read counts nothing**: whatever the device did before
        // the mode was on, or before it was plugged in, is not a turn.
        device->primed = true;
        device->lastSample = gStates[0].sampling_number;
        return total;
    }
    while (*fresh < total && gStates[*fresh].sampling_number > device->lastSample) {
        ++*fresh;
    }
    device->lastSample = gStates[0].sampling_number;
    return total;
}

// **One Joy-Con's sensor, never both**: the hand the setting names, so the
// other Joy-Con resting on the table or moving with the other hand does not
// drag the pointer too. A standard mouse is a source either way.
void selectSource(settings::MouseMode mode)
{
    const u32 joy = mode == settings::MouseMode::Left ? u32(HidNmouseType_JoyLeft)
                                                      : u32(HidNmouseType_JoyRight);
    const Result set = hidSetMergedNmouseSourceTypes(joy | HidNmouseType_StandardMouse);
    if (R_FAILED(set)) {
        logPrintf("mouse: merged source types failed 0x%x", unsigned(set));
    }
    // What the other hand moved before the switch is not a turn.
    gMerged.primed = false;
}

}  // namespace

void mouseEnable(settings::MouseMode mode)
{
    const bool on = mode != settings::MouseMode::Off;
    if (on == gMouseOn && mode == gMouseSide) {
        return;
    }
    if (on && gMouseOn) {
        // Only the hand changed.
        gMouseSide = mode;
        selectSource(mode);
        return;
    }
    if (!on) {
        const Result rc = hidFinalizeNmouse();
        if (R_FAILED(rc)) {
            logPrintf("mouse: hidFinalizeNmouse failed 0x%x", unsigned(rc));
        }
        gMouseOn = false;
        gMouseSide = settings::MouseMode::Off;
        gMerged = Device{};
        gStandard = Device{};
        return;
    }
    const Result rc = hidInitializeNmouse(nullptr, 0, kAreaWidth, kAreaHeight,
                                          HidNmousePointerType_Default);
    if (R_FAILED(rc)) {
        logPrintf("mouse: hidInitializeNmouse failed 0x%x", unsigned(rc));
        return;
    }
    gMouseOn = true;
    gMouseSide = mode;
    selectSource(mode);
    gRefresh = 0;
    logPrintf("mouse: on");
}

bool mouseEnabled()
{
    return gMouseOn;
}

void mouseRead(MouseStatus* out)
{
    *out = MouseStatus{};
    if (!gMouseOn) {
        return;
    }
    // Not every frame: these two are requests to the service, where the
    // samples below are only reads of memory it writes.
    if (gRefresh <= 0) {
        gRefresh = kHandleRefreshFrames;
        refreshHandle(&gMerged, hidGetMergedNmouseHandle);
        refreshHandle(&gStandard, hidGetStandardMouseNmouseHandle);
    }
    --gRefresh;

    size_t fresh = 0;
    size_t total = readDevice(&gMerged, &fresh);
    if (total > 0) {
        const HidNmouseStateWithDelta& now = gStates[0];
        out->present = true;
        out->x = now.width > 1 ? float(now.x) / float(now.width - 1) : 0.5f;
        out->y = now.height > 1 ? float(now.y) / float(now.height - 1) : 0.5f;
        for (size_t i = 0; i < fresh; ++i) {
            out->dx += float(gStates[i].delta_x);
            out->dy += float(gStates[i].delta_y);
        }
    }
    total = readDevice(&gStandard, &fresh);
    if (total > 0) {
        out->mouseButtons = gStates[0].buttons;
        int wheel = 0;
        for (size_t i = 0; i < fresh; ++i) {
            wheel += gStates[i].wheel_delta_y;
        }
        out->wheel = wheel;
    }
}

void mouseCentre()
{
    if (gMouseOn && gMerged.valid) {
        hidSetNmousePointerPosition(gMerged.handle, kAreaWidth / 2, kAreaHeight / 2);
    }
}

#else

// **A Switch 1 has no Nmouse**: the Controls screen does not offer the row, and
// a settings file that says otherwise turns on nothing.
void mouseEnable(settings::MouseMode) {}
bool mouseEnabled()
{
    return false;
}
void mouseRead(MouseStatus* out)
{
    *out = MouseStatus{};
}
void mouseCentre() {}

#endif

}  // namespace mc::nx
