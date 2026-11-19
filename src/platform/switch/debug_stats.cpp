// The debug overlay's performance readout -- see debug_stats.hpp. Everything in
// here is created by `setPerformance(true)` and destroyed by `(false)`.

#include "platform/switch/debug_stats.hpp"

#include "platform/switch/log.hpp"
#include "platform/switch/memory.hpp"

#include <switch.h>

#include <atomic>
#include <cstdint>

namespace mc::nx {

namespace {

constexpr u32 kGpuLoadIoctl = 0x80044715;  // NVGPU_GPU_IOCTL_PMU_GET_GPU_LOAD, per mille
constexpr size_t kSamplerStack = 0x2000;

}  // namespace

struct DebugStats::Impl {
    struct Core {
        Thread thread{};
        bool started = false;
        std::atomic<int> percent{-1};
    };
    Core cores[kCores];
    std::atomic<bool> stop{false};

    bool nvReady = false;
    bool nvOpened = false;
    u32 gpuFd = 0;

    struct GpuTally {
        u32 reads = 0, failures = 0, zeros = 0, odd = 0;
        int lastLoad = -1;
        u32 recent[3] = {0, 0, 0};  // the last three raw readings, per mille
        u32 next = 0;
    } gpuTally;

    static void samplerMain(void* arg);
};

namespace {

struct SamplerArg {
    DebugStats::Impl* impl;
    int core;
};
SamplerArg g_args[DebugStats::kCores];

}  // namespace

// One of these runs on each core. It reads the core's idle ticks once a second
// and publishes the busy fraction; the sleeps are short so `stop` is prompt.
void DebugStats::Impl::samplerMain(void* arg)
{
    const SamplerArg* a = static_cast<const SamplerArg*>(arg);
    Core& me = a->impl->cores[a->core];
    u64 lastIdle = 0, lastTick = 0;
    bool primed = false;
    while (!a->impl->stop.load(std::memory_order_relaxed)) {
        for (int i = 0; i < 4 && !a->impl->stop.load(std::memory_order_relaxed); ++i) {
            svcSleepThread(250'000'000);
        }
        u64 idle = 0;
        const Result rc = svcGetInfo(&idle, InfoType_IdleTickCount, INVALID_HANDLE, UINT64_MAX);
        if (R_FAILED(rc)) {
            if (!primed) {
                logPrintf("debug: core %d idle ticks refused (0x%x)", a->core, unsigned(rc));
            }
            me.percent.store(-1, std::memory_order_relaxed);
            primed = true;
            continue;
        }
        const u64 tick = armGetSystemTick();
        if (primed && tick > lastTick) {
            const double busy = 1.0 - double(idle - lastIdle) / double(tick - lastTick);
            int pct = int(busy * 100.0 + 0.5);
            pct = pct < 0 ? 0 : pct > 100 ? 100 : pct;
            me.percent.store(pct, std::memory_order_relaxed);
        }
        lastIdle = idle;
        lastTick = tick;
        primed = true;
    }
}

void DebugStats::setPerformance(bool on)
{
    if (on == running_) {
        return;
    }
    running_ = on;
    if (!on) {
        if (impl_ != nullptr) {
            impl_->stop.store(true, std::memory_order_relaxed);
            for (Impl::Core& core : impl_->cores) {
                if (core.started) {
                    threadWaitForExit(&core.thread);
                    threadClose(&core.thread);
                }
            }
            if (impl_->nvOpened) {
                nvClose(impl_->gpuFd);
            }
            if (impl_->nvReady) {
                nvExit();
            }
            delete impl_;
            impl_ = nullptr;
        }
        snapshot_ = Snapshot{};
        return;
    }

    impl_ = new Impl;
    s32 mainPriority = 0x2C;
    svcGetThreadPriority(&mainPriority, CUR_THREAD_HANDLE);
    for (int core = 0; core < kCores; ++core) {
        g_args[core] = SamplerArg{impl_, core};
        Impl::Core& slot = impl_->cores[core];
        // Below the main thread, as the game's own workers are: 0x3F is outside
        // the range an installed title is allowed, which is what left every core
        // reading n/a.
        const Result made = threadCreate(&slot.thread, &Impl::samplerMain, &g_args[core], nullptr,
                                         kSamplerStack, mainPriority + 3, core);
        if (R_SUCCEEDED(made)) {
            const Result started = threadStart(&slot.thread);
            if (R_SUCCEEDED(started)) {
                slot.started = true;
            } else {
                logPrintf("debug: core %d sampler would not start (0x%x)", core, unsigned(started));
                threadClose(&slot.thread);
            }
        } else {
            logPrintf("debug: core %d sampler thread refused (0x%x)", core, unsigned(made));
        }
    }
#ifndef __SWITCH2__
    // The PMU load ioctl is the Tegra X1's nvgpu ABI. The Switch 2's GPU is not
    // that one, so the row stays n/a there instead of sending it a foreign ioctl.
    impl_->nvReady = R_SUCCEEDED(nvInitialize());
    if (impl_->nvReady) {
        impl_->nvOpened = R_SUCCEEDED(nvOpen(&impl_->gpuFd, "/dev/nvhost-ctrl-gpu"));
    }
#endif
    nextSample_ = 0;
    windowStart_ = 0;
    windowFrames_ = 0;
    snapshot_.fps = -1.0f;
}

void DebugStats::update(i64 nowNanos)
{
    if (!running_ || impl_ == nullptr) {
        return;
    }
    ++windowFrames_;
    if (nowNanos < nextSample_) {
        return;
    }
    nextSample_ = nowNanos + 1'000'000'000;
    // The window runs from one sample to the next, so the divisor is the real
    // elapsed time and not a nominal second.
    if (windowStart_ != 0 && nowNanos > windowStart_) {
        snapshot_.fps = float(double(windowFrames_) * 1e9 / double(nowNanos - windowStart_));
    }
    windowStart_ = nowNanos;
    windowFrames_ = 0;

    for (int core = 0; core < kCores; ++core) {
        snapshot_.cpu[core] = impl_->cores[core].started
                                  ? impl_->cores[core].percent.load(std::memory_order_relaxed)
                                  : -1;
    }
    // **The heap's real use, not the process's**: the kernel's "used memory" is
    // everything the heap has mapped, which the game takes whole at startup and
    // so always reads ~99%. Total minus what malloc could still hand out is
    // what the game is actually holding.
    const usize total = heapTotalBytes();
    const usize free = heapFreeBytes();
    snapshot_.ramTotal = total;
    snapshot_.ramUsed = free < total ? total - free : 0;
    snapshot_.gpu = -1;
    if (impl_->nvOpened) {
        u32 load = 0xDEADBEEF;  // a value the driver would never write, to see an untouched answer
        const Result rc = nvIoctl(impl_->gpuFd, kGpuLoadIoctl, &load);
        // **Why the GPU row sometimes reads 0 %**, which is being measured: every
        // reading is tallied by kind, and the odd ones are logged with the raw
        // value, once the previous reading is known so the line shows what it
        // jumped from. A summary goes out every 30 readings.
        Impl::GpuTally& t = impl_->gpuTally;
        ++t.reads;
        if (R_SUCCEEDED(rc)) {
            // **The counter answers 0 for about one read in three, whatever the
            // load** (measured: 31 zeros in 90 reads, with 200-500 per mille on
            // either side). So the row shows the largest of the last three
            // readings: a real 0 % needs three zeros in a row.
            t.recent[t.next++ % 3] = load > 1000 ? 0 : load;
            u32 best = t.recent[0];
            for (u32 r : t.recent) {
                best = r > best ? r : best;
            }
            const u32 pct = (best + 5) / 10;
            snapshot_.gpu = int(pct > 100 ? 100 : pct);
            if (load == 0) {
                ++t.zeros;
            } else if (load == 0xDEADBEEF || load > 1000) {
                ++t.odd;
                logPrintf("gpu: odd raw load %u (previous %d per mille)", load, t.lastLoad);
            }
            t.lastLoad = int(load > 100000 ? -1 : load);
        } else {
            ++t.failures;
            logPrintf("gpu: ioctl failed 0x%x (previous %d per mille)", unsigned(rc), t.lastLoad);
        }
        if (t.reads % 30 == 0) {
            logPrintf("gpu: %u reads, %u failed, %u zero, %u odd", t.reads, t.failures, t.zeros,
                      t.odd);
        }
    }
}

}  // namespace mc::nx
