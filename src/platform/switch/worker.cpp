#include "platform/switch/worker.hpp"

#include "core/util/types.hpp"
#include "core/util/worker.hpp"
#include "platform/switch/log.hpp"

#include <switch.h>

#include <cstdlib>
#include <initializer_list>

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
    int core = -2;
};

struct Placement {
    int priority;
    int core;
    const char* name;
    // Other cores the kernel may move it to when they have nothing to do, as bits.
    u32 spare = 0;
};

Placement placementFor(WorkerRole role);

void trampoline(void* record)
{
    Worker* worker = static_cast<Worker*>(record);
    // Logged from the thread itself so the line shows where the scheduler put
    // it, not where it was asked to go.
    logPrintf("worker: running on core %u (asked for %d)", svcGetCurrentProcessorNumber(),
              worker->core);
    worker->entry(worker->arg);
}

// Switch 1: an application owns cores 0-2. The main thread stays on 0, where it
// starts. cpuid -2 would be "the process's default core", i.e. 0 again, and the
// scheduler seldom migrates, so every worker used to queue up behind the main
// thread while cores 1 and 2 idled. Each role therefore names its core.
// Switch 2: games get six cores (0-5), so every role has a core of its own.
constexpr int kCoreMain = 0;
constexpr int kCoreGeneration = 1;  // pure CPU: its own core
constexpr int kCoreMesh = 2;
#ifdef __SWITCH2__
constexpr int kCoreAudio = 3;
constexpr int kCoreIo = 4;
constexpr int kCoreNet = 5;
// Where a mesher may go besides its own core: anywhere but the main thread's.
constexpr u32 kMeshSpare =
    1u << kCoreGeneration | 1u << kCoreAudio | 1u << kCoreIo | 1u << kCoreNet;
#else
// Mesh, audio, chunk I/O and net share core 2: mostly blocked, audio outranks the rest.
constexpr int kCoreAudio = 2;
constexpr int kCoreIo = 2;
constexpr int kCoreNet = 2;
constexpr u32 kMeshSpare = 1u << kCoreGeneration;
#endif
static_assert(kCoreMain != kCoreGeneration, "generation must not share the main thread's core");

Placement placementFor(WorkerRole role)
{
    switch (role) {
    case WorkerRole::Generation:
        // **Below the main thread**, not level with it: terrain is tens of
        // milliseconds of pure CPU at a time and the frame is the thing that must
        // not wait. At equal priority the scheduler time-slices them, and a
        // generating world stuttered exactly while it was generating.
        return {kMainPriority + 3, kCoreGeneration, "AlphaSwitch generation"};
    case WorkerRole::Mesh:
        // Core 2, under everything else there. It used to have core 1 alone, one step
        // under generation, and the kernel is strictly priority-ordered: generation
        // takes its next job the moment it finishes one, so on a new world with a long
        // column queue the mesher never ran and nothing was visible until generation
        // drained. Audio, I/O and net spend their lives blocked, so this core has the
        // slack.
        //
        // **And any idle one besides.** Every player of a split screen has a mesher,
        // so there are up to four on this core, while generation's has nothing to do
        // once the ground is made. A step under generation, which takes its core back
        // the moment it wants it; the kernel only moves a thread to a core that is
        // idle, so the mesher that lost its turn goes on here.
        return {kMainPriority + 4, kCoreMesh, "AlphaSwitch mesh", kMeshSpare};
    case WorkerRole::Audio:
        return {kMainPriority - 1, kCoreAudio, "AlphaSwitch audio"};
    case WorkerRole::Io:
        return {kMainPriority + 2, kCoreIo, "AlphaSwitch chunk I/O"};
    case WorkerRole::Net:
        return {kMainPriority + 2, kCoreNet, "AlphaSwitch net"};
    }
    return {kMainPriority, kCoreMesh, "AlphaSwitch worker"};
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
    // **The named core first, the process's default core if the kernel refuses
    // it.** An application owns cores 0-2, but a process the Homebrew Menu
    // started as a library applet may be granted fewer; a thread that cannot be
    // placed would then mean no mesher at all, and terrain that never appears.
    for (const int core : {placement.core, -2}) {
        worker->core = core;
        if (R_FAILED(threadCreate(&worker->thread, &trampoline, worker, nullptr, kStackBytes,
                                  placement.priority, core))) {
            logPrintf("worker: %s thread would not start on core %d", placement.name, core);
            continue;
        }
        if (placement.spare != 0 && core >= 0) {
            // Refused where the process has fewer cores, and then it stays on its own.
            const Result spread = svcSetThreadCoreMask(worker->thread.handle, core,
                                                       1u << core | placement.spare);
            if (R_FAILED(spread)) {
                logPrintf("worker: %s thread stays on core %d (0x%x)", placement.name, core,
                          unsigned(spread));
            }
        }
        if (R_FAILED(threadStart(&worker->thread))) {
            logPrintf("worker: %s thread would not run on core %d", placement.name, core);
            threadClose(&worker->thread);
            continue;
        }
        return worker;
    }
    std::free(worker);
    return nullptr;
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
