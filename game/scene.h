#pragma once

#include <vector>

#include "engine/engine.h"
#include "game/canvas.h"

namespace game {

inline constexpr int kWorldW = 1280;  // 20 chunks
inline constexpr int kWorldH = 320;   // 5 chunks
inline constexpr int kGroundY = 250;  // top of the ground in the camp

// PixelBody::tag of the chest: the one prop the rider walks through.
inline constexpr uint32_t kChestTag = 1;

// A place where fire keeps being fed into the simulation (campfire, brazier).
// The flames themselves are ordinary fire cells: they rise, give off smoke,
// heat what they touch and can be put out for a moment by water.
struct FireSource {
    int x0, y0, x1, y1;   // cells in which new flames appear
    float perTick;        // average flames per tick
};

// A soft glow drawn over the finished frame.
struct Light {
    float x, y, radius;
    int r, g, b;
    // If set, the glow follows how much fire is burning in this box.
    bool fromFire = false;
    int fx0 = 0, fy0 = 0, fx1 = 0, fy1 = 0;
};

struct Scene {
    // World-sized picture drawn behind the simulated cells: the inside of
    // the hall, a fence. Everything a body or a vial can hit is made of
    // cells instead and lives in the engine's world.
    Canvas decor;
    std::vector<FireSource> fires;
    std::vector<Light> lights;
    float playerStartX = 0, horseStartX = 0;
};

// Creates the world's chunks and builds the camp into them: ground, hall,
// campfire, brazier and all the loose props.
void buildScene(lethyan::Engine& engine, Scene& scene);

// Far and middle backdrop layers (sky is drawn separately). Both tile
// horizontally and scroll slower than the world.
void paintBackdrops(Canvas& sky, Canvas& farLayer, Canvas& midLayer);

}  // namespace game
