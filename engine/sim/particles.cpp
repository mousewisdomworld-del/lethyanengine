#include "engine/sim/particles.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace lethyan {

namespace {

constexpr int kEscapeCellsPerTick = 6;
constexpr uint16_t kMaxAge = 1200;
constexpr size_t kMaxParticles = 200000;

// Puts the particle's cell back into the grid at (x, y) if that spot is free.
bool deposit(World& world, int x, int y, const Particle& p) {
    Cell* target = world.cellPtr(x, y);
    if (!target || target->material != 0) return false;
    Cell cell = p.cell;
    cell.flags &= static_cast<uint8_t>(~(kFlagRigid | kFlagMoved | kFlagWaiting));
    cell.vx = 0;
    cell.vy = 0;
    return world.setCell(x, y, cell);
}

// Looks for a free cell near (x, y), nearest ring first.
bool depositNearby(World& world, int x, int y, const Particle& p) {
    for (int r = 0; r <= 6; ++r) {
        for (int dy = -r; dy <= r; ++dy) {
            for (int dx = -r; dx <= r; ++dx) {
                if (std::max(std::abs(dx), std::abs(dy)) != r) continue;
                if (deposit(world, x + dx, y + dy, p)) return true;
            }
        }
    }
    return false;
}

}  // namespace

void ParticleSystem::spawn(float x, float y, float vx, float vy, const Cell& cell, int escapeDir) {
    if (cell.material == 0 || particles_.size() >= kMaxParticles) return;
    Particle p;
    p.x = x;
    p.y = y;
    p.vx = vx;
    p.vy = vy;
    p.cell = cell;
    p.escaping = true;  // cleared as soon as it is found in open space
    p.escapeDir = static_cast<int8_t>(escapeDir < 0 ? -1 : 1);
    particles_.push_back(p);
}

Dig digToOpenSpace(const World& world, int& x, int& y, int dir, int maxSteps) {
    for (int step = 0; step < maxSteps; ++step) {
        const Cell* here = world.cellPtr(x, y);
        if (!here) return Dig::OutOfWorld;
        if (here->material == 0) return Dig::Found;

        const Cell* up = world.cellPtr(x, y - 1);
        const Cell* side = world.cellPtr(x + dir, y);
        if (!here->rigid()) {
            // In loose material with air beside it: that is open space. This
            // also stops it climbing a thin falling stream to the top.
            const Cell* other = world.cellPtr(x - dir, y);
            if (side && side->material == 0) {
                x += dir;
                return Dig::Found;
            }
            if (other && other->material == 0) {
                x -= dir;
                return Dig::Found;
            }
        }
        bool upOpen = up && !world.isStaticSolid(*up);
        bool sideOpen = side && !world.isStaticSolid(*side);

        // Inside a body, or under one: leave sideways. Otherwise rise.
        bool goSideways = here->rigid() || (up && up->rigid());
        if (goSideways && sideOpen) x += dir;
        else if (upOpen) --y;
        else if (sideOpen) x += dir;
        else return up || side ? Dig::Blocked : Dig::OutOfWorld;
    }
    return Dig::Moving;
}

namespace {

// Moves a buried particle a few cells toward open space. Returns false if
// the particle is finished (deposited or lost).
bool escapeStep(World& world, Particle& p) {
    int x = static_cast<int>(std::floor(p.x)), y = static_cast<int>(std::floor(p.y));
    Dig result = digToOpenSpace(world, x, y, p.escapeDir, kEscapeCellsPerTick);
    if (result == Dig::OutOfWorld) return false;
    if (result == Dig::Blocked) {
        depositNearby(world, x, y, p);
        return false;
    }
    if (result == Dig::Found) p.escaping = false;
    p.x = x + 0.5f;
    p.y = y + 0.5f;
    return true;
}

}  // namespace

void ParticleSystem::update(World& world, float dt) {
    size_t kept = 0;
    for (size_t i = 0; i < particles_.size(); ++i) {
        Particle p = particles_[i];
        bool alive = true;

        int cellX = static_cast<int>(std::floor(p.x)), cellY = static_cast<int>(std::floor(p.y));
        if (!p.escaping) {
            // Something may have moved in on top of it since last tick.
            const Cell* here = world.cellPtr(cellX, cellY);
            if (!here) alive = false;
            else if (here->material != 0) p.escaping = true;
        }

        if (alive && p.escaping) {
            alive = escapeStep(world, p);
        } else if (alive) {
            p.vy += gravity * dt;
            float dx = p.vx * dt, dy = p.vy * dt;
            int steps = std::max(1, static_cast<int>(std::ceil(std::max(std::fabs(dx), std::fabs(dy)))));
            float sx = dx / static_cast<float>(steps), sy = dy / static_cast<float>(steps);

            int freeX = cellX, freeY = cellY;
            for (int s = 0; s < steps; ++s) {
                float nx = p.x + sx, ny = p.y + sy;
                int cx = static_cast<int>(std::floor(nx)), cy = static_cast<int>(std::floor(ny));
                const Cell* c = world.cellPtr(cx, cy);
                if (!c) {
                    alive = false;  // left the loaded world
                    break;
                }
                if (c->material != 0) {
                    // Hit something: settle in the last free cell on the way
                    // here. If even the surroundings are full, dig out again.
                    if (deposit(world, freeX, freeY, p) || depositNearby(world, freeX, freeY, p)) alive = false;
                    else p.escaping = true;
                    break;
                }
                freeX = cx;
                freeY = cy;
                p.x = nx;
                p.y = ny;
            }
        }

        if (alive && ++p.age > kMaxAge) {
            // Give up on particles that never find a place.
            depositNearby(world, static_cast<int>(std::floor(p.x)), static_cast<int>(std::floor(p.y)), p);
            alive = false;
        }
        if (alive) particles_[kept++] = p;
    }
    particles_.resize(kept);
}

}  // namespace lethyan
