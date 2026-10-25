#include "platform/switch/worker.hpp"

#include "core/util/types.hpp"
#include "core/util/worker.hpp"
#include "platform/switch/log.hpp"

#include <switch.h>

#include <cstdlib>

namespace mc::nx {
namespace {

// 256 KB. The 3DS gave these 64 KB and the deepest of them -- worldgen's
// population pass -- fitted; the ceiling is quadrupled because this console has
// no reason to be tight about it and because `-Werror=stack-usage=8192` bounds
// only the frame, not the depth.
constexpr usize kStackBytes = 256 * 1024;

// libnx priorities: 0x00 is highest and application threads live in 0x2C's
// neighbourhood, which is where the main thread starts.
constexpr int kMainPriority = 0x2C;

struct Worker {
    Thread thread;
    void (*entry)(void*) = nullptr;
    void* arg = nullptr;
};

void trampoline(void* record)
{
    Worker* worker = static_cast<Worker*>(record);
    worker->entry(worker->arg);
}

struct Placement {
    int priority;
    const char* name;
};

Placement placementFor(WorkerRole role)
{
    switch (role) {
    case WorkerRole::Generation:
        // **Below the main thread**, not level with it: terrain is tens of
        // milliseconds of pure CPU at a time and the frame is the thing that must
        // not wait. At equal priority the scheduler time-slices them, and a
        // generating world stuttered exactly while it was generating.
        return {kMainPriority + 3, "AlphaSwitch generation"};
    case WorkerRole::Audio:
        return {kMainPriority - 1, "AlphaSwitch audio"};
    case WorkerRole::Io:
        return {kMainPriority + 2, "AlphaSwitch chunk I/O"};
    case WorkerRole::Net:
        return {kMainPriority + 2, "AlphaSwitch net"};
    }
    return {kMainPriority, "AlphaSwitch worker"};
}

void* spawn(void (*entry)(void*), void* arg, WorkerRole role)
{
    Worker* worker = static_cast<Worker*>(std::calloc(1, sizeof(Worker)));
    if (worker == nullptr) {
        // Null is the seam's "could not start"; the caller then does the work
        // inline, which is slow and not broken.
        logPrintf("worker: no memory for a %s thread", placementFor(role).name);
        return nullptr;
    }
    worker->entry = entry;
    worker->arg = arg;

    const Placement placement = placementFor(role);
    // cpuid -2: any of the cores the application owns.
    if (R_FAILED(threadCreate(&worker->thread, &trampoline, worker, nullptr, kStackBytes,
                              placement.priority, -2))) {
        logPrintf("worker: %s thread would not start", placement.name);
        std::free(worker);
        return nullptr;
    }
    if (R_FAILED(threadStart(&worker->thread))) {
        logPrintf("worker: %s thread would not run", placement.name);
        threadClose(&worker->thread);
        std::free(worker);
        return nullptr;
    }
    return worker;
}

void join(void* handle)
{
    if (handle == nullptr) {
        return;
    }
    Worker* worker = static_cast<Worker*>(handle);
    threadWaitForExit(&worker->thread);
    threadClose(&worker->thread);
    std::free(worker);
}

}  // namespace

void installWorkerThreadOps()
{
    setWorkerThreadOps(&spawn, &join);
}

}  // namespace mc::nx
