// See gui_sheets.hpp.

#include "platform/switch/gui_sheets.hpp"

#include "platform/switch/controller_art.hpp"

#include "libctru_console_8x8_bin.h"

namespace mc::nx {

bool GuiSheets::init(const std::vector<u8>& terrainRgba)
{
    return gui::GuiSheets::init(&makeTexture, terrainRgba, libctru_console_8x8_bin)
           && buildControllerArt(&controllers);
}

void GuiSheets::shutdown()
{
    gui::GuiSheets::shutdown();
    controllers.destroy();
}

}  // namespace mc::nx
