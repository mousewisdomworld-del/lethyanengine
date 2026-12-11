#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <vector>

namespace game {

// Colours are 0xAARRGGBB. Alpha 0 means "nothing here".
inline constexpr uint32_t rgb(int r, int g, int b) {
    return 0xFF000000u | (static_cast<uint32_t>(r) << 16) | (static_cast<uint32_t>(g) << 8) | static_cast<uint32_t>(b);
}

// Multiplies the brightness of a colour.
inline uint32_t scaled(uint32_t c, float k) {
    int r = std::clamp(static_cast<int>(((c >> 16) & 0xFF) * k), 0, 255);
    int g = std::clamp(static_cast<int>(((c >> 8) & 0xFF) * k), 0, 255);
    int b = std::clamp(static_cast<int>((c & 0xFF) * k), 0, 255);
    return (c & 0xFF000000u) | (static_cast<uint32_t>(r) << 16) | (static_cast<uint32_t>(g) << 8) | static_cast<uint32_t>(b);
}

inline uint32_t mixed(uint32_t a, uint32_t b, float t) {
    auto channel = [&](int shift) {
        float x = static_cast<float>((a >> shift) & 0xFF), y = static_cast<float>((b >> shift) & 0xFF);
        return static_cast<uint32_t>(std::clamp(x + (y - x) * t, 0.0f, 255.0f)) << shift;
    };
    return 0xFF000000u | channel(16) | channel(8) | channel(0);
}

// A small software framebuffer. Everything the game draws that is not a
// simulated cell (sky, backdrop, horse, rider, vials) goes through this, so
// every pixel on screen is the size of one world cell.
struct Canvas {
    int w = 0, h = 0;
    std::vector<uint32_t> px;

    Canvas() = default;
    Canvas(int width, int height, uint32_t fill = 0) : w(width), h(height), px(size_t(width) * height, fill) {}

    void clear(uint32_t c = 0) { std::fill(px.begin(), px.end(), c); }
    bool inside(int x, int y) const { return x >= 0 && y >= 0 && x < w && y < h; }

    uint32_t get(int x, int y) const { return inside(x, y) ? px[size_t(y) * w + x] : 0; }
    void set(int x, int y, uint32_t c) {
        if (inside(x, y)) px[size_t(y) * w + x] = c;
    }
    // Adds light on top of what is there.
    void add(int x, int y, int r, int g, int b) {
        if (!inside(x, y)) return;
        uint32_t& p = px[size_t(y) * w + x];
        int nr = std::min(255, static_cast<int>((p >> 16) & 0xFF) + r);
        int ng = std::min(255, static_cast<int>((p >> 8) & 0xFF) + g);
        int nb = std::min(255, static_cast<int>(p & 0xFF) + b);
        p = rgb(nr, ng, nb);
    }

    void rect(int x0, int y0, int width, int height, uint32_t c) {
        for (int y = y0; y < y0 + height; ++y) {
            for (int x = x0; x < x0 + width; ++x) set(x, y, c);
        }
    }

    // Line between pixel centres; thickness 2 or 3 fattens it into a limb.
    void line(float x0, float y0, float x1, float y1, uint32_t c, int thickness = 1) {
        int steps = static_cast<int>(std::ceil(std::max(std::fabs(x1 - x0), std::fabs(y1 - y0)))) + 1;
        for (int i = 0; i <= steps; ++i) {
            float t = static_cast<float>(i) / static_cast<float>(steps);
            int x = static_cast<int>(std::floor(x0 + (x1 - x0) * t));
            int y = static_cast<int>(std::floor(y0 + (y1 - y0) * t));
            if (thickness <= 1) {
                set(x, y, c);
            } else if (thickness == 2) {
                rect(x, y, 2, 2, c);
            } else {
                rect(x - 1, y - 1, 3, 3, c);
            }
        }
    }

    void ellipse(float cx, float cy, float rx, float ry, uint32_t c) {
        for (int y = static_cast<int>(std::floor(cy - ry)); y <= static_cast<int>(std::ceil(cy + ry)); ++y) {
            for (int x = static_cast<int>(std::floor(cx - rx)); x <= static_cast<int>(std::ceil(cx + rx)); ++x) {
                float dx = (x + 0.5f - cx) / rx, dy = (y + 0.5f - cy) / ry;
                if (dx * dx + dy * dy <= 1.0f) set(x, y, c);
            }
        }
    }
    void disc(float cx, float cy, float r, uint32_t c) { ellipse(cx, cy, r, r, c); }
};

// Repeatable pseudo-random value in [0, 1) for a pair of integers.
inline float noise2(int x, int y, uint32_t seed = 0) {
    uint32_t h = static_cast<uint32_t>(x) * 0x9E3779B1u ^ (static_cast<uint32_t>(y) + seed * 0x85EBCA77u) * 0xC2B2AE3Du;
    h ^= h >> 15;
    h *= 0x27D4EB2Fu;
    h ^= h >> 13;
    return static_cast<float>(h & 0xFFFFFF) / 16777216.0f;
}

}  // namespace game
