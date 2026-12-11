#pragma once

#include <cstdint>
#include <memory>
#include <unordered_map>
#include <vector>

#include "engine/core/rng.h"
#include "engine/core/types.h"
#include "engine/materials/material.h"
#include "engine/world/chunk.h"

namespace lethyan {

// The pixel grid: a sparse map of chunks. Chunks are only created or removed
// between simulation steps, never while CellSim is running.
class World {
public:
    explicit World(const MaterialTable& materials);

    const MaterialTable& materials() const { return materials_; }

    // --- Chunks --------------------------------------------------------------
    Chunk* findChunk(int cx, int cy) const;
    Chunk& ensureChunk(int cx, int cy);
    // Creates every chunk overlapping the given cell rectangle.
    void ensureRegion(const RectI& cells);
    const std::vector<Chunk*>& chunks() const { return chunkList_; }

    // --- Cells ---------------------------------------------------------------
    // Pointer to a cell, or nullptr outside the loaded chunks. Writing through
    // the pointer skips all bookkeeping; callers must wake the area themselves
    // (see wakeRect), and call markCollidersDirty if blocksBodies changed.
    Cell* cellPtr(int x, int y) const;

    // A fresh cell of the given material with its default temperature,
    // lifetime and a random shade.
    Cell makeCell(MaterialId material, Rng& rng) const;

    // Writes a cell and does the bookkeeping: wakes the area for the
    // simulation and renderer and flags the terrain collider if needed.
    // Returns false outside the loaded chunks.
    bool setCell(int x, int y, const Cell& cell);
    // setCell with makeCell. Refuses to overwrite rigid-body pixels.
    bool paint(int x, int y, MaterialId material);

    // True for fixed terrain: solid material that is not part of a rigid body.
    bool isStaticSolid(const Cell& cell) const {
        return !cell.rigid() && materials_[cell.material].phase == Phase::Solid;
    }
    // True for cells rigid bodies collide with: terrain plus powders, so a
    // crate dropped on a sand pile rests on it. Liquids and gases do not
    // collide; bodies push them aside and float or sink instead.
    bool blocksBodies(const Cell& cell) const {
        if (cell.rigid()) return false;
        Phase phase = materials_[cell.material].phase;
        return phase == Phase::Solid || phase == Phase::Powder;
    }
    // Flags the terrain collider of the chunk containing (x, y) as stale.
    void markCollidersDirty(int x, int y);

    // Marks cells as changed so the simulation looks at them next tick and
    // the renderer re-uploads them. wake pads the cell by two on every side.
    void wake(int x, int y);
    void wakeRect(const RectI& cells);

    Rng& rng() { return rng_; }

    static int chunkCoord(int cell) { return cell >> kChunkShift; }

private:
    static uint64_t key(int cx, int cy) {
        return (uint64_t(uint32_t(cx)) << 32) | uint32_t(cy);
    }

    const MaterialTable& materials_;
    std::unordered_map<uint64_t, std::unique_ptr<Chunk>> chunkMap_;
    std::vector<Chunk*> chunkList_;
    Rng rng_{0xC0FFEEu};
};

}  // namespace lethyan
