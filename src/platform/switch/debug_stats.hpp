#pragma once

// The debug overlay's switches and the one thing behind them that needs a
// machine to ask: the performance readout.
//
// **Nothing here runs unless its row is on.** `DebugOptions` is three bools,
// all off at boot and never saved; `DebugStats` owns no thread, no service
// session and no timer until `setPerformance(true)`, and gives every one of
// them back on `setPerformance(false)`. The coordinates and the entity count
// cost nothing to hold -- the app reads them from the game only while their
// row is on.
//
// What the performance rows read, and from where:
//   CPU, per core   idle ticks (`svcGetInfo(IdleTickCount)`), which the kernel
//                   only answers for the *calling thread's own core* -- so one
//                   small sleeping thread is pinned to each core while the row
//                   is on. Utilisation = 1 - idle / elapsed over the last
//                   second, the whole core and not just this process. A core
//                   the application may not run a thread on reads "n/a".
//   RAM             the game's heap: total less what malloc can still give out
//                   (`memory.hpp`). Not the kernel's per-process figure, which
//                   counts the whole mapped heap as used.
//                   (Switch 2: its six cores, 0-5.)
//   GPU             Switch 1 only. libounce has no GPU load counter, so the
//                   Switch 2 row reads "n/a". The nvgpu PMU's load counter, per mille, through
//                   `/dev/nvhost-ctrl-gpu`; "n/a" if the node will not open.

#include "core/util/types.hpp"

namespace mc::nx {

struct DebugOptions {
    bool coordinates = false;
    bool entities = false;
    bool performance = false;

    bool any() const { return coordinates || entities || performance; }
};

class DebugStats {
public:
#ifdef __SWITCH2__
    static constexpr int kCores = 6;  // a Switch 2 game owns cores 0-5
#else
    static constexpr int kCores = 3;  // an application owns cores 0-2; 3 is the system's
#endif

    struct Snapshot {
        int cpu[kCores];  // percent, or -1: not available
        usize ramUsed = 0;
        usize ramTotal = 0;
        int gpu = -1;  // percent, or -1
        Snapshot()
        {
            for (int& c : cpu) {
                c = -1;
            }
        }
        // Frames per second over the last sample window, or -1 before the
        // first window has closed. Counted from `update`'s own calls, so it is
        // the rate the overlay is drawn at -- which is the rate frames are.
        float fps = -1.0f;
    };

    ~DebugStats() { setPerformance(false); }

    // Starts or stops everything the performance rows need. Idempotent.
    void setPerformance(bool on);
    bool performance() const { return running_; }

    // Once a frame while the rows are on; a clock read and a return on all but
    // one frame a second. Does nothing when they are off.
    void update(i64 nowNanos);

    const Snapshot& snapshot() const { return snapshot_; }

    struct Impl;  // the threads and the nvgpu node; public for the sampler's entry point

private:
    Impl* impl_ = nullptr;
    bool running_ = false;
    i64 nextSample_ = 0;
    i64 windowStart_ = 0;  // when the current fps window opened; 0 until one has
    int windowFrames_ = 0;
    Snapshot snapshot_;
};

}  // namespace mc::nx
