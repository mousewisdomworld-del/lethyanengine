#pragma once

#include "engine/engine.h"

namespace lethyan {

// Size of the sandbox world in cells (10 x 6 chunks).
inline constexpr int kDemoWidth = 640;
inline constexpr int kDemoHeight = 384;

// Fills an empty engine with the starting scene of the sandbox: a pool, a
// wooden shelf with sand on it, a dune, a cup of oil, a lava pit with ice
// hanging over it, and a few rigid bodies.
void buildDemoScene(Engine& engine);

}  // namespace lethyan
