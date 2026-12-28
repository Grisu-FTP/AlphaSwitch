#include "platform/switch/input.hpp"

#include "platform/switch/log.hpp"

#include <algorithm>
#include <cstring>

namespace mc::nx {
namespace {

PadState gPads[kConsolePads];
PadStatus gPaired[kPairedPads];
play::PadInfo gInfo[kPadCount];
bool gConnected[kPadCount] = {};
bool gReady = false;

HidNpadIdType npadOf(int pad)
{
    return pad == kPadHandheld ? HidNpadIdType_Handheld : HidNpadIdType(HidNpadIdType_No1 + pad - 1);
}

bool onConsole(int pad)
{
    return gReady && pad >= 0 && pad < kConsolePads;
}

// Null for one that is not a paired console.
const PadStatus* paired(int pad)
{
    return pad >= kPadPaired && pad < kPadCount && gConnected[pad] ? &gPaired[pad - kPadPaired]
                                                                   : nullptr;
}

float axis(s32 raw)
{
    // libnx reports -32767..32767; the dead zone is the app's to apply.
    const float v = float(raw) / 32767.0f;
    return v < -1.0f ? -1.0f : (v > 1.0f ? 1.0f : v);
}

// The console's colours are bytes R, G, B, A in memory; ours 0xRRGGBB.
u32 rgbOf(u32 colour)
{
    return (colour & 0xFFu) << 16 | (colour & 0xFF00u) | ((colour >> 16) & 0xFFu);
}

// **A Joy-Con 2 says nothing about itself** in what libounce can read: the style
// and the device type are the first Joy-Con's. What it has and the first has not
// is the mouse, so a Joy-Con with an Nmouse device is one. On the console itself
// nothing else fits.
bool isJoyCon2(int pad)
{
#ifdef __SWITCH2__
    if (pad == kPadHandheld) {
        return true;
    }
    HidNmouseHandle handles[HID_NMOUSE_HANDLES_PER_NPAD] = {};
    s32 total = 0;
    return R_SUCCEEDED(hidGetNmouseHandles(handles, HID_NMOUSE_HANDLES_PER_NPAD, npadOf(pad), &total))
           && total > 0;
#else
    (void)pad;
    return false;
#endif
}

// **The colour of a Joy-Con 2 is not its body's**: that is black on all of them,
// and the blue or red is on the stick and the rail. The console keeps it apart,
// in the Npad shared memory behind what libounce names, as three colours for an
// icon (the SDK's NpadJoyIconDecorationColor: button, outline, decoration).
struct JoyIconColours {
    u32 attribute;  // HidColorAttribute
    struct Side {
        u32 button, outline, decoration, unknown;
    } side[2];  // left, right
};
constexpr usize kJoyIconColours = 0x4400;  // in an Npad's entry
static_assert(sizeof(JoyIconColours) == 0x24);
static_assert(sizeof(HidNpadInternalState) <= kJoyIconColours);
static_assert(sizeof(HidNpadSharedMemoryEntry) == 0x5000);

// False where the console has not said them, or is too old to.
bool joyIconColours(int pad, JoyIconColours* out)
{
    const auto* memory = static_cast<const HidSharedMemory*>(hidGetSharedmemAddr());
    if (memory == nullptr) {
        return false;
    }
    // No. 1 to No. 8, then the handheld controls.
    const HidNpadSharedMemoryEntry& entry =
        memory->npad.entries[pad == kPadHandheld ? 8 : pad - 1];
    std::memcpy(out, reinterpret_cast<const u8*>(&entry) + kJoyIconColours, sizeof(*out));
    return out->attribute == HidColorAttribute_Ok;
}

// How far a 0xRRGGBB colour is from grey.
int colourfulness(u32 rgb)
{
    const int r = int(rgb >> 16 & 0xFFu), g = int(rgb >> 8 & 0xFFu), b = int(rgb & 0xFFu);
    return std::max({r, g, b}) - std::min({r, g, b});
}

// The accent: the decoration, unless another of the three has more colour.
u32 accentOf(const JoyIconColours::Side& side)
{
    u32 best = rgbOf(side.decoration);
    for (const u32 other : {rgbOf(side.outline), rgbOf(side.button)}) {
        if (colourfulness(other) > colourfulness(best)) {
            best = other;
        }
    }
    return best;
}

// **`isJoyCon2`, asked only when the controller changes**: it is a call to the system, and
// this is every pad of every frame. What stands for the controller is all in shared memory:
// its style, what is attached, and the colours of its body, which tell a pair swapped for
// another while the console slept. The device may turn up a little after the controller
// does, so a "no" is asked again for the first two seconds.
struct KnownPad {
    bool valid = false;
    bool second = false;
    u32 style = 0, attributes = 0, left = 0, right = 0;
    int asksLeft = 0;
};
KnownPad gKnown[kConsolePads];
constexpr int kAsksAfterChange = 120;

bool knownJoyCon2(int pad, u32 style, u32 attributes)
{
    HidNpadControllerColor colours[2] = {};
    if (R_FAILED(hidGetNpadControllerColorSplit(npadOf(pad), &colours[0], &colours[1]))) {
        colours[0] = colours[1] = HidNpadControllerColor{};
    }
    KnownPad& known = gKnown[pad];
    if (!known.valid || known.style != style || known.attributes != attributes
        || known.left != colours[0].main || known.right != colours[1].main) {
        known = KnownPad{true, false, style, attributes, colours[0].main, colours[1].main,
                         kAsksAfterChange};
    }
    if (!known.second && known.asksLeft > 0) {
        --known.asksLeft;
        known.second = isJoyCon2(pad);
    }
    return known.second;
}

// What the pad is and the colours it has, from its style and what is attached.
play::PadInfo describe(int pad)
{
    const HidNpadIdType npad = npadOf(pad);
    const u32 style = padGetStyleSet(&gPads[pad]);
    const u32 attributes = padGetAttributes(&gPads[pad]);
    play::PadInfo info;
    info.id = u8(pad);
    bool left = false, right = false;
    if ((style & (HidNpadStyleTag_NpadHandheld | HidNpadStyleTag_NpadJoyDual)) != 0) {
        left = (attributes & HidNpadAttribute_IsLeftConnected) != 0;
        right = (attributes & HidNpadAttribute_IsRightConnected) != 0;
        if (!left && !right) {
            left = right = true;
        }
    }
    HidNpadControllerColor colours[2] = {};
    if (!left && !right) {
        info.kind = u8(PadKind::Pro);
        if (R_SUCCEEDED(hidGetNpadControllerColorSingle(npad, &colours[0]))) {
            info.colour[0] = info.colour[1] = rgbOf(colours[0].main);
        }
        return info;
    }
    const bool second = knownJoyCon2(pad, style, attributes);
    info.kind = u8(left && right ? (second ? PadKind::JoyCon2Pair : PadKind::JoyConPair)
                   : left        ? (second ? PadKind::JoyCon2Left : PadKind::JoyConLeft)
                                 : (second ? PadKind::JoyCon2Right : PadKind::JoyConRight));
    if (second) {
        // None rather than the body's black: the dot would be the same grey on
        // every one, and a colour that changes a frame later looks like another
        // controller to `PlayerSlots`.
        JoyIconColours icon = {};
        if (joyIconColours(pad, &icon)) {
            info.colour[0] = left ? accentOf(icon.side[0]) : 0u;
            info.colour[1] = right ? accentOf(icon.side[1]) : 0u;
        }
        return info;
    }
    if (R_SUCCEEDED(hidGetNpadControllerColorSplit(npad, &colours[0], &colours[1]))) {
        info.colour[0] = left ? rgbOf(colours[0].main) : 0u;
        info.colour[1] = right ? rgbOf(colours[1].main) : 0u;
    }
    return info;
}

}  // namespace

bool padHasJoyCon(const play::PadInfo& pad, bool right)
{
    switch (PadKind(pad.kind)) {
    case PadKind::JoyConPair:
    case PadKind::JoyCon2Pair:
        return true;
    case PadKind::JoyConLeft:
    case PadKind::JoyCon2Left:
        return !right;
    case PadKind::JoyConRight:
    case PadKind::JoyCon2Right:
        return right;
    case PadKind::Pro:
    case PadKind::Switch1:
    case PadKind::Switch2:
        break;
    }
    return false;
}

void inputInit()
{
    if (gReady) {
        return;
    }
    // **All eight, whatever the game has room for**: a controller the console is
    // not told to expect is one it disconnects, and the Controllers screen could
    // never show it.
    //
    // **Joy-Cons in pairs only**: one on its side has no second stick to look
    // with, so it is not offered, and the console pairs them itself.
    padConfigureInput(8, HidNpadStyleSet_NpadFullCtrl);
    for (int pad = 0; pad < kConsolePads; ++pad) {
        padInitializeWithMask(&gPads[pad], u64(1) << u32(npadOf(pad)));
    }
    hidInitializeTouchScreen();
    gReady = true;
}

void inputPoll()
{
    if (!gReady) {
        return;
    }
    for (int pad = 0; pad < kConsolePads; ++pad) {
        padUpdate(&gPads[pad]);
        const bool connected = padIsConnected(&gPads[pad]);
        if (!connected) {
            if (gConnected[pad]) {
                logPrintf("pad %d: gone", pad);
            }
            gConnected[pad] = false;
            gKnown[pad].valid = false;
            continue;
        }
        const play::PadInfo now = describe(pad);
        const play::PadInfo& was = gInfo[pad];
        if (!gConnected[pad] || now.kind != was.kind || now.colour[0] != was.colour[0]
            || now.colour[1] != was.colour[1]) {
            logPrintf("pad %d: style 0x%x attributes 0x%x device 0x%x kind %d colours %06x %06x",
                      pad, unsigned(padGetStyleSet(&gPads[pad])),
                      unsigned(padGetAttributes(&gPads[pad])),
                      unsigned(hidGetNpadDeviceType(npadOf(pad))), int(now.kind),
                      unsigned(now.colour[0]), unsigned(now.colour[1]));
            JoyIconColours icon = {};
            if (padHasJoyCon(now, false) || padHasJoyCon(now, true)) {
                const bool said = joyIconColours(pad, &icon);
                logPrintf("pad %d: icon colours %s, left %08x %08x %08x right %08x %08x %08x", pad,
                          said ? "ok" : "none", unsigned(icon.side[0].button),
                          unsigned(icon.side[0].outline), unsigned(icon.side[0].decoration),
                          unsigned(icon.side[1].button), unsigned(icon.side[1].outline),
                          unsigned(icon.side[1].decoration));
            }
        }
        gInfo[pad] = now;
        gConnected[pad] = true;
    }
}

void inputSetPaired(int index, const play::PadInfo* info, const PadStatus& status)
{
    const int pad = kPadPaired + index;
    if (gConnected[pad] != (info != nullptr)) {
        logPrintf("pad %d: %s", pad, info != nullptr ? "a paired console" : "gone");
    }
    gConnected[pad] = info != nullptr;
    gPaired[index] = info != nullptr ? status : PadStatus{};
    if (info != nullptr) {
        gInfo[pad] = *info;
        gInfo[pad].id = u8(pad);
    }
}

int inputPads(play::PadInfo* out)
{
    int count = 0;
    for (int pad = 0; pad < kPadCount; ++pad) {
        if (gConnected[pad]) {
            out[count++] = gInfo[pad];
        }
    }
    return count;
}

bool inputPressed(int pad)
{
    if (const PadStatus* status = paired(pad)) {
        return status->trigger != 0;
    }
    return onConsole(pad) && padGetButtonsDown(&gPads[pad]) != 0;
}

bool inputCombo(int pad, u32 buttons)
{
    if (const PadStatus* status = paired(pad)) {
        return (status->hold & buttons) == buttons && (status->trigger & buttons) != 0;
    }
    return onConsole(pad)
           && (u32(padGetButtons(&gPads[pad])) & buttons) == buttons
           && (u32(padGetButtonsDown(&gPads[pad])) & buttons) != 0;
}

bool inputHeld(int pad)
{
    if (const PadStatus* status = paired(pad)) {
        return status->hold != 0;
    }
    return onConsole(pad) && padGetButtons(&gPads[pad]) != 0;
}

void inputRead(int pad, PadStatus* out)
{
    *out = PadStatus{};
    if (!gReady) {
        return;
    }
    if (const PadStatus* status = paired(pad)) {
        *out = *status;
        if (out->touched) {
            out->ownTouch = true;
            return;
        }
    } else if (onConsole(pad)) {
        const PadState& state = gPads[pad];
        out->hold = u32(padGetButtons(&state));
        out->trigger = u32(padGetButtonsDown(&state));
        out->release = u32(padGetButtonsUp(&state));
        const HidAnalogStickState left = padGetStickPos(&state, 0);
        const HidAnalogStickState right = padGetStickPos(&state, 1);
        out->leftStick = {axis(left.x), axis(left.y)};
        out->rightStick = {axis(right.x), axis(right.y)};
    }

    HidTouchScreenState touch = {};
    if (hidGetTouchScreenStates(&touch, 1) > 0 && touch.count > 0) {
        out->touched = true;
        out->touchX = int(touch.touches[0].x);
        out->touchY = int(touch.touches[0].y);
    }
}

}  // namespace mc::nx

