#include "platform/switch/log.hpp"

#include <cstdarg>
#include <cstdio>
#include <mutex>

namespace mc::nx {
namespace {

std::FILE* gLog = nullptr;
std::mutex gMutex;

}  // namespace

void logOpen(const char* root)
{
    char path[256];
    std::snprintf(path, sizeof(path), "%s/log.txt", root);
    std::lock_guard<std::mutex> lock(gMutex);
    if (gLog == nullptr) {
        gLog = std::fopen(path, "wb");
        if (gLog != nullptr) {
            // A big block: the SD card writes in sectors and a flush per line
            // was a visible hitch of its own on a frame that had just logged a
            // hitch.
            std::setvbuf(gLog, nullptr, _IOFBF, 16 * 1024);
        }
    }
}

void logClose()
{
    std::lock_guard<std::mutex> lock(gMutex);
    if (gLog != nullptr) {
        std::fclose(gLog);
        gLog = nullptr;
    }
}

void logPrintf(const char* format, ...)
{
    char line[512];
    va_list args;
    va_start(args, format);
    std::vsnprintf(line, sizeof(line), format, args);
    va_end(args);
    std::lock_guard<std::mutex> lock(gMutex);
    std::fprintf(stdout, "%s\n", line);
    if (gLog != nullptr) {
        std::fprintf(gLog, "%s\n", line);
    }
}

void logFlush()
{
    std::lock_guard<std::mutex> lock(gMutex);
    if (gLog != nullptr) {
        std::fflush(gLog);
    }
}

}  // namespace mc::nx
