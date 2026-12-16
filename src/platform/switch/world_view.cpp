// See world_view.hpp.

#include "platform/switch/world_view.hpp"

namespace mc::nx {

void WorldView::prepare(const MemoryPlan& plan, int distance, bool snowHidesFloor)
{
    allocator.resize(plan.meshArenaBytes);
    chunks = std::make_unique<render::ChunkRenderer>();
    render::ChunkRendererConfig config;
    config.meshDistance = distance;
    config.budget = {0, plan.meshBudgetBytes};
    config.meshBudgetPerFrame = 16;
    chunks->reset(&allocator, config);

    streamer = std::make_unique<render::WorldStreamer>();
    streamer->setSnowHidesFloor(snowHidesFloor, *chunks);
    streamer->setMemoryBudget(plan.columnBudgetBytes);
    fog.reset();
}

usize WorldView::reclaimable() const
{
    return allocator.arenaBytes() * 2 + (streamer != nullptr ? streamer->stats().blockBytes : 0);
}

void WorldView::drop()
{
    streamer.reset();
    if (chunks != nullptr) {
        chunks->shutdown();
        chunks.reset();
    }
}

}  // namespace mc::nx