// ---------------------------------------------------------------------------
// The mouse: the Switch 2's Nmouse, the Switch 1's hid mouse. See `MouseStatus`.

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
bool gMouseFailed = false;  // asked for once and refused; not asked again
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
// drag the pointer too -- and no hand at all for Off. A standard mouse is a
// source whatever the setting is.
void selectSource(settings::MouseMode mode)
{
    const u32 joy = mode == settings::MouseMode::Left    ? u32(HidNmouseType_JoyLeft)
                    : mode == settings::MouseMode::Right ? u32(HidNmouseType_JoyRight)
                                                         : 0u;
    const Result set = hidSetMergedNmouseSourceTypes(joy | HidNmouseType_StandardMouse);
    if (R_FAILED(set)) {
        logPrintf("mouse: merged source types failed 0x%x", unsigned(set));
    }
    // What the other hand moved before the switch is not a turn.
    gMerged.primed = false;
}

}  // namespace

void mouseEnable(settings::MouseMode hand)
{
    if (gMouseFailed || (gMouseOn && hand == gMouseSide)) {
        return;
    }
    if (gMouseOn) {
        // Only the hand changed.
        gMouseSide = hand;
        selectSource(hand);
        return;
    }
    const Result rc = hidInitializeNmouse(nullptr, 0, kAreaWidth, kAreaHeight,
                                          HidNmousePointerType_Default);
    if (R_FAILED(rc)) {
        logPrintf("mouse: hidInitializeNmouse failed 0x%x", unsigned(rc));
        gMouseFailed = true;
        return;
    }
    gMouseOn = true;
    gMouseSide = hand;
    selectSource(hand);
    gRefresh = 0;
    logPrintf("mouse: on");
}

