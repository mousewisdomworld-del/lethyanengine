#pragma once

#include <string>
#include <vector>

#include "engine/materials/material.h"
#include "engine/world/cell.h"

namespace game {

// A doorway in a blueprint, filled with `door` cells.
struct DoorSpec {
    int x, y, w, h;  // cells, top-left corner
    int hinge;       // the side the leaf folds to when open: -1 left, +1 right
};

// A hearth: a box where the fire is kept burning.
struct HearthSpec {
    int x0, y0, x1, y1;
    float perTick;
};

// A building drawn in cells, in cross-section: side walls, floors and roof
// are what the rider stands on and bumps into, the far wall of each room
// (and what hangs on it) is behind them. Ground level is the bottom row.
// Stone becomes fixed cells. Every wooden part becomes a rigid body: cells
// with the same `part` number (1 and up) form one body, and loose timber
// and planks with part 0 each become a body of their own, so wood can burn,
// break and fall.
struct Blueprint {
    std::string name;
    std::string note;   // one line about it, for the catalog
    int w = 0, h = 0;
    std::vector<lethyan::Cell> cells;  // row-major, w * h
    std::vector<uint8_t> part;         // row-major, w * h
    std::vector<DoorSpec> doors;
    std::vector<HearthSpec> hearths;

    const lethyan::Cell& at(int x, int y) const { return cells[size_t(y) * w + x]; }
    uint8_t partAt(int x, int y) const { return part[size_t(y) * w + x]; }
};

// The catalog of buildings for the two cities. Nothing here is placed in
// the game yet: these are for review first (tools/building_catalog renders
// them to catalog/*.png).
std::vector<Blueprint> ordaranBuildings(const lethyan::MaterialTable& materials);
std::vector<Blueprint> levencordBuildings(const lethyan::MaterialTable& materials);

}  // namespace game
