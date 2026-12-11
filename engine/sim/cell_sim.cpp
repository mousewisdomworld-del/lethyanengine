#include "engine/sim/cell_sim.h"

#include <algorithm>
#include <cstdlib>
#include <utility>

namespace lethyan {

namespace {

constexpr int kDx4[4] = {1, -1, 0, 0};
constexpr int kDy4[4] = {0, 0, 1, -1};

constexpr int kGravity = 2;     // added to vy every tick, in 1/8 cells per tick
constexpr int kMaxFallVy = 64;  // 8 cells per tick
constexpr int kBurnTemp = 250;
constexpr int kSlideBudget = 12;  // sideways moves a fluid gets after each fall
constexpr int kLedgeMomentum = 6;  // push a fluid has when it is driven off a ledge
constexpr int kMaxDrift = 3;       // sideways cells per tick while falling
constexpr int kRollSteps = 5;      // extra cells a rolling grain travels down a slope per tick
constexpr int kMaxPull = 20;       // waiting cells pulled along behind one that moved
constexpr int kSight = 24;        // how far a fluid looks sideways for a drop

constexpr int kFluidWakePad = kMaxDispersion + 1;

static_assert(kSight + 4 <= kMaxReach, "fluids must not look past the thread-safe reach");

// Updates the awake cells of one chunk. Coordinates are local to the chunk
// and may run a little outside 0..63, in which case they resolve into the
// neighbouring chunks.
struct ChunkUpdater {
    const World& world;
    const MaterialTable& mats;
    Chunk& chunk;
    Rng rng;
    bool leftToRight;     // scan direction of this tick
    int pass;             // which of the four checkerboard passes this is
    const int* passOf;    // pass in which each of the four groups runs
    DirtyRect own;        // wakes inside this chunk, merged under the lock at the end
    int scanX = 0, scanY = 0;  // cell currently being updated
    bool releasing = false;    // inside releaseWaiting

    Chunk* chunkAt(int lx, int ly) const {
        return chunk.neighbors[(ly >> kChunkShift) + 1][(lx >> kChunkShift) + 1];
    }

    Cell* at(int lx, int ly) const {
        if (static_cast<unsigned>(lx | ly) < static_cast<unsigned>(kChunkSize)) {
            return &chunk.cells[(ly << kChunkShift) + lx];
        }
        Chunk* c = chunkAt(lx, ly);
        return c ? &c->cells[((ly & kChunkMask) << kChunkShift) + (lx & kChunkMask)] : nullptr;
    }

    // Keeps the cell and its surroundings awake for the next tick. When a
    // fluid cell moves, cells up to a full dispersion away may be able to
    // hop into the gap it left, so those wakes use the wider kFluidWakePad.
    void wake(int lx, int ly, int padX = 2) {
        int x0 = lx - padX, y0 = ly - 2, x1 = lx + padX, y1 = ly + 2;
        if (x0 >= 0 && y0 >= 0 && x1 < kChunkSize && y1 < kChunkSize) {
            own.add(x0, y0, x1, y1);
            return;
        }
        for (int cy = y0 >> kChunkShift; cy <= (y1 >> kChunkShift); ++cy) {
            for (int cx = x0 >> kChunkShift; cx <= (x1 >> kChunkShift); ++cx) {
                Chunk* c = chunk.neighbors[cy + 1][cx + 1];
                if (!c) continue;
                int ox = cx << kChunkShift, oy = cy << kChunkShift;
                int ax0 = std::max(x0 - ox, 0), ay0 = std::max(y0 - oy, 0);
                int ax1 = std::min(x1 - ox, kChunkMask), ay1 = std::min(y1 - oy, kChunkMask);
                if (c == &chunk) own.add(ax0, ay0, ax1, ay1);
                else c->touch(ax0, ay0, ax1, ay1);
            }
        }
    }

