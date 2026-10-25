#pragma once

// The console's clocks. `armGetSystemTick` is the 19.2 MHz counter that was
// `OSGetSystemTime` on the Wii U; the wall clock is POSIX time, which libnx
// keeps from the system's own.

#include "core/util/types.hpp"

#include <switch.h>

#include <ctime>

namespace mc::nx {

// Monotonic nanoseconds. The tick counter runs at 19.2 MHz, so a nanosecond is
// 625/12 of a tick; multiplying first would overflow after a day of uptime, so
// whole seconds and the remainder are converted apart.
inline i64 monotonicNanos()
{
    const u64 ticks = armGetSystemTick();
    const u64 freq = armGetSystemTickFreq();
    return i64((ticks / freq) * 1000000000ull + (ticks % freq) * 1000000000ull / freq);
}

inline double secondsSince(i64 startNanos)
{
    return double(monotonicNanos() - startNanos) / 1e9;
}

// Java's `System.currentTimeMillis()`, which is what level.dat's LastPlayed holds.
inline i64 nowMillis()
{
    return i64(std::time(nullptr)) * 1000LL;
}

}  // namespace mc::nx
