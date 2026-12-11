#include "game/scene.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace game {

using namespace lethyan;

namespace {

// Places cells. `shade` (0..255, 128 = the material's plain colour) is how
// detail is drawn: darker values for seams and shadows, lighter for edges.
struct Painter {
    Engine& engine;
    const MaterialTable& mats;

    MaterialId id(const char* name) const {
        MaterialId m = mats.find(name);
        if (m == MaterialTable::kNotFound) {
            std::fprintf(stderr, "scene: unknown material '%s'\n", name);
            std::abort();
        }
        return m;
    }
    Cell cell(MaterialId material, int shade) const {
        Cell c;
        c.material = material;
        c.temp = mats[material].initTemp;
        c.shade = static_cast<uint8_t>(std::clamp(shade, 0, 255));
        return c;
    }
    void put(int x, int y, MaterialId material, int shade) { engine.world().setCell(x, y, cell(material, shade)); }
    void erase(int x, int y) { engine.world().setCell(x, y, Cell{}); }

    template <typename ShadeFn>
    void fill(int x0, int y0, int x1, int y1, MaterialId material, ShadeFn shade) {
        for (int y = y0; y <= y1; ++y) {
            for (int x = x0; x <= x1; ++x) put(x, y, material, shade(x, y));
        }
    }
    // A thick line of cells, for beams and braces.
    template <typename ShadeFn>
    void beam(float x0, float y0, float x1, float y1, int thickness, MaterialId material, ShadeFn shade) {
        int steps = static_cast<int>(std::ceil(std::max(std::fabs(x1 - x0), std::fabs(y1 - y0)))) * 2 + 1;
        for (int i = 0; i <= steps; ++i) {
            float t = static_cast<float>(i) / static_cast<float>(steps);
            int cx = static_cast<int>(std::floor(x0 + (x1 - x0) * t)), cy = static_cast<int>(std::floor(y0 + (y1 - y0) * t));
            for (int dy = 0; dy < thickness; ++dy) {
                for (int dx = 0; dx < thickness; ++dx) put(cx + dx, cy + dy, material, shade(cx + dx, cy + dy));
            }
        }
    }
};

int noiseShade(int x, int y, int base, int spread, uint32_t seed = 0) {
    return base + static_cast<int>((noise2(x, y, seed) - 0.5f) * 2.0f * static_cast<float>(spread));
}

// Wood grain running along x (beams) or along y (posts, planks).
int grainAlongX(int x, int y) {
    return 128 + static_cast<int>((noise2(x / 5, y, 11) - 0.5f) * 90.0f) + static_cast<int>((noise2(x, y, 12) - 0.5f) * 24.0f);
}
int grainAlongY(int x, int y) {
    return 128 + static_cast<int>((noise2(x, y / 5, 13) - 0.5f) * 90.0f) + static_cast<int>((noise2(x, y, 14) - 0.5f) * 24.0f);
}

// A small bitmap of cells that becomes a rigid body.
struct Sprite {
    int w, h;
    std::vector<Cell> px;
    const Painter& painter;

