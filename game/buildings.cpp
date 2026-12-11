#include "game/buildings.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>

#include "game/canvas.h"

namespace game {

using namespace lethyan;

namespace {

// ---------------------------------------------------------------------------
// Drawing in cells
// ---------------------------------------------------------------------------

struct Mats {
    MaterialId darkstone, slate, lead, daub, timber, plank, lamp, iron, gold, stone;
    MaterialId limestone, marble, bluetile, verdigris, red, blue, cream, water, wallPlank;
};

MaterialId need(const MaterialTable& mats, const char* name) {
    MaterialId m = mats.find(name);
    if (m == MaterialTable::kNotFound) {
        std::fprintf(stderr, "buildings: unknown material '%s'\n", name);
        std::abort();
    }
    return m;
}

Mats lookup(const MaterialTable& t) {
    return Mats{need(t, "darkstone"), need(t, "slate"),     need(t, "lead"),       need(t, "daub"),
                need(t, "timber"),    need(t, "plank"),     need(t, "lamplight"),  need(t, "iron"),
                need(t, "gold"),      need(t, "stone"),     need(t, "limestone"),  need(t, "marble"),
                need(t, "bluetile"),  need(t, "verdigris"), need(t, "cloth_red"),  need(t, "cloth_blue"),
                need(t, "cloth_cream"), need(t, "water"),   need(t, "wall_plank")};
}

int jitter(int x, int y, int spread, uint32_t seed) {
    return static_cast<int>((noise2(x, y, seed) - 0.5f) * 2.0f * static_cast<float>(spread));
}

// A building being drawn. y = 0 is the top row, ground is under row h-1.
struct Plan {
    Blueprint bp;
    const MaterialTable& mats;
    const Mats& m;
    uint32_t seed;

    Plan(const char* name, const char* note, int w, int h, const MaterialTable& t, const Mats& ids, uint32_t s)
        : mats(t), m(ids), seed(s) {
        bp.name = name;
        bp.note = note;
        bp.w = w;
        bp.h = h;
        bp.cells.assign(size_t(w) * h, Cell{});
    }
    int w() const { return bp.w; }
    int h() const { return bp.h; }
    int ground() const { return bp.h; }

    void put(int x, int y, MaterialId mat, int shade) {
        if (x < 0 || y < 0 || x >= bp.w || y >= bp.h) return;
        Cell& c = bp.cells[size_t(y) * bp.w + x];
        c = Cell{};
        c.material = mat;
        c.temp = mats[mat].initTemp;
        c.shade = static_cast<uint8_t>(std::clamp(shade, 0, 255));
    }
    void clear(int x, int y) {
        if (x < 0 || y < 0 || x >= bp.w || y >= bp.h) return;
        bp.cells[size_t(y) * bp.w + x] = Cell{};
    }
    MaterialId get(int x, int y) const {
        if (x < 0 || y < 0 || x >= bp.w || y >= bp.h) return 0;
        return bp.cells[size_t(y) * bp.w + x].material;
    }
    template <typename Fn>
    void fill(int x0, int y0, int x1, int y1, MaterialId mat, Fn shade) {
        for (int y = y0; y <= y1; ++y) {
            for (int x = x0; x <= x1; ++x) put(x, y, mat, shade(x, y));
        }
    }
    void fill(int x0, int y0, int x1, int y1, MaterialId mat, int shade) {
        fill(x0, y0, x1, y1, mat, [shade](int, int) { return shade; });
    }

    // --- Walls ---------------------------------------------------------------

    // Coursed stone: blocks in staggered rows with dark joints.
    void ashlar(int x0, int y0, int x1, int y1, MaterialId mat, int course = 4, int block = 7, int base = 128) {
        for (int y = y0; y <= y1; ++y) {
            int row = (y - y0) / course, ly = (y - y0) % course;
            for (int x = x0; x <= x1; ++x) {
                int shifted = x - x0 + (row % 2 ? block / 2 : 0) + 64;
                int bx = shifted / block, lx = shifted % block;
                int shade = base + jitter(bx, row, 22, seed + 1) + jitter(x, y, 7, seed + 2);
                if (ly == course - 1 || lx == 0) shade = base - 50 + jitter(x, y, 6, seed + 3);
                else if (ly == 0) shade += 14;
                put(x, y, mat, shade);
            }
        }
    }
    // Smooth dressed stone (Levencord): faint courses, no strong joints.
    void dressed(int x0, int y0, int x1, int y1, MaterialId mat, int base = 136) {
        for (int y = y0; y <= y1; ++y) {
            for (int x = x0; x <= x1; ++x) {
                int shade = base + jitter(x / 3, y / 2, 8, seed + 4) + jitter(x, y, 5, seed + 5);
                if ((y - y0) % 6 == 5) shade -= 16;
                put(x, y, mat, shade);
            }
        }
    }
    // Vertical boards.
    void boards(int x0, int y0, int x1, int y1, MaterialId mat, int base = 120) {
        for (int y = y0; y <= y1; ++y) {
            for (int x = x0; x <= x1; ++x) {
                int shade = base + jitter(x / 3, y / 6, 18, seed + 6) + jitter(x, y, 8, seed + 7);
                if ((x - x0) % 3 == 0) shade -= 34;
                put(x, y, mat, shade);
            }
        }
    }
    // Timber framing: daub panels between posts, rails and braces.
    void timberFrame(int x0, int y0, int x1, int y1, int bay = 8) {
        fill(x0, y0, x1, y1, m.daub, [&](int x, int y) { return 132 + jitter(x / 2, y / 2, 10, seed + 8); });
        auto beam = [&](int x, int y) { put(x, y, m.timber, 96 + jitter(x, y / 3, 18, seed + 9)); };
        for (int x = x0; x <= x1; ++x) {
            beam(x, y0);
            beam(x, y1);
        }
        int bays = std::max(1, (x1 - x0) / bay);
        for (int i = 0; i <= bays; ++i) {
            int px = x0 + (x1 - x0) * i / bays;
            for (int y = y0; y <= y1; ++y) beam(px, y);
            if (i == bays) break;
            int nx = x0 + (x1 - x0) * (i + 1) / bays;
            // A diagonal brace across every other bay.
            if (i % 2 == 0 && y1 - y0 > 6) {
                for (int y = y0; y <= y1; ++y) {
                    float t = static_cast<float>(y - y0) / static_cast<float>(y1 - y0);
                    beam(px + static_cast<int>(std::lround(t * (nx - px))), y);
                }
            }
        }
    }