    // Turns a cell into another material in place. Temperature carries over;
    // burning and rigid-body ownership do not.
    void transmute(int lx, int ly, Cell& cell, MaterialId to) {
        bool blocked = world.blocksBodies(cell);
        Cell fresh = world.makeCell(to, rng);
        if (to != 0) fresh.temp = cell.temp;
        cell = fresh;
        if (blocked != world.blocksBodies(cell)) collidersDirty(lx, ly);
        wake(lx, ly);
    }

    void collidersDirty(int lx, int ly) const {
        chunkAt(lx, ly)->solidDirty.store(true, std::memory_order_relaxed);
    }

    // Will the scan still visit (lx, ly) during this tick?
    bool willBeScanned(int lx, int ly) const {
        if (static_cast<unsigned>(lx | ly) < static_cast<unsigned>(kChunkSize)) {
            const DirtyRect& r = chunk.simRect;
            if (lx < r.x0 || lx > r.x1 || ly < r.y0 || ly > r.y1) return false;
            if (ly != scanY) return ly < scanY;  // rows are scanned bottom-up
            return leftToRight ? lx > scanX : lx < scanX;
        }
        const Chunk* c = chunkAt(lx, ly);
        if (!c || passOf[CellSim::groupOf(*c)] <= pass) return false;
        const DirtyRect& r = c->simRect;  // fixed for the whole tick, safe to read
        int ax = lx & kChunkMask, ay = ly & kChunkMask;
        return ax >= r.x0 && ax <= r.x1 && ay >= r.y0 && ay <= r.y1;
    }

    // Call for a cell that has just moved to (lx, ly). If the scan is going
    // to pass over its new position later in this tick, flag it so it is not
    // updated a second time.
    void settle(Cell& moved, int lx, int ly) const {
        if (willBeScanned(lx, ly)) moved.flags |= kFlagMoved;
        else moved.flags &= static_cast<uint8_t>(~kFlagMoved);
    }

    // Can `mover` take the place of `target` when travelling in direction dy
    // (+1 down, -1 up, 0 sideways)? Entering a non-empty cell means swapping
    // with it. This one rule is what makes sand sink in water, oil float and
    // gas bubble up.
    bool canEnter(const MaterialDef& mover, const Cell* target, int dy) const {
        if (!target) return false;
        if (target->material == 0) return true;
        if (target->rigid()) return false;
        const MaterialDef& t = mats[target->material];
        if (mover.phase == Phase::Gas) {
            return dy < 0 && (t.phase == Phase::Liquid || t.phase == Phase::Gas) && t.density > mover.density;
        }
        if (dy > 0) return (t.phase == Phase::Liquid || t.phase == Phase::Gas) && t.density < mover.density;
        if (dy == 0) return t.phase == Phase::Gas;
        return false;
    }

    // Something loose only hardens into a solid once it has come to rest.
    // Otherwise lava cooling in mid-air would leave rock hanging in the sky.
    bool canSetInto(int x, int y, const MaterialDef& from, MaterialId to) const {
        if (to == 0 || mats[to].phase != Phase::Solid) return true;
        if (from.phase == Phase::Solid || from.phase == Phase::Gas) return true;
        return !canEnter(from, at(x, y + 1), 1);
    }

    bool hasAir(int x, int y) const {
        for (int d = 0; d < 4; ++d) {
            const Cell* n = at(x + kDx4[d], y + kDy4[d]);
            if (n && (n->material == 0 || mats[n->material].phase == Phase::Gas)) return true;
        }
        return false;
    }

    // --- Heat ----------------------------------------------------------------

    // Heat flow between a cell and one neighbour (nullable = edge of the world).
    void exchangeHeat(int x, int y, Cell& cell, const MaterialDef& m, Cell* n, int nx, int ny) {
        if (!n) return;
        bool air = n->material == 0;
        int diff = (air ? kAmbientTemp : n->temp) - cell.temp;
        if (diff == 0) return;
        int cond = std::min<int>(m.conductivity, air ? kAirConductivity : mats[n->material].conductivity);
        // delta = diff * cond / 512, rounded up or down at random so that even
        // tiny gaps close eventually.
        int scaled = diff * cond;
        int delta = scaled / 512;
        if (static_cast<int>(rng.next() >> 23) < std::abs(scaled % 512)) delta += diff > 0 ? 1 : -1;
        if (delta == 0) return;
        cell.temp = static_cast<uint8_t>(cell.temp + delta);
        if (!air) n->temp = static_cast<uint8_t>(n->temp - delta);
        wake(x, y);
        wake(nx, ny);
    }

