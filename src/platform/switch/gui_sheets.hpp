#pragma once

// core/gui/gui_sheets.hpp, and the one sheet that is this port's alone.

#include "core/gui/gui_sheets.hpp"
#include "platform/switch/gpu.hpp"

#include <vector>

namespace mc::nx {

struct GuiSheets : gui::GuiSheets {
    // The controllers and their icons, our own -- controller_art.hpp.
    Texture controllers;

    bool init(const std::vector<u8>& terrainRgba);
    void shutdown();
};

}  // namespace mc::nx
