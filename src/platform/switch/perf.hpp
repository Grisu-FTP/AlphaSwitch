#pragma once

// Where a frame goes on this console.
//
// The 3DS build could ask the PICA's own timer what a pass cost; GL on the
// Switch has no such counter either, so this splits the *main thread's* frame
// into the phases `App::run` runs them in, which is enough to tell a CPU-bound
// frame (update or build high) from a frame waiting on the GPU or the display
// (the swap high):
//
//   update high                  CPU-bound: input, the tick, streaming, meshing
//   build high                   CPU-bound: the 2D lists and dynamic geometry
//   draw high                    command submission, or the driver compiling
//   swap high, others low        vsync- or GPU-bound: nothing to win on the CPU
//
// Cost of the instrument itself: `armGetSystemTick` is a register read, six of
// them a frame. It is always on -- a profiler that has to be enabled is a
// profiler nobody has running when the slow frame happens.

#include "core/util/types.hpp"

namespace mc::nx {

// **Per-section timing, switched on by a file.** When `<root>/debug/profile`
// exists this installs the core's section clock (main thread only); otherwise
// it does nothing and costs nothing. Only in a profiling build (`MC_PROFILE`).
#ifdef MC_PROFILE
void startSectionProfiling(const char* root);
bool sectionProfiling();
#else
inline void startSectionProfiling(const char*) {}
inline bool sectionProfiling() { return false; }
#endif

// The GPU pass marks of the Wii U build. GL gives no per-pass counter and
// stalling the pipeline to fake one would change what it measures, so they are
// gone; the macro stays so the renderer reads as it did.
inline void gpuMarkReset() {}
#define MC_GPU_MARK(name) ((void)0)

class FrameProfiler {
public:
    // The main thread's phases. Update is `App::frame` -- input, the tick,
    // streaming and the per-frame mesh budget; Build is the 2D lists and the
    // dynamic geometry; Draw is the world and the GUI; Swap is the wait inside
    // eglSwapBuffers.
    enum class Stage { Update, Build, Draw, Swap, Count };

    // Opens the frame with `Update` running.
    void beginFrame();
    // Closes whatever stage is running and opens `next`. Ignored before
    // beginFrame, so a frame that returns early cannot corrupt the totals.
    void stage(Stage next);
    // Closes the last stage and folds the frame into the accumulators.
    void endFrame();

    // True once `period` seconds of frames have accumulated. Fills `out` with
    // one line and clears the accumulators; `out` is untouched when false.
    bool report(double period, char* out, usize outSize);

    // A frame longer than `thresholdMs`, as one line: which stage ate it. Fills
    // `out` and answers true once per such frame, so a lag spike is named when
    // it happens instead of being averaged into the five-second report. Call
    // after endFrame.
    bool takeSpike(double thresholdMs, char* out, usize outSize);

    // Frames folded in since the last report.
    u32 frames() const { return frames_; }

private:
    void close(i64 now);

    i64 frameStart_ = 0;
    i64 stageStart_ = 0;
    Stage running_ = Stage::Count;  // Count: no frame open

    i64 periodStart_ = 0;
    i64 total_[usize(Stage::Count)] = {};
    i64 worstFrame_ = 0;
    i64 totalFrame_ = 0;
    i64 frameStages_[usize(Stage::Count)] = {};
    i64 lastFrame_ = 0;
    u32 frames_ = 0;
};

}  // namespace mc::nx
