#include "engine/engine.h"

#include <utility>

namespace lethyan {

Engine::Engine(MaterialTable materials, const EngineConfig& config)
    : materials_(std::move(materials)),
      jobs_(config.threads),
      world_(materials_),
      physics_(world_, particles_, config.gravity) {
    particles_.gravity = config.gravity;
}

void Engine::step() {
    // 1. Rigid bodies: read back damage, rebuild colliders, move, re-stamp.
    //    Bodies are in the grid as solid cells while the cell simulation
    //    runs, so sand piles on them and liquid flows around them.
    physics_.preStep();
    physics_.step(kTimeStep);
    physics_.postStep();

    // 2. Cellular automaton: movement, heat, fire, reactions.
    sim_.step(world_, jobs_);

    // 3. Free-flying cells.
    particles_.update(world_, kTimeStep);
}

}  // namespace lethyan
