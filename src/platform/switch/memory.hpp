#pragma once

// What the process knows about its heap, for core's sizing (`planMemory`) and its
// free-heap hint (`setHeapFreeQuery`).
//
// libnx hands the process one heap at startup, sized from the memory the system
// gave it: the whole of the application's share when this runs as an installed
// title, the smaller applet-mode share under the Homebrew Menu's album launch.
// newlib's `malloc` grows into it with `sbrk` and never gives it back, so what is
// free is the part past the break plus whatever `malloc` is holding.

#include "core/util/types.hpp"

namespace mc::nx {

// The heap's whole size.
usize heapTotalBytes();
// What is left of it: past the break, plus the free blocks malloc is keeping.
usize heapFreeBytes();
// True when the Homebrew Menu gave this process an applet's share (the album
// launch) rather than the whole application's: the heap is smaller, and the
// system kills a library applet that overreaches instead of failing an alloc.
bool isAppletMode();
// Installs `heapFreeBytes` as core's free-heap hint. Once, before a world opens.
void installHeapQuery();

}  // namespace mc::nx
