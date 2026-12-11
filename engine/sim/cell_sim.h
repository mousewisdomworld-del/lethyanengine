#pragma once

#include <cstdint>
#include <vector>

#include "engine/core/job_system.h"
#include "engine/world/world.h"

namespace lethyan {

// The cellular automaton. One step() updates every awake cell once:
// lifetime, heat flow, phase change, fire, reactions, then movement.
//
// Chunks are processed in four passes laid out as a 2x2 checkerboard. Within
// a pass no two chunks are neighbours, and a cell never reaches further than
// kMaxReach (half a chunk), so every chunk of a pass can run on its own
// thread without locking cells.
class CellSim {
public:
    void step(World& world, JobSystem& jobs);

    uint32_t frame() const { return frame_; }
    // Number of chunks that had awake cells in the last step.
    int activeChunks() const { return activeChunks_; }

    // Which of the four checkerboard groups a chunk belongs to.
    static int groupOf(const Chunk& chunk) { return (chunk.cx & 1) | ((chunk.cy & 1) << 1); }

private:
    uint32_t frame_ = 0;
    int activeChunks_ = 0;
    std::vector<Chunk*> groups_[4];
};

}  // namespace lethyan
