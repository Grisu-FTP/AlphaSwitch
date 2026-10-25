#pragma once

// Where each background thread runs on the Switch.
//
// `core/util/worker.hpp` is the seam and explains why it exists; this is the
// Switch's answer to it. Without one, every `std::thread` goes through newlib's
// `pthread_create`, which libnx gives the main thread's priority and no say in
// which core it lands on.
//
//   Generation  any core, main priority. Pure CPU for tens of milliseconds at a
//               time -- terrain, population, the relighter behind them.
//   Audio       any core, one step above the main thread. CPU-bound like
//               Generation but with a deadline nothing else here has: a decode
//               that misses its audio buffer is audible at once.
//   Io          any core, one step below. It is blocked in a file system round
//               trip nearly all of its life.
//   Net         any core, one step below, beside Io. Blocked in `poll`.
//
// An application owns three of the Switch's four A57 cores; the fourth belongs
// to the system. The scheduler spreads the rest, and a pinned core would only be
// a wrong guess when the console is in handheld mode with its clocks down.
//
// Installed once, before any world opens, because `setWorkerThreadOps` is
// process-wide.

namespace mc::nx {

void installWorkerThreadOps();

}  // namespace mc::nx