    Sprite(int width, int height, const Painter& p) : w(width), h(height), px(size_t(width) * height), painter(p) {}
    void put(int x, int y, MaterialId material, int shade) {
        if (x < 0 || y < 0 || x >= w || y >= h) return;
        px[size_t(y) * w + x] = painter.cell(material, shade);
    }
    void erase(int x, int y) {
        if (x < 0 || y < 0 || x >= w || y >= h) return;
        px[size_t(y) * w + x] = Cell{};
    }
    template <typename ShadeFn>
    void fill(int x0, int y0, int x1, int y1, MaterialId material, ShadeFn shade) {
        for (int y = y0; y <= y1; ++y) {
            for (int x = x0; x <= x1; ++x) put(x, y, material, shade(x, y));
        }
    }
    // Drops the body so that its bottom edge rests at `groundY`, centred on cx.
    PixelBody* place(Engine& engine, float cx, float groundY) {
        return engine.physics().createBody(w, h, px, cx, groundY - h * 0.5f);
    }
};

// ---------------------------------------------------------------------------
// Ground
// ---------------------------------------------------------------------------

// Top of the ground. Flat through the camp, gently rolling outside it.
int groundTop(int x) {
    float roll = 2.6f * std::sin(x * 0.021f) + 1.6f * std::sin(x * 0.057f + 1.3f);
    float edge = 0.0f;
    if (x < 170) edge = std::clamp((170 - x) / 60.0f, 0.0f, 1.0f);
    if (x > 1010) edge = std::clamp((x - 1010) / 60.0f, 0.0f, 1.0f);
    return kGroundY + static_cast<int>(std::lround(roll * edge));
}

// Shade of the cobbled earth bank: rows of rounded stones with dark joints.
int cobbleShade(int x, int y) {
    const int rowHeight = 8;
    int ry = y - (kGroundY + 10);
    int row = ry >= 0 ? ry / rowHeight : -1;
    int ly = ((ry % rowHeight) + rowHeight) % rowHeight;
    int width = 11 + (row * 7 % 4);
    int shifted = x + static_cast<int>(noise2(row, 3, 21) * 12.0f) + 4096;
    int stone = shifted / width, lx = shifted % width;
    bool joint = lx == 0 || ly == 0 || ((lx == 1 || lx == width - 1) && (ly == 1 || ly == rowHeight - 1));
    if (joint) return 34 + static_cast<int>(noise2(x, y, 22) * 22.0f);
    int shade = 128 + static_cast<int>((noise2(stone, row, 23) - 0.5f) * 110.0f);
    if (ly == 1) shade += 30;                 // lit top edge
    if (ly == rowHeight - 1) shade -= 26;     // shadow underneath
    return shade + static_cast<int>((noise2(x, y, 24) - 0.5f) * 22.0f);
}

void buildGround(Painter& p) {
    MaterialId grass = p.id("grass"), soil = p.id("soil"), earth = p.id("earth");
    for (int x = 0; x < kWorldW; ++x) {
        int top = groundTop(x);
        for (int y = top; y < kWorldH; ++y) {
            if (y < top + 2) p.put(x, y, grass, noiseShade(x, y, y == top ? 150 : 112, 40, 1));
            else if (y < top + 10) p.put(x, y, soil, y == top + 2 ? 84 : noiseShade(x, y, 128, 46, 2));
            else p.put(x, y, earth, cobbleShade(x, y));
        }
    }
}

// Blades of grass standing up from the turf, kept clear of where things stand.
void buildGrassTufts(Painter& p, const std::vector<std::pair<int, int>>& keepClear) {
    MaterialId grass = p.id("grass");
    for (int x = 4; x < kWorldW - 4; ++x) {
        bool clear = true;
        for (const auto& range : keepClear) clear = clear && (x < range.first || x > range.second);
        if (!clear) continue;
        bool wild = x < 200 || x > 990;
        float n = noise2(x, 7, 31);
        if (n > (wild ? 0.34f : 0.10f)) continue;
        int height = 1 + static_cast<int>(noise2(x, 8, 32) * (wild ? 4.0f : 2.2f));
        int top = groundTop(x);
        for (int i = 1; i <= height; ++i) p.put(x, top - i, grass, 150 + i * 22);
    }
}

// ---------------------------------------------------------------------------
// The hall: a timber longhouse shown in cross-section. Roof, beams and posts
// are cells; the far wall behind them is painted into the decor layer.
// ---------------------------------------------------------------------------

constexpr int kHallLeft = 262, kHallRight = 457, kHallMid = 360;
constexpr int kEaveY = 198, kRidgeY = 146;
constexpr int kRoofLeft = 236, kRoofRight = 484;

float roofTop(int x) {
    return kRidgeY + std::fabs(static_cast<float>(x - kHallMid)) * (static_cast<float>(kEaveY + 2 - kRidgeY) / (kHallMid - kRoofLeft));
}

void buildHall(Painter& p, Canvas& decor) {
    MaterialId thatch = p.id("thatch"), timber = p.id("timber"), plank = p.id("plank"), stone = p.id("stone");
    MaterialId red = p.id("cloth_red"), cream = p.id("cloth_cream"), gold = p.id("gold");
    const int floorY = kGroundY;

    // --- Decor: the far wall, seen through the open frame --------------------
    {
        const uint32_t wall = rgb(58, 38, 25), seam = rgb(44, 28, 18), wallHigh = rgb(48, 32, 22);
        for (int x = kHallLeft + 2; x <= kHallRight - 2; ++x) {
            int top = static_cast<int>(roofTop(x)) + 6;
            for (int y = top; y < floorY; ++y) {
                bool gable = y < kEaveY;
                uint32_t c = gable ? wallHigh : wall;
                if ((x - kHallLeft) % 7 == 0) c = seam;
                if (!gable && noise2(x / 7, y / 13, 41) < 0.16f && y % 13 == 0) c = seam;  // plank ends
                decor.set(x, y, scaled(c, 0.92f + 0.16f * noise2(x / 7, 5, 42)));
            }
        }
        // A door in the far wall, two lit windows, a round window in the gable.
        for (int y = 214; y < floorY; ++y) {
            // Round-topped: the door narrows over its top eight rows.
            float rise = y < 222 ? (222 - y) / 8.0f : 0.0f;
            float halfWidth = 11.5f * std::sqrt(std::max(0.0f, 1.0f - rise * rise));
            for (int x = 349; x <= 371; ++x) {
                if (std::fabs(x - 360.0f) > halfWidth) continue;
                decor.set(x, y, (x - 349) % 6 == 0 ? rgb(30, 19, 12) : rgb(40, 26, 17));
            }
        }
        decor.rect(349, 226, 23, 1, rgb(70, 72, 78));
        decor.rect(349, 240, 23, 1, rgb(70, 72, 78));
        decor.rect(367, 232, 2, 2, rgb(190, 150, 60));
        for (int wx : {300, 414}) {
            decor.rect(wx - 5, 213, 11, 14, rgb(34, 22, 14));
            decor.rect(wx - 4, 214, 9, 12, rgb(232, 176, 84));
            decor.rect(wx - 4, 214, 9, 3, rgb(246, 208, 120));
            decor.rect(wx, 214, 1, 12, rgb(34, 22, 14));
            decor.rect(wx - 4, 219, 9, 1, rgb(34, 22, 14));
        }
        for (int y = -5; y <= 5; ++y) {
            for (int x = -5; x <= 5; ++x) {
                int d = x * x + y * y;
                if (d <= 30) decor.set(kHallMid - 34 + x, 180 + y, d <= 16 ? rgb(222, 168, 84) : rgb(34, 22, 14));
                if (d <= 30) decor.set(kHallMid + 34 + x, 180 + y, d <= 16 ? rgb(222, 168, 84) : rgb(34, 22, 14));
            }
        }
        // Shields on the wall and a lantern on a chain under the tie beam.
        auto shield = [&](int cx, int cy, uint32_t a, uint32_t b) {
            for (int y = -5; y <= 6; ++y) {
                for (int x = -4; x <= 4; ++x) {
                    float edge = y < 2 ? 4.5f : 4.5f - (y - 2) * 1.0f;
                    if (std::fabs(static_cast<float>(x)) > edge) continue;
                    decor.set(cx + x, cy + y, (x < 0) == (y < 1) ? a : b);
                }
            }
        };
        shield(326, 222, rgb(52, 84, 132), rgb(206, 198, 170));
        shield(392, 222, rgb(150, 52, 44), rgb(206, 198, 170));
        decor.rect(kHallMid, 202, 1, 5, rgb(60, 62, 70));
        decor.rect(kHallMid - 2, 207, 5, 6, rgb(60, 62, 70));
        decor.rect(kHallMid - 1, 208, 3, 4, rgb(255, 214, 120));
    }

    // --- Stone floor, a step wider than the hall -----------------------------
    p.fill(kHallLeft - 14, floorY, kHallRight + 14, floorY + 1, stone, [](int x, int y) {
        if ((x + 2) % 11 == 0) return 60;
        return noiseShade(x / 11, y, y == kGroundY ? 150 : 110, 40, 51) + static_cast<int>((noise2(x, y, 52) - 0.5f) * 16.0f);
    });

    // --- Thatched roof ---------------------------------------------------------
    for (int x = kRoofLeft; x <= kRoofRight; ++x) {
        float top = roofTop(x);
        int y0 = static_cast<int>(std::floor(top));
        // Thick in the middle, thinning to a ragged edge at the eaves.
        int fromEave = std::min(x - kRoofLeft, kRoofRight - x);
        int thickness = std::min(9, 3 + fromEave / 3) + (noise2(x, 0, 61) < 0.35f ? 1 : 0);
        for (int i = 0; i < thickness; ++i) {
            int y = y0 + i;
            // Courses of straw: a light lip at the top, a shadow line every few rows.
            int shade = 128 + static_cast<int>((noise2(x / 2, y, 62) - 0.5f) * 70.0f);
            if (i == 0) shade += 60;
            if (i > 0 && (i + x / 9) % 4 == 3) shade -= 70;
            if (i == thickness - 1) shade -= 46;
            p.put(x, y, thatch, shade);
        }
    }
    // Ridge beam and a carved finial at each gable end of the ridge.
    p.fill(kHallMid - 3, kRidgeY - 3, kHallMid + 3, kRidgeY + 1, timber, grainAlongX);
    p.fill(kHallMid - 1, kRidgeY - 6, kHallMid + 1, kRidgeY - 4, timber, grainAlongY);

    // --- Frame: tie beam, king post, braces, end posts ------------------------
    p.fill(kHallLeft, kEaveY, kHallRight, kEaveY + 3, timber, [](int x, int y) {
        return grainAlongX(x, y) + (y == kEaveY ? 34 : 0) - (y == kEaveY + 3 ? 40 : 0);
    });
    p.fill(kHallMid - 2, kRidgeY + 8, kHallMid + 1, kEaveY - 1, timber, grainAlongY);
    p.beam(kHallMid - 2.0f, kRidgeY + 22.0f, kHallMid - 52.0f, kEaveY - 3.0f, 3, timber, grainAlongX);
    p.beam(kHallMid + 0.0f, kRidgeY + 22.0f, kHallMid + 50.0f, kEaveY - 3.0f, 3, timber, grainAlongX);
    for (int postX : {kHallLeft, kHallRight - 3}) {
        p.fill(postX, kEaveY + 4, postX + 3, floorY - 1, timber, [postX](int x, int y) {
            return grainAlongY(x, y) + (x == postX ? 30 : 0) - (x == postX + 3 ? 36 : 0);
        });
        // Knee braces under the tie beam.
        float dir = postX == kHallLeft ? 1.0f : -1.0f;
        p.beam(postX + (dir > 0 ? 3.0f : -1.0f), kEaveY + 16.0f, postX + (dir > 0 ? 15.0f : -13.0f), kEaveY + 4.0f, 2, plank,
               grainAlongX);
    }

    // --- Banner on the ridge -----------------------------------------------------
    p.fill(kHallMid - 1, kRidgeY - 34, kHallMid, kRidgeY - 7, timber, grainAlongY);
    p.fill(kHallMid - 7, kRidgeY - 33, kHallMid + 6, kRidgeY - 32, timber, grainAlongX);
    p.put(kHallMid - 1, kRidgeY - 35, gold, 170);
    p.put(kHallMid, kRidgeY - 35, gold, 170);
    for (int y = 0; y < 21; ++y) {
        for (int x = -6; x <= 5; ++x) {
            // The banner is 12 wide, so its middle falls between two columns:
            // ex runs -6..-1, 1..6 and is symmetric about that middle.
            int ex = x + (x >= 0 ? 1 : 0), ey = y - 12;
            // Swallow-tailed bottom edge.
            if (y > 20 - std::max(0, 4 - std::abs(ex))) continue;
            bool border = x == -6 || x == 5 || y == 0;
            // Emblem: a rising sun, half a disc with rays over a horizon line.
            bool sun = (ey <= 0 && ex * ex + ey * ey <= 11) || (std::abs(ex) == 1 && (ey == -5 || ey == -6)) ||
                       (std::abs(ex) == 4 && ey == -4) || (std::abs(ex) == 5 && ey == -5);
            bool bar = ey == 1 && std::abs(ex) <= 5;
            MaterialId m = (sun || bar) ? cream : red;
            int shade = border ? 80 : 128 + static_cast<int>(std::sin((x + y * 0.5f) * 0.9f) * 34.0f);
            p.put(kHallMid + x, kRidgeY - 31 + y, m, shade);
        }
    }
}

// ---------------------------------------------------------------------------
// Fire
// ---------------------------------------------------------------------------

void clearTurf(Painter& p, int x0, int x1) {
    MaterialId soil = p.id("soil");
    for (int x = x0; x <= x1; ++x) {
        int top = groundTop(x);
        for (int y = top - 5; y < top; ++y) p.erase(x, y);
        p.put(x, top, soil, noiseShade(x, top, 150, 30, 71));
        p.put(x, top + 1, soil, noiseShade(x, top + 1, 120, 30, 71));
    }
}

void buildCampfire(Painter& p, Scene& scene, int cx) {
    MaterialId hearth = p.id("hearthstone"), ember = p.id("ember");
    const int g = kGroundY;
    clearTurf(p, cx - 16, cx + 16);
    p.fill(cx - 12, g, cx + 12, g + 1, hearth, [](int x, int y) { return noiseShade(x / 4, y, 118, 46, 72); });
    auto stone = [&](int x0, int y0, int x1, int y1) {
        p.fill(x0, y0, x1, y1, hearth, [=](int x, int y) {
            int shade = noiseShade(x0, y0, 138, 36, 73) + static_cast<int>((noise2(x, y, 74) - 0.5f) * 20.0f);
            if (y == y0) shade += 40;
            if (y == y1 || x == x1) shade -= 34;
            return shade;
        });
    };
    stone(cx - 11, g - 4, cx - 8, g - 1);
    stone(cx - 7, g - 2, cx - 6, g - 1);
    stone(cx + 8, g - 4, cx + 11, g - 1);
    stone(cx + 6, g - 2, cx + 7, g - 1);
    // Glowing logs: bright cracks in dark char.
    p.fill(cx - 5, g - 3, cx + 5, g - 1, ember, [](int x, int y) {
        bool crack = noise2(x, y, 75) < 0.45f;
        return crack ? 190 + static_cast<int>(noise2(x, y, 76) * 60.0f) : 30 + static_cast<int>(noise2(x, y, 77) * 50.0f);
    });
    p.erase(cx - 5, g - 3);
    p.erase(cx + 5, g - 3);

    scene.fires.push_back(FireSource{cx - 3, g - 7, cx + 3, g - 4, 8.0f});
    Light light{static_cast<float>(cx), static_cast<float>(g - 8), 88.0f, 120, 66, 20};
    light.fromFire = true;
    light.fx0 = cx - 12;
    light.fy0 = g - 34;
    light.fx1 = cx + 12;
    light.fy1 = g - 1;
    scene.lights.push_back(light);
}

// A fire basket on a short iron stand, low enough to jump over.
void buildBrazier(Painter& p, Scene& scene, int x) {
    MaterialId iron = p.id("iron"), ember = p.id("ember");
    const int g = kGroundY;
    clearTurf(p, x - 5, x + 6);
    auto metal = [](int px, int py) { return noiseShade(px, py, 130, 26, 81); };
    p.fill(x - 2, g - 1, x + 3, g - 1, iron, metal);                                                   // foot
    p.fill(x, g - 14, x + 1, g - 2, iron, [x](int px, int py) { return noiseShade(px, py / 3, px == x ? 150 : 100, 20, 81); });
    p.fill(x - 2, g - 15, x + 3, g - 15, iron, metal);                                                 // basket
    p.fill(x - 3, g - 16, x + 4, g - 16, iron, metal);
    for (int y = g - 18; y <= g - 17; ++y) {
        p.put(x - 4, y, iron, 160);
        p.put(x + 5, y, iron, 160);
    }
    p.fill(x - 3, g - 18, x + 4, g - 17, ember, [](int px, int py) { return 170 + static_cast<int>(noise2(px, py, 83) * 80.0f); });

    scene.fires.push_back(FireSource{x - 2, g - 22, x + 3, g - 19, 3.0f});
    Light light{x + 0.5f, g - 22.0f, 60.0f, 96, 54, 16};
    light.fromFire = true;
    light.fx0 = x - 5;
    light.fy0 = g - 44;
    light.fx1 = x + 6;
    light.fy1 = g - 17;
    scene.lights.push_back(light);
}

// ---------------------------------------------------------------------------
// Loose props: every one of these is a rigid body made of cells.
// ---------------------------------------------------------------------------

void placeLog(Painter& p, float cx, float groundY, int length) {
    MaterialId timber = p.id("timber");
    Sprite s(length, 5, p);
    s.fill(0, 0, length - 1, 4, timber, [&](int x, int y) {
        if (x == 0 || x == length - 1) return 190 - (y == 2 ? 60 : 0);  // pale cut ends with a dark heart
        return grainAlongX(x, y) + (y == 0 ? 30 : 0) - (y == 4 ? 40 : 0);
    });
    s.erase(0, 0);
    s.erase(0, 4);
    s.erase(length - 1, 0);
    s.erase(length - 1, 4);
    s.place(p.engine, cx, groundY);
}

void placeChest(Painter& p, float cx, float groundY) {
    MaterialId plank = p.id("plank"), timber = p.id("timber"), gold = p.id("gold");
    const int w = 18, h = 12;
    Sprite s(w, h, p);
    s.fill(0, 0, w - 1, h - 1, plank, [&](int x, int y) { return grainAlongX(x, y * 3) + (y < 4 ? 26 : 0) - (y == h - 1 ? 30 : 0); });
    s.fill(0, 0, w - 1, 0, timber, [](int, int) { return 190; });
    s.fill(0, 4, w - 1, 4, gold, [](int x, int) { return 120 + (x % 3) * 24; });   // band under the lid
    for (int x : {2, 3, w - 4, w - 3}) s.fill(x, 0, x, h - 1, gold, [x](int, int y) { return 150 - y * 4 + (x % 2) * 20; });
    s.fill(w / 2 - 1, 4, w / 2, 6, gold, [](int, int y) { return y == 4 ? 220 : 140; });  // lock
    s.erase(0, 0);
    s.erase(w - 1, 0);
    if (PixelBody* body = s.place(p.engine, cx, groundY)) body->tag = kChestTag;
}

void placeBarrel(Painter& p, float cx, float groundY) {
    MaterialId timber = p.id("timber"), iron = p.id("iron");
    const int w = 11, h = 15;
    Sprite s(w, h, p);
    s.fill(0, 0, w - 1, h - 1, timber, [&](int x, int y) {
        int stave = 128 + static_cast<int>((noise2(x / 2, 0, 91) - 0.5f) * 60.0f);
        int round = -std::abs(x - w / 2) * 10 + 20;  // lit in the middle, dark at the sides
        return stave + round + (x % 2 == 0 ? -14 : 0) + (y == 0 ? 30 : 0);
    });
    for (int y : {2, h - 3}) s.fill(0, y, w - 1, y, iron, [](int x, int) { return 110 + (x % 4 == 0 ? 50 : 0); });
    for (int y : {0, h - 1}) {
        s.erase(0, y);
        s.erase(w - 1, y);
    }
    s.place(p.engine, cx, groundY);
}

void placeCrate(Painter& p, float cx, float groundY) {
    MaterialId plank = p.id("plank"), timber = p.id("timber");
    const int w = 13, h = 12;
    Sprite s(w, h, p);
    s.fill(0, 0, w - 1, h - 1, plank, [&](int x, int y) { return grainAlongY(x * 3, y) - 10; });
    for (int i = 0; i < w; ++i) {
        s.put(i, 0, timber, 180);
        s.put(i, h - 1, timber, 110);
    }
    for (int i = 0; i < h; ++i) {
        s.put(0, i, timber, 170);
        s.put(w - 1, i, timber, 120);
    }
    for (int i = 1; i < h - 1; ++i) s.put(1 + (i * (w - 3)) / (h - 2), i, timber, 160);  // diagonal brace
    s.place(p.engine, cx, groundY);
}

// A round straw target on two splayed legs.
void placeTarget(Painter& p, float cx, float groundY) {
    MaterialId hay = p.id("hay"), red = p.id("paint_red"), white = p.id("paint_white"), timber = p.id("timber");
    const int w = 19, h = 29;
    Sprite s(w, h, p);
    auto leg = [&](float x0, float y0, float x1, float y1) {
        int steps = 60;
        for (int i = 0; i <= steps; ++i) {
            float t = static_cast<float>(i) / steps;
            int x = static_cast<int>(std::floor(x0 + (x1 - x0) * t)), y = static_cast<int>(std::floor(y0 + (y1 - y0) * t));
            s.put(x, y, timber, grainAlongY(x, y));
            s.put(x + 1, y, timber, grainAlongY(x + 1, y) - 30);
        }
    };
    leg(8.0f, 9.0f, 1.0f, 28.0f);
    leg(9.0f, 9.0f, 16.0f, 28.0f);
    s.fill(4, 21, 14, 21, timber, grainAlongX);
    for (int y = 0; y <= 18; ++y) {
        for (int x = 0; x < w; ++x) {
            float d = std::sqrt((x - 9.0f) * (x - 9.0f) + (y - 9.0f) * (y - 9.0f));
            if (d > 9.3f) continue;
            MaterialId m = d > 8.2f ? hay : (d > 6.2f ? white : (d > 4.2f ? red : (d > 2.2f ? white : red)));
            s.put(x, y, m, 128 + static_cast<int>((noise2(x, y, 95) - 0.5f) * 40.0f) - (y > 12 ? 18 : 0));
        }
    }
    s.place(p.engine, cx, groundY);
}

void placeBench(Painter& p, float cx, float groundY) {
    MaterialId timber = p.id("timber"), plank = p.id("plank");
    const int w = 30, h = 12;
    Sprite s(w, h, p);
    s.fill(0, 0, w - 1, 2, timber, [](int x, int y) { return grainAlongX(x, y) + (y == 0 ? 40 : 0) - (y == 2 ? 40 : 0); });
    for (int x0 : {3, w - 6}) s.fill(x0, 3, x0 + 2, h - 1, plank, [x0](int x, int y) { return grainAlongY(x, y) + (x == x0 ? 24 : 0); });
    s.fill(6, 7, w - 7, 8, plank, grainAlongX);
    s.place(p.engine, cx, groundY);
}

void placeHayBale(Painter& p, float cx, float groundY) {
    MaterialId hay = p.id("hay"), timber = p.id("timber");
    const int w = 17, h = 11;
    Sprite s(w, h, p);
    s.fill(0, 0, w - 1, h - 1, hay, [&](int x, int y) {
        int shade = 128 + static_cast<int>((noise2(x / 3, y, 97) - 0.5f) * 90.0f);
        return shade + (y == 0 ? 40 : 0) - (y == h - 1 ? 50 : 0) - (y % 4 == 3 ? 30 : 0);
    });
    for (int x : {4, w - 5}) s.fill(x, 0, x, h - 1, timber, [](int, int) { return 90; });  // twine
    for (int y : {0, h - 1}) {
        s.erase(0, y);
        s.erase(w - 1, y);
    }
    s.place(p.engine, cx, groundY);
}

// A tall pole with a cloth flag hanging from a crossbar (cells, not a body).
void buildRangeFlag(Painter& p, int x) {
    MaterialId timber = p.id("timber"), cream = p.id("cloth_cream"), blue = p.id("cloth_blue");
    const int g = kGroundY, top = g - 66;
    clearTurf(p, x - 2, x + 3);
    p.fill(x, top, x + 1, g - 1, timber, [x](int px, int py) { return grainAlongY(px, py) + (px == x ? 26 : -20); });
    p.fill(x - 6, top + 2, x + 13, top + 3, timber, grainAlongX);
    for (int y = 0; y < 27; ++y) {
        for (int fx = 0; fx < 15; ++fx) {
            if (y > 26 - std::max(0, 4 - std::abs(fx - 7))) continue;  // pointed notch
            // Emblem: an arrow pointing up.
            int ex = fx - 7, ey = y - 5;
            bool arrow = (ex == 0 && ey >= 0 && ey <= 14) || (ey >= 0 && ey <= 3 && std::abs(ex) == ey) ||
                         (ey >= 12 && ey <= 15 && std::abs(ex) == ey - 11);
            bool border = fx == 0 || fx == 14;
            int shade = border ? 86 : 128 + static_cast<int>(std::sin(fx * 0.8f + y * 0.25f) * 30.0f);
            p.put(x - 3 + fx, top + 4 + y, arrow ? blue : cream, shade);
        }
    }
}

// Rail fence painted into the decor layer.
void paintFence(Canvas& decor, int x0, int x1) {
    const uint32_t post = rgb(88, 66, 46), rail = rgb(104, 80, 56), shadow = rgb(66, 50, 36);
    for (int x = x0; x <= x1; ++x) {
        decor.set(x, kGroundY - 12, rail);
        decor.set(x, kGroundY - 11, shadow);
        decor.set(x, kGroundY - 6, rail);
        decor.set(x, kGroundY - 5, shadow);
    }
    for (int x = x0; x <= x1; x += 24) {
        decor.rect(x, kGroundY - 16, 3, 16, post);
        decor.rect(x + 2, kGroundY - 16, 1, 16, shadow);
    }
}

}  // namespace

