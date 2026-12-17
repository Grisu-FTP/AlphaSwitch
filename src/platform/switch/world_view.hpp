#pragma once

// **The part of a world one player sees**: the columns around them, the meshes
// made of those, and the memory both live in. The world itself is somebody else's
// to open and to close (`render::WorldStreamer`); this is what every way of opening
// one needs first, and what is left of it when it is over.
//
// Every player of a split screen has one of their own. It cannot be shared: the grid
// has one middle, and nobody could walk away from whoever that was.

#include "core/render/chunk_renderer.hpp"
#include "core/render/guest_fog.hpp"
#include "core/render/world_streamer.hpp"
#include "core/util/memory_plan.hpp"
#include "platform/switch/gpu.hpp"

#include <memory>

namespace mc::nx {

struct WorldView {
    // An empty view `distance` chunks far, out of what `plan` has for it. The
    // streamer is there and not open yet.
    void prepare(const MemoryPlan& plan, int distance, bool snowHidesFloor);
    // Another distance for the world that is open. `plan` is asked for once the old
    // meshes have been given back.
    template <typename Plan>
    void resize(int distance, Plan&& plan);
    // What the open world holds that a `resize` would give back.
    usize reclaimable() const;
    // What it was planned and has not taken from the heap yet.
    usize promised() const;
    // Everything goes. The streamer is closed by now, if it was ever open.
    void drop();

    GlVboAllocator allocator{0};
    std::unique_ptr<render::ChunkRenderer> chunks;
    std::unique_ptr<render::WorldStreamer> streamer;
    // The fog a world that arrives over a link is seen through, reset outside one.
    render::GuestFog fog;

private:
    usize columnBudget_ = 0;
};

template <typename Plan>
void WorldView::resize(int distance, Plan&& plan)
{
    // The renderer first, then the streamer -- see WorldStreamer::setMeshDistance.
    render::ChunkRendererConfig config = chunks->config();
    config.meshDistance = distance;
    // **Re-planned for the new distance.** The pool is emptied first so its blocks go
    // back to the arena they came from, then the arena is made the size the new view
    // wants, and what the open world already holds counts as free again.
    const usize reclaim = reclaimable();
    chunks->shutdown();
    const MemoryPlan wanted = plan(reclaim);
    allocator.resize(wanted.meshArenaBytes);
    config.budget = {0, wanted.meshBudgetBytes};
    streamer->setMemoryBudget(wanted.columnBudgetBytes);
    columnBudget_ = wanted.columnBudgetBytes;
    chunks->reset(&allocator, config);
    streamer->setMeshDistance(distance, *chunks);
}

}  // namespace mc::nx
