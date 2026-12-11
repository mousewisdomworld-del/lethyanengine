#pragma once

#include <algorithm>
#include <atomic>
#include <cstdint>

#include "engine/core/types.h"
#include "engine/world/cell.h"

namespace lethyan {

// Bounding box of cells inside one chunk, in chunk-local coordinates.
struct DirtyRect {
    int16_t x0 = kChunkSize, y0 = kChunkSize, x1 = -1, y1 = -1;

    bool empty() const { return x1 < x0; }
    void clear() { *this = DirtyRect{}; }
    void add(int ax0, int ay0, int ax1, int ay1) {
        x0 = static_cast<int16_t>(std::min<int>(x0, ax0));
        y0 = static_cast<int16_t>(std::min<int>(y0, ay0));
        x1 = static_cast<int16_t>(std::max<int>(x1, ax1));
        y1 = static_cast<int16_t>(std::max<int>(y1, ay1));
    }
    void merge(const DirtyRect& o) {
        if (!o.empty()) add(o.x0, o.y0, o.x1, o.y1);
    }
};

class SpinLock {
public:
    void lock() {
        while (flag_.test_and_set(std::memory_order_acquire)) {
        }
    }
    void unlock() { flag_.clear(std::memory_order_release); }

private:
    std::atomic_flag flag_ = ATOMIC_FLAG_INIT;
};

struct Chunk {
    int cx = 0, cy = 0;  // chunk coordinates; cell (0,0) of the chunk is at (cx*64, cy*64)

    // 3x3 neighbourhood, [dy + 1][dx + 1]; [1][1] is this chunk. Null where
    // the world has no chunk, which the simulation treats as a solid wall.
    Chunk* neighbors[3][3] = {};

    // Cells the simulation works on this tick, and the box being collected
    // for the next tick. Anything outside is asleep and costs nothing.
    DirtyRect simRect;
    DirtyRect simNext;
    // Cells that changed since the renderer last uploaded this chunk.
    DirtyRect renderRect;
    // Set when a cell that rigid bodies collide with (terrain or powder)
    // appeared, vanished or moved: this chunk's collider is out of date.
    std::atomic<bool> solidDirty{true};

    SpinLock lock;  // guards simNext and renderRect

    Cell cells[kChunkCells];

    Cell& at(int lx, int ly) { return cells[(ly << kChunkShift) + lx]; }
    const Cell& at(int lx, int ly) const { return cells[(ly << kChunkShift) + lx]; }

    // Marks a local rectangle (already clamped to the chunk) as changed.
    // Safe to call from several threads.
    void touch(int x0, int y0, int x1, int y1) {
        lock.lock();
        simNext.add(x0, y0, x1, y1);
        renderRect.add(x0, y0, x1, y1);
        lock.unlock();
    }
};

}  // namespace lethyan
