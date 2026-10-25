#pragma once

// The console log: one line at a time to the SD card's log file and to stdout,
// which nxlink forwards to a PC when the title is launched with `nxlink -s`.
// What `WHBLogPrintf` was on the Wii U.

namespace mc::nx {

// Opens `<root>/log.txt`, truncating the last run's. Safe to skip: logging
// before it only reaches stdout.
void logOpen(const char* root);
void logClose();
// Writes what is buffered. Once a second from the main loop, so a crash loses
// at most that, and never inside a frame that is trying to be fast.
void logFlush();
void logPrintf(const char* format, ...) __attribute__((format(printf, 1, 2)));

}  // namespace mc::nx
