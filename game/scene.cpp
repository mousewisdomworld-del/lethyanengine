#include "game/scene.h"

#include "game/buildings.h"
#include "game/terrain.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace game {

using namespace lethyan;

namespace {

struct Sprite;

// Places cells. `shade` (0..255, 128 = the material's plain colour) is how
// detail is drawn: darker values for seams and shadows, lighter for edges.
// Coordinates are the camp's: (ox, oy) is where camp (0, 0) is in the world.
// With `into` set, cells go into that body bitmap instead of the world, with
// camp (ix, iy) at its top-left corner.
struct Painter {
    Engine& engine;
    const MaterialTable& mats;
    int ox = 0, oy = 0;
    Sprite* into = nullptr;
    int ix = 0, iy = 0;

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
    void put(int x, int y, MaterialId material, int shade);
    void erase(int x, int y);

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
    // Drops the body so that its bottom edge rests at `groundY`, centred on
    // cx (camp coordinates).
    PixelBody* place(Engine& engine, float cx, float groundY) {
        return engine.physics().createBody(w, h, px, cx + painter.ox, groundY - h * 0.5f + painter.oy);
    }
    // Makes the body where it was drawn: camp (x0, y0) is its top-left cell.
    PixelBody* placeAt(Engine& engine, int x0, int y0) {
        return engine.physics().createBody(w, h, px, painter.ox + x0 + w * 0.5f, painter.oy + y0 + h * 0.5f);
    }
};

void Painter::put(int x, int y, MaterialId material, int shade) {
    if (into) into->put(x - ix, y - iy, material, shade);
    else engine.world().setCell(x + ox, y + oy, cell(material, shade));
}

void Painter::erase(int x, int y) {
    if (into) into->erase(x - ix, y - iy);
    else engine.world().setCell(x + ox, y + oy, Cell{});
}

// ---------------------------------------------------------------------------
// Ground
// ---------------------------------------------------------------------------

}  // namespace

// Top of the ground. Flat through the camp, gently rolling outside it.
int campGroundTop(int x) {
    float roll = 2.6f * std::sin(x * 0.021f) + 1.6f * std::sin(x * 0.057f + 1.3f);
    float edge = 0.0f;
    if (x < 170) edge = std::clamp((170 - x) / 60.0f, 0.0f, 1.0f);
    if (x > kCampW - 20) edge = std::clamp((x - (kCampW - 20)) / 60.0f, 0.0f, 1.0f);
    return kGroundY + static_cast<int>(std::lround(roll * edge));
}

