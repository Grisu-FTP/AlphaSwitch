#pragma once

// The Switch's own on-screen keyboard (libnx's swkbd applet), for the text rows
// -- Create World's name and seed, the server address, the chat line, a sign line.
//
// The 3DS and Wii U builds reach for the same thing -- the system software's
// keyboard -- rather than drawing letters themselves, and this is that on this
// console. **The difference is that it is modal**: swkbd is a library applet
// that takes the screen and the controls until it is dismissed, so there is
// nothing to Calc every frame or to draw inside a render pass. `open` records
// the request; the next `update` shows the applet, blocks until the player
// answers, and returns the answer.

#include "core/util/types.hpp"

#include <string>

namespace mc::nx {

struct PadStatus;

class Keyboard {
public:
    bool init() { return true; }
    void shutdown() {}

    // Asks for the keyboard over `initial`, at most `maxLength` characters.
    // False when it cannot be shown, which the caller has to know: a row that
    // opens a keyboard and gets nothing is a button that does nothing.
    bool open(const std::string& initial, int maxLength);
    bool visible() const { return visible_; }

    // Withdraws a request that has not been shown yet.
    void close() { visible_ = false; }

    enum class Result { None, Ok, Cancel };
    // Once a frame while a request is up: shows the applet and returns its
    // answer. On Ok, `text` is what was typed.
    Result update(PadStatus* pad, std::string* text);

    // Kept for the shape of the Wii U build's loop; nothing to settle here.
    void settle(const PadStatus*) {}

private:
    bool visible_ = false;
    std::string initial_;
    int maxLength_ = 0;
};

}  // namespace mc::nx