    // A cell that is warmer or colder than something next to it must stay
    // awake until the difference is gone, or hot things would freeze in time.
    void stayAwakeWhileUneven(int x, int y, const Cell& cell) {
        for (int d = 0; d < 4; ++d) {
            const Cell* n = at(x + kDx4[d], y + kDy4[d]);
            if (!n) continue;
            if ((n->material == 0 ? kAmbientTemp : n->temp) != cell.temp) {
                wake(x, y);
                return;
            }
        }
    }

    // --- Movement ------------------------------------------------------------

    static int wakePad(const MaterialDef& m) {
        return m.phase == Phase::Powder ? 2 : kFluidWakePad;
    }

    // Straight vertical movement. Falling things accelerate; rising gas moves
    // one cell per tick. Returns the cell's new location, or nullptr.
    // `congested` is set when the cell was stopped short by loose material
    // that is itself on the move, the way a fast grain catches a slow one.
    Cell* moveVertical(int x, int y, Cell& cell, const MaterialDef& m, int dy, int* newY = nullptr,
                       bool* congested = nullptr) {
        int vy = 0, speed = 1;
        if (dy > 0) {
            vy = std::min<int>(cell.vy + kGravity, kMaxFallVy);
            speed = std::max(1, vy >> 3);
        }
        Cell* cur = &cell;
        int cy = y;
        for (int s = 0; s < speed; ++s) {
            Cell* target = at(x, cy + dy);
            if (!canEnter(m, target, dy)) {
                if (congested) *congested = target && isLoose(*target) && target->vy != 0;
                break;
            }
            bool intoMatter = target->material != 0;
            std::swap(*cur, *target);
            cur = target;
            cy += dy;
            if (intoMatter) {
                // Pushing through a fluid is slow.
                vy = std::min(vy, 8);
                break;
            }
        }
        if (cy == y) return nullptr;
        // Rising gas has no speed of its own; 1 just marks it as on the move.
        cur->vy = static_cast<int8_t>(dy > 0 ? vy : 1);
        settle(*cur, x, cy);
        if (m.phase == Phase::Powder) {
            // Powder is part of what rigid bodies collide with.
            collidersDirty(x, y);
            collidersDirty(x, cy);
        }
        int pad = wakePad(m);
        wake(x, y, pad);
        wake(x, cy, pad);
        if (newY) *newY = cy;
        return cur;
    }

    // Loose material: something that moves on its own.
    bool isLoose(const Cell& c) const {
        if (c.material == 0 || c.rigid()) return false;
        Phase phase = mats[c.material].phase;
        return phase == Phase::Powder || phase == Phase::Liquid || phase == Phase::Gas;
    }

    // One step diagonally in direction dy. `side` receives the side taken.
    Cell* moveDiagonal(int x, int y, Cell& cell, const MaterialDef& m, int dy, int firstDir, int& side) {
        for (int k = 0; k < 2; ++k) {
            int sx = k ? -firstDir : firstDir;
            Cell* target = at(x + sx, y + dy);
            if (!canEnter(m, target, dy)) continue;
            std::swap(cell, *target);
            settle(*target, x + sx, y + dy);
            if (m.phase == Phase::Powder) {
                collidersDirty(x, y);
                collidersDirty(x + sx, y + dy);
            }
            int pad = wakePad(m);
            wake(x, y, pad);
            wake(x + sx, y + dy, pad);
            side = sx;
            return target;
        }
        return nullptr;
    }

