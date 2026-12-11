#pragma once

#include <cstdint>

namespace lethyan {

using MaterialId = uint16_t;

// The world is split into square chunks of kChunkSize x kChunkSize cells.
inline constexpr int kChunkShift = 6;
inline constexpr int kChunkSize = 1 << kChunkShift;
inline constexpr int kChunkMask = kChunkSize - 1;
inline constexpr int kChunkCells = kChunkSize * kChunkSize;

// A cell may read or write at most this far from where it started in one tick.
// It must stay at or below half a chunk: that is what lets the checkerboard
// passes in CellSim run on several threads without locks.
inline constexpr int kMaxReach = kChunkSize / 2;

// Largest sideways slide of a liquid or gas per tick. CellSim wakes this far
// around every fluid move, so raising it means raising that pad too.
inline constexpr int kMaxDispersion = 7;

struct Vec2 {
    float x = 0.0f;
    float y = 0.0f;
};

// Inclusive integer rectangle in cell coordinates.
struct RectI {
    int x0 = 0, y0 = 0, x1 = -1, y1 = -1;
    bool empty() const { return x1 < x0 || y1 < y0; }
};

}  // namespace lethyan
