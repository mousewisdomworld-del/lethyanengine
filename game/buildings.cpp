#include "game/buildings.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <utility>

#include "game/canvas.h"

namespace game {

using namespace lethyan;

namespace {

// Sizes every building shares, so the rider fits: he is 5 cells wide and
// 20 tall and steps up 4 cells at a time.
constexpr int kWall = 3;     // side walls; doorways go through them
constexpr int kDoorH = 22;   // doorway height
constexpr int kStorey = 30;  // floor to floor
constexpr int kSlab = 3;     // floor thickness

// Stairs climb 3 cells every 2 across, so a storey takes a flight 20 wide.
// Flights in one building switch back: one rises to the right from 4 cells
// inside the room, the next rises to the left from at least 23 further on
// (so the two do not get in each other's way), and a room needs to be at
// least 32 wide inside to hold both.
constexpr int kFlight = 2 * kStorey / 3;

using Span = std::pair<int, int>;  // first and last column
constexpr Span kNoGap{1, 0};

struct Mats {
    // Shared.
    MaterialId door, timber, plank, iron, gold, stone, lamp, ember, hearth, grass, water;
    MaterialId wallPlank, backIron, backCloth, backClay, backGlass, backGreen, backTufa;
    MaterialId redCloth, blueCloth, creamCloth, stairsStone, stairsWood, stairsDark;
    // Ordaran.
    MaterialId darkstone, slate, lead, daub, backStone, backDaub;
    // Levencord.
    MaterialId whitewash, tufa, terracotta, backLime;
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
    Mats m{};
    m.door = need(t, "door");
    m.timber = need(t, "timber");
    m.plank = need(t, "plank");
    m.iron = need(t, "iron");
    m.gold = need(t, "gold");
    m.stone = need(t, "stone");
    m.lamp = need(t, "lamplight");
    m.ember = need(t, "ember");
    m.hearth = need(t, "hearthstone");
    m.grass = need(t, "grass");
    m.water = need(t, "water");
    m.wallPlank = need(t, "wall_plank");
    m.backIron = need(t, "back_iron");
    m.backCloth = need(t, "back_cloth");
    m.backClay = need(t, "back_clay");
    m.backGlass = need(t, "back_glass");
    m.backGreen = need(t, "back_green");
    m.backTufa = need(t, "back_tufa");
    m.redCloth = need(t, "cloth_red");
    m.blueCloth = need(t, "cloth_blue");
    m.creamCloth = need(t, "cloth_cream");
    m.stairsDark = need(t, "stairs_stone");
    m.stairsWood = need(t, "stairs_wood");
    m.stairsDark = need(t, "stairs_dark");
    m.darkstone = need(t, "darkstone");
    m.slate = need(t, "slate");
    m.lead = need(t, "lead");
    m.daub = need(t, "daub");
    m.backStone = need(t, "back_stone");
    m.backDaub = need(t, "back_daub");
    m.whitewash = need(t, "whitewash");
    m.tufa = need(t, "tufa");
    m.terracotta = need(t, "terracotta");
    m.backLime = need(t, "back_lime");
    return m;
}

int jitter(int x, int y, int spread, uint32_t seed) {
    return static_cast<int>((noise2(x, y, seed) - 0.5f) * 2.0f * static_cast<float>(spread));
}

// A building being drawn, in cross-section. y = 0 is the top row; the
// ground is under row h-1.
struct Plan {
    Blueprint bp;
    const MaterialTable& mats;
    const Mats& m;
    uint32_t seed;
    uint8_t part = 0;  // body number for what is drawn now (0: fixed, or loose wood)

    Plan(const char* name, const char* note, int w, int h, const MaterialTable& t, const Mats& ids, uint32_t s)
        : mats(t), m(ids), seed(s) {
        bp.name = name;
        bp.note = note;
        bp.w = w;
        bp.h = h;
        bp.cells.assign(size_t(w) * h, Cell{});
        bp.part.assign(size_t(w) * h, 0);
    }
    int g() const { return bp.h; }  // ground: the first row below the building

    // --- Cells -----------------------------------------------------------------

    void put(int x, int y, MaterialId mat, int shade) {
        if (x < 0 || y < 0 || x >= bp.w || y >= bp.h) return;
        Cell& c = bp.cells[size_t(y) * bp.w + x];
        c = Cell{};
        c.material = mat;
        c.temp = mats[mat].initTemp;
        c.shade = static_cast<uint8_t>(std::clamp(shade, 0, 255));
        bp.part[size_t(y) * bp.w + x] = part;
    }
    void clear(int x, int y) {
        if (x < 0 || y < 0 || x >= bp.w || y >= bp.h) return;
        bp.cells[size_t(y) * bp.w + x] = Cell{};
        bp.part[size_t(y) * bp.w + x] = 0;
    }
    void clearRect(int x0, int y0, int x1, int y1) {
        for (int y = y0; y <= y1; ++y) {
            for (int x = x0; x <= x1; ++x) clear(x, y);
        }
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
        fill(x0, y0, x1, y1, mat, [&](int x, int y) { return shade + jitter(x, y, 5, seed + 1); });
    }

    // --- Wall surfaces ---------------------------------------------------------

    // Coursed stone: blocks with dark joints.
    void ashlar(int x0, int y0, int x1, int y1, MaterialId mat, int base = 120, int course = 4, int block = 7) {
        for (int y = y0; y <= y1; ++y) {
            int row = (y - y0) / course, ly = (y - y0) % course;
            for (int x = x0; x <= x1; ++x) {
                int shifted = x - x0 + (row % 2 ? block / 2 : 0) + 64;
                int bx = shifted / block, lx = shifted % block;
                int shade = base + jitter(bx, row, 20, seed + 2) + jitter(x, y, 6, seed + 3);
                if (ly == course - 1 || lx == 0) shade = base - 46 + jitter(x, y, 5, seed + 4);
                else if (ly == 0) shade += 12;
                put(x, y, mat, shade);
            }
        }
    }
    // Lime-washed rubble wall (Levencord): white with the soft unevenness of
    // many coats of lime, greyer toward the foot where the rain splashes.
    void lime(int x0, int y0, int x1, int y1, MaterialId mat, int base = 140) {
        for (int y = y0; y <= y1; ++y) {
            for (int x = x0; x <= x1; ++x) {
                int shade = base + jitter(x / 4, y / 3, 7, seed + 5) + jitter(x, y, 3, seed + 6);
                if (noise2(x / 2, y / 2, seed + 7) < 0.05f) shade -= 10;  // chipped spots
                int fromFoot = y1 - y;
                if (fromFoot < 4 && y1 >= g() - 1) shade -= (4 - fromFoot) * 5;
                put(x, y, mat, shade);
            }
        }
    }
    // Corner stones up the edge of a lime-washed wall.
    void quoins(int x0, int x1, int y0, int y1, MaterialId mat) {
        for (int y = y1, row = 0; y >= y0; y -= 4, ++row) {
            int w = (x1 - x0 + 1) - (row % 2 ? 0 : 1);
            for (int yy = std::max(y0, y - 3); yy <= y; ++yy) {
                for (int x = x0; x < x0 + w; ++x) put(x, yy, mat, (yy == y - 3 ? 150 : 128) + jitter(x, yy, 8, seed + 8));
            }
        }
    }

    // --- Rooms -------------------------------------------------------------------