    // --- Openings --------------------------------------------------------------

    enum class Top { Flat, Round, Pointed };

    static bool inShape(float x, float y, int w, int h, Top top) {
        if (x < 0 || y < 0 || x >= w || y >= h) return false;
        float cx = w * 0.5f;
        if (top == Top::Round) {
            float r = w * 0.5f;
            if (y < r) return (x + 0.5f - cx) * (x + 0.5f - cx) + (r - y - 0.5f) * (r - y - 0.5f) <= r * r;
        } else if (top == Top::Pointed) {
            float spring = w * 0.87f;  // two arcs of radius w from the jambs
            if (y < spring) {
                float dy = spring - (y + 0.5f), px = x + 0.5f;
                return px * px + dy * dy <= float(w * w) && (w - px) * (w - px) + dy * dy <= float(w * w);
            }
        }
        return true;
    }
    // A window with a frame, lit or dark. Lit panes glow in the catalog and
    // in the game's lighting.
    void window(int x0, int y0, int w, int h, Top top, MaterialId frame, int frameShade, bool lit, bool mullion = true) {
        for (int y = -1; y <= h; ++y) {
            for (int x = -1; x <= w; ++x) {
                bool in = inShape(static_cast<float>(x), static_cast<float>(y), w, h, top);
                bool edge = !in && (inShape(x - 1.0f, static_cast<float>(y), w, h, top) || inShape(x + 1.0f, static_cast<float>(y), w, h, top) ||
                                    inShape(static_cast<float>(x), y - 1.0f, w, h, top) || inShape(static_cast<float>(x), y + 1.0f, w, h, top));
                if (edge) put(x0 + x, y0 + y, frame, frameShade);
                if (!in) continue;
                bool bar = mullion && ((w >= 5 && x == w / 2) || (h >= 9 && y == h * 3 / 5));
                if (bar) put(x0 + x, y0 + y, frame, frameShade);
                else if (lit) put(x0 + x, y0 + y, m.lamp, 150 - y * 40 / std::max(h, 1) + jitter(x, y, 10, seed + 10));
                else put(x0 + x, y0 + y, m.lead, 40 + y * 2);
            }
        }
    }
    bool lights(int x, int y, float chance) const { return noise2(x, y, seed + 11) < chance; }
    // A plank door, flat or arched.
    void door(int cx, int w, int h, Top top, MaterialId frame, int frameShade) {
        int x0 = cx - w / 2, y0 = ground() - h;
        for (int y = -1; y < h; ++y) {
            for (int x = -1; x <= w; ++x) {
                bool in = inShape(static_cast<float>(x), static_cast<float>(y), w, h, top);
                bool edge = !in && (inShape(x - 1.0f, static_cast<float>(y), w, h, top) || inShape(x + 1.0f, static_cast<float>(y), w, h, top) ||
                                    inShape(static_cast<float>(x), y - 1.0f, w, h, top));
                if (edge) put(x0 + x, y0 + y, frame, frameShade);
                else if (in) put(x0 + x, y0 + y, m.plank, (x % 3 == 0 ? 70 : 104) + jitter(x, y / 4, 10, seed + 12));
            }
        }
        put(x0 + w - 3, y0 + h / 2 + 1, m.iron, 170);  // handle
    }

    // --- Roofs and tops --------------------------------------------------------