namespace {

int groundTop(int x) {
    return campGroundTop(x);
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
    for (int x = 0; x < kCampW; ++x) {
        int top = groundTop(x);
        for (int y = top; y < 320; ++y) {
            if (y < top + 2) p.put(x, y, grass, noiseShade(x, y, y == top ? 150 : 112, 40, 1));
            else if (y < top + 10) p.put(x, y, soil, y == top + 2 ? 84 : noiseShade(x, y, 128, 46, 2));
            else p.put(x, y, earth, cobbleShade(x, y));
        }
    }
}

// Blades of grass standing up from the turf, kept clear of where things stand.
void buildGrassTufts(Painter& p, const std::vector<std::pair<int, int>>& keepClear) {
    MaterialId grass = p.id("grass");
    for (int x = 4; x < kCampW - 4; ++x) {
        bool clear = true;
        for (const auto& range : keepClear) clear = clear && (x < range.first || x > range.second);
        if (!clear) continue;
        bool wild = x < 200 || x > kCampW - 20;
        float n = noise2(x, 7, 31);
        if (n > (wild ? 0.34f : 0.10f)) continue;
        int height = 1 + static_cast<int>(noise2(x, 8, 32) * (wild ? 4.0f : 2.2f));
        int top = groundTop(x);
        for (int i = 1; i <= height; ++i) p.put(x, top - i, grass, 150 + i * 22);
    }
}

// ---------------------------------------------------------------------------
// The hall: a timber longhouse shown in cross-section. Everything above the
// stone floor (frame, roof, banner and the far wall seen through the frame)
// is one rigid body: it stands on its floor, burns, breaks up and falls over
// like any other prop. The far wall and its windows are of materials the
// rider and arrows pass in front of.
// ---------------------------------------------------------------------------

constexpr int kHallMid = 1120;
constexpr int kHallLeft = kHallMid - 98, kHallRight = kHallMid + 97;
constexpr int kEaveY = 198, kRidgeY = 146;
constexpr int kRoofLeft = kHallMid - 124, kRoofRight = kHallMid + 124;
constexpr int kHallTop = kRidgeY - 35;  // top of the banner

float roofTop(int x) {
    return kRidgeY + std::fabs(static_cast<float>(x - kHallMid)) * (static_cast<float>(kEaveY + 2 - kRidgeY) / (kHallMid - kRoofLeft));
}

void buildHall(Painter& p) {
    MaterialId thatch = p.id("thatch"), timber = p.id("timber"), plank = p.id("plank"), stone = p.id("stone");
    MaterialId red = p.id("cloth_red"), cream = p.id("cloth_cream"), blue = p.id("cloth_blue"), gold = p.id("gold");
    MaterialId wall = p.id("wall_plank"), lamp = p.id("lamplight"), iron = p.id("iron");
    const int floorY = kGroundY;

    // --- Stone floor, a step wider than the hall (ground, not part of the body)
    p.fill(kHallLeft - 14, floorY, kHallRight + 14, floorY + 1, stone, [](int x, int y) {
        if ((x + 2) % 11 == 0) return 60;
        return noiseShade(x / 11, y, y == kGroundY ? 150 : 110, 40, 51) + static_cast<int>((noise2(x, y, 52) - 0.5f) * 16.0f);
    });

    Sprite body(kRoofRight - kRoofLeft + 1, floorY - kHallTop, p);
    p.into = &body;
    p.ix = kRoofLeft;
    p.iy = kHallTop;

    // --- The far wall, seen through the open frame ----------------------------
    for (int x = kHallLeft + 2; x <= kHallRight - 2; ++x) {
        int top = static_cast<int>(roofTop(x)) + 6;
        for (int y = top; y < floorY; ++y) {
            bool gable = y < kEaveY;
            int shade = gable ? 104 : 128;
            if ((x - kHallLeft) % 7 == 0) shade = 84;
            if (!gable && noise2(x / 7, y / 13, 41) < 0.16f && y % 13 == 0) shade = 84;  // plank ends
            p.put(x, y, wall, static_cast<int>(shade * (0.92f + 0.16f * noise2(x / 7, 5, 42))));
        }
    }
    // A door, two lit windows, round windows in the gable.
    for (int y = 214; y < floorY; ++y) {
        // Round-topped: the door narrows over its top eight rows.
        float rise = y < 222 ? (222 - y) / 8.0f : 0.0f;
        float halfWidth = 11.5f * std::sqrt(std::max(0.0f, 1.0f - rise * rise));
        for (int x = kHallMid - 11; x <= kHallMid + 11; ++x) {
            if (std::fabs(static_cast<float>(x - kHallMid)) > halfWidth) continue;
            p.put(x, y, wall, (x - kHallMid + 11) % 6 == 0 ? 62 : 86);
        }
    }
    p.fill(kHallMid - 11, 226, kHallMid + 11, 226, iron, [](int, int) { return 100; });
    p.fill(kHallMid - 11, 240, kHallMid + 11, 240, iron, [](int, int) { return 100; });
    p.fill(kHallMid + 7, 232, kHallMid + 8, 233, gold, [](int, int) { return 150; });
    for (int wx : {kHallMid - 60, kHallMid + 54}) {
        p.fill(wx - 5, 213, wx + 5, 226, wall, [](int, int) { return 70; });
        p.fill(wx - 4, 214, wx + 4, 225, lamp, [](int, int y) { return y < 217 ? 170 : 128; });
        p.fill(wx, 214, wx, 225, wall, [](int, int) { return 70; });
        p.fill(wx - 4, 219, wx + 4, 219, wall, [](int, int) { return 70; });
    }
    for (int y = -5; y <= 5; ++y) {
        for (int x = -5; x <= 5; ++x) {
            int d = x * x + y * y;
            if (d > 30) continue;
            for (int cx : {kHallMid - 34, kHallMid + 34}) {
                if (d <= 16) p.put(cx + x, 180 + y, lamp, 118);
                else p.put(cx + x, 180 + y, wall, 70);
            }
        }
    }
    // Shields on the wall.
    auto shield = [&](int cx, int cy, MaterialId a, MaterialId b) {
        for (int y = -5; y <= 6; ++y) {
            for (int x = -4; x <= 4; ++x) {
                float edge = y < 2 ? 4.5f : 4.5f - (y - 2) * 1.0f;
                if (std::fabs(static_cast<float>(x)) > edge) continue;
                p.put(cx + x, cy + y, (x < 0) == (y < 1) ? a : b, 120);
            }
        }
    };
    shield(kHallMid - 34, 222, blue, cream);
    shield(kHallMid + 32, 222, red, cream);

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
    // A lantern on a chain under the tie beam.
    p.fill(kHallMid, 202, kHallMid, 206, iron, [](int, int) { return 90; });
    p.fill(kHallMid - 2, 207, kHallMid + 2, 212, iron, [](int, int) { return 90; });
    p.fill(kHallMid - 1, 208, kHallMid + 1, 211, lamp, [](int, int) { return 200; });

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

    p.into = nullptr;
    if (PixelBody* hall = body.placeAt(p.engine, kRoofLeft, kHallTop)) hall->tag = kHallTag;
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

// A tall pole on a wooden foot with a cloth flag hanging from a crossbar:
// one rigid body, which a push or a blast can knock over.
void buildRangeFlag(Painter& p, int x) {
    MaterialId timber = p.id("timber"), plank = p.id("plank"), cream = p.id("cloth_cream"), blue = p.id("cloth_blue");
    const int g = kGroundY, top = g - 66;
    clearTurf(p, x - 8, x + 9);
    Sprite body(22, g - top, p);
    p.into = &body;
    p.ix = x - 8;
    p.iy = top;
    p.fill(x, top, x + 1, g - 1, timber, [x](int px, int py) { return grainAlongY(px, py) + (px == x ? 26 : -20); });
    p.fill(x - 6, top + 2, x + 13, top + 3, timber, grainAlongX);
    // The foot: a crosspiece on the ground and two struts up to the pole.
    p.fill(x - 8, g - 2, x + 9, g - 1, plank, [](int px, int py) { return grainAlongX(px, py) - (py == kGroundY - 1 ? 30 : 0); });
    p.beam(x - 0.5f, g - 13.0f, x - 7.0f, g - 3.0f, 2, plank, grainAlongX);
    p.beam(x + 1.5f, g - 13.0f, x + 8.0f, g - 3.0f, 2, plank, grainAlongX);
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
    p.into = nullptr;
    body.placeAt(p.engine, x - 8, top);
}

// The old dry-stone wall behind the camp, crumbling away at both ends.
void paintCampWall(Canvas& decor, int x0, int x1) {
    const int wallTop = 219;
    for (int x = x0; x <= x1; ++x) {
        // How much of the wall is left: full in the middle, ragged toward the ends.
        int fromEnd = std::min(x - x0, x1 - x);
        int lost = fromEnd < 90 ? static_cast<int>((90 - fromEnd) * (0.2f + 0.25f * noise2(x / 6, 1, 144))) : 0;
        for (int y = wallTop + lost; y < kGroundY + 2; ++y) {
            int row = (y - wallTop) / 6, ly = (y - wallTop) % 6;
            int width = 9 + (row * 5 % 4);
            int shifted = x + static_cast<int>(noise2(row, 9, 141) * 9.0f);
            int stone = shifted / width, lx = shifted % width;
            if (row == 0 && noise2(stone, 0, 142) < 0.3f) continue;  // ragged top
            bool joint = lx == 0 || ly == 0;
            float k = joint ? 0.62f : 0.86f + 0.3f * noise2(stone, row, 143) + (ly == 1 ? 0.1f : 0.0f);
            decor.set(x, y, scaled(rgb(86, 88, 96), k));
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
    scene.fires.clear();

    // The land from end to end.
    Terrain terrain;
    terrain.build(engine);
    scene.surface = terrain.surfaces();

    // The camp, in its own coordinates.
    scene.decor = Canvas(kCampW, 320, 0);
    scene.decorX = kCampX;
    scene.decorY = kCampY;
    Painter p{engine, engine.materials()};
    p.ox = kCampX;
    p.oy = kCampY;
    buildGround(p);

    // Leave the turf smooth under the hall and wherever a prop stands.
    buildGrassTufts(p, {{kHallLeft - 20, kHallRight + 20}, {1262, 1314}, {536, 584}, {588, 612}, {640, 656}, {684, 790},
                        {822, 962}, {1396, 1422}});

    paintCampWall(scene.decor, 40, 1420);
    buildHall(p);
    buildCampfire(p, scene, 560);
    buildBrazier(p, scene, 648);
    // The flag stands at the end of the camp, past the hall.
    buildRangeFlag(p, 1410);
    paintFence(scene.decor, 800, 992);
    paintFence(scene.decor, 1256, 1376);

    const float g = static_cast<float>(kGroundY);
    placeLog(p, 1276.0f, g, 18);
    placeLog(p, 1296.0f, g, 18);
    placeLog(p, 1286.0f, g - 5.0f, 18);
    placeLog(p, 600.0f, g, 20);
    placeChest(p, 702.0f, g);
    placeBarrel(p, 742.0f, g);
    placeBarrel(p, 756.0f, g);
    placeCrate(p, 776.0f, g);
    placeTarget(p, 868.0f, g);
    placeBench(p, 908.0f, g);
    placeHayBale(p, 944.0f, g);

    // Fires were placed in camp coordinates too.
    for (FireSource& f : scene.fires) {
        f.x0 += kCampX;
        f.x1 += kCampX;
        f.y0 += kCampY;
        f.y1 += kCampY;
    }

    scene.playerStartX = kCampX + 616.0f;
    scene.horseStartX = kCampX + 684.0f;
}

// ---------------------------------------------------------------------------
// Backdrops
// ---------------------------------------------------------------------------

namespace {
// Smooth 1-D noise in -1..1 that repeats every 960 cells (the middle layer's width).
float wave1(int x, float wavelength, uint32_t seed) {
    const int period = static_cast<int>(std::lround(960.0f / wavelength));
    float u = static_cast<float>(x) / wavelength;
    int i = static_cast<int>(std::floor(u));
    float f = u - static_cast<float>(i);
    f = f * f * (3.0f - 2.0f * f);
    float a = noise2(((i % period) + period) % period, 0, seed), b = noise2((((i + 1) % period) + period) % period, 0, seed);
    return (a + (b - a) * f) * 2.0f - 1.0f;
}
}  // namespace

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

    // --- Middle layer: bushes and low trees ------------------------------------
    midLayer.clear(0);
    for (int i = 0; i < 16; ++i) {
        int cx = static_cast<int>(i * midLayer.w / 16 + noise2(i, 5, 131) * 30.0f);
        if (noise2(i, 6, 132) < 0.45f) continue;
        treeMass(midLayer, cx, 182, 10 + static_cast<int>(noise2(i, 7, 133) * 16.0f), rgb(74, 84, 82), 134 + i);
    }
    // A low, unbroken line of scrub under them, so they read as a treeline
    // from any height.
    for (int x = 0; x < midLayer.w; ++x) {
        int top = 196 + static_cast<int>(wave1(x, 40.0f, 135) * 5.0f + wave1(x, 13.0f, 136) * 2.0f);
        midLayer.rect(x, top, 1, midLayer.h - top, rgb(74, 84, 82));
    }
}

// ---------------------------------------------------------------------------
// Buildings
// ---------------------------------------------------------------------------

void placeBlueprint(Engine& engine, Scene& scene, const Blueprint& bp, int x, int groundY) {
    World& world = engine.world();
    const MaterialTable& mats = engine.materials();
    const MaterialId timber = mats.find("timber"), plank = mats.find("plank"), stairs = mats.find("stairs_wood");
    const int y0 = groundY - bp.h;
    auto wooden = [&](int bx, int by) {
        MaterialId m = bp.at(bx, by).material;
        return m == timber || m == plank || m == stairs;
    };

    // Which body each cell goes into: explicit parts first, then every
    // loose piece of wood (4-connected) a body of its own.
    std::vector<int> body(size_t(bp.w) * bp.h, -1);
    int bodies = 0;
    std::vector<int> partBody(256, -1);
    for (int by = 0; by < bp.h; ++by) {
        for (int bx = 0; bx < bp.w; ++bx) {
            uint8_t part = bp.partAt(bx, by);
            if (part == 0 || bp.at(bx, by).material == 0) continue;
            if (partBody[part] < 0) partBody[part] = bodies++;
            body[size_t(by) * bp.w + bx] = partBody[part];
        }
    }
    for (int by = 0; by < bp.h; ++by) {
        for (int bx = 0; bx < bp.w; ++bx) {
            size_t i = size_t(by) * bp.w + bx;
            if (body[i] >= 0 || bp.partAt(bx, by) != 0 || !wooden(bx, by)) continue;
            int id = bodies++;
            std::vector<std::pair<int, int>> stack{{bx, by}};
            body[i] = id;
            while (!stack.empty()) {
                auto [cx, cy] = stack.back();
                stack.pop_back();
                const int nx[4] = {cx + 1, cx - 1, cx, cx}, ny[4] = {cy, cy, cy + 1, cy - 1};
                for (int k = 0; k < 4; ++k) {
                    if (nx[k] < 0 || ny[k] < 0 || nx[k] >= bp.w || ny[k] >= bp.h) continue;
                    size_t j = size_t(ny[k]) * bp.w + nx[k];
                    if (body[j] >= 0 || bp.partAt(nx[k], ny[k]) != 0 || !wooden(nx[k], ny[k])) continue;
                    body[j] = id;
                    stack.push_back({nx[k], ny[k]});
                }
            }
        }
    }

    // Fixed cells straight into the world.
    for (int by = 0; by < bp.h; ++by) {
        for (int bx = 0; bx < bp.w; ++bx) {
            const Cell& cell = bp.at(bx, by);
            if (cell.material == 0 || body[size_t(by) * bp.w + bx] >= 0) continue;
            world.setCell(x + bx, y0 + by, cell);
        }
    }
    // Each body from the bounding box of its cells.
    for (int id = 0; id < bodies; ++id) {
        int minX = bp.w, minY = bp.h, maxX = -1, maxY = -1;
        for (int by = 0; by < bp.h; ++by) {
            for (int bx = 0; bx < bp.w; ++bx) {
                if (body[size_t(by) * bp.w + bx] != id) continue;
                minX = std::min(minX, bx);
                maxX = std::max(maxX, bx);
                minY = std::min(minY, by);
                maxY = std::max(maxY, by);
            }
        }
        if (maxX < 0) continue;
        int w = maxX - minX + 1, h = maxY - minY + 1;
        std::vector<Cell> px(size_t(w) * h, Cell{});
        for (int by = minY; by <= maxY; ++by) {
            for (int bx = minX; bx <= maxX; ++bx) {
                if (body[size_t(by) * bp.w + bx] == id) px[size_t(by - minY) * w + (bx - minX)] = bp.at(bx, by);
            }
        }
        engine.physics().createBody(w, h, px, x + minX + w * 0.5f, y0 + minY + h * 0.5f);
    }
    for (const DoorSpec& d : bp.doors) {
        Door door;
        door.x0 = x + d.x;
        door.y0 = y0 + d.y;
        door.w = d.w;
        door.h = d.h;
        door.hinge = d.hinge;
        scene.doors.push_back(door);
    }
    for (const HearthSpec& hs : bp.hearths) {
        scene.fires.push_back(FireSource{x + hs.x0, y0 + hs.y0, x + hs.x1, y0 + hs.y1, hs.perTick});
    }
}

// ---------------------------------------------------------------------------
// City skylines
// ---------------------------------------------------------------------------

namespace {

// Drawing on a layer that tiles across: everything wraps round its width.
struct Tile {
    Canvas& c;
    void set(int x, int y, uint32_t col) { c.set(((x % c.w) + c.w) % c.w, y, col); }
    void rect(int x0, int y0, int w, int h, uint32_t col) {
        for (int y = y0; y < y0 + h; ++y) {
            for (int x = x0; x < x0 + w; ++x) set(x, y, col);
        }
    }
    // Columns from `top` down to the bottom of the layer.
    void column(int x, int top, uint32_t col) {
        for (int y = std::max(0, top); y < c.h; ++y) set(x, y, col);
    }
    // A gable or spire: a triangle on base row `base`, from x0 to x1, peak `peak` rows up.
    void gable(int x0, int x1, int base, int peak, uint32_t col) {
        float mid = (x0 + x1) * 0.5f, half = std::max(1.0f, (x1 - x0) * 0.5f);
        for (int x = x0; x <= x1; ++x) {
            float d = std::fabs(x + 0.5f - mid) / half;
            int top = base - static_cast<int>(std::lround((1.0f - d) * peak));
            for (int y = top; y <= base; ++y) set(x, y, col);
        }
    }
};

uint32_t shadeOf(uint32_t c, float k) {
    auto ch = [&](int s) { return std::clamp(static_cast<int>(((c >> s) & 255) * k), 0, 255); };
    return rgb(ch(16), ch(8), ch(0));
}

// A smooth hill top for a layer, in rows from the top.
int hillTop(int x, int w, int base, int height, int centre, int halfWidth) {
    int d = std::abs(((x - centre) % w + w + w / 2) % w - w / 2);
    float t = std::clamp(1.0f - static_cast<float>(d) / static_cast<float>(halfWidth), 0.0f, 1.0f);
    t = t * t * (3.0f - 2.0f * t);
    return base - static_cast<int>(t * static_cast<float>(height));
}

void paintOrdaran(Skyline& sky) {
    // Far: the castle on its hill over a haze of roofs and spires.
    Canvas& far = sky.far;
    far = Canvas(960, 240, 0);
    Tile f{far};
    const uint32_t hill = rgb(70, 74, 92), stone = rgb(80, 84, 104), roof = rgb(64, 68, 88), lit = rgb(226, 160, 86);
    for (int x = 0; x < far.w; ++x) {
        int top = hillTop(x, far.w, 214, 92, 480, 300) + static_cast<int>(noise2(x / 9, 0, 501) * 4.0f);
        f.column(x, top, hill);
    }
    // Roofs climbing the hill and along the bottom.
    for (int i = 0; i < 70; ++i) {
        int x = static_cast<int>(noise2(i, 1, 502) * far.w);
        int ground = hillTop(x, far.w, 214, 92, 480, 300) + 6 + static_cast<int>(noise2(i, 2, 503) * 8.0f);
        int w = 8 + static_cast<int>(noise2(i, 3, 504) * 10.0f), h = 8 + static_cast<int>(noise2(i, 4, 505) * 14.0f);
        f.rect(x, ground - h, w, h + 30, stone);
        f.gable(x - 1, x + w, ground - h, w / 2 + 3, roof);
        if (noise2(i, 5, 506) < 0.5f) f.set(x + w / 2, ground - h + 4, lit);
    }
    // Church spires out in the town.
    for (int cx : {150, 300, 690, 820}) {
        int ground = hillTop(cx, far.w, 214, 92, 480, 300) + 4;
        f.rect(cx - 4, ground - 36, 9, 40, stone);
        f.gable(cx - 5, cx + 5, ground - 36, 34, roof);
        f.set(cx, ground - 26, lit);
    }
    // The castle: curtain wall, towers with cones, the keep with its spire.
    const int cx = 480, wallTop = hillTop(cx, far.w, 214, 92, 480, 300) - 22;
    f.rect(cx - 70, wallTop, 141, 40, stone);
    for (int x = cx - 70; x <= cx + 70; x += 4) f.rect(x, wallTop - 3, 2, 3, stone);
    for (int tx : {cx - 72, cx - 34, cx + 30, cx + 66}) {
        f.rect(tx, wallTop - 26, 12, 30, stone);
        f.gable(tx - 2, tx + 13, wallTop - 26, 22, roof);
        f.set(tx + 5, wallTop - 14, lit);
    }
    f.rect(cx - 14, wallTop - 62, 29, 66, stone);
    f.gable(cx - 18, cx + 18, wallTop - 62, 52, roof);
    for (int y = wallTop - 50; y < wallTop - 10; y += 10) f.set(cx, y, lit);
    f.rect(cx, wallTop - 122, 1, 8, roof);  // the flagpole

    // Near: tall narrow houses with steep gables, chimneys, a chapel spire
    // and a lead dome, lamps in a few windows.
    Canvas& near = sky.near;
    near = Canvas(960, 170, 0);
    Tile n{near};
    const uint32_t wall = rgb(50, 52, 66), wallDark = rgb(42, 44, 56), slate = rgb(38, 40, 54), window = rgb(28, 30, 40);
    const uint32_t lamp = rgb(255, 184, 96), timber = rgb(58, 50, 50);
    int x = 0, i = 0;
    while (x < near.w) {
        int w = 22 + static_cast<int>(noise2(i, 0, 511) * 20.0f);
        int h = 50 + static_cast<int>(noise2(i, 1, 512) * 56.0f);
        int top = near.h - h;
        bool timbered = noise2(i, 2, 513) < 0.4f;
        n.rect(x, top, w, h, i % 2 ? wall : wallDark);
        if (timbered) {
            for (int y = top; y < top + h / 2; y += 8) n.rect(x, y, w, 1, timber);
            for (int xx = x; xx < x + w; xx += 6) n.rect(xx, top, 1, h / 2, timber);
        }
        n.gable(x - 2, x + w + 1, top, w / 2 + 8 + static_cast<int>(noise2(i, 3, 514) * 10.0f), slate);
        if (noise2(i, 4, 515) < 0.6f) n.rect(x + w - 6, top - 14, 4, 12, wallDark);  // chimney
        for (int wy = top + 8; wy < near.h - 14; wy += 14) {
            for (int wx = x + 4; wx < x + w - 4; wx += 8) {
                bool on = noise2(wx, wy, 516) < 0.22f;
                n.rect(wx, wy, 3, 5, on ? lamp : window);
            }
        }
        x += w + (noise2(i, 5, 517) < 0.25f ? 4 : 0);
        ++i;
    }
    // A chapel spire and a domed hall standing above the roofs.
    n.rect(300, near.h - 130, 18, 130, wall);
    n.gable(296, 321, near.h - 130, 64, slate);
    n.rect(307, near.h - 112, 4, 10, lamp);
    n.rect(690, near.h - 96, 60, 96, wallDark);
    for (int yy = 0; yy < 28; ++yy) {
        float hw = 30.0f * std::sqrt(std::max(0.0f, 1.0f - (yy / 28.0f) * (yy / 28.0f)));
        n.rect(720 - static_cast<int>(hw), near.h - 96 - yy, static_cast<int>(hw * 2.0f) + 1, 1, slate);
    }
    n.rect(719, near.h - 134, 3, 10, slate);
}

void paintLevencord(Skyline& sky) {
    // Far: the white town stacked up its hill, the cathedral on top, the
    // walls and round towers at the foot.
    Canvas& far = sky.far;
    far = Canvas(960, 250, 0);
    Tile f{far};
    const uint32_t hill = rgb(150, 146, 128), white = rgb(206, 202, 192), side = rgb(170, 166, 158), dark = rgb(96, 94, 96);
    const uint32_t tufa = rgb(176, 150, 112), clay = rgb(160, 96, 70), lit = rgb(240, 182, 104);
    const int centre = 470;
    for (int x = 0; x < far.w; ++x) f.column(x, hillTop(x, far.w, 236, 120, centre, 330), hill);
    // Houses all over the hill, the higher ones drawn first so the lower
    // ones stand in front of them.
    struct House { int x, ground, w, h, tone; };
    std::vector<House> houses;
    for (int i = 0; i < 240; ++i) {
        int x = centre - 320 + static_cast<int>(noise2(i, 0, 521) * 640.0f);
        int ground = hillTop(x, far.w, 236, 120, centre, 330) + 4 + static_cast<int>(noise2(i, 1, 522) * 10.0f);
        houses.push_back({x, ground, 6 + static_cast<int>(noise2(i, 2, 523) * 9.0f), 6 + static_cast<int>(noise2(i, 3, 524) * 8.0f),
                          static_cast<int>(noise2(i, 4, 525) * 3.0f)});
    }
    std::sort(houses.begin(), houses.end(), [](const House& a, const House& b) { return a.ground < b.ground; });
    const uint32_t tones[3] = {white, rgb(214, 208, 196), rgb(194, 190, 182)};
    for (size_t i = 0; i < houses.size(); ++i) {
        const House& hs = houses[i];
        int top = hs.ground - hs.h;
        f.rect(hs.x, top, hs.w, hs.h + 12, tones[hs.tone]);
        f.rect(hs.x + hs.w - 2, top, 2, hs.h + 12, side);
        f.rect(hs.x, top + hs.h, hs.w, 1, shadeOf(side, 0.85f));
        for (int k = 0; k < 2; ++k) {
            if (noise2(static_cast<int>(i), k, 526) < 0.55f) {
                int wx = hs.x + 1 + static_cast<int>(noise2(static_cast<int>(i), k + 5, 527) * (hs.w - 3));
                f.rect(wx, top + 2 + k * 3, 1, 2, noise2(static_cast<int>(i), k + 9, 528) < 0.18f ? lit : dark);
            }
        }
        float r = noise2(static_cast<int>(i), 20, 529);
        if (r < 0.18f) f.gable(hs.x - 1, hs.x + hs.w, top, 3, clay);
        else if (r < 0.45f) f.rect(hs.x + 1, top - 3, 2, 3, tones[hs.tone]);  // chimney
    }
    // The cathedral on the crown of the hill.
    const int top = hillTop(centre, far.w, 236, 120, centre, 330);
    f.rect(centre - 26, top - 30, 52, 34, white);
    f.gable(centre - 28, centre + 28, top - 30, 12, clay);
    f.rect(centre - 26, top - 44, 14, 48, tufa);
    f.gable(centre - 26, centre - 13, top - 44, 8, tufa);
    for (int yy = -4; yy <= 4; ++yy) f.rect(centre - 20 - (4 - std::abs(yy)), top - 36 + yy, 2 * (4 - std::abs(yy)) + 1, 1, dark);
    f.set(centre - 20, top - 36, lit);
    f.rect(centre + 18, top - 64, 12, 68, white);
    f.rect(centre + 20, top - 58, 8, 8, dark);
    f.gable(centre + 16, centre + 31, top - 64, 14, clay);
    // The town wall with round towers along the foot of the hill.
    for (int x = 0; x < far.w; ++x) f.column(x, 222 + (x % 6 < 3 ? -2 : 0), tufa);
    for (int tx = 30; tx < far.w; tx += 120) {
        f.rect(tx, 204, 16, 30, tufa);
        for (int k = 0; k < 16; k += 4) f.rect(tx + k, 201, 2, 3, tufa);
        f.rect(tx + 12, 206, 3, 24, shadeOf(tufa, 0.8f));
    }

    // Near: a row of lime-washed houses with flat roofs, parapets, white
    // chimneys, green shutters, arches over alleys and stairs up the walls.
    Canvas& near = sky.near;
    near = Canvas(960, 140, 0);
    Tile n{near};
    const uint32_t lime = rgb(220, 214, 202), limeSide = rgb(186, 180, 170), shutter = rgb(64, 98, 78), glass = rgb(58, 60, 70);
    const uint32_t lamp = rgb(255, 196, 110), step = rgb(198, 190, 176), pot = rgb(168, 98, 66);
    int x = 0, i = 0;
    while (x < near.w) {
        int w = 26 + static_cast<int>(noise2(i, 0, 531) * 26.0f);
        int h = 36 + static_cast<int>(noise2(i, 1, 532) * 60.0f);
        int top = near.h - h;
        n.rect(x, top, w, h, lime);
        n.rect(x + w - 3, top, 3, h, limeSide);
        n.rect(x, top - 4, 2, 4, lime);
        n.rect(x + w - 2, top - 4, 2, 4, lime);
        n.rect(x, top, w, 1, tufa);
        if (noise2(i, 2, 533) < 0.7f) {  // chimney with a little hood
            int cx = x + 4 + static_cast<int>(noise2(i, 3, 534) * (w - 10));
            n.rect(cx, top - 10, 4, 10, lime);
            n.rect(cx - 1, top - 11, 6, 1, tufa);
            n.rect(cx, top - 13, 4, 2, lime);
        }
        if (noise2(i, 4, 535) < 0.35f) {  // a tiled roof instead of a terrace
            n.gable(x - 1, x + w, top, 7, clay);
        }
        for (int wy = top + 7; wy < near.h - 18; wy += 16) {
            for (int wx = x + 5; wx < x + w - 8; wx += 12) {
                bool on = noise2(wx, wy, 536) < 0.2f;
                n.rect(wx, wy, 3, 6, on ? lamp : glass);
                n.rect(wx - 2, wy, 2, 6, shutter);
                n.rect(wx + 3, wy, 2, 6, shutter);
            }
        }
        // A door with a tufa frame; sometimes an outside stair up the wall.
        n.rect(x + w / 2 - 2, near.h - 12, 5, 12, rgb(92, 70, 52));
        n.rect(x + w / 2 - 3, near.h - 13, 7, 1, tufa);
        if (noise2(i, 5, 537) < 0.35f && h > 50) {
            for (int k = 0; k < 18; ++k) n.rect(x + 2 + k, near.h - 1 - k, 2, k + 1, step);
            n.rect(x + 6, near.h - 18, 3, 3, pot);
        }
        x += w;
        if (noise2(i, 6, 538) < 0.3f) {  // an arch over an alley to the next house
            int aw = 12;
            n.rect(x, near.h - 46, aw, 46, lime);
            for (int yy = 0; yy < 30; ++yy) {
                for (int xx = 0; xx < aw; ++xx) {
                    float dx = (xx + 0.5f - aw * 0.5f) / (aw * 0.5f - 1.0f), dy = (30 - yy) / 8.0f;
                    if (yy > 22 || dx * dx + dy * dy <= 1.0f) n.set(x + xx, near.h - 30 + yy, rgb(120, 116, 108));
                }
            }
            x += aw;
        }
        ++i;
    }
}

}  // namespace

void paintSkyline(Skyline& skyline, const std::string& city) {
    if (city == "ordaran") paintOrdaran(skyline);
    else paintLevencord(skyline);
}

void buildReviewScene(Engine& engine, Scene& scene) {
    World& world = engine.world();
    const MaterialTable& mats = engine.materials();
    auto need = [&](const char* name) {
        MaterialId m = mats.find(name);
        if (m == MaterialTable::kNotFound) {
            std::fprintf(stderr, "review: unknown material '%s'\n", name);
            std::abort();
        }
        return m;
    };
    const MaterialId darkstone = need("darkstone"), limestone = need("limestone"), earth = need("earth");
    const MaterialId rock = need("rock"), water = need("water"), tufa = need("tufa");

    const std::vector<Blueprint> ordaran = ordaranBuildings(mats), levencord = levencordBuildings(mats);
    const int gap = 28;
    // Ordaran: the pier in its basin at the west end, then the town.
    const int groundY = kPlainY;
    const int pierX = 40, townX = 220;
    int ordaranEnd = townX;
    for (const Blueprint& bp : ordaran) {
        if (bp.name != "Pier and crane") ordaranEnd += bp.w + gap;
    }
    const int levencordX = ordaranEnd + 120;
    int end = levencordX;
    for (const Blueprint& bp : levencord) end += bp.w + gap;
    scene.width = end + 100;

    scene.fires.clear();
    scene.doors.clear();
    scene.surface.assign(kWorldW, groundY);
    world.ensureRegion(RectI{0, groundY - 330, scene.width + kChunkSize, groundY + 64});

    auto put = [&](int x, int y, MaterialId m, int shade) {
        Cell* cell = world.cellPtr(x, y);
        if (!cell) return;
        Cell c;
        c.material = m;
        c.temp = mats[m].initTemp;
        c.shade = static_cast<uint8_t>(std::clamp(shade, 0, 255));
        *cell = c;
    };
    // The ground: paving on earth on rock; dark cobbles in Ordaran, pale
    // flags in Levencord.
    const int split = ordaranEnd + 60;
    for (int x = 0; x < scene.width + kChunkSize; ++x) {
        bool white = x >= split;
        for (int y = groundY; y < groundY + 64; ++y) {
            int d = y - groundY;
            if (d < 3) {
                int cobble = white ? (x / 7 + d) : (x / 4 + (d % 2) * 2);
                int shade = 128 + static_cast<int>((noise2(cobble, d / 2, 41) - 0.5f) * 40.0f) + (d == 0 ? 12 : 0);
                if (!white && (x % 4 == 0)) shade -= 30;
                if (white && (x % 7 == 0)) shade -= 22;
                put(x, y, white ? limestone : darkstone, shade);
            } else if (d < 20) {
                put(x, y, earth, 120 + static_cast<int>((noise2(x, y, 42) - 0.5f) * 30.0f));
            } else {
                put(x, y, rock, 120 + static_cast<int>((noise2(x / 2, y / 2, 43) - 0.5f) * 30.0f));
            }
        }
    }
    // The harbour basin under the pier, with a stone quay wall round it.
    const int basinDepth = 22;
    const Blueprint* pier = nullptr;
    for (const Blueprint& bp : ordaran) {
        if (bp.name == "Pier and crane") pier = &bp;
    }
    for (int x = pierX - 4; x < pierX + pier->w + 4; ++x) {
        for (int y = groundY; y < groundY + basinDepth + 4; ++y) {
            bool wall = x < pierX || x >= pierX + pier->w || y >= groundY + basinDepth;
            if (wall) put(x, y, darkstone, 110 + static_cast<int>(noise2(x / 3, y / 2, 44) * 30.0f));
            else world.setCell(x, y, Cell{});
        }
    }
    placeBlueprint(engine, scene, *pier, pierX, groundY + basinDepth);
    // The rest of the water, up to well under the quay so that the pier
    // settling into it does not slop it over.
    for (int x = pierX; x < pierX + pier->w; ++x) {
        for (int y = groundY + 9; y < groundY + basinDepth; ++y) {
            const Cell* c = world.cellPtr(x, y);
            if (c && c->material == 0) put(x, y, water, 128);
        }
    }

    int x = townX;
    for (const Blueprint& bp : ordaran) {
        if (&bp == pier) continue;
        placeBlueprint(engine, scene, bp, x, groundY);
        x += bp.w + gap;
    }
    // A step of tufa marks where the white city begins.
    for (int xx = split - 2; xx < split + 2; ++xx) put(xx, groundY - 1, tufa, 140);
    x = levencordX;
    for (const Blueprint& bp : levencord) {
        placeBlueprint(engine, scene, bp, x, groundY);
        x += bp.w + gap;
    }

    scene.skylines.clear();
    Skyline o;
    o.x0 = 0;
    o.x1 = split;
    o.groundY = groundY;
    paintSkyline(o, "ordaran");
    scene.skylines.push_back(std::move(o));
    Skyline l;
    l.x0 = split;
    l.x1 = scene.width;
    l.groundY = groundY;
    paintSkyline(l, "levencord");
    scene.skylines.push_back(std::move(l));

    scene.playerStartX = static_cast<float>(townX - 12);
    scene.horseStartX = static_cast<float>(ordaranEnd + 30);
}

}  // namespace game
