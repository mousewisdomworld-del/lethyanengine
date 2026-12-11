#pragma once

#include <vector>

#include "engine/engine.h"

namespace game {

// The land from end to end, after the sketch of the world:
//
//   x      0 ..  1100   open sea, its floor rising to the shore
//       1100 ..  3100   Ordaran: harbour flats, then the town climbing a
//                       hill to the castle, and down again to the plain
//       3100 ..  4500   the plain outside Ordaran
//       4500 ..  5600   a valley
//       5600 .. 10400   Mount Miyr: long foothills, a steep rocky summit
//                       with snow, and the slope down the far side
//      10400 .. 13200   the eastern plain
//      13200 .. 14880   Levencord: pale limestone terraces stepping up
//      14880 .. 16320   a shelf above the top terrace: the camp
//      16320 .. 16384   the mountainside, closing off the end of the world
//
// Heights are world y (down is positive). Every slope can be walked: the
// steepest climbs at 3.5 cells per cell, about the most a step up allows.
class Terrain {
public:
    Terrain();

    int surface(int x) const;  // world y of the top of the ground
    const std::vector<int>& surfaces() const { return surface_; }

    // Creates the band of chunks around the surface and fills it: sea,
    // shore, turf, soil, earth, rock, cliffs and snow. Leaves the camp's
    // columns to the camp, which builds its own ground.
    void build(lethyan::Engine& engine) const;

private:
    std::vector<int> surface_;
};

}  // namespace game
