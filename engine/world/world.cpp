#include "engine/world/world.h"

#include <algorithm>

namespace lethyan {

World::World(const MaterialTable& materials) : materials_(materials) {}

Chunk* World::findChunk(int cx, int cy) const {
    auto it = chunkMap_.find(key(cx, cy));
    return it == chunkMap_.end() ? nullptr : it->second.get();
}

Chunk& World::ensureChunk(int cx, int cy) {
    if (Chunk* existing = findChunk(cx, cy)) return *existing;

    auto owned = std::make_unique<Chunk>();
    Chunk* chunk = owned.get();
    chunk->cx = cx;
    chunk->cy = cy;
    chunkMap_.emplace(key(cx, cy), std::move(owned));
    chunkList_.push_back(chunk);

    // Link the new chunk with whatever neighbours already exist.
    for (int dy = -1; dy <= 1; ++dy) {
        for (int dx = -1; dx <= 1; ++dx) {
            Chunk* other = (dx == 0 && dy == 0) ? chunk : findChunk(cx + dx, cy + dy);
            chunk->neighbors[dy + 1][dx + 1] = other;
            if (other) other->neighbors[1 - dy][1 - dx] = chunk;
        }
    }
    return *chunk;
}

void World::ensureRegion(const RectI& cells) {
    if (cells.empty()) return;
    for (int cy = chunkCoord(cells.y0); cy <= chunkCoord(cells.y1); ++cy) {
        for (int cx = chunkCoord(cells.x0); cx <= chunkCoord(cells.x1); ++cx) {
            ensureChunk(cx, cy);
        }
    }
}

Cell* World::cellPtr(int x, int y) const {
    Chunk* chunk = findChunk(chunkCoord(x), chunkCoord(y));
    return chunk ? &chunk->at(x & kChunkMask, y & kChunkMask) : nullptr;
}

Cell World::makeCell(MaterialId material, Rng& rng) const {
    Cell cell;
    if (material == 0) return cell;
    const MaterialDef& def = materials_[material];
    cell.material = material;
    cell.temp = def.initTemp;
    cell.shade = static_cast<uint8_t>(rng.next() >> 24);
    if (def.lifetime) {
        // Spread lifetimes over 0.5x .. 1.5x so groups do not vanish in one tick.
        uint32_t life = def.lifetime / 2 + rng.range(uint32_t(def.lifetime) + 1);
        cell.life = static_cast<uint8_t>(std::clamp<uint32_t>(life, 1, 255));
    }
    return cell;
}

bool World::setCell(int x, int y, const Cell& cell) {
    Chunk* chunk = findChunk(chunkCoord(x), chunkCoord(y));
    if (!chunk) return false;
    Cell& target = chunk->at(x & kChunkMask, y & kChunkMask);
    if (blocksBodies(target) != blocksBodies(cell)) {
        chunk->solidDirty.store(true, std::memory_order_relaxed);
    }
    target = cell;
    wake(x, y);
    return true;
}

bool World::paint(int x, int y, MaterialId material) {
    Cell* existing = cellPtr(x, y);
    if (!existing || existing->rigid()) return false;
    return setCell(x, y, makeCell(material, rng_));
}

void World::markCollidersDirty(int x, int y) {
    if (Chunk* chunk = findChunk(chunkCoord(x), chunkCoord(y))) {
        chunk->solidDirty.store(true, std::memory_order_relaxed);
    }
}

void World::wake(int x, int y) {
    wakeRect(RectI{x - 2, y - 2, x + 2, y + 2});
}

void World::wakeRect(const RectI& r) {
    if (r.empty()) return;
    for (int cy = chunkCoord(r.y0); cy <= chunkCoord(r.y1); ++cy) {
        for (int cx = chunkCoord(r.x0); cx <= chunkCoord(r.x1); ++cx) {
            Chunk* chunk = findChunk(cx, cy);
            if (!chunk) continue;
            int ox = cx << kChunkShift;
            int oy = cy << kChunkShift;
            chunk->touch(std::max(r.x0 - ox, 0), std::max(r.y0 - oy, 0),
                         std::min(r.x1 - ox, kChunkMask), std::min(r.y1 - oy, kChunkMask));
        }
    }
}

}  // namespace lethyan
