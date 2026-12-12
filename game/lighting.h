#pragma once

#include <cstdint>
#include <vector>

namespace game {

struct Rgb {
    float r = 0, g = 0, b = 0;
};

// How a cell treats light passing through it.
enum LightOpacity : uint8_t {
    kLightAir = 0,      // open air, smoke, steam
    kLightBacking = 1,  // the far wall of a room: lit, but light crosses the room in front of it
    kLightLiquid = 2,   // dims light a little
    kLightSolid = 3,    // lit on its surface, dark a few cells in
};

// Light over a window of the world, worked out on a grid of 2 x 2 cell
// blocks. Sky light falls straight down open columns; emitters (flames,
// embers, lamplight, a burning arrow, a blast) give off coloured light. Both
// spread from block to block, fading a little in the open and a lot inside
// anything solid, so the open land is in dusk light, a room is dark except
// where its lamps and doorways light it, and fire throws light over the
// ground around it.
class LightMap {
public:
    static constexpr int kBlock = 2;

    struct Emitter {
        int x, y;   // cell in the window
        Rgb color;  // 1.0 = full light, more reaches further
    };

    // `opacity` is w * h cells, row-major. `skyTop[x]` is the first row of
    // column x (0..h) that stops sky light, or -1 if the column is roofed
    // over somewhere above the window. `groundTop[x]` is the row where the
    // land itself begins in column x (whatever stands on it): the earth is
    // lit from there down, fading with depth, so its cut face can be seen
    // under props and buildings too.
    void compute(int w, int h, const std::vector<uint8_t>& opacity, const std::vector<Emitter>& emitters,
                 const std::vector<int>& skyTop, const std::vector<int>& groundTop, Rgb sky);

    // Light at a cell of the window (smoothly between blocks): everything,
    // and the part that comes from emitters only (which also glows in the air).
    Rgb at(float x, float y) const;
    Rgb glowAt(float x, float y) const;

    // The same for a whole row of cells at once (much faster): light and
    // glow for cells x0 .. x0 + count - 1 of row y.
    void row(int y, int x0, int count, std::vector<Rgb>& light, std::vector<Rgb>& glow) const;

private:
    template <typename Get>
    Rgb sample(float x, float y, Get get) const;

    int bw_ = 0, bh_ = 0;
    Rgb skyColor_;
    std::vector<uint8_t> opacity_;  // per block
    std::vector<Rgb> emit_, total_;
    mutable std::vector<Rgb> rowLight_, rowGlow_;
    std::vector<float> sky_;
};

}  // namespace game