    // A falling cell can be stopped by a cell that has not had its turn yet
    // this tick: at a chunk border the chunk above is often updated before
    // the one below. That is not a landing. Treating it as one would reset
    // the cell's speed and send it sideways, and streams would bunch up in
    // mid-air along chunk borders. Instead the cell keeps its speed, stays
    // awake and is flagged, and so is everything stacked up behind it. The
    // cell in front pulls them along the moment it moves (releaseWaiting).
    bool waitsOnPendingCell(int x, int y, Cell& cell, int dy) {
        const Cell* ahead = at(x, y + dy);
        if (!ahead || !isLoose(*ahead)) return false;
        if (!(ahead->flags & kFlagWaiting) && !willBeScanned(x, y + dy)) return false;
        if (cell.vy == 0) cell.vy = 1;
        cell.flags |= kFlagWaiting;
        wake(x, y);
        return true;
    }

    // (x, y) has just been vacated by a falling cell. Cells stacked above it
    // that were waiting for exactly this get to fall now, in the same tick,
    // even if they belong to the chunk above, which already had its turn.
    void releaseWaiting(int x, int y) {
        if (releasing) return;
        releasing = true;
        for (int i = 1; i <= kMaxPull; ++i) {
            Cell* above = at(x, y - i);
            if (!above || !(above->flags & kFlagWaiting)) break;
            above->flags &= static_cast<uint8_t>(~kFlagWaiting);
            const MaterialDef& m = mats[above->material];
            bool moved = false;
            if (m.phase == Phase::Powder) moved = movePowder(x, y - i, *above, m);
            else if (m.phase == Phase::Liquid) moved = moveFluid(x, y - i, *above, m, 1);
            if (!moved) break;
        }
        releasing = false;
    }

    bool movePowder(int x, int y, Cell& cell, const MaterialDef& m) {
        int ny = y, side = 0;
        bool congested = false;
        if (Cell* moved = moveVertical(x, y, cell, m, 1, &ny, &congested)) {
            // Held up by slower grains in front: some of the crowd spills
            // sideways, so a stream that pours faster than a pile can take
            // it widens out instead of backing up into a hanging column.
            if (congested && rng.coin()) moveDiagonal(x, ny, *moved, m, 1, rng.coin() ? 1 : -1, side);
            releaseWaiting(x, y);
            return true;
        }
        if (waitsOnPendingCell(x, y, cell, 1)) return false;

        if (congested) {
            // Stuck behind moving grains: spill sideways or try again next tick.
            if (moveDiagonal(x, y, cell, m, 1, rng.coin() ? 1 : -1, side)) {
                releaseWaiting(x, y);
                return true;
            }
            wake(x, y);
            return false;
        }

        // Landed.
        cell.vy = 0;
        Cell* cur = moveDiagonal(x, y, cell, m, 1, rng.coin() ? 1 : -1, side);
        if (!cur) return false;

        // Once a grain is rolling it keeps going down the slope for a few
        // cells in the same tick. One step per tick would let a slope carry
        // away far less than a stream pours onto it, and the pile under a
        // steady pour would grow into a spike instead of a cone.
        int cx = x + side, cy = y + 1;
        for (int step = 0; step < kRollSteps; ++step) {
            Cell* below = at(cx, cy + 1);
            if (canEnter(m, below, 1)) {
                bool intoMatter = below->material != 0;
                std::swap(*cur, *below);
                cur = below;
                ++cy;
                if (intoMatter) break;
                continue;
            }
            Cell* next = at(cx + side, cy + 1);
            if (!canEnter(m, next, 1)) break;
            bool intoMatter = next->material != 0;
            std::swap(*cur, *next);
            cur = next;
            cx += side;
            ++cy;
            if (intoMatter) break;
        }
        if (cx != x + side || cy != y + 1) {
            settle(*cur, cx, cy);
            collidersDirty(x + side, y + 1);
            collidersDirty(cx, cy);
            wake(x + side, y + 1);
            wake(cx, cy);
        }
        releaseWaiting(x, y);
        return true;
    }

