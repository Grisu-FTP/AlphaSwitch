#pragma once

// Who creates a background thread, and on which core.
//
// This is a platform seam and it exists because the portable API cannot express
// the one thing that matters on a New 3DS. `std::thread` cannot name a core, and
// on this toolchain it does not merely decline to: devkitARM's pthread shim
// hardcodes `threadCreate(..., 0x3F, 0, ...)`, so **every `std::thread` lands on
// core 0 at the bottom priority**. The ARM11 scheduler is strictly
// priority-ordered, so such a thread runs only in whatever is left of a frame
// after the main thread blocks -- which on a console holding 30 fps is a sliver.
//
// Cores are the platform's business. On the Switch (platform/switch/worker.cpp)
// the main thread keeps core 0, Generation has core 1, Audio, Io, Net
// and Mesh share core 2, with Audio at the highest priority because a decoder
// that misses its buffer is audible. Naming the cores matters: `cpuid -2` means
// "the process's default core", the scheduler seldom migrates, and every worker
// used to queue behind the main thread. (The 3DS version of this note, with its
// core-2 and pinned-std::thread story, lives in 3DAlpha.)
//
// `spawn` returns an opaque handle, or null if the thread could not be started
// -- in which case the caller falls back to doing the work inline, which is slow
// but not broken. `join` is handed that handle back, once, and must not return
// until the thread has finished. Set both or neither, before any world is
// opened. With neither set, `std::thread` is used and the role is ignored, which
// is what the host tests and harnesses run on.

namespace mc {

enum class WorkerRole {
    Generation,
    Io,
    Audio,
    // A multiplayer session: blocked in poll almost all the time, awake to parse
    // and inflate what arrives. See core/net/client_session.hpp.
    Net,
    // Section meshing: pure CPU like Generation, but it must give way to it. See
    // core/mesh/mesh_pool.hpp.
    Mesh,
};

using WorkerSpawn = void* (*)(void (*entry)(void*), void* arg, WorkerRole role);
using WorkerJoin = void (*)(void* handle);

// Process-wide, because the platform's answer does not vary per world and
// threading a pair of function pointers through every constructor would put
// them in the signature of code that has no opinion about threads.
void setWorkerThreadOps(WorkerSpawn spawn, WorkerJoin join);

// Both null unless a platform set them.
WorkerSpawn workerSpawn();
WorkerJoin workerJoin();

}  // namespace mc
