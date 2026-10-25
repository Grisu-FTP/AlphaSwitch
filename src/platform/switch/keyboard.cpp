#include "platform/switch/keyboard.hpp"

#include "platform/switch/log.hpp"

#include <switch.h>

#include <cstring>

namespace mc::nx {

bool Keyboard::open(const std::string& initial, int maxLength)
{
    if (visible_) {
        return true;
    }
    initial_ = initial;
    maxLength_ = maxLength > 0 && maxLength < 500 ? maxLength : 500;
    visible_ = true;
    return true;
}

Keyboard::Result Keyboard::update(PadStatus*, std::string* text)
{
    if (!visible_) {
        return Result::None;
    }
    visible_ = false;

    SwkbdConfig keyboard;
    if (R_FAILED(swkbdCreate(&keyboard, 0))) {
        logPrintf("keyboard: swkbd would not start");
        return Result::Cancel;
    }
    swkbdConfigMakePresetDefault(&keyboard);
    swkbdConfigSetInitialText(&keyboard, initial_.c_str());
    swkbdConfigSetStringLenMax(&keyboard, u32(maxLength_));
    swkbdConfigSetBlurBackground(&keyboard, true);

    // The applet writes UTF-8 and a NUL; five hundred bytes is what a sign (four
    // lines of fifteen) or a chat line (a1.1.2's hundred) ever needs.
    char out[2048] = {};
    const Result rc = R_SUCCEEDED(swkbdShow(&keyboard, out, sizeof(out) - 1)) ? Result::Ok
                                                                                : Result::Cancel;
    swkbdClose(&keyboard);
    if (rc == Result::Ok) {
        *text = out;
    }
    return rc;
}

}  // namespace mc::nx