    // Liquids (dy = +1) and gases (dy = -1) share one rule set, mirrored.
    //
    // vx is the fluid's sideways state: its sign is the direction it last
    // travelled, its magnitude how much push it has left. That push is spent
    // as drift while falling (water leaving a ledge arcs outward) and as the
    // slide budget once it has landed (see slideSideways).
    bool moveFluid(int x, int y, Cell& cell, const MaterialDef& m, int dy) {
        int dir = rng.coin() ? 1 : -1;
        // Gas wanders a little instead of rising in straight lines.
        bool diagonalFirst = dy < 0 && rng.chance(64);
        int side = 0;
        if (diagonalFirst) {
            if (Cell* moved = moveDiagonal(x, y, cell, m, dy, dir, side)) {
                rolledTo(*moved, side);
                return true;
            }
        }
        int cy = y;
        if (Cell* moved = moveVertical(x, y, cell, m, dy, &cy)) {
            drift(x, cy, *moved, m);
            if (dy > 0) releaseWaiting(x, y);
            return true;
        }
        if (dy > 0 && waitsOnPendingCell(x, y, cell, dy)) return false;
        if (!diagonalFirst) {
            if (Cell* moved = moveDiagonal(x, y, cell, m, dy, dir, side)) {
                rolledTo(*moved, side);
                if (dy > 0) releaseWaiting(x, y);
                return true;
            }
        }

        if (cell.vy != 0) {
            // Just landed: the impact becomes sideways push.
            int sign = cell.vx > 0 ? 1 : (cell.vx < 0 ? -1 : dir);
            cell.vx = static_cast<int8_t>(sign * kSlideBudget);
            cell.vy = 0;
        }
        return slideSideways(x, y, cell, m, dy, dir);
    }

    // After a diagonal step the cell keeps heading that way.
    void rolledTo(Cell& moved, int side) {
        int push = std::max(std::abs(static_cast<int>(moved.vx)), 1);
        moved.vx = static_cast<int8_t>(side * push);
        if (moved.vy == 0) moved.vy = 1;
    }

    // Sideways drift of a cell in free fall, using up its push.
    void drift(int x, int y, Cell& cell, const MaterialDef& m) {
        int push = std::abs(static_cast<int>(cell.vx));
        if (push == 0) return;
        int sx = cell.vx > 0 ? 1 : -1;
        int want = std::min((push + 1) / 2, kMaxDrift);
        int reach = 0;
        for (int i = 1; i <= want; ++i) {
            const Cell* target = at(x + sx * i, y);
            if (!target || target->material != 0) break;
            reach = i;
        }
        cell.vx = static_cast<int8_t>(sx * (push - 1));
        if (reach == 0) return;
        Cell* target = at(x + sx * reach, y);
        std::swap(cell, *target);
        settle(*target, x + sx * reach, y);
        int pad = wakePad(m);
        wake(x, y, pad);
        wake(x + sx * reach, y, pad);
    }

