#pragma once

#include <string>
#include <vector>

#include "engine/materials/material.h"
#include "engine/world/cell.h"

namespace game {

// A building drawn in cells, ready to be stamped into the world. Ground
// level is the bottom row. Stone parts are meant to become terrain; parts
// of timber and plank are meant to become rigid bodies, so they can burn,
// break and fall (see `Blueprint::isTimber`).
struct Blueprint {
    std::string name;
    std::string note;   // one line about it, for the catalog
    int w = 0, h = 0;
    std::vector<lethyan::Cell> cells;  // row-major, w * h

    const lethyan::Cell& at(int x, int y) const { return cells[size_t(y) * w + x]; }
};

// The catalog of buildings for the two cities. Nothing here is placed in
// the game yet: these are for review first (tools/building_catalog renders
// them to catalog/*.png).
std::vector<Blueprint> ordaranBuildings(const lethyan::MaterialTable& materials);
std::vector<Blueprint> levencordBuildings(const lethyan::MaterialTable& materials);

}  // namespace game
