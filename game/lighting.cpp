#include "game/lighting.h"

#include <algorithm>
#include <cmath>

namespace game {

namespace {

// How much light carries from one block into the next, by what the next one is.
constexpr float kCarry[4] = {0.88f, 0.88f, 0.72f, 0.36f};
constexpr float kAmbient = 0.035f;     // nothing is ever quite black
constexpr float kIntoGround = 0.9f;    // sky light fading block by block down into the ground
constexpr float kIndoors = 0.3f;       // rooms are dim, never black: you can see inside
constexpr float kBuilt = 0.5f;         // what is built above the land shows its face to the open air

}  // namespace

void LightMap::compute(int w, int h, const std::vector<uint8_t>& opacity, const std::vector<Emitter>& emitters,
                       const std::vector<int>& skyTop, const std::vector<int>& groundTop, Rgb sky) {
    bw_ = (w + kBlock - 1) / kBlock;
    bh_ = (h + kBlock - 1) / kBlock;
    skyColor_ = sky;
    const size_t n = size_t(bw_) * bh_;
    opacity_.assign(n, kLightAir);
    emit_.assign(n, Rgb{});
    sky_.assign(n, 0.0f);

    // A block is solid if at least half of it is; otherwise it takes the
    // densest of what is in it.
    for (int by = 0; by < bh_; ++by) {
        for (int bx = 0; bx < bw_; ++bx) {
            int solid = 0, densest = 0, cells = 0;
            for (int dy = 0; dy < kBlock; ++dy) {
                for (int dx = 0; dx < kBlock; ++dx) {
                    int x = bx * kBlock + dx, y = by * kBlock + dy;
                    if (x >= w || y >= h) continue;
                    uint8_t o = opacity[size_t(y) * w + x];
                    ++cells;
                    if (o == kLightSolid) ++solid;
                    else densest = std::max<int>(densest, o);
                }
            }
            opacity_[size_t(by) * bw_ + bx] = static_cast<uint8_t>(solid * 2 >= cells ? kLightSolid : densest);
        }
    }

    // Sky light down every open column.
    for (int bx = 0; bx < bw_; ++bx) {
        int top = h;
        for (int dx = 0; dx < kBlock; ++dx) {
            int x = bx * kBlock + dx;
            if (x < w) top = std::min(top, skyTop[x] < 0 ? -1 : skyTop[x]);
        }
        if (top < 0) continue;
        int by = 0;
        for (; by * kBlock < top && by < bh_; ++by) sky_[size_t(by) * bw_ + bx] = 1.0f;
        // It carries on fading down into the ground it falls on (so the
        // earth near the surface can be seen), but stops at any hollow
        // under it: a room under a roof gets no light through the roof.
        float s = 1.0f;
        for (; by < bh_ && opacity_[size_t(by) * bw_ + bx] == kLightSolid; ++by) {
            s *= kIntoGround;
            sky_[size_t(by) * bw_ + bx] = s;
        }
    }

    for (const Emitter& e : emitters) {
        if (e.x < 0 || e.y < 0 || e.x >= w || e.y >= h) continue;
        Rgb& b = emit_[size_t(e.y / kBlock) * bw_ + e.x / kBlock];
        b.r = std::max(b.r, e.color.r);
        b.g = std::max(b.g, e.color.g);
        b.b = std::max(b.b, e.color.b);
    }

    // Spread: sweeps in all four directions, twice, each block taking the
    // brightest of what it has and what its neighbour passes on.
    auto pass = [&](size_t to, size_t from) {
        float k = kCarry[opacity_[to]];
        Rgb& t = emit_[to];
        const Rgb& f = emit_[from];
        t.r = std::max(t.r, f.r * k);
        t.g = std::max(t.g, f.g * k);
        t.b = std::max(t.b, f.b * k);
        sky_[to] = std::max(sky_[to], sky_[from] * k);
    };
    // The land, lit by depth below its own surface.
    for (int bx = 0; bx < bw_; ++bx) {
        int x = std::min(bx * kBlock, w - 1);
        float s = 1.0f;
        for (int by = std::max(0, groundTop[x] / kBlock); by < bh_; ++by) {
            size_t i = size_t(by) * bw_ + bx;
            if (opacity_[i] != kLightSolid) continue;  // caves stay dark
            sky_[i] = std::max(sky_[i], s);
            s *= kIntoGround;
            if (s < 0.01f) break;
        }
    }
    for (size_t i = 0; i < n; ++i) {
        if (opacity_[i] == kLightBacking) sky_[i] = std::max(sky_[i], kIndoors);
    }
    // Walls, towers and roofs standing above the land: a thick wall is
    // seen from the side, not from inside, so it is never darker than this.
    for (int bx = 0; bx < bw_; ++bx) {
        int x = std::min(bx * kBlock, w - 1);
        for (int by = 0; by < bh_ && (by + 1) * kBlock <= groundTop[x]; ++by) {
            size_t i = size_t(by) * bw_ + bx;
            if (opacity_[i] == kLightSolid) sky_[i] = std::max(sky_[i], kBuilt);
        }
    }
    for (int round = 0; round < 2; ++round) {
        for (int by = 0; by < bh_; ++by) {
            size_t row = size_t(by) * bw_;
            for (int bx = 1; bx < bw_; ++bx) pass(row + bx, row + bx - 1);
            for (int bx = bw_ - 2; bx >= 0; --bx) pass(row + bx, row + bx + 1);
        }
        for (int bx = 0; bx < bw_; ++bx) {
            for (int by = 1; by < bh_; ++by) pass(size_t(by) * bw_ + bx, size_t(by - 1) * bw_ + bx);
            for (int by = bh_ - 2; by >= 0; --by) pass(size_t(by) * bw_ + bx, size_t(by + 1) * bw_ + bx);
        }
    }
    total_.resize(n);
    for (size_t i = 0; i < n; ++i) {
        total_[i] = Rgb{kAmbient + sky_[i] * sky.r + emit_[i].r, kAmbient + sky_[i] * sky.g + emit_[i].g, kAmbient + sky_[i] * sky.b + emit_[i].b};
    }
}

template <typename Get>
Rgb LightMap::sample(float x, float y, Get get) const {
    if (bw_ == 0) return Rgb{1, 1, 1};
    float fx = std::clamp(x / kBlock - 0.5f, 0.0f, static_cast<float>(bw_ - 1));
    float fy = std::clamp(y / kBlock - 0.5f, 0.0f, static_cast<float>(bh_ - 1));
    int x0 = static_cast<int>(fx), y0 = static_cast<int>(fy);
    int x1 = std::min(x0 + 1, bw_ - 1), y1 = std::min(y0 + 1, bh_ - 1);
    float tx = fx - x0, ty = fy - y0;
    Rgb a = get(size_t(y0) * bw_ + x0), b = get(size_t(y0) * bw_ + x1), c = get(size_t(y1) * bw_ + x0), d = get(size_t(y1) * bw_ + x1);
    auto mix = [&](float p, float q, float r, float s) { return (p * (1 - tx) + q * tx) * (1 - ty) + (r * (1 - tx) + s * tx) * ty; };
    return Rgb{mix(a.r, b.r, c.r, d.r), mix(a.g, b.g, c.g, d.g), mix(a.b, b.b, c.b, d.b)};
}

Rgb LightMap::at(float x, float y) const {
    return sample(x, y, [this](size_t i) { return total_[i]; });
}

void LightMap::row(int y, int x0, int count, std::vector<Rgb>& light, std::vector<Rgb>& glow) const {
    light.resize(size_t(count));
    glow.resize(size_t(count));
    // Blend the two block rows around y once, then along the row.
    float fy = std::clamp((y + 0.5f) / kBlock - 0.5f, 0.0f, static_cast<float>(bh_ - 1));
    int y0 = static_cast<int>(fy), y1 = std::min(y0 + 1, bh_ - 1);
    float ty = fy - y0;
    rowLight_.resize(size_t(bw_));
    rowGlow_.resize(size_t(bw_));
    for (int bx = 0; bx < bw_; ++bx) {
        const Rgb& a = total_[size_t(y0) * bw_ + bx];
        const Rgb& b = total_[size_t(y1) * bw_ + bx];
        rowLight_[bx] = Rgb{a.r + (b.r - a.r) * ty, a.g + (b.g - a.g) * ty, a.b + (b.b - a.b) * ty};
        const Rgb& c = emit_[size_t(y0) * bw_ + bx];
        const Rgb& d = emit_[size_t(y1) * bw_ + bx];
        rowGlow_[bx] = Rgb{c.r + (d.r - c.r) * ty, c.g + (d.g - c.g) * ty, c.b + (d.b - c.b) * ty};
    }
    for (int i = 0; i < count; ++i) {
        float fx = std::clamp((x0 + i + 0.5f) / kBlock - 0.5f, 0.0f, static_cast<float>(bw_ - 1));
        int a = static_cast<int>(fx), b = std::min(a + 1, bw_ - 1);
        float t = fx - a;
        const Rgb &la = rowLight_[a], &lb = rowLight_[b], &ga = rowGlow_[a], &gb = rowGlow_[b];
        light[i] = Rgb{la.r + (lb.r - la.r) * t, la.g + (lb.g - la.g) * t, la.b + (lb.b - la.b) * t};
        glow[i] = Rgb{ga.r + (gb.r - ga.r) * t, ga.g + (gb.g - ga.g) * t, ga.b + (gb.b - ga.b) * t};
    }
}

Rgb LightMap::glowAt(float x, float y) const {
    return sample(x, y, [this](size_t i) { return emit_[i]; });
}

}  // namespace game