settings::MouseMode mouseHand()
{
    return gMouseSide;
}

void mouseShutdown()
{
    if (!gMouseOn) {
        return;
    }
    const Result rc = hidFinalizeNmouse();
    if (R_FAILED(rc)) {
        logPrintf("mouse: hidFinalizeNmouse failed 0x%x", unsigned(rc));
    }
    gMouseOn = false;
    gMouseSide = settings::MouseMode::Off;
    gMerged = Device{};
    gStandard = Device{};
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
        // With no hand pointing, the merged pointer is only there for a
        // standard mouse, and without one there is nothing to point.
        out->present = gMouseSide != settings::MouseMode::Off || gStandard.valid;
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

bool mouseCentre()
{
    if (gMouseOn && gMerged.valid) {
        hidSetNmousePointerPosition(gMerged.handle, kAreaWidth / 2, kAreaHeight / 2);
    }
    return true;
}

#else

namespace {

// What the service's own pointer is clamped to, and so what a count of its
// movement is a pixel of.
constexpr float kAreaWidth = 1280.0f;
constexpr float kAreaHeight = 720.0f;
// The service keeps 16 samples, one every 8 ms or so.
constexpr size_t kSamples = 16;

bool gMouseOn = false;
bool gPrimed = false;  // gLastSample means something
u64 gLastSample = 0;   // the newest sampling number already counted
// **The pointer is kept here and not read from the service**, which clamps its
// own at the screen's edge and has no call to move it. The movement is not
// clamped, so a turn never runs out of table and the centre is ours to set.
float gPointerX = kAreaWidth * 0.5f;
float gPointerY = kAreaHeight * 0.5f;
HidMouseState gStates[kSamples];

float clampTo(float v, float high)
{
    return v < 0.0f ? 0.0f : (v > high ? high : v);
}

}  // namespace

void mouseEnable(settings::MouseMode)
{
    if (gMouseOn) {
        return;
    }
    hidInitializeMouse();
    gMouseOn = true;
    logPrintf("mouse: on");
}

settings::MouseMode mouseHand()
{
    return settings::MouseMode::Off;
}

// Nothing is held: the samples are in hid's own shared memory.
void mouseShutdown() {}

void mouseRead(MouseStatus* out)
{
    *out = MouseStatus{};
    if (!gMouseOn) {
        return;
    }
    const size_t total = hidGetMouseStates(gStates, kSamples);  // newest first
    if (total == 0 || (gStates[0].attributes & HidMouseAttribute_IsConnected) == 0) {
        gPrimed = false;
        return;
    }
    // **The first read counts nothing**, as on the Switch 2: what the mouse did
    // before it was looked at is not a turn. Nor does one whose numbering has
    // started again.
    if (!gPrimed || gStates[0].sampling_number < gLastSample) {
        gPrimed = true;
        gLastSample = gStates[0].sampling_number;
    }
    for (size_t i = 0; i < total && gStates[i].sampling_number > gLastSample; ++i) {
        out->dx += float(gStates[i].delta_x);
        out->dy += float(gStates[i].delta_y);
        // **An ordinary wheel comes in on the X field** (moonlight-nx found the
        // same), whatever libnx's names say. Y is taken too, should a mouse or
        // a firmware use it; only the sign is used.
        out->wheel += gStates[i].wheel_delta_x != 0 ? gStates[i].wheel_delta_x
                                                    : gStates[i].wheel_delta_y;
    }
    gLastSample = gStates[0].sampling_number;
    gPointerX = clampTo(gPointerX + out->dx, kAreaWidth);
    gPointerY = clampTo(gPointerY + out->dy, kAreaHeight);
    out->present = true;
    out->x = gPointerX / kAreaWidth;
    out->y = gPointerY / kAreaHeight;
    out->mouseButtons = gStates[0].buttons;
}

bool mouseCentre()
{
    gPointerX = kAreaWidth * 0.5f;
    gPointerY = kAreaHeight * 0.5f;
    return false;
}

#endif

}  // namespace mc::nx
