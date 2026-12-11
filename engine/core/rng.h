#pragma once

#include <cstdint>

namespace lethyan {

// Small, fast xorshift generator. Each simulated chunk gets its own instance
// seeded from (frame, chunk position), so results do not depend on which
// thread happened to run the chunk.
struct Rng {
    uint32_t state;

    explicit Rng(uint32_t seed = 0x9E3779B9u) : state(seed ? seed : 0x9E3779B9u) {}

    uint32_t next() {
        uint32_t s = state;
        s ^= s << 13;
        s ^= s >> 17;
        s ^= s << 5;
        return state = s;
    }
    // True with probability n/256.
    bool chance(uint32_t n) { return (next() >> 24) < n; }
    bool coin() { return (next() & 0x80000000u) != 0; }
    // Uniform integer in [0, n).
    uint32_t range(uint32_t n) { return static_cast<uint32_t>((uint64_t(next()) * n) >> 32); }
    // Uniform float in [0, 1).
    float unit() { return static_cast<float>(next() >> 8) * (1.0f / 16777216.0f); }
    float range(float lo, float hi) { return lo + (hi - lo) * unit(); }
};

inline uint32_t hash32(uint32_t a, uint32_t b, uint32_t c) {
    uint32_t h = a * 0x9E3779B1u;
    h ^= (b + 0x7F4A7C15u) * 0x85EBCA77u;
    h ^= h >> 15;
    h ^= (c + 0x165667B1u) * 0xC2B2AE3Du;
    h ^= h >> 13;
    h *= 0x27D4EB2Fu;
    h ^= h >> 16;
    return h;
}

}  // namespace lethyan