    // A fluid that cannot fall spreads sideways, at most `dispersion` cells a
    // tick, hopping over cells of its own kind. It only goes when one of
    // three things holds, so that every pool eventually comes to rest and
    // its chunk can go to sleep:
    //   - there is a drop in sight in that direction,
    //   - it is under pressure (more of the fluid is stacked on it), or
    //   - it still has slide budget left from its last fall. vx holds that
    //     budget: sign = direction, magnitude = slides remaining.
    bool slideSideways(int x, int y, Cell& cell, const MaterialDef& m, int dy, int randomDir) {
        int preferred = cell.vx > 0 ? 1 : (cell.vx < 0 ? -1 : randomDir);
        int budget = std::abs(static_cast<int>(cell.vx));

        const Cell* stacked = at(x, y - dy);
        bool pressured = stacked && stacked->material != 0 && !stacked->rigid() &&
                         mats[stacked->material].phase == m.phase;

        for (int k = 0; k < 2; ++k) {
            int sx = k ? -preferred : preferred;
            int reach = 0;
            bool drop = false;
            for (int i = 1; i <= kSight; ++i) {
                const Cell* target = at(x + sx * i, y);
                if (!target) break;
                if (target->material == cell.material && !target->rigid()) {
                    if (i >= m.dispersion && reach == 0) break;  // nowhere to land
                    continue;
                }
                if (!canEnter(m, target, 0)) break;
                if (i <= m.dispersion) reach = i;
                else if (reach == 0) break;
                if (canEnter(m, at(x + sx * i, y + dy), dy)) {
                    drop = true;
                    break;
                }
            }
            if (reach == 0) continue;
            if (!drop && !pressured) {
                if (budget == 0) continue;
                --budget;
            }
            Cell* target = at(x + sx * reach, y);
            std::swap(cell, *target);
            // Moves that are driven by a drop or by pressure carry momentum.
            int push = (drop || pressured) ? std::max(budget, kLedgeMomentum) : budget;
            target->vx = static_cast<int8_t>(sx * push);
            settle(*target, x + sx * reach, y);
            wake(x, y, kFluidWakePad);
            wake(x + sx * reach, y, kFluidWakePad);
            if (dy > 0) releaseWaiting(x, y);
            return true;
        }
        return false;
    }

    // --- One cell --------------------------------------------------------------

    void updateCell(int x, int y, Cell& cell) {
        const MaterialDef& m = mats[cell.material];

        // Lifetime (smoke fades, flames die out).
        if (m.lifetime && !cell.burning()) {
            if (cell.life <= 1) {
                transmute(x, y, cell, m.expiresTo);
                return;
            }
            --cell.life;
            wake(x, y);
        }

        // Heat flow with one random neighbour, then phase change.
        int touchedTemp = -1;  // temperature of that neighbour before the exchange
        {
            int d = static_cast<int>(rng.next() >> 30);
            int nx = x + kDx4[d], ny = y + kDy4[d];
            Cell* n = at(nx, ny);
            if (n && n->material != 0) touchedTemp = n->temp;
            if (m.conductivity) {
                exchangeHeat(x, y, cell, m, n, nx, ny);
                if (cell.temp != kAmbientTemp) stayAwakeWhileUneven(x, y, cell);
            }
        }
        if (m.heatAt && cell.temp >= m.heatAt && canSetInto(x, y, m, m.heatTo)) {
            transmute(x, y, cell, m.heatTo);
            return;
        }
        if (m.coolAt && cell.temp <= m.coolAt && canSetInto(x, y, m, m.coolTo)) {
            transmute(x, y, cell, m.coolTo);
            return;
        }

        // Fire.
        if (cell.burning()) {
            if (!hasAir(x, y)) {
                // Smothered: no air, no fire.
                if (rng.chance(64)) cell.flags &= static_cast<uint8_t>(~kFlagBurning);
            } else {
                cell.temp = static_cast<uint8_t>(std::min<int>(cell.temp + 12, kBurnTemp));
                if (m.burnEmit && rng.chance(90)) {
                    int d = rng.chance(150) ? 3 : static_cast<int>(rng.next() >> 30);  // mostly upward
                    int nx = x + kDx4[d], ny = y + kDy4[d];
                    Cell* n = at(nx, ny);
                    if (n && n->material == 0) {
                        *n = world.makeCell(m.burnEmit, rng);
                        if (world.blocksBodies(*n)) collidersDirty(nx, ny);
                        wake(nx, ny);
                    }
                }
                if (rng.chance(64)) {
                    if (cell.life <= 1) {
                        // Burnt out. Most of it is simply gone; some leaves residue.
                        transmute(x, y, cell, rng.chance(m.residueChance) ? m.burnsTo : MaterialId(0));
                        return;
                    }
                    --cell.life;
                }
            }
            wake(x, y);
        } else if (m.igniteAt && (cell.temp >= m.igniteAt || touchedTemp >= m.igniteAt) &&
                   rng.chance(m.flammability) && hasAir(x, y)) {
            // Hot enough itself, or touching something hotter than its
            // ignition point (a flame, lava, a burning neighbour).
            cell.flags |= kFlagBurning;
            cell.life = std::max<uint8_t>(m.burnTime, 1);
            wake(x, y);
        }

        // Reaction with one random neighbour.
        {
            int d = static_cast<int>(rng.next() >> 30);
            int nx = x + kDx4[d], ny = y + kDy4[d];
            Cell* n = at(nx, ny);
            if (n && n->material != 0 && n->material != cell.material) {
                const Reaction* r = mats.reaction(cell.material, n->material);
                if (r && rng.chance(r->chance)) {
                    if (r->bOut != n->material) transmute(nx, ny, *n, r->bOut);
                    if (r->aOut != cell.material) {
                        transmute(x, y, cell, r->aOut);
                        return;
                    }
                }
            }
        }

        // Movement.
        if (cell.rigid()) return;
        switch (m.phase) {
            case Phase::Powder: movePowder(x, y, cell, m); break;
            case Phase::Liquid: moveFluid(x, y, cell, m, 1); break;
            case Phase::Gas: moveFluid(x, y, cell, m, -1); break;
            default: break;
        }
    }

