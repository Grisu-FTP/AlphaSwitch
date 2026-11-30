#include "platform/switch/splash_defaults.hpp"

#include "core/texture/splash_text.hpp"
#include "version_config.hpp"

#include <ctime>

namespace mc::nx {

void defaultSplashes(std::vector<std::string>* out)
{
    static const char* const kList[] = {
        "Now on Switch!",
        "Also try AlphaU!",
        "Also try 3DAlpha!",
        "Ported to AArch64!",
        "Uses libnx!",
        "Not on the eShop",
        "Pre-beta!",
        "Seed-exact!",
        "AI Slop :(",
        "OpenGL 4.5!",
        "Cube Game, not GameCube!",
        "No RTTI, no exceptions! ;)",
        "Beta than ever!",
        "Lots of sleepless nights!",
        "Settings -> Texture Packs -> Extract Jar",
        "Sheep happens!",
    };
    out->clear();
    for (const char* s : kList) {
        out->emplace_back(s);
    }

    // The target's own resolution and frame rate, one line each.
#ifdef __SWITCH2__
    out->emplace_back("Playable at 4K!");
    out->emplace_back("Playable at 120 FPS!");
#else
    out->emplace_back("Playable at 1080p!");
    out->emplace_back("Playable at 60 FPS!");
#endif

    // Only a version without a Nether can claim it never heard of it. Keyed on
    // the generated feature flag, not on the version string.
    if (!mcver::kHasNether) {
        out->emplace_back("Nether heard of it!");
    }

    // Advent season: three entries, so it is three times as likely as any
    // other line while the season lasts.
    time_t now = time(nullptr);
    tm local{};
    if (localtime_r(&now, &local) != nullptr
        && texture::isAdventSeason(local.tm_mon + 1, local.tm_mday)) {
        for (int i = 0; i < 3; ++i) {
            out->emplace_back("Hoe, Hoe, Hoe!");
        }
    }
}

}  // namespace mc::nx
