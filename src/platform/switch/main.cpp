// Nintendo Switch entry point. Everything is platform/switch/app: the menus, the
// world they open and the frame loop -- see app.hpp. The App is large (the file
// system, the settings and every subsystem's owner), so it lives on the heap
// rather than on a main-thread stack the platform keeps under core's 8 KB frames.
//
// libnx sizes the heap itself, from the memory the process was given: the whole
// of it when this runs as an installed title or under title takeover, and the
// smaller applet-mode budget when the Homebrew Menu launches it from the album.
// A world's section meshes, the chunk cache and the texture packs all live in
// it, so nothing here tries to second-guess that.

#include "platform/switch/app.hpp"

#include <memory>

int main(int, char**)
{
    auto app = std::make_unique<mc::nx::App>();
    return app->run();
}