void buildScene(Engine& engine, Scene& scene) {
    engine.world().ensureRegion(RectI{0, 0, kWorldW - 1, kWorldH - 1});
    scene.decor = Canvas(kWorldW, kWorldH, 0);
    scene.fires.clear();
    scene.lights.clear();

    Painter p{engine, engine.materials()};
    buildGround(p);

    // Leave the turf smooth under the hall and wherever a prop stands.
    buildGrassTufts(p, {{kHallLeft - 20, kHallRight + 20}, {180, 232}, {536, 584}, {588, 612}, {640, 656}, {684, 790},
                        {822, 962}, {994, 1010}});

    buildHall(p, scene.decor);
    buildCampfire(p, scene, 560);
    buildBrazier(p, scene, 648);
    // The flag marks the far end of the range, where its pole closes off
    // nothing but empty field.
    buildRangeFlag(p, 1000);
    paintFence(scene.decor, 800, 992);
    paintFence(scene.decor, 96, 216);

    // Lantern glow inside the hall (the lantern itself is painted decor).
    scene.lights.push_back(Light{static_cast<float>(kHallMid), 210.0f, 62.0f, 70, 46, 16});

    const float g = static_cast<float>(kGroundY);
    placeLog(p, 196.0f, g, 18);
    placeLog(p, 216.0f, g, 18);
    placeLog(p, 206.0f, g - 5.0f, 18);
    placeLog(p, 600.0f, g, 20);
    placeChest(p, 702.0f, g);
    placeBarrel(p, 742.0f, g);
    placeBarrel(p, 756.0f, g);
    placeCrate(p, 776.0f, g);
    placeTarget(p, 868.0f, g);
    placeBench(p, 908.0f, g);
    placeHayBale(p, 944.0f, g);

    scene.playerStartX = 616.0f;
    scene.horseStartX = 684.0f;
}

