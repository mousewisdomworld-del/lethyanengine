#pragma once

#include "engine/core/job_system.h"
#include "engine/materials/material.h"
#include "engine/physics/physics_world.h"
#include "engine/sim/cell_sim.h"
#include "engine/sim/particles.h"
#include "engine/world/world.h"

namespace lethyan {

struct EngineConfig {
    unsigned threads = 0;     // simulation threads, 0 = one per hardware thread
    float gravity = 500.0f;   // cells per second squared, for bodies and particles
};

// Owns every system and runs them in the right order. One step() is one
// fixed tick of kTimeStep seconds.
class Engine {
public:
    static constexpr float kTimeStep = 1.0f / 60.0f;

    explicit Engine(MaterialTable materials, const EngineConfig& config = {});

    void step();

    const MaterialTable& materials() const { return materials_; }
    World& world() { return world_; }
    const World& world() const { return world_; }
    const ParticleSystem& particles() const { return particles_; }
    const PhysicsWorld& physics() const { return physics_; }
    CellSim& sim() { return sim_; }
    ParticleSystem& particles() { return particles_; }
    PhysicsWorld& physics() { return physics_; }
    JobSystem& jobs() { return jobs_; }

private:
    MaterialTable materials_;
    JobSystem jobs_;
    World world_;
    ParticleSystem particles_;
    PhysicsWorld physics_;
    CellSim sim_;
};

}  // namespace lethyan
