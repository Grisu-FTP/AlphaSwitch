#pragma once

// The Switch's own splash texts, shown on the title screen only when the active
// texture pack carries no `title/splashes.txt` of its own.

#include <vector>
#include <string>

namespace mc::nx {

void defaultSplashes(std::vector<std::string>* out);

}  // namespace mc::nx