    // The far wall of a room from x0 to x1 and y0 down to y1 (the last row
    // above the floor). It is behind the rider: he walks in front of it.
    enum class Back { Lime, Ashlar, Timber };
    void room(int x0, int y0, int x1, int y1, Back style) {
        if (style == Back::Lime) {
            for (int y = y0; y <= y1; ++y) {
                for (int x = x0; x <= x1; ++x) {
                    int shade = 132 + jitter(x / 5, y / 4, 8, seed + 9) + jitter(x, y, 3, seed + 10);
                    shade -= std::max(0, 6 - (y - y0)) * 4;                      // shadow under the ceiling
                    if (y1 - y < 3) shade = 104 + jitter(x, y, 4, seed + 11);  // a painted band at the foot
                    put(x, y, m.backLime, shade);
                }
            }
        } else if (style == Back::Ashlar) {
            ashlar(x0, y0, x1, y1, m.backStone, 128, 4, 8);
            for (int y = y0; y < std::min(y1, y0 + 5); ++y) {
                for (int x = x0; x <= x1; ++x) put(x, y, m.backStone, 70 + (y - y0) * 8);
            }
        } else {
            // Daub panels between posts and rails, with a brace in every other bay.
            fill(x0, y0, x1, y1, m.backDaub, [&](int x, int y) { return 132 + jitter(x / 3, y / 3, 9, seed + 12); });
            auto beam = [&](int x, int y) { put(x, y, m.wallPlank, 112 + jitter(x, y / 3, 12, seed + 13)); };
            const int rail = (y0 + y1) / 2;
            for (int x = x0; x <= x1; ++x) {
                beam(x, y0);
                beam(x, rail);
            }
            int bays = std::max(1, (x1 - x0) / 9);
            for (int i = 0; i <= bays; ++i) {
                int px = x0 + (x1 - x0) * i / bays;
                for (int y = y0; y <= y1; ++y) beam(px, y);
                if (i < bays && i % 2 == 0) {
                    int nx = x0 + (x1 - x0) * (i + 1) / bays;
                    for (int y = y0; y <= rail; ++y) {
                        float t = static_cast<float>(y - y0) / static_cast<float>(std::max(1, rail - y0));
                        beam(px + static_cast<int>(std::lround(t * static_cast<float>(nx - px))), y);
                    }
                }
            }
        }
    }
    // A floor (and the ceiling below it) from x0 to x1, top row at y, with a
    // gap for the stairwell.
    void floorSlab(int x0, int x1, int y, MaterialId mat, Span gap = kNoGap, int base = 120) {
        for (int x = x0; x <= x1; ++x) {
            if (x >= gap.first && x <= gap.second) {
                // The stairwell: the far wall carries on behind it.
                const Cell below = bp.cells[size_t(std::min(y + kSlab, bp.h - 1)) * bp.w + std::clamp(x, 0, bp.w - 1)];
                if (below.material != 0) {
                    for (int k = 0; k < kSlab; ++k) put(x, y + k, below.material, below.shade);
                }
                continue;
            }
            for (int k = 0; k < kSlab; ++k) {
                put(x, y + k, mat, base + (k == 0 ? 20 : k == kSlab - 1 ? -24 : 0) + jitter(x, y + k, 5, seed + 14));
            }
        }
    }
    // A flight of stairs up one storey from floor row floorY (the row walked
    // on), its foot at column x, rising toward dir. Treads 2 wide and 3 high
    // on a stringer, with open space under it. Returns the columns it takes,
    // which is the gap the floor above needs.
    Span flight(int x, int floorY, int dir, MaterialId mat, int rise = kStorey) {
        const int steps = rise / 3;
        for (int k = 0; k < steps; ++k) {
            int top = floorY - (k + 1) * 3;
            for (int i = 0; i < 2; ++i) {
                int sx = x + dir * (k * 2 + i);
                for (int yy = top; yy < std::min(floorY, top + 5); ++yy) {
                    int shade = yy == top ? 166 : (yy == top + 4 ? 80 : 118);
                    if (i == 0 && yy > top) shade -= 14;
                    put(sx, yy, mat, shade + jitter(sx, yy, 5, seed + 15));
                }
            }
        }
        int end = x + dir * (steps * 2 - 1);
        return {std::min(x, end), std::max(x, end)};
    }
    // A doorway through a side wall with its door and a frame above it. The
    // leaf folds toward `hinge` (into the room) when opened.
    void door(int x, int floorY, int w, int hinge, MaterialId frame, bool arched) {
        const int top = floorY - kDoorH;
        for (int y = top; y < floorY; ++y) {
            for (int dx = 0; dx < w; ++dx) {
                int shade = (dx == 0 ? 72 : 108) + jitter(x + dx, y / 4, 10, seed + 16);
                if ((y - top) % 7 == 3) shade = 84;  // a batten
                put(x + dx, y, m.door, shade);
            }
        }
        put(x + (hinge > 0 ? 0 : w - 1), top + kDoorH / 2, m.door, 200);  // handle
        // Frame: a lintel, or the deeper stones of an arch.
        for (int dx = -1; dx <= w; ++dx) {
            int over = arched ? (dx < 0 || dx >= w ? 1 : 3) : 2;
            for (int k = 1; k <= over; ++k) put(x + dx, top - k, frame, 150 - k * 10 + jitter(x + dx, k, 8, seed + 17));
        }
        bp.doors.push_back(DoorSpec{x, top, w, kDoorH, hinge});
    }
    // The finished blueprint. Doors are drawn again last, in case anything
    // drawn after them (a quoin, a shutter, a column) ran over a doorway.
    Blueprint finish() {
        for (const DoorSpec& d : bp.doors) {
            for (int y = d.y; y < d.y + d.h; ++y) {
                for (int dx = 0; dx < d.w; ++dx) {
                    int shade = (dx == 0 ? 72 : 108) + jitter(d.x + dx, y / 4, 10, seed + 16);
                    if ((y - d.y) % 7 == 3) shade = 84;
                    put(d.x + dx, y, m.door, shade);
                }
            }
            put(d.x + (d.hinge > 0 ? 0 : d.w - 1), d.y + d.h / 2, m.door, 200);
        }
        return bp;
    }
    // A window through a side wall: a hole with a sill. Light gets through.
    void sideWindow(int x, int y, int w, int h, MaterialId sill) {
        clearRect(x, y, x + w - 1, y + h - 1);
        for (int dx = -1; dx <= w; ++dx) put(x + dx, y + h, sill, 150);
    }
    // A window in the far wall: night glass in a frame, with shutters.
    void backWindow(int x, int y, int w, int h, MaterialId frame, MaterialId shutter, bool arched) {
        for (int yy = y - 1; yy <= y + h; ++yy) {
            for (int xx = x - 1; xx <= x + w; ++xx) {
                bool edge = yy < y || yy >= y + h || xx < x || xx >= x + w;
                int ry = yy - y;
                if (arched && ry < w / 2) {
                    float dx = static_cast<float>(xx) + 0.5f - (static_cast<float>(x) + static_cast<float>(w) * 0.5f);
                    float dy = static_cast<float>(w) * 0.5f - (static_cast<float>(ry) + 0.5f);
                    float r = static_cast<float>(w) * 0.5f, r2 = dx * dx + dy * dy;
                    if (r2 > (r + 1.0f) * (r + 1.0f)) continue;
                    edge = r2 > r * r;
                }
                if (edge) put(xx, yy, frame, 140 + jitter(xx, yy, 8, seed + 18));
                else put(xx, yy, m.backGlass, (xx - x == w / 2 || ry == h / 2) ? 60 : 110 + ry * 3 + jitter(xx, yy, 6, seed + 19));
            }
        }
        if (shutter) {
            const int sw = w / 2 + 1;
            for (int side : {-1, 1}) {
                int sx0 = side < 0 ? x - 1 - sw : x + w + 1;
                for (int yy = y; yy < y + h; ++yy) {
                    for (int xx = sx0; xx < sx0 + sw; ++xx) put(xx, yy, shutter, (yy - y) % 3 == 0 ? 96 : 126);
                }
            }
        }
    }

    // --- Things in rooms (on the far wall: walked in front of) ------------------

    void table(int cx, int floorY, int w) {
        fill(cx - w / 2, floorY - 9, cx + w / 2, floorY - 8, m.wallPlank, 150);
        fill(cx - w / 2 + 1, floorY - 7, cx - w / 2 + 1, floorY - 1, m.wallPlank, 100);
        fill(cx + w / 2 - 1, floorY - 7, cx + w / 2 - 1, floorY - 1, m.wallPlank, 100);
    }
    void stool(int cx, int floorY) {
        fill(cx - 2, floorY - 6, cx + 2, floorY - 6, m.wallPlank, 140);
        fill(cx - 2, floorY - 5, cx - 2, floorY - 1, m.wallPlank, 100);
        fill(cx + 2, floorY - 5, cx + 2, floorY - 1, m.wallPlank, 100);
    }
    void jug(int cx, int baseY) {
        fill(cx - 1, baseY - 3, cx + 1, baseY - 1, m.backClay, 130);
        put(cx, baseY - 4, m.backClay, 150);
    }
    void candle(int cx, int baseY) {
        put(cx, baseY - 1, m.backLime, 170);
        put(cx, baseY - 2, m.lamp, 220);
    }
    void shelf(int x0, int y, int w, bool pots) {
        fill(x0, y, x0 + w - 1, y, m.wallPlank, 140);
        put(x0, y + 1, m.wallPlank, 90);
        put(x0 + w - 1, y + 1, m.wallPlank, 90);
        for (int x = x0 + 1; x < x0 + w - 2; x += 3) {
            if (pots) jug(x + 1, y);
            else fill(x, y - 4, x + 1, y - 1, (x / 3) % 2 ? m.backCloth : m.backGreen, 120 + (x % 5) * 8);  // books
        }
    }
    void bed(int x0, int floorY, int w) {
        fill(x0, floorY - 8, x0 + 1, floorY - 1, m.wallPlank, 110);  // headboard
        fill(x0 + 2, floorY - 4, x0 + w - 1, floorY - 3, m.backLime, 170);
        fill(x0 + 5, floorY - 5, x0 + w - 1, floorY - 4, m.backCloth, 130);
        fill(x0 + 2, floorY - 2, x0 + w - 1, floorY - 1, m.wallPlank, 96);
        put(x0 + 3, floorY - 5, m.backLime, 190);  // pillow
        put(x0 + 4, floorY - 5, m.backLime, 180);
    }
    void barrel(int cx, int floorY) {
        for (int y = floorY - 9; y < floorY; ++y) {
            int hw = (y == floorY - 9 || y == floorY - 1) ? 2 : 3;
            for (int x = cx - hw; x <= cx + hw; ++x) {
                bool hoop = y == floorY - 7 || y == floorY - 3;
                put(x, y, hoop ? m.backIron : m.wallPlank, hoop ? 120 : 110 + (x - cx) * 6);
            }
        }
    }
    void crate(int x0, int floorY, int s) {
        for (int y = floorY - s; y < floorY; ++y) {
            for (int x = x0; x < x0 + s; ++x) {
                bool edge = y == floorY - s || y == floorY - 1 || x == x0 || x == x0 + s - 1 || x - x0 == y - (floorY - s);
                put(x, y, m.wallPlank, edge ? 90 : 130);
            }
        }
    }
    void jar(int cx, int floorY) {  // a big oil jar
        for (int y = floorY - 12; y < floorY; ++y) {
            int hw = y < floorY - 10 ? 1 : (y < floorY - 8 ? 3 : (y > floorY - 3 ? 2 : 3));
            for (int x = cx - hw; x <= cx + hw; ++x) put(x, y, m.backClay, 120 + (x - cx) * -8 + (y == floorY - 12 ? 30 : 0));
        }
    }
    void lantern(int cx, int ceilingY, int drop) {
        for (int y = ceilingY; y < ceilingY + drop; ++y) put(cx, y, m.backIron, 100);
        fill(cx - 1, ceilingY + drop, cx + 1, ceilingY + drop + 3, m.backIron, 90);
        put(cx, ceilingY + drop + 1, m.lamp, 220);
        put(cx, ceilingY + drop + 2, m.lamp, 200);
    }
    void wallLamp(int cx, int y) {
        put(cx - 1, y + 2, m.backIron, 90);
        put(cx, y + 2, m.backIron, 90);
        put(cx, y, m.lamp, 230);
        put(cx, y + 1, m.lamp, 200);
    }
    void hanging(int x0, int y0, int w, int h, MaterialId cloth, MaterialId trim) {
        for (int y = y0; y < y0 + h; ++y) {
            for (int x = x0; x < x0 + w; ++x) {
                bool border = x == x0 || x == x0 + w - 1 || y == y0;
                put(x, y, border ? trim : cloth, border ? 150 : 120 + jitter(x, y, 10, seed + 20));
            }
        }
    }
    void pews(int x0, int floorY, int count, int pitch) {
        for (int i = 0; i < count; ++i) {
            int px = x0 + i * pitch;
            fill(px, floorY - 6, px + pitch - 3, floorY - 6, m.wallPlank, 140);
            fill(px, floorY - 11, px, floorY - 1, m.wallPlank, 110);
            fill(px + pitch - 3, floorY - 5, px + pitch - 3, floorY - 1, m.wallPlank, 100);
        }
    }
    // A fireplace against the far wall: an open mouth where the fire burns,
    // a hood over it, embers on a hearthstone, and a flue up the wall.
    void fireplace(int cx, int floorY, MaterialId hood, int flueTo) {
        const int w = 13;
        const int x0 = cx - w / 2;
        for (int y = flueTo; y < floorY - 18; ++y) fill(cx - 2, y, cx + 2, y, hood, 104 + jitter(cx, y, 4, seed + 22));
        fill(x0 - 1, floorY - 18, x0 + w, floorY - 13, hood,
             [&](int x, int y) { return 150 - (y - (floorY - 18)) * 4 + jitter(x, y, 5, seed + 21); });
        fill(x0 - 1, floorY - 12, x0, floorY - 1, hood, 130);
        fill(x0 + w - 1, floorY - 12, x0 + w, floorY - 1, hood, 130);
        clearRect(x0 + 1, floorY - 12, x0 + w - 2, floorY - 3);
        fill(x0 + 1, floorY - 2, x0 + w - 2, floorY - 2, m.ember, 200);
        fill(x0, floorY - 1, x0 + w - 1, floorY - 1, m.hearth, 120);
        bp.hearths.push_back(HearthSpec{x0 + 2, floorY - 8, x0 + w - 3, floorY - 4, 1.2f});
    }
    // A pot of flowers (outside, on a terrace or a step).
    void flowerPot(int cx, int baseY, MaterialId bloom) {
        fill(cx - 1, baseY - 3, cx + 1, baseY - 1, m.terracotta, 130);
        put(cx - 2, baseY - 3, m.terracotta, 150);
        put(cx + 2, baseY - 3, m.terracotta, 150);
        for (int dx = -2; dx <= 2; ++dx) put(cx + dx, baseY - 4 - (std::abs(dx) < 2 ? 1 : 0), m.grass, 110 + dx * 10);
        put(cx - 1, baseY - 6, bloom, 140);
        put(cx + 1, baseY - 6, bloom, 140);
        put(cx, baseY - 7, bloom, 150);
    }