    void run() {
        const DirtyRect r = chunk.simRect;
        // Bottom-up, so a falling column moves as one piece.
        for (int y = r.y1; y >= r.y0; --y) {
            for (int i = r.x0; i <= r.x1; ++i) {
                int x = leftToRight ? i : r.x1 - (i - r.x0);
                Cell& cell = chunk.cells[(y << kChunkShift) + x];
                if (cell.material == 0) continue;
                if (cell.flags & kFlagMoved) {
                    // Already updated this tick: it moved ahead of the scan.
                    // The wake covers the rare case where it was shoved here
                    // by something else and still needs its own turn.
                    cell.flags &= static_cast<uint8_t>(~kFlagMoved);
                    wake(x, y);
                    continue;
                }
                cell.flags &= static_cast<uint8_t>(~kFlagWaiting);
                scanX = x;
                scanY = y;
                updateCell(x, y, cell);
            }
        }
        chunk.lock.lock();
        chunk.simNext.merge(own);
        chunk.renderRect.merge(own);
        chunk.lock.unlock();
    }
};

}  // namespace

void CellSim::step(World& world, JobSystem& jobs) {
    ++frame_;

    // Hand each chunk the box collected during the previous tick.
    for (auto& group : groups_) group.clear();
    activeChunks_ = 0;
    for (Chunk* c : world.chunks()) {
        c->simRect = c->simNext;
        c->simNext.clear();
        if (c->simRect.empty()) continue;
        groups_[groupOf(*c)].push_back(c);
        ++activeChunks_;
    }

    const bool leftToRight = (frame_ & 1) != 0;
    const MaterialTable& mats = world.materials();

    // Shuffle the order of the four groups every tick. Whether a chunk runs
    // before or after its neighbour decides how freely material crosses the
    // border that tick, so a fixed order would favour one direction.
    int order[4] = {0, 1, 2, 3};
    Rng orderRng(hash32(frame_, 0x51ED270Bu, 0));
    for (int i = 3; i > 0; --i) std::swap(order[i], order[orderRng.range(static_cast<uint32_t>(i + 1))]);

    int passOf[4];
    for (int pass = 0; pass < 4; ++pass) passOf[order[pass]] = pass;

    for (int pass = 0; pass < 4; ++pass) {
        std::vector<Chunk*>& group = groups_[order[pass]];
        jobs.parallelFor(group.size(), [&](size_t i) {
            Chunk& chunk = *group[i];
            uint32_t seed = hash32(frame_, static_cast<uint32_t>(chunk.cx), static_cast<uint32_t>(chunk.cy));
            ChunkUpdater updater{world, mats, chunk, Rng(seed), leftToRight, pass, passOf, DirtyRect{}};
            updater.run();
        });
    }
}

}  // namespace lethyan
