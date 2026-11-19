#include "platform/switch/perf.hpp"

#include "core/diag/section_timer.hpp"
#include "platform/switch/clock.hpp"
#include "platform/switch/log.hpp"

#include <pthread.h>

#include <cerrno>
#include <cstdio>

namespace mc::nx {
namespace {

float millis(i64 nanos)
{
    return float(double(nanos) / 1e6);
}

}  // namespace

#ifdef MC_PROFILE
namespace {

pthread_t g_mainThread;
bool g_profiling = false;

i64 sectionClock()
{
    // A worker's time overlaps the main thread's; count the main thread only.
    if (!pthread_equal(pthread_self(), g_mainThread)) {
        return -1;
    }
    return monotonicNanos();
}

}  // namespace

void startSectionProfiling(const char* root)
{
    char path[256];
    std::snprintf(path, sizeof(path), "%s/debug/profile", root);
    if (std::FILE* f = std::fopen(path, "rb")) {
        std::fclose(f);
        g_mainThread = pthread_self();
        g_profiling = true;
        diag::setClock(&sectionClock);
        logPrintf("profile: section timer ON (found %s)", path);
    } else {
        // A build that has the timer but not the file: say which file, and why
        // it would not open, since the name is the usual slip (a hidden
        // extension, a folder where the file should be).
        logPrintf("profile: this build has the timer but %s did not open (errno %d)", path,
                  errno);
    }
}

bool sectionProfiling()
{
    return g_profiling;
}
#endif  // MC_PROFILE

void FrameProfiler::beginFrame()
{
    const i64 now = monotonicNanos();
    frameStart_ = now;
    stageStart_ = now;
    running_ = Stage::Update;
    for (i64& t : frameStages_) {
        t = 0;
    }
    if (periodStart_ == 0) {
        periodStart_ = now;
    }
}

void FrameProfiler::close(i64 now)
{
    total_[usize(running_)] += now - stageStart_;
    frameStages_[usize(running_)] += now - stageStart_;
    stageStart_ = now;
}

void FrameProfiler::stage(Stage next)
{
    if (running_ == Stage::Count) {
        return;
    }
    close(monotonicNanos());
    running_ = next;
}

void FrameProfiler::endFrame()
{
    if (running_ == Stage::Count) {
        return;
    }
    const i64 now = monotonicNanos();
    close(now);
    running_ = Stage::Count;

    const i64 frame = now - frameStart_;
    totalFrame_ += frame;
    if (frame > worstFrame_) {
        worstFrame_ = frame;
    }
    lastFrame_ = frame;
    ++frames_;
}

bool FrameProfiler::takeSpike(double thresholdMs, char* out, usize outSize)
{
    if (lastFrame_ == 0 || double(millis(lastFrame_)) < thresholdMs) {
        lastFrame_ = 0;
        return false;
    }
    std::snprintf(out, outSize,
                  "spike: frame %.2f ms = update %.2f + build %.2f + draw %.2f + swap %.2f",
                  double(millis(lastFrame_)), double(millis(frameStages_[usize(Stage::Update)])),
                  double(millis(frameStages_[usize(Stage::Build)])),
                  double(millis(frameStages_[usize(Stage::Draw)])),
                  double(millis(frameStages_[usize(Stage::Swap)])));
    lastFrame_ = 0;
    return true;
}

bool FrameProfiler::report(double period, char* out, usize outSize)
{
    if (frames_ == 0 || periodStart_ == 0) {
        return false;
    }
    const i64 now = monotonicNanos();
    const double elapsed = double(now - periodStart_) / 1e9;
    if (elapsed < period) {
        return false;
    }

    const float n = float(frames_);
    const float fps = n / float(elapsed);
    std::snprintf(out, outSize,
                  "perf: %.1f fps | frame %.2f ms (worst %.2f) = update %.2f + build %.2f "
                  "+ draw %.2f + swap %.2f",
                  double(fps), double(millis(totalFrame_) / n), double(millis(worstFrame_)),
                  double(millis(total_[usize(Stage::Update)]) / n),
                  double(millis(total_[usize(Stage::Build)]) / n),
                  double(millis(total_[usize(Stage::Draw)]) / n),
                  double(millis(total_[usize(Stage::Swap)]) / n));

    for (i64& t : total_) {
        t = 0;
    }
    worstFrame_ = 0;
    totalFrame_ = 0;
    frames_ = 0;
    periodStart_ = now;
    return true;
}

}  // namespace mc::nx