    // --- Roofs and tops --------------------------------------------------------

    void slateRoof(int x0, int x1, int baseY, int peakY, MaterialId mat, int base = 118) {
        float mid = (x0 + x1) * 0.5f, half = (x1 - x0) * 0.5f;
        for (int x = x0; x <= x1; ++x) {
            float d = std::fabs(x + 0.5f - mid);
            int top = peakY + static_cast<int>(std::lround(d / std::max(half, 1.0f) * (baseY - peakY)));
            for (int y = top; y <= baseY; ++y) {
                int course = (y - peakY) / 3;
                int shade = base + jitter((x + course * 2) / 3, course, 14, seed + 23);
                if ((y - peakY) % 3 == 2) shade -= 28;
                if (y == top) shade += 26;
                if (x + 0.5f > mid) shade -= 16;
                put(x, y, mat, shade);
            }
        }
    }
    // Curved clay tiles on a gentle roof.
    void tileRoof(int x0, int x1, int baseY, int peakY) {
        float mid = (x0 + x1) * 0.5f, half = (x1 - x0) * 0.5f;
        for (int x = x0; x <= x1; ++x) {
            float d = std::fabs(x + 0.5f - mid);
            int top = peakY + static_cast<int>(std::lround(d / std::max(half, 1.0f) * (baseY - peakY)));
            for (int y = top; y <= baseY; ++y) {
                int shade = 128 + ((x / 2) % 2 ? 14 : -10) + jitter(x, y, 8, seed + 24);
                if (y == top) shade += 20;
                if (y == baseY) shade -= 30;
                put(x, y, m.terracotta, shade);
            }
        }
    }
    // A flat roof terrace with a low parapet capped in tufa at each end.
    void terrace(int x0, int x1, int y, int parapet) {
        lime(x0, y, x1, y + kSlab - 1, m.whitewash, 150);
        for (int x = x0; x <= x1; ++x) put(x, y, m.tufa, 140 + jitter(x, y, 8, seed + 25));
        for (int side : {0, 1}) {
            int px = side ? x1 - 1 : x0;
            lime(px, y - parapet, px + 1, y - 1, m.whitewash, 146);
            put(px, y - parapet - 1, m.tufa, 150);
            put(px + 1, y - parapet - 1, m.tufa, 150);
        }
    }
    // A white chimney stack with a little hood on top.
    void chimney(int cx, int baseY, int height) {
        lime(cx - 2, baseY - height, cx + 2, baseY - 1, m.whitewash, 148);
        fill(cx - 3, baseY - height - 1, cx + 3, baseY - height - 1, m.tufa, 140);
        fill(cx - 1, baseY - height - 4, cx + 1, baseY - height - 2, m.whitewash, 150);
        put(cx - 2, baseY - height - 3, m.whitewash, 140);
        put(cx + 2, baseY - height - 3, m.whitewash, 140);
        fill(cx - 2, baseY - height - 5, cx + 2, baseY - height - 5, m.terracotta, 130);
    }
    void spire(float cx, int baseY, float halfWidth, int height, MaterialId mat, int base = 128) {
        for (int y = baseY - height; y <= baseY; ++y) {
            float t = static_cast<float>(y - (baseY - height)) / static_cast<float>(height);
            float hw = halfWidth * t;
            for (int x = static_cast<int>(std::floor(cx - hw)); x <= static_cast<int>(std::ceil(cx + hw)); ++x) {
                float u = (x + 0.5f - cx) / std::max(hw, 0.5f);
                if (std::fabs(u) > 1.05f) continue;
                put(x, y, mat, base - static_cast<int>(u * 40.0f) + ((y - baseY) % 4 == 0 ? -14 : 0) + jitter(x, y, 6, seed + 26));
            }
        }
    }
    void dome(float cx, int baseY, float rx, float ry, MaterialId mat, MaterialId rib = 0, int ribs = 0, int base = 128) {
        for (int y = baseY - static_cast<int>(std::ceil(ry)); y < baseY; ++y) {
            for (int x = static_cast<int>(std::floor(cx - rx)); x <= static_cast<int>(std::ceil(cx + rx)); ++x) {
                float nx = (x + 0.5f - cx) / rx, ny = (baseY - (y + 0.5f)) / ry;
                if (nx * nx + ny * ny > 1.0f) continue;
                int shade = base + static_cast<int>((-nx * 0.55f + ny * 0.35f) * 60.0f) + jitter(x, y, 4, seed + 27);
                MaterialId use = mat;
                if (rib && ribs > 0) {
                    float across = std::sqrt(std::max(0.0f, 1.0f - ny * ny));
                    for (int k = 1; k < ribs; ++k) {
                        if (std::fabs(nx + std::cos(3.14159265f * k / ribs) * across) * rx < 0.55f) {
                            use = rib;
                            shade += 22;
                        }
                    }
                }
                put(x, y, use, shade);
            }
        }
    }
    void battlements(int x0, int x1, int topY, MaterialId mat, int merlon = 3, int gap = 2, int height = 3, int base = 128) {
        for (int x = x0; x <= x1; ++x) {
            bool up = ((x - x0) % (merlon + gap)) < merlon;
            for (int y = topY - (up ? height : 0); y <= topY; ++y) {
                put(x, y, mat, base + jitter(x, y, 8, seed + 28) + (y == topY - height ? 16 : 0));
            }
        }
    }
    void finial(int cx, int baseY, int height, MaterialId mat) {
        for (int y = baseY - height; y < baseY; ++y) put(cx, y, mat, 150);
        put(cx, baseY - height - 1, mat, 210);
    }
    void cross(int cx, int baseY, MaterialId mat) {
        for (int y = baseY - 7; y < baseY; ++y) put(cx, y, mat, 150);
        fill(cx - 2, baseY - 5, cx + 2, baseY - 5, mat, 150);
    }
    void pennant(int poleX, int topY, int length, MaterialId mat) {
        for (int i = 0; i < length; ++i) {
            int halfH = std::max(0, 2 - i * 2 / std::max(length, 1));
            for (int dy = -halfH; dy <= halfH; ++dy) put(poleX + 1 + i, topY + 1 + dy + (i > length / 2 ? 1 : 0), mat, 128 + (dy == 0 ? 20 : 0));
        }
    }
    // An arch drawn as a ring of stones, centre (cx, springY), half-width r,
    // rise h (pointed if `pointed`).
    void archRing(int cx, int springY, int r, int h, MaterialId mat, int shade) {
        for (int i = 0; i <= 2 * r + 2 * h; ++i) {
            float a = 3.14159265f * static_cast<float>(i) / static_cast<float>(2 * r + 2 * h);
            int x = cx + static_cast<int>(std::lround(-std::cos(a) * static_cast<float>(r)));
            int y = springY - static_cast<int>(std::lround(std::sin(a) * static_cast<float>(h)));
            put(x, y, mat, shade + jitter(x, y, 8, seed + 29));
        }
    }
};

// ===========================================================================
// Ordaran: a dark, gloomy port. Dark ashlar ground floors, timber-framed
// upper floors (one rigid body with their roof), steep slate, lead spires.
// ===========================================================================

// The timber upper storeys of an Ordaran house, as one rigid body standing
// on the stone below: floors (with a stairwell gap each), framed side walls,
// far walls, roof. gaps[s] is the gap in storey s's floor.
void timberStoreys(Plan& p, int x0, int x1, int floorY, int storeys, int jetty, int roofPeak, const std::vector<Span>& gaps) {
    const Mats& m = p.m;
    p.part = 1;
    int y = floorY;
    for (int s = 0; s < storeys; ++s) {
        int left = x0 - jetty * s, right = x1 + jetty * s;
        Span gap = s < static_cast<int>(gaps.size()) ? gaps[s] : kNoGap;
        int top = y - (kStorey - kSlab);
        p.room(left + kWall, top, right - kWall, y - 1, Plan::Back::Timber);
        for (int x = left; x <= right; ++x) {
            if (x >= gap.first && x <= gap.second) {
                MaterialId behind = s == 0 ? m.backStone : m.backDaub;
                for (int k = 0; k < kSlab; ++k) p.put(x, y + k, behind, 90);
                continue;
            }
            for (int k = 0; k < kSlab; ++k) p.put(x, y + k, k == 0 ? m.plank : m.timber, (k == 0 ? 140 : 96) + jitter(x, k, 8, p.seed + 30));
        }
        // Framed side walls: posts and rails filled with daub, a window in each.
        for (int side : {0, 1}) {
            int wx = side ? right - kWall + 1 : left;
            for (int yy = top; yy < y; ++yy) {
                for (int xx = wx; xx < wx + kWall; ++xx) {
                    bool post = xx == wx || xx == wx + kWall - 1 || (yy - top) % 9 == 0;
                    p.put(xx, yy, post ? m.timber : m.daub, post ? 96 + jitter(xx, yy / 3, 10, p.seed + 31) : 130);
                }
            }
            p.clearRect(wx, top + 7, wx + kWall - 1, top + 12);
            for (int xx = wx - 1; xx <= wx + kWall; ++xx) p.put(xx, top + 13, m.timber, 120);
        }
        y = top - kSlab;
    }
    // Roof over the top storey, eaves out past the walls, a tie beam under it.
    int left = x0 - jetty * (storeys - 1) - 3, right = x1 + jetty * (storeys - 1) + 3;
    p.slateRoof(left, right, y + kSlab - 1, roofPeak, m.slate, 116);
    for (int x = left + 4; x <= right - 4; ++x) p.put(x, y + kSlab - 1, m.timber, 90);
    p.part = 0;
}

Blueprint harbourWarehouse(const MaterialTable& t, const Mats& m) {
    Plan p("Harbour warehouse", "Stone store room with a door each end; stairs up to two timber lofts that, with the roof, are one rigid body", 84, 132, t, m, 101);
    const int g = p.g();
    const int f1 = g - kStorey, f2 = f1 - kStorey;
    p.ashlar(0, f1, kWall - 1, g - 1, m.darkstone, 112);
    p.ashlar(84 - kWall, f1, 83, g - 1, m.darkstone, 112);
    p.room(kWall, f1, 83 - kWall, g - 1, Plan::Back::Ashlar);
    const Span gap1{7, 7 + kFlight - 1}, gap2{40 - kFlight + 1, 40};
    timberStoreys(p, 0, 83, f1, 2, 0, 6, {gap1, gap2});
    p.door(0, g, kWall, +1, m.stone, false);
    p.door(84 - kWall, g, kWall, -1, m.stone, false);
    // Stock: barrels, a stack of crates, sacks; a lamp and a small window.
    p.barrel(40, g);
    p.barrel(47, g);
    p.crate(56, g, 8);
    p.crate(64, g, 8);
    p.crate(60, g - 8, 7);
    p.crate(72, g, 6);
    p.lantern(52, f1 + kSlab, 4);
    p.backWindow(33, f1 + 9, 5, 7, m.backStone, 0, false);
    // Lofts (part of the timber body).
    p.part = 1;
    p.shelf(50, f1 - 12, 14, true);
    p.crate(68, f1, 7);
    p.barrel(46, f1);
    p.lantern(62, f2 + kSlab, 3);
    p.crate(60, f2, 8);
    p.crate(70, f2, 6);
    p.flight(40, f1, -1, m.stairsWood);
    p.part = 0;
    p.flight(7, g, +1, m.stairsDark);
    return p.finish();
}

Blueprint narrowTownhouse(const MaterialTable& t, const Mats& m) {
    Plan p("Narrow townhouse", "A chandler's shop below with a door each side; stairs up to jettied timber floors (one rigid body with the roof)", 52, 140, t, m, 202);
    const int g = p.g();
    const int f1 = g - kStorey, f2 = f1 - kStorey;
    p.ashlar(2, f1, 2 + kWall - 1, g - 1, m.darkstone, 108);
    p.ashlar(49 - kWall + 1, f1, 49, g - 1, m.darkstone, 108);
    p.room(2 + kWall, f1, 49 - kWall, g - 1, Plan::Back::Ashlar);
    const Span gap1{9, 9 + kFlight - 1}, gap2{36 - kFlight + 1, 36};
    timberStoreys(p, 2, 49, f1, 2, 2, 12, {gap1, gap2});
    p.door(2, g, kWall, +1, m.stone, true);
    p.door(50 - kWall, g, kWall, -1, m.stone, true);
    // The shop: a counter, shelves of goods, a lamp.
    p.fill(32, g - 9, 44, g - 9, m.wallPlank, 150);
    p.fill(32, g - 8, 44, g - 1, m.wallPlank, 108);
    p.jug(35, g - 9);
    p.candle(40, g - 9);
    p.shelf(32, f1 + 11, 13, true);
    p.shelf(32, f1 + 17, 13, false);
    p.lantern(30, f1 + kSlab, 3);
    // Upstairs: a table and a hanging on the first floor, the bed above.
    p.part = 1;
    p.table(42, f1, 7);
    p.candle(42, f1 - 9);
    p.hanging(10, f1 - 22, 9, 11, m.backCloth, m.wallPlank);
    p.wallLamp(40, f1 - 20);
    p.bed(3, f2, 13);
    p.table(43, f2, 8);
    p.jug(43, f2 - 9);
    p.lantern(26, f2 - kStorey + kSlab + 1, 2);
    p.flight(36, f1, -1, m.stairsWood);
    p.part = 0;
    p.flight(9, g, +1, m.stairsDark);
    return p.finish();
}

Blueprint merchantHouse(const MaterialTable& t, const Mats& m) {
    Plan p("Merchant's house", "Three storeys of dark stone: counting house with a hearth, parlour, bedchamber; a stepped gable on top", 66, 146, t, m, 303);
    const int g = p.g();
    const int f1 = g - kStorey, f2 = f1 - kStorey, attic = f2 - kStorey;
    const int L = kWall + 1, R = 65 - kWall - 1;  // inside: 4..61
    p.ashlar(0, attic - 2, kWall, g - 1, m.darkstone, 116);
    p.ashlar(65 - kWall, attic - 2, 65, g - 1, m.darkstone, 116);
    for (int step = 0; step < 6; ++step) {
        int inset = step * 5, y1 = attic - 2 - step * 5;
        p.ashlar(inset, y1 - 4, 65 - inset, y1, m.darkstone, 112);
        p.fill(inset, y1 - 5, inset + 2, y1 - 5, m.darkstone, 156);
        p.fill(63 - inset, y1 - 5, 65 - inset, y1 - 5, m.darkstone, 156);
    }
    p.backWindow(31, attic - 24, 4, 8, m.backStone, 0, true);
    for (int floorY : {g, f1, f2}) p.room(L, floorY - kStorey + kSlab, R, floorY - 1, Plan::Back::Ashlar);
    const Span gap1{L + 4, L + 4 + kFlight - 1}, gap2{L + 36 - kFlight + 1, L + 36};
    p.floorSlab(L, R, f1, m.darkstone, gap1, 112);
    p.floorSlab(L, R, f2, m.darkstone, gap2, 112);
    p.ashlar(L, attic, R, attic + kSlab - 1, m.darkstone, 110);
    // Ground floor: the counting house.
    p.door(0, g, kWall + 1, +1, m.stone, true);
    p.door(65 - kWall, g, kWall + 1, -1, m.stone, true);
    p.fireplace(51, g, m.backStone, f1 + kSlab);
    p.table(35, g, 11);
    p.candle(33, g - 9);
    p.jug(38, g - 9);
    p.stool(43, g);
    p.shelf(30, g - 21, 14, false);
    p.crate(56, g - 19, 5);  // a strongbox on the mantel shelf
    p.lantern(36, f1 + kSlab, 4);
    // First floor: the parlour, with a window through the side wall.
    p.hanging(28, f1 - 23, 12, 14, m.backCloth, m.gold);
    p.table(52, f1, 12);
    p.jug(50, f1 - 9);
    p.candle(54, f1 - 9);
    p.stool(59, f1);
    p.sideWindow(65 - kWall, f1 - 19, kWall + 1, 8, m.stone);
    p.wallLamp(44, f1 - 18);
    // Top floor: the bedchamber.
    p.bed(42, f2, 18);
    p.shelf(6, f2 - 16, 12, true);
    p.table(12, f2, 9);
    p.candle(12, f2 - 9);
    p.lantern(52, attic + kSlab, 3);
    p.sideWindow(0, f2 - 19, kWall + 1, 8, m.stone);
    p.flight(gap1.first, g, +1, m.stairsDark);
    p.flight(gap2.second, f1, -1, m.stairsDark);
    return p.finish();
}

Blueprint chapel(const MaterialTable& t, const Mats& m) {
    Plan p("Chapel", "Nave with pews, altar and candles, doors both ends; stairs up the tower to the bell", 96, 200, t, m, 404);
    const int g = p.g();
    // Tower on the left: two storeys and a belfry under a lead spire.
    const int tx1 = 39, L = 4, R = 35;
    const int f1 = g - kStorey, belfry = f1 - kStorey, towerTop = belfry - 34;
    p.ashlar(0, towerTop, kWall, g - 1, m.darkstone, 112);
    p.ashlar(tx1 - kWall, towerTop, tx1, g - 1, m.darkstone, 112);
    p.room(L, f1 + kSlab, R, g - 1, Plan::Back::Ashlar);
    p.room(L, belfry + kSlab, R, f1 - 1, Plan::Back::Ashlar);
    p.room(L, towerTop + 1, R, belfry - 1, Plan::Back::Ashlar);
    const Span gap1{L + 4, L + 4 + kFlight - 1}, gap2{R - 4 - kFlight + 1, R - 4};
    p.floorSlab(L, R, f1, m.darkstone, gap1);
    p.floorSlab(L, R, belfry, m.darkstone, gap2);
    p.door(0, g, kWall + 1, +1, m.stone, true);
    p.lantern(28, f1 + kSlab, 4);
    p.sideWindow(tx1 - kWall, f1 - 20, kWall + 1, 6, m.stone);
    // Belfry: open arches each side, the bell high up.
    p.sideWindow(0, towerTop + 6, kWall + 1, 18, m.stone);
    p.sideWindow(tx1 - kWall, towerTop + 6, kWall + 1, 18, m.stone);
    p.fill(13, towerTop + 3, 26, towerTop + 4, m.timber, 110);
    p.dome(19.5f, towerTop + 13, 5.0f, 8.0f, m.gold, 0, 0, 150);
    p.fill(13, towerTop + 13, 26, towerTop + 13, m.gold, 120);
    p.battlements(-1, tx1 + 1, towerTop, m.darkstone, 2, 2, 3, 124);
    p.spire(19.5f, towerTop - 1, 14.0f, 78, m.lead, 118);
    p.cross(19, towerTop - 80, m.iron);
    // Nave: one tall room with tall windows, pews and the altar.
    const int nx0 = tx1 + 1, nx1 = 95, navTop = g - 54;
    p.ashlar(nx1 - kWall, navTop, nx1, g - 1, m.darkstone, 112);
    p.room(nx0, navTop + 1, nx1 - kWall - 1, g - 1, Plan::Back::Ashlar);
    p.ashlar(tx1 - kWall, navTop, tx1, g - 1, m.darkstone, 112);
    p.door(nx1 - kWall, g, kWall + 1, -1, m.stone, true);
    p.door(tx1 - kWall, g, kWall + 1, -1, m.stone, true);  // between tower and nave
    for (int wx : {47, 61, 75}) {
        p.backWindow(wx, navTop + 10, 6, 24, m.backStone, 0, true);
        for (int y = navTop + 13; y < navTop + 34; ++y) {
            for (int x = wx; x < wx + 6; ++x) {
                if (p.get(x, y) == m.backGlass && (x + y) % 5 == 0) p.put(x, y, (x + y) % 2 ? m.backCloth : m.backGreen, 150);
            }
        }
    }
    p.pews(45, g, 3, 11);
    p.fill(80, g - 8, 88, g - 1, m.backStone, 160);  // altar
    p.hanging(81, g - 9, 7, 1, m.creamCloth, m.creamCloth);
    p.candle(81, g - 9);
    p.candle(87, g - 9);
    p.fill(83, g - 24, 85, g - 12, m.gold, 140);
    p.fill(81, g - 21, 87, g - 21, m.gold, 150);
    p.lantern(56, navTop + 1, 9);
    p.lantern(74, navTop + 1, 9);
    p.slateRoof(nx0 - 2, nx1 + 2, navTop, navTop - 24, m.lead, 100);
    p.flight(gap1.first, g, +1, m.stairsDark);
    p.flight(gap2.second, f1, -1, m.stairsDark);
    return p.finish();
}

Blueprint domedExchange(const MaterialTable& t, const Mats& m) {
    Plan p("Domed exchange", "A great hall of merchants' stalls under a ribbed lead dome; doors each side, a chandelier", 110, 140, t, m, 505);
    const int g = p.g();
    const int hallTop = g - 50;
    p.ashlar(0, hallTop, kWall + 1, g - 1, m.darkstone, 118);
    p.ashlar(109 - kWall - 1, hallTop, 109, g - 1, m.darkstone, 118);
    p.room(kWall + 2, hallTop + 1, 109 - kWall - 2, g - 1, Plan::Back::Ashlar);
    p.door(0, g, kWall + 2, +1, m.stone, true);
    p.door(109 - kWall - 1, g, kWall + 2, -1, m.stone, true);
    // Pilasters and arches on the far wall, a stall in each bay.
    for (int bx = 12; bx <= 92; bx += 20) {
        p.fill(bx, hallTop + 8, bx + 2, g - 1, m.backStone, 160);
        if (bx + 20 <= 100) {
            p.archRing(bx + 11, hallTop + 18, 9, 9, m.backStone, 165);
            int sx = bx + 4;
            p.fill(sx, g - 9, sx + 12, g - 9, m.wallPlank, 150);
            p.fill(sx, g - 8, sx + 12, g - 1, m.wallPlank, 104);
            for (int x = sx - 1; x <= sx + 13; ++x) {
                p.put(x, g - 22, (x / 2) % 2 ? m.backCloth : m.backLime, 130);
                p.put(x, g - 21 + (x - sx) % 2, (x / 2) % 2 ? m.backCloth : m.backLime, 110);
            }
            p.jug(sx + 3, g - 9);
            p.jug(sx + 7, g - 9);
            p.candle(sx + 10, g - 9);
        }
    }
    for (int y = hallTop + 1; y < hallTop + 14; ++y) p.put(55, y, m.backIron, 100);
    p.fill(47, hallTop + 14, 63, hallTop + 14, m.backIron, 110);
    for (int cx = 47; cx <= 63; cx += 4) p.candle(cx, hallTop + 14);
    // Roof, drum and dome.
    p.ashlar(0, hallTop - 2, 109, hallTop, m.darkstone, 150);
    p.ashlar(30, hallTop - 16, 79, hallTop - 3, m.darkstone, 124, 3, 6);
    for (int wx = 34; wx <= 72; wx += 8) p.backWindow(wx, hallTop - 13, 3, 7, m.darkstone, 0, true);
    p.dome(54.5f, hallTop - 16, 26.0f, 30.0f, m.lead, m.lead, 8, 116);
    p.ashlar(51, hallTop - 52, 58, hallTop - 45, m.darkstone, 130, 3, 3);
    p.dome(54.5f, hallTop - 52, 5.0f, 6.0f, m.lead, 0, 0, 128);
    p.finial(54, hallTop - 58, 8, m.iron);
    for (int side : {0, 1}) {
        int cx = side ? 106 : 3;
        for (int k = 0; k < 4; ++k) p.fill(cx - 4 + k, g - kDoorH - 4 - k, cx + 4 - k, g - kDoorH - 4 - k, m.stone, 150);
    }
    return p.finish();
}

Blueprint lighthouse(const MaterialTable& t, const Mats& m) {
    Plan p("Harbour light", "Four floors of stairs up a stone tower to the lantern room; a door each side at the foot", 40, 180, t, m, 606);
    const int g = p.g();
    const int floors = 4, L = kWall + 1, R = 39 - kWall - 1;  // inside: 4..35
    const int top = g - floors * kStorey;
    const Span up{L + 4, L + 4 + kFlight - 1}, down{R - 4 - kFlight + 1, R - 4};
    for (int s = 0; s < floors; ++s) {
        int floorY = g - s * kStorey;
        MaterialId mat = s % 2 ? m.stone : m.darkstone;
        p.ashlar(0, floorY - kStorey, kWall, floorY - 1, mat, s % 2 ? 140 : 110);
        p.ashlar(39 - kWall, floorY - kStorey, 39, floorY - 1, mat, s % 2 ? 140 : 110);
        p.room(L, floorY - kStorey + kSlab, R, floorY - 1, Plan::Back::Ashlar);
        if (s > 0) p.floorSlab(L, R, floorY, m.darkstone, s % 2 ? up : down);
        p.sideWindow(s % 2 ? 0 : 39 - kWall, floorY - 19, kWall + 1, 6, m.stone);
    }
    p.door(0, g, kWall + 1, +1, m.stone, true);
    p.door(39 - kWall, g, kWall + 1, -1, m.stone, true);
    p.lantern(32, g - kStorey + kSlab, 3);
    p.barrel(32, g - kStorey);
    // Gallery, the lantern room with its great lamp, and the cap.
    p.floorSlab(0, 39, top, m.darkstone, down, 130);
    for (int x = 0; x <= 39; x += 3) p.fill(x, top - 7, x, top - 1, m.backIron, 110);
    p.fill(0, top - 8, 39, top - 8, m.backIron, 130);
    p.fill(9, top - 24, 30, top - 9, m.lamp, [](int, int y) { return 210 - (y % 6) * 6; });
    for (int x : {9, 16, 23, 30}) p.fill(x, top - 24, x, top - 9, m.backIron, 90);
    p.fill(6, top - 26, 33, top - 25, m.iron, 120);
    p.slateRoof(6, 33, top - 27, top - 42, m.lead, 110);
    p.finial(19, top - 42, 4, m.iron);
    for (int s = 0; s < floors; ++s) {
        int floorY = g - s * kStorey;
        if (s % 2 == 0) p.flight(up.first, floorY, +1, m.stairsDark);
        else p.flight(down.second, floorY, -1, m.stairsDark);
    }
    return p.finish();
}

Blueprint pierAndCrane(const MaterialTable& t, const Mats& m) {
    Plan p("Pier and crane", "Timber decking (one rigid body) on piles standing on stone footings in the water, and a treadwheel crane", 120, 90, t, m, 707);
    const int g = p.g();
    p.fill(0, g - 14, 119, g - 1, m.water, 128);
    // Stone footings under the water: wood in the water would float the
    // pier off.
    for (int x = 4; x < 120; x += 14) p.ashlar(x - 1, g - 15, x + 3, g - 1, m.darkstone, 96, 3, 5);
    p.part = 1;
    for (int x = 4; x < 120; x += 14) {
        p.fill(x, g - 28, x + 2, g - 16, m.timber, 110);
        for (int i = 0; i < 12 && x + 3 + i < 120; ++i) p.put(x + 3 + i, g - 25 + i / 2, m.timber, 84);
    }
    p.fill(0, g - 31, 119, g - 28, m.plank, 120);
    p.part = 2;
    const int cx = 34, base = g - 32;
    p.fill(cx - 12, base - 2, cx + 12, base, m.timber, 100);
    for (int x : {cx - 10, cx + 9}) p.fill(x, base - 30, x + 1, base - 3, m.timber, 104);
    for (int a = 0; a < 360; a += 2) {
        float rad = a * 3.14159265f / 180.0f;
        int x = static_cast<int>(std::lround(cx + std::cos(rad) * 12.0f)), y = static_cast<int>(std::lround(base - 15 + std::sin(rad) * 12.0f));
        p.put(x, y, m.timber, 110);
        p.put(x + 1, y, m.timber, 90);
    }
    for (int a = 0; a < 180; a += 30) {
        float rad = a * 3.14159265f / 180.0f;
        for (int i = -11; i <= 11; ++i) p.put(cx + static_cast<int>(std::lround(std::cos(rad) * i)), base - 15 + static_cast<int>(std::lround(std::sin(rad) * i)), m.timber, 90);
    }
    for (int i = 0; i <= 50; ++i) {
        p.put(cx + i, base - 30 - i / 3, m.timber, 116);
        p.put(cx + i, base - 29 - i / 3, m.timber, 86);
    }
    for (int i = 0; i <= 40; ++i) p.put(cx + 1 + i, base - 3 - static_cast<int>(i * 0.6f), m.timber, 90);
    p.part = 0;
    for (int y = base - 46; y < base - 8; ++y) p.put(cx + 50, y, m.backIron, 70);
    p.crate(cx + 47, base - 3, 6);
    p.fill(99, g - 49, 99, g - 32, m.wallPlank, 100);
    p.lantern(100, g - 49, 0);
    return p.finish();
}

Blueprint castleOrdaran(const MaterialTable& t, const Mats& m) {
    Plan p("Castle Ordaran", "Gates through both towers into the great hall (hearth, long table, banners); stairs to the solar; keep and lead spires", 230, 300, t, m, 808);
    const int g = p.g();
    const int hallH = 45;  // a tall hall: 15 steps of stairs
    const int f1 = g - hallH, solarTop = f1 - kStorey + kSlab;
    for (int side : {0, 1}) {
        int x0 = side ? 200 : 0, x1 = side ? 229 : 29;
        p.ashlar(x0, g - 120, x1, g - 1, m.darkstone, 104);
        for (int y = g - 100; y < g - 30; y += 24) p.fill(x0 + 14, y, x0 + 15, y + 8, m.backStone, 20);  // arrow slits
        p.battlements(x0 - 1, x1 + 1, g - 121, m.darkstone, 3, 2, 4, 112);
        p.spire(x0 + 15.0f, g - 125, 17.0f, 46, m.lead, 112);
        p.finial(x0 + 15, g - 171, 6, m.iron);
        // A gateway through the tower: a door out, a door in.
        int gx0 = side ? 204 : 3, gx1 = side ? 226 : 25;
        p.room(gx0, g - kDoorH - 2, gx1, g - 1, Plan::Back::Ashlar);
        p.wallLamp((gx0 + gx1) / 2, g - 20);
    }
    p.door(0, g, kWall, +1, m.stone, true);
    p.door(227, g, kWall, -1, m.stone, true);
    p.door(26, g, 4, +1, m.stone, true);
    p.door(200, g, 4, -1, m.stone, true);
    // The hall and the solar above it.
    const int hx0 = 30, hx1 = 199;
    p.room(hx0, f1 + kSlab, hx1, g - 1, Plan::Back::Ashlar);
    const Span gap{36, 36 + 2 * hallH / 3 - 1};
    p.floorSlab(hx0, hx1, f1, m.darkstone, gap);
    p.room(hx0, solarTop, hx1, f1 - 1, Plan::Back::Ashlar);
    p.ashlar(hx0, solarTop - 6, hx1, solarTop - 1, m.darkstone, 110);
    for (int bx = 74; bx <= 186; bx += 28) p.hanging(bx, f1 + 10, 9, 20, bx % 56 ? m.backCloth : m.blueCloth, m.gold);
    p.table(118, g, 40);
    for (int sx = 102; sx <= 134; sx += 8) p.stool(sx, g);
    p.fireplace(170, g, m.backStone, f1 + kSlab);
    p.lantern(90, f1 + kSlab, 8);
    p.lantern(146, f1 + kSlab, 8);
    // Solar: bed, table, books, a lamp, windows out.
    p.bed(160, f1, 22);
    p.table(110, f1, 14);
    p.candle(110, f1 - 9);
    p.shelf(76, f1 - 16, 16, false);
    p.hanging(130, f1 - 22, 12, 14, m.backCloth, m.gold);
    p.lantern(124, solarTop, 4);
    // The keep rising over the middle, and two smaller towers.
    const int keepTop = g - 220;
    p.ashlar(84, keepTop, 145, solarTop - 7, m.darkstone, 108);
    p.backWindow(108, keepTop + 30, 12, 26, m.darkstone, 0, true);
    for (int y = keepTop + 36; y < keepTop + 56; y += 6) p.fill(108, y, 119, y, m.lead, 60);
    p.battlements(83, 146, keepTop, m.darkstone, 3, 2, 4, 114);
    p.spire(114.5f, keepTop - 1, 26.0f, 70, m.lead, 110);
    p.finial(114, keepTop - 71, 6, m.iron);
    for (int tx : {50, 160}) {
        p.ashlar(tx, g - 160, tx + 20, solarTop - 7, m.darkstone, 112);
        p.spire(tx + 10.5f, g - 161, 13.0f, 46, m.lead, 114);
        p.finial(tx + 10, g - 207, 5, m.iron);
    }
    p.flight(gap.first, g, +1, m.stairsDark, hallH);
    return p.finish();
}

// ===========================================================================
// Levencord, after Ostuni: lime-washed houses stacked up a hill, honey
// stone around doors and at the corners, green shutters, flat roof terraces
// with white chimneys, stairs up the outside, arches over the alleys, a
// Romanesque cathedral with a rose window, round towers in the town wall.
// ===========================================================================

Blueprint whiteHouse(const MaterialTable& t, const Mats& m) {
    Plan p("Lime-washed house", "A vaulted kitchen with a hearth, stairs to the bedroom, a roof terrace with a chimney and pots", 60, 92, t, m, 1101);
    const int g = p.g();
    const int f1 = g - kStorey, roofY = f1 - kStorey;
    const int L = kWall, R = 59 - kWall;  // inside: 3..56
    p.lime(0, roofY, kWall - 1, g - 1, m.whitewash, 146);
    p.lime(60 - kWall, roofY, 59, g - 1, m.whitewash, 146);
    p.quoins(0, kWall - 1, roofY, g - 1, m.tufa);
    p.quoins(60 - kWall, 59, roofY, g - 1, m.tufa);
    p.room(L, f1 + kSlab, R, g - 1, Plan::Back::Lime);
    p.room(L, roofY + kSlab, R, f1 - 1, Plan::Back::Lime);
    p.archRing(30, f1 + 14, 25, 10, m.backTufa, 150);  // the vault
    const Span gap{R - 4 - kFlight + 1, R - 4};
    p.floorSlab(L, R, f1, m.whitewash, gap, 140);
    p.door(0, g, kWall, +1, m.tufa, true);
    p.door(60 - kWall, g, kWall, -1, m.tufa, true);
    // Kitchen: hearth, table, a shelf of pots, a lamp.
    p.fireplace(12, g, m.backLime, f1 + kSlab);
    p.table(26, g, 11);
    p.jug(24, g - 9);
    p.candle(29, g - 9);
    p.shelf(20, g - 21, 12, true);
    p.lantern(24, f1 + kSlab, 3);
    // Bedroom: bed, window with green shutters, a lamp, a chest.
    p.bed(4, f1, 18);
    p.backWindow(27, f1 - 21, 5, 9, m.backTufa, m.backGreen, false);
    p.crate(22, f1, 5);
    p.wallLamp(46, f1 - 18);
    // Roof terrace: chimney from the kitchen, flowers.
    p.terrace(0, 59, roofY, 5);
    p.chimney(12, roofY, 10);
    p.flowerPot(30, roofY, m.redCloth);
    p.flowerPot(38, roofY, m.redCloth);
    p.flowerPot(46, roofY, m.blueCloth);
    p.flight(gap.second, g, -1, m.stairsStone);
    return p.finish();
}

Blueprint stairHouse(const MaterialTable& t, const Mats& m) {
    Plan p("House with an outside stair", "Store room below with a door each side; stairs up the outside to the upper door", 76, 100, t, m, 1202);
    const int g = p.g();
    const int hx0 = 22, hx1 = 75;
    const int f1 = g - kStorey, roofY = f1 - kStorey;
    p.lime(hx0, roofY, hx0 + kWall - 1, g - 1, m.whitewash, 146);
    p.lime(hx1 - kWall + 1, roofY, hx1, g - 1, m.whitewash, 146);
    p.quoins(hx1 - kWall + 1, hx1, roofY, g - 1, m.tufa);
    p.room(hx0 + kWall, f1 + kSlab, hx1 - kWall, g - 1, Plan::Back::Lime);
    p.room(hx0 + kWall, roofY + kSlab, hx1 - kWall, f1 - 1, Plan::Back::Lime);
    p.floorSlab(hx0 + kWall, hx1 - kWall, f1, m.whitewash, kNoGap, 140);
    p.door(hx0, g, kWall, +1, m.tufa, true);
    p.door(hx1 - kWall + 1, g, kWall, -1, m.tufa, true);
    p.door(hx0, f1, kWall, +1, m.tufa, false);  // the upper door, off the landing
    // Store room: oil jars, barrels, a lamp.
    for (int x : {32, 40, 48}) p.jar(x, g);
    p.barrel(60, g);
    p.barrel(67, g);
    p.lantern(48, f1 + kSlab, 4);
    // Upper room: table, a niche with an icon and candles, window.
    p.table(44, f1, 14);
    p.jug(42, f1 - 9);
    p.candle(47, f1 - 9);
    p.fill(58, f1 - 22, 64, f1 - 12, m.backTufa, 120);
    p.fill(59, f1 - 21, 63, f1 - 14, m.backGlass, 70);
    p.fill(60, f1 - 19, 62, f1 - 16, m.gold, 140);
    p.candle(59, f1 - 12);
    p.candle(63, f1 - 12);
    p.backWindow(31, f1 - 21, 5, 9, m.backTufa, m.backGreen, false);
    p.terrace(hx0, hx1, roofY, 4);
    p.chimney(66, roofY, 8);
    p.flowerPot(34, roofY, m.redCloth);
    // The outside stair against the wall, with a parapet behind it and a
    // landing at the top; pots on the steps.
    Span stair = p.flight(0, g, +1, m.stairsStone);
    for (int x = stair.first; x <= stair.second; ++x) {
        int tread = g - (x / 2 + 1) * 3;
        p.fill(x, tread - 6, x, tread - 1, m.backLime, 150);
    }
    p.fill(stair.second + 1, f1, hx0 - 1, f1 + kSlab - 1, m.stairsStone, 150);
    return p.finish();
}

Blueprint archHouse(const MaterialTable& t, const Mats& m) {
    Plan p("House over the arch", "Built across an alley: walk under the arch; a room each side, and one above across the passage", 96, 96, t, m, 1303);
    const int g = p.g();
    const int f1 = g - kStorey, roofY = f1 - kStorey - 2;
    // The passage: the far side of the alley seen through it, the arch ring
    // on the far wall.
    p.room(34, f1 + kSlab, 61, g - 1, Plan::Back::Lime);
    for (int y = f1 + kSlab; y < g; ++y) {
        for (int x = 34; x <= 61; ++x) {
            float dx = (x + 0.5f - 48.0f) / 14.0f, dy = static_cast<float>(f1 + kSlab + 12 - y) / 12.0f;
            bool open = dy <= 0.0f || dx * dx + dy * dy <= 1.0f;
            p.put(x, y, m.backLime, open ? 96 + jitter(x, y, 6, 4) : 150 + jitter(x, y, 4, 3));
        }
    }
    p.archRing(48, f1 + kSlab + 12, 14, 12, m.backTufa, 150);
    // A room each side of it.
    for (int side : {0, 1}) {
        int x0 = side ? 62 : 0, x1 = side ? 95 : 33;
        p.lime(x0, f1, x0 + kWall - 1, g - 1, m.whitewash, 146);
        p.lime(x1 - kWall + 1, f1, x1, g - 1, m.whitewash, 146);
        p.room(x0 + kWall, f1 + kSlab, x1 - kWall, g - 1, Plan::Back::Lime);
        p.door(x0, g, kWall, +1, m.tufa, true);
        p.door(x1 - kWall + 1, g, kWall, -1, m.tufa, true);
    }
    p.quoins(0, kWall - 1, roofY, g - 1, m.tufa);
    p.quoins(96 - kWall, 95, roofY, g - 1, m.tufa);
    // Left: a weaver's loom; right: the stairs, a barrel, a lamp.
    p.fill(8, g - 20, 9, g - 1, m.wallPlank, 110);
    p.fill(24, g - 20, 25, g - 1, m.wallPlank, 110);
    p.fill(8, g - 20, 25, g - 19, m.wallPlank, 130);
    for (int x = 10; x < 24; x += 2) p.fill(x, g - 18, x, g - 6, x % 4 ? m.backCloth : m.backGreen, 130);
    p.lantern(17, f1 + kSlab, 2);
    p.barrel(89, g);
    p.wallLamp(66, g - 22);
    // Upstairs across the whole width.
    const Span gap{69, 69 + kFlight - 1};
    p.lime(0, roofY, kWall - 1, f1 - 1, m.whitewash, 146);
    p.lime(96 - kWall, roofY, 95, f1 - 1, m.whitewash, 146);
    p.room(kWall, roofY + kSlab, 95 - kWall, f1 - 1, Plan::Back::Lime);
    p.floorSlab(0, 95, f1, m.whitewash, gap, 140);
    p.bed(6, f1, 20);
    p.table(48, f1, 14);
    p.candle(48, f1 - 9);
    p.jug(45, f1 - 9);
    p.backWindow(34, f1 - 22, 5, 10, m.backTufa, m.backGreen, false);
    p.backWindow(59, f1 - 22, 5, 10, m.backTufa, m.backGreen, false);
    p.wallLamp(78, f1 - 20);
    p.lime(0, roofY, 95, roofY + kSlab - 1, m.whitewash, 150);
    p.tileRoof(-2, 97, roofY - 1, roofY - 12);
    p.chimney(20, roofY - 6, 8);
    p.flight(gap.first, g, +1, m.stairsStone);
    return p.finish();
}

Blueprint palazzo(const MaterialTable& t, const Mats& m) {
    Plan p("Palazzo", "A noble house: honey stone portal and quoins, iron balconies off both upper doors, stairs to a painted hall", 96, 140, t, m, 1404);
    const int g = p.g();
    const int f1 = g - kStorey, f2 = f1 - kStorey, roofY = f2 - kStorey;
    const int x0 = 8, x1 = 87, L = x0 + kWall + 1, R = x1 - kWall - 1;  // inside: 12..83
    p.lime(x0, roofY, x0 + kWall, g - 1, m.whitewash, 144);
    p.lime(x1 - kWall, roofY, x1, g - 1, m.whitewash, 144);
    p.quoins(x0, x0 + kWall, roofY, g - 1, m.tufa);
    p.quoins(x1 - kWall, x1, roofY, g - 1, m.tufa);
    p.ashlar(x0, g - 8, x0 + kWall, g - 1, m.tufa, 130, 4, 6);
    p.ashlar(x1 - kWall, g - 8, x1, g - 1, m.tufa, 130, 4, 6);
    for (int floorY : {g, f1, f2}) p.room(L, floorY - kStorey + kSlab, R, floorY - 1, Plan::Back::Lime);
    const Span gap1{24, 24 + kFlight - 1}, gap2{70 - kFlight + 1, 70};
    p.floorSlab(L, R, f1, m.whitewash, gap1, 140);
    p.floorSlab(L, R, f2, m.whitewash, gap2, 140);
    p.terrace(x0, x1, roofY, 5);
    // Ground floor: the entrance hall, a stone basin, a lamp.
    p.door(x0, g, kWall + 1, +1, m.tufa, true);
    p.door(x1 - kWall, g, kWall + 1, -1, m.tufa, true);
    p.lantern(52, f1 + kSlab, 6);
    p.fill(58, g - 8, 70, g - 1, m.backTufa, 130);
    p.fill(59, g - 7, 69, g - 4, m.backGlass, 90);
    p.fill(63, g - 18, 65, g - 9, m.backTufa, 150);
    p.archRing(48, f1 + 18, 34, 12, m.backTufa, 150);
    // First floor, the painted hall, with a balcony off each side door.
    for (int side : {0, 1}) {
        int wx = side ? x1 - kWall : x0;
        p.door(wx, f1, kWall + 1, side ? -1 : +1, m.tufa, false);
        int bx0 = side ? x1 + 1 : 0, bx1 = side ? 95 : x0 - 1;
        p.fill(bx0, f1, bx1, f1 + 1, m.tufa, 150);
        for (int x = bx0; x <= bx1; ++x) p.put(x, f1 + 2, m.tufa, 110);
        for (int x = bx0; x <= bx1; x += 2) p.fill(x, f1 - 8, x, f1 - 1, m.backIron, 90);
        p.fill(bx0, f1 - 9, bx1, f1 - 9, m.backIron, 110);
    }
    p.hanging(46, f1 - 24, 18, 14, m.backCloth, m.gold);
    p.backWindow(20, f1 - 22, 5, 10, m.backTufa, m.backGreen, false);
    for (int y = f2 + kSlab; y < f2 + kSlab + 7; ++y) p.put(40, y, m.backIron, 100);
    p.fill(34, f2 + kSlab + 7, 46, f2 + kSlab + 7, m.backIron, 110);
    for (int cx = 34; cx <= 46; cx += 4) p.candle(cx, f2 + kSlab + 7);
    p.table(56, f1, 14);
    p.candle(52, f1 - 9);
    p.jug(58, f1 - 9);
    p.stool(66, f1);
    // Top floor: bedchamber and study.
    p.bed(14, f2, 20);
    p.table(42, f2, 10);
    p.candle(40, f2 - 9);
    p.shelf(72, f2 - 18, 12, false);
    p.backWindow(58, f2 - 21, 5, 10, m.backTufa, m.backGreen, false);
    p.chimney(78, roofY, 10);
    p.flowerPot(30, roofY, m.redCloth);
    p.flowerPot(60, roofY, m.redCloth);
    p.flight(gap1.first, g, +1, m.stairsStone);
    p.flight(gap2.second, f1, -1, m.stairsStone);
    return p.finish();
}

Blueprint cathedral(const MaterialTable& t, const Mats& m) {
    Plan p("Cathedral", "Romanesque: a honey stone front with a rose window, an arcaded nave, the great door and a side door", 140, 160, t, m, 1505);
    const int g = p.g();
    const int navTop = g - 64;
    p.ashlar(0, navTop - 30, 9, g - 1, m.tufa, 132, 4, 6);
    p.door(0, g, 10, +1, m.tufa, true);
    for (int k = 0; k < 4; ++k) p.fill(-1 + k, g - kDoorH - 4 - k, 10 - k, g - kDoorH - 4 - k, m.tufa, 150);
    p.lime(136 - kWall, navTop, 139, g - 1, m.whitewash, 146);
    p.door(136 - kWall, g, kWall + 1, -1, m.tufa, true);
    p.room(10, navTop + 1, 135 - kWall, g - 1, Plan::Back::Lime);
    // An arcade of round arches on honey stone columns along the far wall.
    for (int bx = 14; bx + 22 <= 132; bx += 24) {
        p.fill(bx, navTop + 26, bx + 2, g - 1, m.backTufa, 140);
        p.fill(bx + 22, navTop + 26, bx + 24, g - 1, m.backTufa, 140);
        p.fill(bx - 1, navTop + 26, bx + 3, navTop + 27, m.backTufa, 160);
        p.archRing(bx + 12, navTop + 26, 11, 11, m.backTufa, 150);
    }
    // The rose window, high on the far wall over the door.
    const int rx = 40, ry = navTop + 14;
    for (int y = ry - 12; y <= ry + 12; ++y) {
        for (int x = rx - 12; x <= rx + 12; ++x) {
            float d = std::hypot(static_cast<float>(x - rx), static_cast<float>(y - ry));
            if (d > 12.0f) continue;
            float a = std::atan2(static_cast<float>(y - ry), static_cast<float>(x - rx));
            bool spoke = std::fabs(std::sin(a * 6.0f)) < 0.18f && d > 3.0f;
            bool ring = d > 10.5f || (d > 4.5f && d < 5.5f);
            MaterialId use = (spoke || ring) ? m.backTufa : (d < 4.5f ? m.lamp : ((static_cast<int>(a * 3.0f) + 9) % 2 ? m.backCloth : m.backGlass));
            p.put(x, y, use, use == m.lamp ? 170 : 140);
        }
    }
    p.pews(52, g, 5, 11);
    p.fill(114, g - 9, 126, g - 1, m.backTufa, 160);
    p.hanging(115, g - 10, 11, 1, m.creamCloth, m.creamCloth);
    for (int cx = 115; cx <= 125; cx += 5) p.candle(cx, g - 10);
    p.fill(119, g - 30, 121, g - 13, m.gold, 140);
    p.fill(115, g - 26, 125, g - 25, m.gold, 150);
    for (int lx : {64, 94}) p.lantern(lx, navTop + 1, 10);
    // Terracotta roof over the nave; a stepped gable over the front.
    p.lime(10, navTop - 2, 136, navTop, m.whitewash, 150);
    p.tileRoof(8, 140, navTop - 3, navTop - 26);
    for (int k = 0; k < 28; ++k) p.fill(0, navTop - 30 + k, std::min(9, 2 + k / 3), navTop - 30 + k, m.tufa, 140);
    p.cross(5, navTop - 30, m.iron);
    return p.finish();
}

Blueprint belltower(const MaterialTable& t, const Mats& m) {
    Plan p("Bell tower", "Three flights of stairs inside up to the bells; a doorway each side at the foot; a tiled pyramid cap", 40, 186, t, m, 1606);
    const int g = p.g();
    const int floors = 3, L = kWall + 1, R = 39 - kWall - 1;  // inside: 4..35
    const int belfry = g - floors * kStorey, cap = belfry - 44;
    const Span up{L + 4, L + 4 + kFlight - 1}, down{R - 4 - kFlight + 1, R - 4};
    p.ashlar(0, cap, kWall, g - 1, m.tufa, 130, 4, 5);
    p.ashlar(39 - kWall, cap, 39, g - 1, m.tufa, 130, 4, 5);
    for (int s = 0; s < floors; ++s) {
        int floorY = g - s * kStorey;
        p.room(L, floorY - kStorey + kSlab, R, floorY - 1, Plan::Back::Lime);
        if (s > 0) p.floorSlab(L, R, floorY, m.whitewash, s % 2 ? up : down, 140);
        p.sideWindow(s % 2 ? 0 : 39 - kWall, floorY - 19, kWall + 1, 6, m.tufa);
    }
    p.door(0, g, kWall + 1, +1, m.tufa, true);
    p.door(39 - kWall, g, kWall + 1, -1, m.tufa, true);
    p.wallLamp(32, g - 20);
    // Belfry: open arches each side, the bell high up.
    p.floorSlab(L, R, belfry, m.tufa, up, 140);
    p.room(L, cap + 1, R, belfry - 1, Plan::Back::Lime);
    p.sideWindow(0, cap + 8, kWall + 1, 24, m.tufa);
    p.sideWindow(39 - kWall, cap + 8, kWall + 1, 24, m.tufa);
    p.fill(12, cap + 3, 27, cap + 4, m.timber, 110);
    p.dome(19.5f, cap + 16, 6.0f, 11.0f, m.gold, 0, 0, 140);
    p.fill(12, cap + 16, 27, cap + 17, m.gold, 120);
    p.fill(-1, cap - 3, 40, cap, m.tufa, 150);
    p.spire(19.5f, cap - 4, 21.0f, 30, m.terracotta, 128);
    p.cross(19, cap - 34, m.iron);
    for (int s = 0; s < floors; ++s) {
        int floorY = g - s * kStorey;
        if (s % 2 == 0) p.flight(up.first, floorY, +1, m.stairsStone);
        else p.flight(down.second, floorY, -1, m.stairsStone);
    }
    return p.finish();
}

Blueprint townGate(const MaterialTable& t, const Mats& m) {
    Plan p("Round tower and town gate", "A gate passage with a great door through the wall, into a round tower with stairs to the battlements", 104, 136, t, m, 1707);
    const int g = p.g();
    const int wallTop = g - 56;
    // The gate: a thick wall with an arched passage through it.
    p.ashlar(0, wallTop, 47, g - 1, m.tufa, 122, 5, 8);
    p.room(0, g - 30, 47, g - 1, Plan::Back::Lime);
    for (int y = g - 34; y < g - 30; ++y) {
        for (int x = 0; x <= 47; ++x) p.put(x, y, m.tufa, 150 + jitter(x, y, 6, 9));
    }
    p.door(0, g, 3, +1, m.tufa, true);
    p.battlements(-1, 48, wallTop, m.tufa, 4, 3, 5, 132);
    p.fill(18, g - 46, 29, g - 38, m.tufa, 160);  // a carved coat of arms
    p.fill(20, g - 45, 27, g - 39, m.blueCloth, 130);
    p.fill(23, g - 44, 24, g - 40, m.gold, 150);
    p.lantern(24, g - 30, 2);
    // The round tower: thick walls shaded round.
    const int tx0 = 48, tx1 = 103, L = tx0 + kWall + 1, R = tx1 - kWall - 1;  // inside: 52..99
    const int top = g - 3 * kStorey;
    for (int y = top - 2; y < g; ++y) {
        for (int x = tx0; x <= tx1; ++x) {
            if (x >= L && x <= R) continue;
            float u = (x + 0.5f - (tx0 + tx1) * 0.5f) / ((tx1 - tx0) * 0.5f);
            p.put(x, y, m.tufa, 150 - static_cast<int>(u * 34.0f) + ((y - g) % 5 == 0 ? -16 : 0) + jitter(x, y, 6, 3));
        }
    }
    const Span gap1{L + 4, L + 4 + kFlight - 1}, gap2{R - 9 - kFlight + 1, R - 9};
    for (int s = 0; s < 3; ++s) {
        int floorY = g - s * kStorey;
        p.room(L, floorY - kStorey + kSlab, R, floorY - 1, Plan::Back::Lime);
        p.sideWindow(tx1 - kWall, floorY - 19, kWall + 1, 6, m.tufa);
    }
    p.floorSlab(L, R, g - kStorey, m.tufa, gap1, 140);
    p.floorSlab(L, R, g - 2 * kStorey, m.tufa, gap2, 140);
    p.floorSlab(tx0, tx1, top, m.tufa, gap1, 150);
    p.battlements(tx0 - 1, tx1 + 1, top - 1, m.tufa, 4, 3, 5, 134);
    p.door(tx0, g, kWall + 1, +1, m.tufa, true);
    p.door(tx1 - kWall, g, kWall + 1, -1, m.tufa, true);
    // Guardroom: a rack of spears, a lamp; a cot and a chest above.
    for (int x = 82; x <= 92; x += 3) p.fill(x, g - 22, x, g - 6, m.wallPlank, 120);
    p.fill(81, g - 18, 93, g - 18, m.wallPlank, 140);
    p.lantern(80, g - kStorey + kSlab, 4);
    p.crate(93, g - kStorey, 6);
    p.wallLamp(58, g - 2 * kStorey - 18);
    for (int y = top - 22; y < top - 1; ++y) p.put(88, y, m.backIron, 100);
    p.pennant(88, top - 22, 12, m.blueCloth);
    p.flight(gap1.first, g, +1, m.stairsStone);
    p.flight(gap2.second, g - kStorey, -1, m.stairsStone);
    p.flight(gap1.first, g - 2 * kStorey, +1, m.stairsStone);
    return p.finish();
}

Blueprint chapelWithCupola(const MaterialTable& t, const Mats& m) {
    Plan p("Chapel with a cupola", "A small white church with a bell gable and a lime-washed dome; a door each side", 64, 104, t, m, 1808);
    const int g = p.g();
    const int top = g - 40;
    p.lime(0, top, kWall, g - 1, m.whitewash, 148);
    p.lime(63 - kWall, top, 63, g - 1, m.whitewash, 148);
    p.room(kWall + 1, top + 1, 62 - kWall, g - 1, Plan::Back::Lime);
    p.door(0, g, kWall + 1, +1, m.tufa, true);
    p.door(63 - kWall, g, kWall + 1, -1, m.tufa, true);
    p.fill(26, g - 9, 38, g - 1, m.backTufa, 150);
    p.fill(27, g - 30, 37, g - 12, m.backTufa, 130);
    p.fill(28, g - 29, 36, g - 13, m.blueCloth, 120);
    p.fill(31, g - 26, 33, g - 16, m.gold, 150);
    for (int cx = 27; cx <= 37; cx += 5) p.candle(cx, g - 9);
    p.lantern(32, top + 1, 8);
    p.pews(10, g, 1, 12);
    p.pews(44, g, 1, 12);
    p.lime(-1, top - 2, 64, top, m.whitewash, 150);
    p.fill(-1, top - 3, 64, top - 3, m.tufa, 150);
    p.lime(20, top - 12, 43, top - 4, m.whitewash, 150);
    for (int wx = 24; wx <= 38; wx += 7) p.backWindow(wx, top - 11, 2, 5, m.backTufa, 0, true);
    p.dome(31.5f, top - 12, 13.0f, 15.0f, m.whitewash, 0, 0, 150);
    p.cross(31, top - 27, m.iron);
    p.lime(0, top - 22, 11, top - 4, m.whitewash, 148);
    p.clearRect(3, top - 18, 8, top - 8);
    p.fill(4, top - 16, 7, top - 12, m.gold, 140);
    for (int i = 0; i < 4; ++i) p.fill(i, top - 23 - i, 11 - i, top - 23 - i, m.tufa, 140);
    p.cross(5, top - 26, m.iron);
    return p.finish();
}

}  // namespace

std::vector<Blueprint> ordaranBuildings(const MaterialTable& t) {
    Mats m = lookup(t);
    return {harbourWarehouse(t, m), narrowTownhouse(t, m), merchantHouse(t, m), chapel(t, m),
            domedExchange(t, m),    lighthouse(t, m),      pierAndCrane(t, m),  castleOrdaran(t, m)};
}

std::vector<Blueprint> levencordBuildings(const MaterialTable& t) {
    Mats m = lookup(t);
    return {whiteHouse(t, m), stairHouse(t, m), archHouse(t, m), palazzo(t, m),
            cathedral(t, m),  belltower(t, m),  townGate(t, m),  chapelWithCupola(t, m)};
}

}  // namespace game