    // A pitched roof seen from the side: a triangle (or a trapezoid with a
    // ridge) of tiles or slates in courses.
    void roof(int x0, int x1, int baseY, int peakY, MaterialId mat, int ridge = 0, int base = 120) {
        float mid = (x0 + x1) * 0.5f, half = (x1 - x0) * 0.5f - ridge * 0.5f;
        for (int x = x0; x <= x1; ++x) {
            float d = std::max(0.0f, std::fabs(x + 0.5f - mid) - ridge * 0.5f);
            int top = peakY + static_cast<int>(std::lround(d / std::max(half, 1.0f) * (baseY - peakY)));
            for (int y = top; y <= baseY; ++y) {
                int course = (y - peakY) / 3;
                int shade = base + jitter((x + course * 2) / 3, course, 16, seed + 13) - (y - top < 1 ? -26 : 0);
                if ((y - peakY) % 3 == 2) shade -= 30;
                if (x + 0.5f > mid) shade -= 18;  // the far slope is in shade
                put(x, y, mat, shade);
            }
        }
    }
    // A pointed spire or a cone, lit from the left.
    void spire(float cx, int baseY, float halfWidth, int height, MaterialId mat, int base = 128) {
        for (int y = baseY - height; y <= baseY; ++y) {
            float t = static_cast<float>(y - (baseY - height)) / static_cast<float>(height);
            float hw = halfWidth * t;
            for (int x = static_cast<int>(std::floor(cx - hw)); x <= static_cast<int>(std::ceil(cx + hw)); ++x) {
                float u = (x + 0.5f - cx) / std::max(hw, 0.5f);
                if (std::fabs(u) > 1.05f) continue;
                int shade = base - static_cast<int>(u * 40.0f) + ((y - baseY) % 4 == 0 ? -14 : 0) + jitter(x, y, 6, seed + 14);
                put(x, y, mat, shade);
            }
        }
    }
    // A dome on (cx, baseY), radii rx by ry, lit from the upper left, with
    // optional ribs of another material.
    void dome(float cx, int baseY, float rx, float ry, MaterialId mat, MaterialId rib = 0, int ribs = 0, int base = 128) {
        for (int y = baseY - static_cast<int>(std::ceil(ry)); y < baseY; ++y) {
            for (int x = static_cast<int>(std::floor(cx - rx)); x <= static_cast<int>(std::ceil(cx + rx)); ++x) {
                float nx = (x + 0.5f - cx) / rx, ny = (baseY - (y + 0.5f)) / ry;
                float r2 = nx * nx + ny * ny;
                if (r2 > 1.0f) continue;
                int shade = base + static_cast<int>((-nx * 0.55f + ny * 0.35f) * 70.0f) + jitter(x, y, 5, seed + 15);
                MaterialId use = mat;
                if (rib && ribs > 0) {
                    // Meridians: equally spaced in angle around the dome.
                    float across = std::sqrt(std::max(0.0f, 1.0f - ny * ny));
                    for (int k = 1; k < ribs; ++k) {
                        float xr = -std::cos(3.14159265f * k / ribs) * across;
                        if (std::fabs(nx - xr) * rx < 0.55f) use = rib;
                    }
                }
                put(x, y, use, use == rib ? shade + 20 : shade);
            }
        }
    }
    // An onion dome: swelling out from its neck, drawn in to a point.
    void onion(float cx, int baseY, float r, int height, MaterialId mat, int base = 128) {
        for (int y = baseY - height; y < baseY; ++y) {
            float t = static_cast<float>(baseY - y) / static_cast<float>(height);  // 0 at base, 1 at tip
            float profile = t < 0.45f ? 0.55f + 0.45f * std::sin(t / 0.45f * 1.5708f) : std::pow(std::max(0.0f, std::cos((t - 0.45f) / 0.55f * 1.5708f)), 1.6f);
            float hw = r * profile;
            for (int x = static_cast<int>(std::floor(cx - hw)); x <= static_cast<int>(std::ceil(cx + hw)); ++x) {
                float u = (x + 0.5f - cx) / std::max(hw, 0.5f);
                if (std::fabs(u) > 1.0f) continue;
                put(x, y, mat, base - static_cast<int>(u * 50.0f) + static_cast<int>(t * 20.0f) + jitter(x, y, 5, seed + 16));
            }
        }
    }
    // Battlements: merlons along the top of a wall.
    void battlements(int x0, int x1, int topY, MaterialId mat, int merlon = 3, int gap = 2, int height = 3, int base = 128) {
        for (int x = x0; x <= x1; ++x) {
            bool up = ((x - x0) % (merlon + gap)) < merlon;
            for (int y = topY - (up ? height : 0); y <= topY; ++y) put(x, y, mat, base + jitter(x, y, 10, seed + 17) + (y == topY - height ? 18 : 0));
        }
    }
    // A thin pole with a finial.
    void finial(int cx, int baseY, int height, MaterialId mat) {
        for (int y = baseY - height; y < baseY; ++y) put(cx, y, mat, 150);
        put(cx, baseY - height - 1, mat, 210);
    }
    // A horizontal band (string course, cornice).
    void band(int x0, int x1, int y, MaterialId mat, int shade) { fill(x0, y, x1, y, mat, [&](int x, int) { return shade + jitter(x, y, 8, seed + 18); }); }
    // A pennant flying from the top of a pole.
    void pennant(int poleX, int topY, int length, MaterialId mat) {
        for (int i = 0; i < length; ++i) {
            int halfH = std::max(0, 2 - i * 2 / std::max(length, 1));
            for (int dy = -halfH; dy <= halfH; ++dy) put(poleX + 1 + i, topY + 1 + dy + (i > length / 2 ? 1 : 0), mat, 128 + (dy == 0 ? 20 : 0));
        }
    }
};

// ===========================================================================
// Ordaran: a dark, gloomy port. Dark ashlar, slate roofs, lead spires,
// timber-framed upper floors, few lit windows.
// ===========================================================================

Blueprint harbourWarehouse(const MaterialTable& t, const Mats& m) {
    Plan p("Harbour warehouse", "Stone ground floor, timber upper floors and hoist (timber = rigid)", 64, 88, t, m, 101);
    const int g = p.ground();
    p.ashlar(0, g - 24, 63, g - 1, m.darkstone, 4, 8, 118);
    // A wide arched loading door.
    for (int y = g - 18; y < g; ++y) {
        for (int x = 20; x <= 43; ++x) {
            float dx = x + 0.5f - 32.0f, rise = y < g - 12 ? (g - 12 - y) / 6.0f : 0.0f;
            if (rise > 0 && dx * dx > 144.0f * (1.0f - rise * rise)) continue;
            p.put(x, y, m.plank, (x % 3 == 0 ? 64 : 96) + jitter(x, y / 5, 10, 1));
        }
    }
    p.band(0, 63, g - 25, m.darkstone, 160);
    p.window(6, g - 16, 6, 8, Plan::Top::Round, m.darkstone, 70, p.lights(6, 1, 0.5f));
    p.window(52, g - 16, 6, 8, Plan::Top::Round, m.darkstone, 70, p.lights(52, 1, 0.5f));
    // Two timber-framed floors, the upper one jettied out.
    p.timberFrame(1, g - 46, 62, g - 26, 10);
    p.timberFrame(-1, g - 66, 64, g - 47, 10);
    for (int floor = 0; floor < 2; ++floor) {
        int y0 = floor ? g - 63 : g - 43;
        p.boards(28, y0, 35, y0 + 13, m.plank, 108);  // loading doors, stacked
        for (int wx : {8, 46}) p.window(wx, y0 + 2, 6, 7, Plan::Top::Flat, m.timber, 80, p.lights(wx, floor + 3, 0.45f));
    }
    // A steep slate gable.
    p.roof(-3, 66, g - 67, 2, m.slate, 0, 118);
    // A hoist beam from the gable with a rope and hook.
    p.fill(30, 10, 33, 12, m.timber, 100);
    p.fill(28, 14, 35, 15, m.timber, 90);
    for (int y = 16; y < 26; ++y) p.put(31, y, m.iron, 80);
    p.put(31, 26, m.iron, 160);
    p.put(32, 27, m.iron, 160);
    return p.bp;
}

Blueprint narrowTownhouse(const MaterialTable& t, const Mats& m) {
    Plan p("Narrow townhouse", "Stone ground floor, two jettied timber floors, slate roof", 32, 90, t, m, 202);
    const int g = p.ground();
    p.ashlar(2, g - 20, 29, g - 1, m.darkstone, 4, 7, 112);
    p.door(10, 7, 15, Plan::Top::Round, m.darkstone, 70);
    p.window(17, g - 15, 8, 8, Plan::Top::Flat, m.darkstone, 70, true);
    p.timberFrame(1, g - 38, 30, g - 21, 7);
    p.timberFrame(0, g - 56, 31, g - 39, 8);
    p.window(5, g - 34, 6, 9, Plan::Top::Flat, m.timber, 80, p.lights(1, 2, 0.6f));
    p.window(20, g - 34, 6, 9, Plan::Top::Flat, m.timber, 80, p.lights(2, 2, 0.6f));
    p.window(12, g - 52, 8, 9, Plan::Top::Flat, m.timber, 80, true);
    // Steep roof with a dormer, and a chimney.
    p.roof(-2, 33, g - 57, 12, m.slate, 0, 112);
    p.ashlar(23, 4, 27, 24, m.darkstone, 3, 5, 108);
    p.fill(22, 3, 28, 4, m.darkstone, 150);
    p.fill(12, g - 70, 19, g - 62, m.timber, 90);
    p.window(13, g - 68, 6, 6, Plan::Top::Flat, m.timber, 70, p.lights(4, 4, 0.5f), false);
    p.roof(10, 21, g - 71, g - 76, m.slate, 0, 120);
    return p.bp;
}

Blueprint merchantHouse(const MaterialTable& t, const Mats& m) {
    Plan p("Merchant's house", "Three storeys of dark ashlar, stepped gable, oriel window", 54, 100, t, m, 303);
    const int g = p.ground();
    p.ashlar(0, g - 66, 53, g - 1, m.darkstone, 4, 7, 120);
    // Stepped (crow-stepped) gable.
    for (int step = 0; step < 6; ++step) {
        int inset = step * 4, y1 = g - 67 - step * 5;
        p.ashlar(inset, y1 - 4, 53 - inset, y1, m.darkstone, 4, 7, 116);
        p.band(inset, inset + 2, y1 - 5, m.darkstone, 160);
        p.band(51 - inset, 53 - inset, y1 - 5, m.darkstone, 160);
    }
    p.window(23, g - 92, 8, 7, Plan::Top::Round, m.darkstone, 70, p.lights(5, 5, 0.4f));
    for (int floor = 0; floor < 3; ++floor) {
        int y = g - 20 - floor * 20;
        p.band(0, 53, y - 4, m.darkstone, 156);
        for (int wx : {5, 41}) p.window(wx, y - 14 + 4, 7, 12, Plan::Top::Pointed, m.darkstone, 72, p.lights(wx, floor, 0.55f));
    }
    // An oriel: a timber bay window hung from the first floor.
    p.fill(19, g - 46, 34, g - 26, m.timber, 92);
    p.window(21, g - 44, 12, 12, Plan::Top::Flat, m.timber, 80, true);
    p.fill(18, g - 47, 35, g - 47, m.lead, 120);
    for (int i = 0; i < 4; ++i) p.fill(20 + i, g - 25 + i, 33 - i, g - 25 + i, m.timber, 84 - i * 6);
    p.door(27, 9, 16, Plan::Top::Pointed, m.darkstone, 70);
    p.fill(26, g - 12, 28, g - 12, m.iron, 150);
    return p.bp;
}

Blueprint chapel(const MaterialTable& t, const Mats& m) {
    Plan p("Chapel", "Nave with lancet windows and buttresses, bell tower with a lead spire", 60, 160, t, m, 404);
    const int g = p.ground();
    // Tower on the left.
    p.ashlar(2, g - 74, 19, g - 1, m.darkstone, 4, 6, 116);
    p.battlements(1, 20, g - 75, m.darkstone, 2, 2, 3, 124);
    p.window(7, g - 68, 7, 11, Plan::Top::Pointed, m.darkstone, 64, false);   // belfry
    p.fill(10, g - 62, 11, g - 59, m.gold, 140);                              // the bell
    p.window(8, g - 44, 5, 12, Plan::Top::Pointed, m.darkstone, 70, true);
    p.door(10, 8, 16, Plan::Top::Pointed, m.darkstone, 60);
    p.spire(10.5f, g - 76, 8.5f, 70, m.lead, 120);
    p.finial(10, g - 146, 6, m.iron);
    p.fill(8, g - 150, 12, g - 150, m.iron, 150);
    // Nave.
    p.ashlar(20, g - 44, 57, g - 1, m.darkstone, 4, 7, 110);
    p.roof(18, 59, g - 45, g - 66, m.lead, 4, 100);
    for (int bx : {27, 38, 49}) {
        p.window(bx - 3, g - 38, 6, 24, Plan::Top::Pointed, m.darkstone, 66, true);
        p.fill(bx - 3, g - 17, bx + 3, g - 17, m.lead, 70);  // tracery bar
    }
    for (int bx : {21, 32, 43, 55}) {
        // Buttresses stepping out toward the ground.
        p.ashlar(bx, g - 30, bx + 2, g - 1, m.darkstone, 4, 3, 132);
        p.fill(bx - 1, g - 12, bx + 3, g - 1, m.darkstone, [&](int x, int y) { return 120 + jitter(x, y, 10, 3); });
    }
    return p.bp;
}

Blueprint domedExchange(const MaterialTable& t, const Mats& m) {
    Plan p("Domed exchange", "Merchants' hall with a columned front and a lead dome", 96, 112, t, m, 505);
    const int g = p.ground();
    p.ashlar(0, g - 40, 95, g - 1, m.darkstone, 4, 8, 122);
    p.band(-1, 96, g - 41, m.darkstone, 170);
    p.band(-1, 96, g - 42, m.darkstone, 140);
    // Portico: columns under a pediment.
    p.fill(22, g - 36, 73, g - 1, m.darkstone, [&](int x, int y) { return 70 + jitter(x, y, 6, 7); });  // shadowed porch
    for (int cx = 24; cx <= 70; cx += 9) {
        p.fill(cx, g - 34, cx + 2, g - 2, m.stone, [&](int x, int y) { return (x == cx ? 170 : 130) + jitter(x, y, 6, 8); });
        p.fill(cx - 1, g - 35, cx + 3, g - 35, m.stone, 160);
        p.fill(cx - 1, g - 1, cx + 3, g - 1, m.stone, 150);
    }
    p.door(48, 10, 20, Plan::Top::Round, m.darkstone, 60);
    for (int y = 0; y < 12; ++y) p.fill(20 + y * 2, g - 42 - y, 75 - y * 2, g - 42 - y, m.stone, 140 + (y == 11 ? 30 : 0));
    for (int wx : {5, 84}) p.window(wx, g - 32, 7, 14, Plan::Top::Round, m.darkstone, 70, p.lights(wx, 6, 0.6f));
    // Drum with windows, then the dome and a lantern.
    p.ashlar(30, g - 66, 65, g - 55, m.darkstone, 3, 6, 128);
    for (int wx = 33; wx <= 60; wx += 6) p.window(wx, g - 64, 3, 6, Plan::Top::Round, m.darkstone, 70, true, false);
    p.band(28, 67, g - 67, m.darkstone, 160);
    p.dome(48.0f, g - 67, 20.0f, 22.0f, m.lead, m.lead, 6, 120);
    p.fill(45, g - 95, 50, g - 89, m.darkstone, 130);
    p.window(46, g - 94, 4, 4, Plan::Top::Round, m.darkstone, 70, true, false);
    p.dome(47.5f, g - 95, 4.5f, 5.0f, m.lead, 0, 0, 130);
    p.finial(47, g - 100, 8, m.iron);
    return p.bp;
}

Blueprint lighthouse(const MaterialTable& t, const Mats& m) {
    Plan p("Harbour light", "Tapering stone tower with a lantern room and iron gallery", 34, 168, t, m, 606);
    const int g = p.ground();
    for (int y = 30; y < g; ++y) {
        float hw = 8.0f + 6.0f * static_cast<float>(y - 30) / static_cast<float>(g - 30);
        int band = ((y - 30) / 22) % 2;
        for (int x = static_cast<int>(17 - hw); x <= static_cast<int>(16 + hw); ++x) {
            float u = (x + 0.5f - 17.0f) / hw;
            int shade = (band ? 150 : 110) - static_cast<int>(u * 40.0f) + ((y % 4) == 3 ? -20 : 0) + jitter(x, y, 6, 9);
            p.put(x, y, band ? m.stone : m.darkstone, shade);
        }
    }
    for (int i = 0; i < 4; ++i) p.window(15, 52 + i * 26, 4, 7, Plan::Top::Round, m.darkstone, 60, p.lights(i, 7, 0.5f), false);
    p.door(17, 7, 13, Plan::Top::Round, m.darkstone, 60);
    // Gallery and lantern room.
    p.fill(5, 29, 28, 30, m.darkstone, 150);
    for (int x = 5; x <= 28; x += 2) p.fill(x, 24, x, 28, m.iron, 110);
    p.fill(5, 23, 28, 23, m.iron, 130);
    p.fill(10, 12, 23, 28, m.lamp, [](int, int y) { return 200 - (y - 12) * 3; });
    for (int x : {10, 14, 19, 23}) p.fill(x, 12, x, 28, m.iron, 90);
    p.roof(8, 25, 11, 1, m.lead, 0, 110);
    p.finial(16, 1, 1, m.iron);
    return p.bp;
}

Blueprint pierAndCrane(const MaterialTable& t, const Mats& m) {
    Plan p("Pier and crane", "All timber: decking on piles over the water, and a treadwheel crane", 120, 82, t, m, 707);
    const int g = p.ground();
    // Water under the pier (for the picture; the sea provides it in the world).
    p.fill(0, g - 12, 119, g - 1, m.water, 128);
    // Piles and deck.
    for (int x = 4; x < 120; x += 14) p.fill(x, g - 24, x + 2, g - 1, m.timber, [&](int px, int y) { return (px == x ? 120 : 84) + jitter(px, y / 3, 10, 10); });
    p.fill(0, g - 26, 119, g - 23, m.plank, [&](int x, int y) { return (y == g - 26 ? 140 : 100) + (x % 5 == 0 ? -30 : 0); });
    for (int x = 4; x < 110; x += 14) {
        for (int i = 0; i < 12; ++i) p.put(x + 2 + i, g - 22 + i / 2 + (i > 6 ? 0 : 0), m.timber, 80);  // cross bracing
    }
    // Treadwheel crane: a frame, a big wheel and a jib reaching out over the water.
    const int cx = 34, base = g - 27;
    p.fill(cx - 12, base - 2, cx + 12, base, m.timber, 100);
    for (int x : {cx - 10, cx + 9}) p.fill(x, base - 30, x + 1, base - 3, m.timber, 104);
    for (int a = 0; a < 360; a += 2) {
        float r = 12.0f, rad = a * 3.14159265f / 180.0f;
        int x = static_cast<int>(std::lround(cx + std::cos(rad) * r)), y = static_cast<int>(std::lround(base - 15 + std::sin(rad) * r));
        p.put(x, y, m.timber, 110);
        p.put(x + 1, y, m.timber, 90);
    }
    for (int a = 0; a < 180; a += 30) {
        float rad = a * 3.14159265f / 180.0f;
        for (int i = -11; i <= 11; ++i) p.put(cx + static_cast<int>(std::lround(std::cos(rad) * i)), base - 15 + static_cast<int>(std::lround(std::sin(rad) * i)), m.timber, 90);
    }
    // Jib.
    for (int i = 0; i <= 50; ++i) {
        int x = cx + i, y = base - 30 - i / 3;
        p.put(x, y, m.timber, 116);
        p.put(x, y + 1, m.timber, 86);
    }
    for (int i = 0; i <= 40; ++i) p.put(cx + 1 + i, base - 3 - static_cast<int>(i * 0.6f), m.timber, 90);  // brace
    for (int y = base - 46; y < base - 8; ++y) p.put(cx + 50, y, m.iron, 70);  // rope
    p.fill(cx + 48, base - 8, cx + 52, base - 4, m.plank, 110);                // a crate on the hook
    // Mooring posts.
    for (int x : {80, 112}) p.fill(x, g - 30, x + 2, g - 27, m.timber, 100);
    return p.bp;
}

Blueprint castleOrdaran(const MaterialTable& t, const Mats& m) {
    Plan p("Castle Ordaran", "The gothic keep on the hill: a cluster of towers and slender lead spires", 210, 280, t, m, 808);
    const int g = p.ground();
    // Curtain wall with a gate.
    p.ashlar(0, g - 46, 209, g - 1, m.darkstone, 4, 8, 108);
    p.battlements(0, 209, g - 47, m.darkstone, 3, 3, 4, 118);
    for (int y = g - 30; y < g; ++y) {
        for (int x = 92; x <= 117; ++x) {
            if (!Plan::inShape(static_cast<float>(x - 92), static_cast<float>(y - (g - 30)), 26, 30, Plan::Top::Pointed)) continue;
            p.put(x, y, (x - 92) % 4 == 1 ? m.iron : m.darkstone, (x - 92) % 4 == 1 ? 90 : 30);  // dark gateway with a portcullis
        }
    }
    // Towers: x, width, height of body, spire height.
    struct Tower {
        int x, w, top, spire;
    };
    const Tower towers[] = {{6, 22, 120, 40}, {40, 26, 170, 56}, {84, 42, 210, 62}, {134, 28, 185, 58}, {176, 26, 135, 44}};
    for (const Tower& tw : towers) {
        int y0 = g - tw.top;
        p.ashlar(tw.x, y0, tw.x + tw.w - 1, g - 47, m.darkstone, 4, 6, 104 + (tw.w % 3) * 8);
        p.band(tw.x - 1, tw.x + tw.w, y0 + 6, m.darkstone, 150);
        // Corner turrets on the big ones.
        if (tw.w >= 26) {
            for (int side : {0, 1}) {
                int tx = side ? tw.x + tw.w - 5 : tw.x - 1;
                p.ashlar(tx, y0 - 14, tx + 5, y0 + 10, m.darkstone, 3, 3, 118);
                p.spire(tx + 3.0f, y0 - 14, 4.0f, 22, m.lead, 118);
            }
        }
        p.spire(tw.x + tw.w * 0.5f, y0, tw.w * 0.5f + 2.0f, tw.spire, m.lead, 112);
        p.finial(tw.x + tw.w / 2, y0 - tw.spire, 6, m.iron);
        for (int fy = y0 + 14; fy < g - 56; fy += 22) {
            p.window(tw.x + tw.w / 2 - 2, fy, 4, 10, Plan::Top::Pointed, m.darkstone, 60, p.lights(tw.x, fy, 0.35f));
        }
    }
    // A great lit window in the keep.
    p.window(97, g - 140, 16, 34, Plan::Top::Pointed, m.darkstone, 56, true);
    p.fill(104, g - 140, 105, g - 107, m.lead, 60);
    p.pennant(105, g - 272, 12, m.red);
    return p.bp;
}

// ===========================================================================
// Levencord: a white stronghold on the cliffs. Limestone and marble, domes
// in white, gold, copper green and deep blue, many lit arched windows.
// ===========================================================================

Blueprint terraceHouse(const MaterialTable& t, const Mats& m) {
    Plan p("Terrace house", "White limestone, flat roof with a parapet, balcony, arched windows", 42, 52, t, m, 1101);
    const int g = p.ground();
    p.dressed(1, g - 40, 40, g - 1, m.limestone, 140);
    p.band(0, 41, g - 41, m.limestone, 176);
    for (int x = 0; x <= 41; x += 4) p.fill(x, g - 45, x + 1, g - 42, m.limestone, 160);  // parapet
    p.fill(0, g - 42, 41, g - 42, m.limestone, 168);
    p.door(10, 7, 15, Plan::Top::Pointed, m.marble, 110);
    p.window(22, g - 15, 6, 10, Plan::Top::Round, m.marble, 110, p.lights(1, 1, 0.8f));
    p.window(32, g - 15, 6, 10, Plan::Top::Round, m.marble, 110, p.lights(2, 1, 0.8f));
    p.window(7, g - 35, 6, 11, Plan::Top::Round, m.marble, 110, true);
    p.window(28, g - 35, 6, 11, Plan::Top::Round, m.marble, 110, p.lights(3, 1, 0.8f));
    // Balcony with balusters, and an awning.
    p.fill(24, g - 23, 40, g - 22, m.marble, 150);
    for (int x = 24; x <= 40; x += 2) p.fill(x, g - 27, x, g - 24, m.marble, 170);
    p.fill(24, g - 28, 40, g - 28, m.marble, 160);
    for (int i = 0; i < 4; ++i) p.fill(26 - i, g - 40 + i, 38 + i, g - 40 + i, (i % 2) ? m.cream : m.blue, 120 + i * 6);
    return p.bp;
}

Blueprint domedHouse(const MaterialTable& t, const Mats& m) {
    Plan p("Domed house", "Limestone with a white dome banded in gold", 46, 74, t, m, 1202);
    const int g = p.ground();
    p.dressed(2, g - 42, 43, g - 1, m.limestone, 136);
    p.band(1, 44, g - 43, m.marble, 176);
    p.band(1, 44, g - 21, m.marble, 160);
    p.door(23, 8, 16, Plan::Top::Round, m.marble, 110);
    for (int wx : {6, 34}) {
        p.window(wx, g - 16, 6, 11, Plan::Top::Round, m.marble, 110, p.lights(wx, 2, 0.8f));
        p.window(wx, g - 38, 6, 12, Plan::Top::Round, m.marble, 110, p.lights(wx, 3, 0.8f));
    }
    p.window(19, g - 39, 9, 14, Plan::Top::Round, m.marble, 110, true);
    // Drum and dome.
    p.dressed(10, g - 50, 35, g - 44, m.marble, 150);
    p.dome(23.0f, g - 50, 15.0f, 17.0f, m.marble, 0, 0, 150);
    p.band(8, 37, g - 50, m.gold, 140);
    p.fill(22, g - 70, 24, g - 67, m.gold, 160);
    p.finial(23, g - 70, 2, m.gold);
    return p.bp;
}

Blueprint minaret(const MaterialTable& t, const Mats& m) {
    Plan p("Minaret", "Slender marble tower with gold rings, a balcony and a pointed cap", 22, 186, t, m, 1303);
    const int g = p.ground();
    p.dressed(3, g - 24, 18, g - 1, m.limestone, 136);      // square base
    p.band(2, 19, g - 25, m.marble, 176);
    p.door(11, 6, 12, Plan::Top::Pointed, m.marble, 110);
    // Shaft, stepping in.
    p.fill(5, g - 120, 16, g - 26, m.marble, [](int x, int y) { return 160 - (x - 5) * 6 + jitter(x, y, 5, 1); });
    for (int y : {g - 50, g - 80, g - 110}) p.band(4, 17, y, m.gold, 150);
    for (int y = g - 105; y < g - 30; y += 25) p.window(9, y, 3, 7, Plan::Top::Round, m.marble, 110, p.lights(1, y, 0.7f), false);
    // Balcony on corbels with a railing.
    for (int i = 0; i < 4; ++i) p.fill(5 - i, g - 121 - i, 16 + i, g - 121 - i, m.marble, 170 - i * 8);
    p.fill(1, g - 126, 20, g - 125, m.marble, 176);
    for (int x = 1; x <= 20; x += 2) p.fill(x, g - 131, x, g - 127, m.marble, 168);
    p.fill(1, g - 132, 20, g - 132, m.gold, 150);
    // Upper shaft, a little dome, then the needle.
    p.fill(7, g - 150, 14, g - 133, m.marble, [](int x, int y) { return 166 - (x - 7) * 7 + jitter(x, y, 5, 2); });
    p.window(9, g - 146, 4, 8, Plan::Top::Round, m.marble, 110, true, false);
    p.band(6, 15, g - 151, m.gold, 150);
    p.onion(10.5f, g - 151, 6.0f, 18, m.marble, 160);
    p.spire(10.5f, g - 166, 2.0f, 12, m.gold, 150);
    p.finial(10, g - 178, 5, m.gold);
    return p.bp;
}

Blueprint grandTemple(const MaterialTable& t, const Mats& m) {
    Plan p("Temple of the Dome", "White temple under a great blue dome ribbed in gold, with a tall lit window", 124, 150, t, m, 1404);
    const int g = p.ground();
    p.dressed(4, g - 70, 119, g - 1, m.limestone, 138);
    p.band(2, 121, g - 71, m.marble, 180);
    p.band(2, 121, g - 72, m.gold, 140);
    // The great window, tall and round-headed with gold tracery.
    p.window(44, g - 66, 36, 58, Plan::Top::Round, m.marble, 116, true, false);
    for (int x = 52; x <= 72; x += 10) p.fill(x, g - 52, x, g - 8, m.gold, 130);
    for (int y = g - 40; y <= g - 20; y += 20) p.fill(44, y, 79, y, m.gold, 130);
    for (int i = 0; i < 12; ++i) {
        float a = 3.14159265f * (i + 0.5f) / 12.0f;
        for (int r = 4; r < 17; ++r) p.put(62 + static_cast<int>(std::lround(-std::cos(a) * r)), g - 49 - static_cast<int>(std::lround(std::sin(a) * r)), m.gold, 130);
    }
    // Side wings with arched windows and doors.
    for (int wx : {10, 26, 90, 106}) p.window(wx, g - 44, 8, 18, Plan::Top::Round, m.marble, 110, p.lights(wx, 4, 0.85f));
    p.door(20, 9, 16, Plan::Top::Round, m.marble, 110);
    p.door(104, 9, 16, Plan::Top::Round, m.marble, 110);
    // Half domes over the wings and the great dome over the middle.
    p.dome(22.0f, g - 72, 16.0f, 12.0f, m.marble, 0, 0, 150);
    p.dome(102.0f, g - 72, 16.0f, 12.0f, m.marble, 0, 0, 150);
    p.dressed(36, g - 82, 87, g - 73, m.limestone, 146);
    for (int wx = 40; wx <= 80; wx += 8) p.window(wx, g - 81, 4, 7, Plan::Top::Round, m.marble, 110, true, false);
    p.band(34, 89, g - 83, m.gold, 150);
    p.dome(61.5f, g - 83, 30.0f, 40.0f, m.bluetile, m.gold, 8, 116);
    p.fill(58, g - 128, 65, g - 123, m.marble, 160);
    p.onion(61.5f, g - 128, 5.0f, 12, m.gold, 150);
    p.finial(61, g - 140, 6, m.gold);
    // Corner turrets.
    for (int tx : {0, 117}) {
        p.dressed(tx, g - 96, tx + 6, g - 1, m.marble, 150);
        p.onion(tx + 3.5f, g - 96, 4.5f, 14, m.verdigris, 128);
        p.finial(tx + 3, g - 110, 4, m.gold);
    }
    return p.bp;
}

Blueprint palace(const MaterialTable& t, const Mats& m) {
    Plan p("Palace of Levencord", "The citadel: tiers of white stone, domes of white, gold and copper, many towers", 214, 290, t, m, 1505);
    const int g = p.ground();
    // Three tiers stepping back and up.
    struct Tier {
        int x0, x1, top;
    };
    const Tier tiers[] = {{0, 213, 70}, {22, 191, 132}, {52, 161, 186}};
    for (const Tier& tr : tiers) {
        int y0 = g - tr.top;
        p.dressed(tr.x0, y0, tr.x1, g - 1, m.limestone, 136 + (tr.top / 70) * 4);
        p.band(tr.x0 - 1, tr.x1 + 1, y0, m.marble, 182);
        p.band(tr.x0 - 1, tr.x1 + 1, y0 + 1, m.gold, 140);
        for (int x = tr.x0; x <= tr.x1; x += 4) p.fill(x, y0 - 3, x + 1, y0 - 1, m.marble, 170);
        for (int wx = tr.x0 + 6; wx + 6 < tr.x1; wx += 12) {
            for (int wy = y0 + 8; wy < (&tr == &tiers[0] ? g - 18 : y0 + 50); wy += 22) {
                p.window(wx, wy, 6, 12, Plan::Top::Round, m.marble, 110, p.lights(wx, wy, 0.75f));
            }
        }
    }
    p.door(107, 16, 26, Plan::Top::Pointed, m.marble, 110);
    p.fill(99, g - 28, 115, g - 28, m.gold, 150);
    // Towers rising out of the tiers.
    struct Tower {
        int x, w, top;
        MaterialId cap;
    };
    const Tower towers[] = {{6, 14, 130, 0}, {194, 14, 130, 0}, {30, 16, 200, 1}, {168, 16, 200, 1}, {84, 12, 236, 2}, {118, 12, 236, 2}};
    for (const Tower& tw : towers) {
        int y0 = g - tw.top;
        p.dressed(tw.x, y0, tw.x + tw.w - 1, g - 60, m.marble, 152);
        p.band(tw.x - 1, tw.x + tw.w, y0 + 4, m.gold, 150);
        for (int wy = y0 + 10; wy < g - 80; wy += 20) p.window(tw.x + tw.w / 2 - 2, wy, 4, 9, Plan::Top::Round, m.marble, 110, p.lights(tw.x, wy, 0.7f), false);
        float cx = tw.x + tw.w * 0.5f;
        if (tw.cap == 0) p.onion(cx, y0, tw.w * 0.6f, 20, m.verdigris, 128);
        else if (tw.cap == 1) p.dome(cx, y0, tw.w * 0.55f, tw.w * 0.75f, m.marble, m.gold, 4, 150);
        else p.spire(cx, y0, tw.w * 0.5f, 34, m.marble, 160);
        p.finial(static_cast<int>(cx), y0 - (tw.cap == 2 ? 34 : 20), 5, m.gold);
    }
    // The great golden dome in the middle.
    p.dressed(80, g - 206, 133, g - 187, m.marble, 156);
    for (int wx = 84; wx <= 126; wx += 7) p.window(wx, g - 203, 3, 9, Plan::Top::Round, m.marble, 110, true, false);
    p.band(78, 135, g - 207, m.gold, 160);
    p.dome(106.5f, g - 207, 27.0f, 34.0f, m.gold, m.gold, 6, 132);
    p.onion(106.5f, g - 241, 5.0f, 14, m.gold, 160);
    p.finial(106, g - 255, 8, m.gold);
    p.pennant(106, g - 264, 14, m.blue);
    return p.bp;
}

Blueprint gatehouse(const MaterialTable& t, const Mats& m) {
    Plan p("Gatehouse", "Twin round towers with copper roofs around a pointed gate", 100, 108, t, m, 1606);
    const int g = p.ground();
    p.dressed(20, g - 56, 79, g - 1, m.limestone, 134);
    p.battlements(20, 79, g - 57, m.limestone, 3, 2, 4, 150);
    // The gate: a pointed arch with an iron portcullis half raised.
    for (int y = g - 40; y < g; ++y) {
        for (int x = 36; x <= 63; ++x) {
            if (!Plan::inShape(static_cast<float>(x - 36), static_cast<float>(y - (g - 40)), 28, 40, Plan::Top::Pointed)) continue;
            bool grid = y < g - 16 && ((x - 36) % 4 == 1 || (y - g) % 4 == 0);
            p.put(x, y, grid ? m.iron : m.lead, grid ? 100 : 30);
        }
    }
    p.window(46, g - 54, 8, 9, Plan::Top::Round, m.marble, 110, true);
    for (int tx : {2, 74}) {
        // Round towers: shaded as cylinders.
        for (int y = g - 82; y < g; ++y) {
            for (int x = tx; x < tx + 24; ++x) {
                float u = (x + 0.5f - (tx + 12.0f)) / 12.0f;
                p.put(x, y, m.limestone, 150 - static_cast<int>(u * 46.0f) + ((y - g) % 6 == 0 ? -14 : 0) + jitter(x, y, 5, 2));
            }
        }
        p.band(tx - 1, tx + 24, g - 83, m.marble, 180);
        for (int wy : {g - 70, g - 44}) p.window(tx + 10, wy, 4, 10, Plan::Top::Round, m.marble, 110, p.lights(tx, wy, 0.8f), false);
        p.spire(tx + 12.0f, g - 84, 14.0f, 22, m.verdigris, 128);
        p.finial(tx + 12, g - 106, 2, m.gold);
    }
    return p.bp;
}

Blueprint aqueduct(const MaterialTable& t, const Mats& m) {
    Plan p("Cliffside arches", "A run of tall limestone arches carrying a water channel", 144, 78, t, m, 1707);
    const int g = p.ground();
    p.dressed(0, 0, 143, g - 1, m.limestone, 136);
    // Cut the arches out.
    for (int a = 0; a < 5; ++a) {
        int x0 = 6 + a * 28;
        for (int y = 14; y < g; ++y) {
            for (int x = x0; x < x0 + 20; ++x) {
                if (Plan::inShape(static_cast<float>(x - x0), static_cast<float>(y - 14), 20, g - 14, Plan::Top::Round)) p.clear(x, y);
            }
        }
        // Voussoirs round the arch.
        for (int i = 0; i <= 16; ++i) {
            float ang = 3.14159265f * i / 16.0f;
            int x = x0 + 10 + static_cast<int>(std::lround(-std::cos(ang) * 11.0f)), y = 24 - static_cast<int>(std::lround(std::sin(ang) * 11.0f));
            p.put(x, y, m.marble, i % 2 ? 176 : 150);
        }
    }
    p.band(0, 143, 4, m.marble, 176);
    p.band(0, 143, 10, m.marble, 160);
    p.fill(0, 5, 143, 7, m.water, 128);  // the channel
    return p.bp;
}

Blueprint watchtower(const MaterialTable& t, const Mats& m) {
    Plan p("Watchtower", "Square limestone tower with an open lookout and a copper dome", 30, 128, t, m, 1808);
    const int g = p.ground();
    p.dressed(3, g - 96, 26, g - 1, m.limestone, 138);
    for (int y = g - 90; y < g - 10; y += 26) p.window(12, y, 5, 10, Plan::Top::Round, m.marble, 110, p.lights(1, y, 0.7f));
    p.door(15, 7, 13, Plan::Top::Round, m.marble, 110);
    // Open lookout: four columns under the cap.
    p.fill(1, g - 98, 28, g - 97, m.marble, 176);
    for (int x : {2, 9, 19, 26}) p.fill(x, g - 112, x + 1, g - 99, m.marble, 170);
    p.fill(1, g - 114, 28, g - 113, m.marble, 176);
    p.band(1, 28, g - 115, m.gold, 150);
    p.dome(14.5f, g - 115, 12.0f, 9.0f, m.verdigris, 0, 0, 128);
    p.finial(14, g - 124, 3, m.gold);
    return p.bp;
}

}  // namespace

std::vector<Blueprint> ordaranBuildings(const MaterialTable& t) {
    Mats m = lookup(t);
    return {harbourWarehouse(t, m), narrowTownhouse(t, m), merchantHouse(t, m), chapel(t, m),
            domedExchange(t, m),    lighthouse(t, m),      pierAndCrane(t, m),  castleOrdaran(t, m)};
}

std::vector<Blueprint> levencordBuildings(const MaterialTable& t) {
    Mats m = lookup(t);
    return {terraceHouse(t, m), domedHouse(t, m), minaret(t, m), grandTemple(t, m),
            palace(t, m),       gatehouse(t, m),  aqueduct(t, m), watchtower(t, m)};
}

}  // namespace game
