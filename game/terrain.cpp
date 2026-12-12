#include "game/terrain.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>

#include "game/canvas.h"
#include "game/scene.h"

namespace game {

using namespace lethyan;

namespace {

// Height above the plain (up is positive) at a few points along the world.
// Shape after the sketch; the rest is smooth interpolation plus noise.
struct Point {
    float x, h;
};
const Point kProfile[] = {
    // The sea floor rises from the edge of the world to the shore.
    {0, -260}, {500, -210}, {900, -110}, {1100, -40},
    // Ordaran: harbour flats just above the water, the town climbing to
    // the castle hill, then down to the plain.
    {1250, -28}, {1550, -26}, {1800, 30}, {2050, 110}, {2300, 190}, {2450, 205}, {2560, 190},
    {2800, 90}, {3000, 16}, {3100, 0},
    // The plain outside the town.
    {3600, 14}, {4100, -6}, {4500, 0},
    // A valley.
    {4750, -60}, {5000, -110}, {5250, -85}, {5550, -10},
    // Mount Miyr: foothills, the summit, the long way down.
    {5850, 70}, {6100, 140}, {6300, 120}, {6650, 240}, {6950, 340}, {7250, 460}, {7500, 580},
    {7750, 730}, {7950, 880}, {8120, 1000}, {8220, 1040}, {8330, 1010}, {8520, 890}, {8760, 720},
    {9000, 540}, {9300, 370}, {9600, 220}, {9900, 110}, {10200, 40}, {10450, 0}, {10560, -14}, {10700, 8},
    // The eastern plain.
    {11200, 28}, {11800, 18}, {12400, 34}, {13100, 40},
    // Levencord: limestone terraces stepping up.
    {13300, 70}, {13550, 110}, {13780, 120}, {13990, 290}, {14420, 305}, {14640, 470},
    // A shelf above the top terrace with the camp on it (the camp makes its
    // own ground), and the mountainside rising to the end of the world.
    {14880, 490}, {16320, 490}, {16384, 570},
};
constexpr int kProfileCount = sizeof(kProfile) / sizeof(kProfile[0]);

// Monotone cubic interpolation through the profile: smooth, and never
// overshooting a hilltop or a valley floor.
float profileHeight(float x) {
    if (x <= kProfile[0].x) return kProfile[0].h;
    if (x >= kProfile[kProfileCount - 1].x) return kProfile[kProfileCount - 1].h;
    int i = 0;
    while (kProfile[i + 1].x < x) ++i;
    auto slope = [](int k) { return (kProfile[k + 1].h - kProfile[k].h) / (kProfile[k + 1].x - kProfile[k].x); };
    auto tangent = [&](int k) {
        if (k == 0) return slope(0);
        if (k == kProfileCount - 1) return slope(k - 1);
        float a = slope(k - 1), b = slope(k);
        if (a * b <= 0.0f) return 0.0f;
        return 2.0f / (1.0f / a + 1.0f / b);  // harmonic mean keeps it monotone
    };
    const Point& p0 = kProfile[i];
    const Point& p1 = kProfile[i + 1];
    float dx = p1.x - p0.x, t = (x - p0.x) / dx;
    float t2 = t * t, t3 = t2 * t;
    return (2 * t3 - 3 * t2 + 1) * p0.h + (t3 - 2 * t2 + t) * dx * tangent(i) + (-2 * t3 + 3 * t2) * p1.h +
           (t3 - t2) * dx * tangent(i + 1);
}

// Smooth 1-D value noise in -1..1 with the given wavelength.
float wave(float x, float wavelength, uint32_t seed) {
    float u = x / wavelength;
    int i = static_cast<int>(std::floor(u));
    float f = u - static_cast<float>(i);
    f = f * f * (3.0f - 2.0f * f);
    float a = noise2(i, 0, seed), b = noise2(i + 1, 0, seed);
    return (a + (b - a) * f) * 2.0f - 1.0f;
}

enum class Region { Sea, Ordaran, Camp, Wilds, Mountain, Plain, Levencord, Peaks };

Region regionAt(int x) {
    if (x < 1180) return Region::Sea;
    if (x < 3100) return Region::Ordaran;
    if (x < 5600) return Region::Wilds;
    if (x < 10400) return Region::Mountain;
    if (x < 13200) return Region::Plain;
    if (x < kCampX) return Region::Levencord;
    if (x < kCampX + kCampW) return Region::Camp;
    return Region::Peaks;
}

bool inCamp(int x) {
    return x >= kCampX && x < kCampX + kCampW;
}

MaterialId need(const MaterialTable& mats, const char* name) {
    MaterialId m = mats.find(name);
    if (m == MaterialTable::kNotFound) {
        std::fprintf(stderr, "terrain: unknown material '%s'\n", name);
        std::abort();
    }
    return m;
}

int shadeNoise(int x, int y, int base, int spread, uint32_t seed) {
    return base + static_cast<int>((noise2(x, y, seed) - 0.5f) * 2.0f * static_cast<float>(spread));
}

constexpr float kMaxSlope = 1.3f;  // a ridden horse still gets up this
constexpr int kAirAbove = 320;    // created chunks reach this far above the ground...
constexpr int kDepthBelow = 192;  // ...and this far below it

}  // namespace

Terrain::Terrain() : surface_(kWorldW) {
    std::vector<float> h(kWorldW);
    for (int x = 0; x < kWorldW; ++x) {
        float fx = static_cast<float>(x);
        float base = profileHeight(fx);
        float rough = 0.0f;
        switch (regionAt(x)) {
            case Region::Sea: rough = 7.0f * wave(fx, 90.0f, 3); break;
            case Region::Ordaran: rough = 3.0f * wave(fx, 70.0f, 4); break;
            case Region::Camp: break;
            case Region::Wilds:
            case Region::Plain: rough = 5.0f * wave(fx, 110.0f, 5) + 1.5f * wave(fx, 23.0f, 6); break;
            case Region::Mountain: {
                // Rougher the higher it goes, with small rocky steps up top.
                float rock = std::clamp((base - 250.0f) / 400.0f, 0.0f, 1.0f);
                rough = (6.0f + 20.0f * rock) * wave(fx, 150.0f, 7) + (2.0f + 6.0f * rock) * wave(fx, 37.0f, 8);
                rough += rock * 3.0f * std::floor(wave(fx, 19.0f, 9) * 2.0f);
                break;
            }
            case Region::Levencord: rough = 2.0f * wave(fx, 60.0f, 10); break;
            case Region::Peaks: rough = 26.0f * wave(fx, 130.0f, 11) + 6.0f * wave(fx, 31.0f, 12); break;
        }
        // Fade the roughness out toward the camp so the two meet cleanly.
        float toCamp = std::min(std::fabs(fx - kCampX), std::fabs(fx - (kCampX + kCampW)));
        rough *= std::clamp(toCamp / 150.0f, 0.0f, 1.0f);
        h[x] = base + rough;
    }
    // No slope steeper than kMaxSlope: cut down anything that rises faster.
    for (int pass = 0; pass < 2; ++pass) {
        for (int x = 1; x < kWorldW; ++x) h[x] = std::min(h[x], h[x - 1] + kMaxSlope);
        for (int x = kWorldW - 2; x >= 0; --x) h[x] = std::min(h[x], h[x + 1] + kMaxSlope);
    }
    for (int x = 0; x < kWorldW; ++x) {
        surface_[x] = inCamp(x) ? kCampY + campGroundTop(x - kCampX) : kPlainY - static_cast<int>(std::lround(h[x]));
    }
}

int Terrain::surface(int x) const {
    return surface_[static_cast<size_t>(std::clamp(x, 0, kWorldW - 1))];
}

void Terrain::build(Engine& engine) const {
    World& world = engine.world();
    const MaterialTable& mats = engine.materials();
    const MaterialId grass = need(mats, "grass"), soil = need(mats, "soil"), earth = need(mats, "earth");
    const MaterialId rock = need(mats, "rock"), darkrock = need(mats, "darkrock"), shore = need(mats, "shore");
    const MaterialId cliff = need(mats, "cliffstone"), snow = need(mats, "snow"), water = need(mats, "water");
    const MaterialId glowcap = need(mats, "glowcap");

    // Chunks: a band around the ground in each column of chunks, wide
    // enough for the neighbouring columns too (cliffs, the sea).
    const int columns = kWorldW / kChunkSize;
    for (int c = 0; c < columns; ++c) {
        int x0 = c * kChunkSize, x1 = x0 + kChunkSize - 1;
        int lo = kWorldH, hi = 0;
        for (int x = std::max(0, x0 - kChunkSize); x <= std::min(kWorldW - 1, x1 + kChunkSize); ++x) {
            lo = std::min(lo, surface(x));
            hi = std::max(hi, surface(x));
        }
        if (hi > kSeaLevel) lo = std::min(lo, kSeaLevel);
        world.ensureRegion(RectI{x0, std::max(0, lo - kAirAbove), x1, std::min(kWorldH - 1, hi + kDepthBelow)});
    }

    auto put = [&](int x, int y, MaterialId m, int shade) {
        Cell* cell = world.cellPtr(x, y);
        if (!cell) return;
        Cell c;
        c.material = m;
        c.temp = mats[m].initTemp;
        c.shade = static_cast<uint8_t>(std::clamp(shade, 0, 255));
        *cell = c;
    };

    for (int x = 0; x < kWorldW; ++x) {
        const int top = surface(x);
        const Region region = regionAt(x);
        const float height = static_cast<float>(kPlainY - top);
        const bool camp = inCamp(x);

        // Sea water down to the floor (only the sea: inland hollows stay dry).
        if (region == Region::Sea || region == Region::Ordaran) {
            for (int y = kSeaLevel; y < top; ++y) put(x, y, water, 128);
        }

        // Layer thicknesses change smoothly from column to column, so one
        // kind of ground fades into the next instead of meeting it at a seam.
        auto smoothstep = [](float a, float b, float v) {
            float t = std::clamp((v - a) / (b - a), 0.0f, 1.0f);
            return t * t * (3.0f - 2.0f * t);
        };
        const float fx = static_cast<float>(x);
        const float slope = std::fabs(static_cast<float>(surface(x + 12) - surface(x - 12))) / 24.0f;
        // Bare rock on the high mountain and its steepest faces.
        float rocky = 0.0f;
        if (region == Region::Mountain || region == Region::Peaks) {
            rocky = std::max(smoothstep(380.0f, 560.0f, height + 90.0f * wave(fx, 260.0f, 26)), smoothstep(0.9f, 1.2f, slope));
        }
        // Bare limestone on the faces of Levencord's terraces.
        float cliffy = region == Region::Levencord ? smoothstep(0.3f, 0.6f, slope) : 0.0f;
        // Sand near and under the sea.
        float sandy = (region == Region::Sea || region == Region::Ordaran) ? smoothstep(kSeaLevel - 48.0f, kSeaLevel - 30.0f, static_cast<float>(top)) : 0.0f;
        const float bare = std::max({rocky, cliffy, sandy});

        const int sandDepth = static_cast<int>(sandy * (9.0f + 5.0f * noise2(x / 5, 1, 23)));
        const int soilDepth = static_cast<int>((1.0f - bare) * (8.0f + 6.0f * noise2(x / 9, 0, 21)));
        const int grassDepth = soilDepth >= 4 ? 2 : 0;
        const int earthDepth = static_cast<int>((1.0f - std::max(rocky, sandy)) * (50.0f + 20.0f * wave(fx, 80.0f, 22)));
        const bool snowy = rocky > 0.5f && height > 840.0f + 60.0f * wave(fx, 90.0f, 27) && slope < 1.2f;
        const int snowDepth = snowy ? 2 + static_cast<int>(noise2(x / 4, 3, 28) * 4.0f) : 0;
        const int darkFrom = 150 + static_cast<int>(noise2(x / 20, 4, 36) * 40.0f);

        int bottom = top + kDepthBelow + 64;
        for (int y = top; y < bottom; ++y) {
            if (camp && y < kCampY + 320) continue;  // the camp lays its own ground there
            const int d = y - top;
            MaterialId m;
            int shade;
            if (d < snowDepth) {
                m = snow;
                shade = shadeNoise(x, y, d == 0 ? 170 : 128, 20, 29);
            } else if (d < sandDepth) {
                m = shore;
                shade = shadeNoise(x, y, d == 0 ? 160 : 128, 30, 24);
            } else if (d - sandDepth < grassDepth) {
                m = grass;
                shade = shadeNoise(x, y, d == sandDepth ? 150 : 112, 40, 32);
            } else if (d - sandDepth < soilDepth) {
                m = soil;
                shade = d - sandDepth == grassDepth ? 84 : shadeNoise(x, y, 128, 46, 33);
            } else if (d - sandDepth < soilDepth + earthDepth) {
                // Earth, or the pale limestone beds under Levencord.
                if (region == Region::Levencord) {
                    m = cliff;
                    shade = 128 + static_cast<int>((noise2(x / 13, y / 4, 25) - 0.5f) * 70.0f) + ((y / 4) % 3 == 0 ? -26 : 0);
                } else {
                    m = earth;
                    shade = 128 + static_cast<int>((noise2(x / 7, y / 5, 34) - 0.5f) * 80.0f) - (d - soilDepth) / 2;
                }
            } else if (d < darkFrom) {
                if (cliffy > 0.0f && d < 40 + soilDepth + earthDepth) {
                    m = cliff;
                    shade = 128 + static_cast<int>((noise2(x / 13, y / 4, 25) - 0.5f) * 70.0f) + ((y / 4) % 3 == 0 ? -26 : 0);
                } else {
                    m = rock;
                    shade = 120 + static_cast<int>((noise2(x / 6, y / 3, 30) - 0.5f) * 90.0f) +
                            static_cast<int>((noise2(x, y, 31) - 0.5f) * 30.0f);
                }
            } else {
                m = darkrock;
                shade = 128 + static_cast<int>((noise2(x / 6, y / 4, 37) - 0.5f) * 70.0f);
            }
            put(x, y, m, shade);
        }

        // Blades of grass on open grassland.
        if ((region == Region::Wilds || region == Region::Plain || region == Region::Mountain || region == Region::Ordaran) &&
            !camp) {
            const Cell* turf = world.cellPtr(x, top);
            if (turf && turf->material == grass && slope < 0.8f && noise2(x, 7, 38) < 0.3f) {
                int blades = 1 + static_cast<int>(noise2(x, 8, 39) * 4.0f);
                for (int i = 1; i <= blades; ++i) put(x, top - i, grass, 150 + i * 22);
            }
            // Patches of glowing mushrooms in the valley and on the lower slopes of the mountain.
            bool damp = (x > 4550 && x < 5600) || (x > 5600 && x < 6700);
            if (damp && turf && turf->material == grass && slope < 0.6f && noise2(x / 23, 9, 41) < 0.22f && noise2(x, 10, 42) < 0.4f) {
                int stalk = 1 + static_cast<int>(noise2(x, 11, 43) * 3.0f);
                for (int i = 1; i <= stalk; ++i) put(x, top - i, glowcap, i == stalk ? 190 : 110);
            }
        }
    }
    // Everything above was written straight into the chunks, which leaves
    // them asleep (ground and a calm sea have nothing to do until something
    // disturbs them). The terrain colliders still need building.
    for (Chunk* chunk : world.chunks()) world.markCollidersDirty(chunk->cx * kChunkSize, chunk->cy * kChunkSize);
}

}  // namespace game
