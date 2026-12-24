#pragma once

// A player's view of a world (core/play/world_view.hpp) with this console's mesh memory:
// one arena and one GL buffer, both the size the plan gives them.

#include "core/play/world_view.hpp"
#include "platform/switch/gpu.hpp"

namespace mc::nx {

class WorldView final : public play::WorldView {
public:
    WorldView() : play::WorldView(allocator) {}
    ~WorldView() override { drop(); }  // while there is still an arena to give back to

    GlVboAllocator allocator{0};

private:
    void sizeMeshes(usize arenaBytes) override { allocator.resize(arenaBytes); }
    // Twice: the array the CPU writes and the buffer the GPU reads.
    usize meshBytesHeld() const override
    {
        return allocator.made() ? allocator.arenaBytes() * 2 : 0;
    }
    usize meshBytesPromised() const override
    {
        return allocator.made() ? 0 : allocator.arenaBytes() * 2;
    }
};

}  // namespace mc::nx