// ---------------------------------------------------------------------------
// Backdrops
// ---------------------------------------------------------------------------

void paintBackdrops(Canvas& sky, Canvas& farLayer, Canvas& midLayer) {
    // --- Sky: hazy dusk with a pale sun ---------------------------------------
    const int horizon = 205;
    for (int y = 0; y < sky.h; ++y) {
        float t = std::clamp(static_cast<float>(y) / horizon, 0.0f, 1.0f);
        uint32_t top = rgb(104, 122, 150), mid = rgb(150, 164, 180), low = rgb(204, 200, 190);
        uint32_t c = t < 0.55f ? mixed(top, mid, t / 0.55f) : mixed(mid, low, (t - 0.55f) / 0.45f);
        for (int x = 0; x < sky.w; ++x) sky.set(x, y, c);
    }
    const float sunX = 330.0f, sunY = 70.0f;
    for (int y = 0; y < sky.h; ++y) {
        for (int x = 0; x < sky.w; ++x) {
            float d = std::sqrt((x - sunX) * (x - sunX) + (y - sunY) * (y - sunY));
            if (d < 25.0f) sky.set(x, y, rgb(246, 238, 150));
            else if (d < 70.0f) {
                float k = 1.0f - (d - 25.0f) / 45.0f;
                sky.add(x, y, static_cast<int>(46 * k * k), static_cast<int>(40 * k * k), static_cast<int>(8 * k * k));
            }
        }
    }
    // Clouds: long flat bands with stepped ends.
    auto cloud = [&](Canvas& c, int cx, int cy, int length, uint32_t colour) {
        for (int i = 0; i < 5; ++i) {
            int inset = (i == 0 || i == 4) ? length / 4 : ((i == 1 || i == 3) ? length / 10 : 0);
            int wobble = static_cast<int>(noise2(cx, cy + i, 101) * 10.0f);
            c.rect(cx - length / 2 + inset + wobble, cy + i * 2, length - inset * 2, 2, colour);
        }
    };
    cloud(sky, 70, 96, 150, rgb(186, 168, 196));
    cloud(sky, 250, 104, 110, rgb(196, 178, 202));
    cloud(sky, 420, 92, 130, rgb(186, 168, 196));
    cloud(sky, 150, 118, 90, rgb(176, 162, 190));

    // --- Far layer: soft, pale tree masses --------------------------------------
    farLayer.clear(0);
    auto treeMass = [&](Canvas& c, int cx, int baseY, int size, uint32_t colour, uint32_t seed) {
        for (int i = 0; i < 7; ++i) {
            float ox = (noise2(i, cx, seed) - 0.5f) * size * 1.5f;
            float oy = -noise2(i, cx, seed + 1) * size * 1.2f;
            float r = size * (0.45f + 0.45f * noise2(i, cx, seed + 2));
            c.ellipse(cx + ox, baseY + oy, r, r * 0.8f, colour);
            // Wrap around so the layer tiles.
            c.ellipse(cx + ox - c.w, baseY + oy, r, r * 0.8f, colour);
            c.ellipse(cx + ox + c.w, baseY + oy, r, r * 0.8f, colour);
        }
        c.rect(cx - size, baseY, size * 2, c.h - baseY, colour);
    };
    for (int i = 0; i < 9; ++i) {
        int cx = static_cast<int>(i * farLayer.w / 9 + noise2(i, 1, 111) * 30.0f);
        treeMass(farLayer, cx, 170, 26 + static_cast<int>(noise2(i, 2, 112) * 26.0f), rgb(134, 140, 152), 113 + i);
    }
    farLayer.rect(0, 164, farLayer.w, farLayer.h - 164, rgb(134, 140, 152));
    for (int i = 0; i < 11; ++i) {
        int cx = static_cast<int>(i * farLayer.w / 11 + noise2(i, 3, 121) * 24.0f);
        treeMass(farLayer, cx, 188, 16 + static_cast<int>(noise2(i, 4, 122) * 18.0f), rgb(108, 114, 128), 123 + i);
    }
    farLayer.rect(0, 182, farLayer.w, farLayer.h - 182, rgb(108, 114, 128));

    // --- Middle layer: bushes and a dry-stone wall behind the camp ------------
    midLayer.clear(0);
    for (int i = 0; i < 16; ++i) {
        int cx = static_cast<int>(i * midLayer.w / 16 + noise2(i, 5, 131) * 30.0f);
        if (noise2(i, 6, 132) < 0.45f) continue;
        treeMass(midLayer, cx, 182, 10 + static_cast<int>(noise2(i, 7, 133) * 16.0f), rgb(74, 84, 82), 134 + i);
    }
    const int wallTop = 174;
    for (int y = wallTop; y < midLayer.h; ++y) {
        for (int x = 0; x < midLayer.w; ++x) {
            int row = (y - wallTop) / 6, ly = (y - wallTop) % 6;
            int width = 9 + (row * 5 % 4);
            int shifted = x + static_cast<int>(noise2(row, 9, 141) * 9.0f);
            int stone = shifted / width, lx = shifted % width;
            // Ragged top: some stones of the first row are missing.
            if (row == 0 && noise2(stone, 0, 142) < 0.3f) continue;
            bool joint = lx == 0 || ly == 0;
            uint32_t base = rgb(86, 88, 96);
            float k = joint ? 0.62f : 0.86f + 0.3f * noise2(stone, row, 143) + (ly == 1 ? 0.1f : 0.0f);
            midLayer.set(x, y, scaled(base, k));
        }
    }
}

}  // namespace game
