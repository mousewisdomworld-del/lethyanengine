#pragma once

#include <cstdint>
#include <vector>

#include "engine/world/world.h"

namespace lethyan {

// A cell that has left the grid and flies on its own: splashes, debris and
// whatever a rigid body shoves out of its way. It carries the full Cell, so
// it lands as exactly the material (and temperature) it took off as.
struct Particle {
    float x = 0, y = 0;
    float vx = 0, vy = 0;
    Cell cell;
    uint16_t age = 0;
    // True while the particle is still buried in whatever pushed it out. It
    // works its way to open space first (sideways out of a rigid body, then
    // up through loose material) and only then starts to fly.
    bool escaping = false;
    int8_t escapeDir = 1;  // which side of the body it leaves by
};

// Result of digToOpenSpace.
enum class Dig {
    Found,       // (x, y) is now an empty cell
    Moving,      // ran out of steps; (x, y) is as far as it got
    Blocked,     // boxed in by terrain; (x, y) is where it stopped
    OutOfWorld,  // walked off the loaded chunks
};

// Walks from a buried position toward open space: sideways (in direction dir,
// -1 or +1) while inside a rigid body, straight up while inside loose
// material. Terrain is never passed through. Used for whatever a rigid body
// pushes out of its way.
Dig digToOpenSpace(const World& world, int& x, int& y, int dir, int maxSteps);

class ParticleSystem {
public:
    float gravity = 500.0f;  // cells per second squared

    // escapeDir (-1 or +1) is the side a buried particle heads for.
    void spawn(float x, float y, float vx, float vy, const Cell& cell, int escapeDir = 1);
    void update(World& world, float dt);

    const std::vector<Particle>& particles() const { return particles_; }
    size_t count() const { return particles_.size(); }

private:
    std::vector<Particle> particles_;
};

}  // namespace lethyan
