#pragma once

#include <algorithm>
#include <cstdint>

#include "engine/materials/material.h"
#include "engine/world/cell.h"

namespace lethyan {

// Colour of one cell as 0xAARRGGBB. Empty cells are fully transparent.
// Kept free of any graphics API so tools and tests can use it too.
inline uint32_t cellColor(const Cell& cell, const MaterialTable& materials) {
    if (cell.material == 0) return 0;
    const MaterialDef& def = materials[cell.material];
    int r = (def.color >> 16) & 0xFF;
    int g = (def.color >> 8) & 0xFF;
    int b = def.color & 0xFF;

    // Per-pixel brightness noise so flat areas do not look like plastic.
    int noise = ((static_cast<int>(cell.shade) - 128) * def.colorVariation) / 128;
    r += noise;
    g += noise;
    b += noise;

    if (cell.burning()) {
        r = (r + 2 * 255) / 3;
        g = (g + 2 * 130) / 3;
        b = b / 3;
    } else if (cell.temp > 130 && def.phase != Phase::Gas) {
        // Hot matter glows.
        int glow = std::min(255, (cell.temp - 130) * 2);
        r += glow / 2;
        g += glow / 8;
    }

    r = std::clamp(r, 0, 255);
    g = std::clamp(g, 0, 255);
    b = std::clamp(b, 0, 255);
    return 0xFF000000u | (static_cast<uint32_t>(r) << 16) | (static_cast<uint32_t>(g) << 8) | static_cast<uint32_t>(b);
}

}  // namespace lethyan
