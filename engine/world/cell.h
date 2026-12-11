#pragma once

#include <cstdint>

#include "engine/core/types.h"

namespace lethyan {

// Temperature is an abstract 0..255 scale. Empty space behaves like air at
// kAmbientTemp that slowly pulls everything touching it back toward ambient.
inline constexpr uint8_t kAmbientTemp = 30;
inline constexpr uint8_t kAirConductivity = 6;

enum CellFlags : uint8_t {
    // Set on a cell that moved to a spot the scan has not reached yet this
    // tick, so it is not updated twice. Cleared when the scan gets there.
    kFlagMoved = 0x01,
    // Set on a falling cell that could not move because the cell in its way
    // had not finished moving yet. Whoever clears the way pulls it along.
    kFlagWaiting = 0x02,
    kFlagBurning = 0x04,
    // The cell belongs to a rigid body. It never moves on its own; if the
    // simulation turns it into something else the flag is dropped and the
    // body notices the loss on its next sync.
    kFlagRigid = 0x08,
};

// One pixel of the world.
struct Cell {
    MaterialId material = 0;  // index into the MaterialTable, 0 = empty
    uint8_t flags = 0;        // CellFlags
    uint8_t life = 0;         // lifetime countdown, or fuel left while burning
    int8_t vx = 0;            // last horizontal flow direction
    int8_t vy = 0;            // fall speed in 1/8 cells per tick
    uint8_t temp = kAmbientTemp;
    uint8_t shade = 0;        // per-pixel colour variation

    bool empty() const { return material == 0; }
    bool burning() const { return (flags & kFlagBurning) != 0; }
    bool rigid() const { return (flags & kFlagRigid) != 0; }
};

static_assert(sizeof(Cell) == 8, "Cell is expected to stay 8 bytes");

}  // namespace lethyan
