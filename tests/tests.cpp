// Headless behaviour tests for the engine. No window, no graphics: each test
// builds a small world, runs it for a while and checks what came out.

#include <cmath>
#include <cstdio>
#include <functional>
#include <string>
#include <vector>

#include "engine/engine.h"
#include "engine/physics/contour.h"

using namespace lethyan;

namespace {

int g_failures = 0;

#define CHECK(condition)                                                              \
    do {                                                                              \
        if (!(condition)) {                                                           \
            std::printf("    FAILED %s:%d: %s\n", __FILE__, __LINE__, #condition);    \
            ++g_failures;                                                             \
        }                                                                             \
    } while (0)

const int kWidth = 256, kHeight = 192;  // 4 x 3 chunks

MaterialTable loadMaterials() {
    MaterialTable table;
    std::string error;
    if (!table.loadFromFile(std::string(LETHYAN_DATA_DIR) + "/materials.ini", &error)) {
        std::printf("could not load materials: %s\n", error.c_str());
        std::exit(2);
    }
    return table;
}

struct Sandbox {
    Engine engine;
    explicit Sandbox(unsigned threads = 1) : engine(loadMaterials(), EngineConfig{threads, 500.0f}) {
        engine.world().ensureRegion(RectI{0, 0, kWidth - 1, kHeight - 1});
    }
    MaterialId id(const char* name) const {
        MaterialId m = engine.materials().find(name);
        if (m == MaterialTable::kNotFound) {
            std::printf("unknown material %s\n", name);
            std::exit(2);
        }
        return m;
    }
    void fill(int x0, int y0, int x1, int y1, const char* name) {
        MaterialId m = id(name);
        for (int y = y0; y <= y1; ++y) {
            for (int x = x0; x <= x1; ++x) engine.world().paint(x, y, m);
        }
    }
    // Rock floor and side walls, leaving x in [8, 247] and y < 180 open.
    void basin() {
        fill(0, 180, kWidth - 1, kHeight - 1, "rock");
        fill(0, 0, 7, kHeight - 1, "rock");
        fill(kWidth - 8, 0, kWidth - 1, kHeight - 1, "rock");
    }
    void run(int steps) {
        for (int i = 0; i < steps; ++i) engine.step();
    }
    // Cells of a material in the grid plus those in flight as particles.
    int count(const char* name) {
        MaterialId m = id(name);
        int n = 0;
        for (int y = 0; y < kHeight; ++y) {
            for (int x = 0; x < kWidth; ++x) {
                const Cell* c = engine.world().cellPtr(x, y);
                if (c && c->material == m) ++n;
            }
        }
        for (const Particle& p : engine.particles().particles()) {
            if (p.cell.material == m) ++n;
        }
        return n;
    }
    double meanY(const char* name) {
        MaterialId m = id(name);
        double sum = 0;
        int n = 0;
        for (int y = 0; y < kHeight; ++y) {
            for (int x = 0; x < kWidth; ++x) {
                const Cell* c = engine.world().cellPtr(x, y);
                if (c && c->material == m) {
                    sum += y;
                    ++n;
                }
            }
        }
        return n ? sum / n : -1.0;
    }
    uint64_t hash() {
        uint64_t h = 1469598103934665603ull;
        for (int y = 0; y < kHeight; ++y) {
            for (int x = 0; x < kWidth; ++x) {
                const Cell* c = engine.world().cellPtr(x, y);
                uint64_t v = c->material | (uint64_t(c->temp) << 16) | (uint64_t(c->flags & (kFlagBurning | kFlagRigid)) << 24);
                h = (h ^ v) * 1099511628211ull;
            }
        }
        return h;
    }
};

// ---------------------------------------------------------------------------

void testMaterialsLoad() {
    MaterialTable table = loadMaterials();
    CHECK(table.find("sand") != MaterialTable::kNotFound);
    CHECK(table.find("nonsense") == MaterialTable::kNotFound);
    MaterialId water = table.find("water"), steam = table.find("steam");
    CHECK(table[water].phase == Phase::Liquid);
    CHECK(table[water].heatTo == steam);
    CHECK(table[steam].coolTo == water);

    // Reactions are found from either side, with the outputs swapped to match.
    MaterialId acid = table.find("acid"), rock = table.find("rock");
    const Reaction* forward = table.reaction(acid, rock);
    const Reaction* backward = table.reaction(rock, acid);
    CHECK(forward && backward);
    if (forward && backward) {
        CHECK(forward->a == acid && backward->a == rock);
        CHECK(forward->aOut == backward->bOut);
    }
    CHECK(table.reaction(water, rock) == nullptr);

    // Bad input is rejected with a message instead of half-loading.
    MaterialTable bad;
    std::string error;
    CHECK(!bad.loadFromString("[material x]\nphase = plasma\n", &error));
    CHECK(!error.empty());
    CHECK(!bad.loadFromString("[material x]\nphase = solid\nheat_to = missing\n", &error));
}

void testSandSettlesAndSleeps() {
    Sandbox s;
    s.basin();
    s.fill(100, 40, 139, 79, "sand");
    int before = s.count("sand");
    s.run(600);
    CHECK(s.count("sand") == before);
    // Nothing left hanging in the air.
    MaterialId sand = s.id("sand");
    int floating = 0;
    for (int y = 0; y < kHeight - 1; ++y) {
        for (int x = 0; x < kWidth; ++x) {
            const Cell* c = s.engine.world().cellPtr(x, y);
            if (c->material == sand && s.engine.world().cellPtr(x, y + 1)->material == 0) ++floating;
        }
    }
    CHECK(floating == 0);
    // A settled world costs nothing: every chunk is asleep.
    CHECK(s.engine.sim().activeChunks() == 0);
}

void testWaterLevelsAndSleeps() {
    Sandbox s;
    s.basin();
    s.fill(100, 60, 139, 179, "water");  // a tall column that has to spread across chunk borders
    int before = s.count("water");
    s.run(1500);
    CHECK(s.count("water") == before);

    MaterialId water = s.id("water");
    int lowest = kHeight, highest = 0;
    for (int x = 8; x < kWidth - 8; ++x) {
        int height = 0;
        for (int y = 0; y < 180; ++y) {
            if (s.engine.world().cellPtr(x, y)->material == water) ++height;
        }
        lowest = std::min(lowest, height);
        highest = std::max(highest, height);
    }
    CHECK(lowest > 0);
    CHECK(highest - lowest <= 3);
    CHECK(s.engine.sim().activeChunks() == 0);
}

void testDensityLayering() {
    Sandbox s;
    s.basin();
    s.fill(8, 150, 247, 179, "oil");    // light liquid at the bottom
    s.fill(8, 120, 247, 149, "water");  // heavier liquid on top of it
    s.fill(100, 60, 150, 80, "sand");   // and sand above both
    s.run(1500);
    // Oil ends up above water, sand below both.
    CHECK(s.meanY("oil") < s.meanY("water"));
    CHECK(s.meanY("sand") > s.meanY("water"));
}

void testLavaBoilsWater() {
    Sandbox s;
    s.basin();
    s.fill(60, 150, 200, 179, "water");
    s.fill(110, 60, 150, 100, "lava");
    int rockBefore = s.count("rock"), lavaBefore = s.count("lava");
    int steamPeak = 0;
    for (int i = 0; i < 20; ++i) {
        s.run(30);
        steamPeak = std::max(steamPeak, s.count("steam"));
    }
    CHECK(steamPeak > 0);                    // water flashed to steam...
    CHECK(s.count("rock") > rockBefore);     // ...and the lava it touched froze to rock
    CHECK(s.count("lava") < lavaBefore);
    // Nothing was created or destroyed, only converted.
    CHECK(s.count("rock") + s.count("lava") == rockBefore + lavaBefore);
}

void testWoodBurns() {
    Sandbox s;
    s.basin();
    s.fill(60, 140, 200, 147, "wood");
    s.fill(120, 130, 130, 139, "fire");
    int before = s.count("wood");
    s.run(900);
    CHECK(s.count("wood") < before / 2);
    CHECK(s.count("ash") > 0);
}

void testWaterPutsOutFlames() {
    // The same beam, but flooded: it must not catch fire.
    Sandbox s;
    s.basin();
    s.fill(60, 150, 200, 157, "wood");
    s.fill(8, 120, 247, 179, "water");  // only fills the empty cells around the beam
    int before = s.count("wood");
    s.fill(120, 100, 130, 119, "fire");
    s.run(600);
    CHECK(s.count("wood") == before);
}

void testContours() {
    // A plain rectangle: one loop, four corners, area w*h.
    {
        int w = 6, h = 4;
        std::vector<uint8_t> mask(w * h, 1);
        std::vector<Loop> loops = traceContours(mask, w, h);
        CHECK(loops.size() == 1);
        if (loops.size() == 1) {
            CHECK(loops[0].size() == 4);
            CHECK(std::fabs(signedArea(loops[0]) - w * h) < 1e-3f);
        }
    }
    // A ring: the outer loop is positive, the hole negative.
    {
        int w = 5, h = 5;
        std::vector<uint8_t> mask(w * h, 1);
        mask[2 * w + 2] = 0;
        std::vector<Loop> loops = traceContours(mask, w, h);
        CHECK(loops.size() == 2);
        float total = 0;
        for (const Loop& loop : loops) total += signedArea(loop);
        CHECK(std::fabs(total - (w * h - 1)) < 1e-3f);
    }
    // Two pixels touching only at a corner stay two separate outlines.
    {
        std::vector<uint8_t> mask = {1, 0, 0, 1};
        CHECK(traceContours(mask, 2, 2).size() == 2);
        std::vector<int> labels;
        CHECK(labelComponents(mask, 2, 2, labels) == 2);
    }
    // An L shape triangulates to exactly its own area.
    {
        int w = 8, h = 8;
        std::vector<uint8_t> mask(w * h, 0);
        for (int y = 0; y < h; ++y) {
            for (int x = 0; x < w; ++x) mask[y * w + x] = (x < 3 || y >= 5);
        }
        std::vector<Loop> loops = traceContours(mask, w, h);
        CHECK(loops.size() == 1);
        if (loops.size() == 1) {
            float area = 0;
            for (const Triangle& t : triangulate(simplifyLoop(loops[0], 1.0f))) {
                area += 0.5f * ((t.b.x - t.a.x) * (t.c.y - t.a.y) - (t.b.y - t.a.y) * (t.c.x - t.a.x));
            }
            CHECK(std::fabs(area - signedArea(loops[0])) < 1e-2f);
        }
    }
    // Simplifying a staircase diagonal keeps far fewer points than pixels.
    {
        int n = 24;
        std::vector<uint8_t> mask(n * n, 0);
        for (int y = 0; y < n; ++y) {
            for (int x = 0; x <= y; ++x) mask[y * n + x] = 1;
        }
        std::vector<Loop> loops = traceContours(mask, n, n);
        CHECK(loops.size() == 1);
        if (loops.size() == 1) {
            Loop simple = simplifyLoop(loops[0], 1.0f);
            CHECK(simple.size() >= 3 && simple.size() <= 6);
            CHECK(loops[0].size() > 40);
        }
    }
}

int rigidCells(Sandbox& s) {
    int n = 0;
    for (int y = 0; y < kHeight; ++y) {
        for (int x = 0; x < kWidth; ++x) {
            if (s.engine.world().cellPtr(x, y)->rigid()) ++n;
        }
    }
    return n;
}

void testBodyRestsOnTerrain() {
    Sandbox s;
    s.basin();
    PixelBody* box = s.engine.physics().createBox(128.0f, 80.0f, 20, 12, s.id("wood"), 0.0f);
    CHECK(box != nullptr);
    if (!box) return;
    s.run(400);
    Vec2 p = s.engine.physics().position(*box);
    // Resting on the floor at y = 180: centre half a box height above it.
    CHECK(std::fabs(p.y - (180.0f - 6.0f)) < 1.5f);
    CHECK(std::fabs(p.x - 128.0f) < 2.0f);
    CHECK(!s.engine.physics().awake(*box));
    // The body is in the grid as rigid cells, about one per bitmap pixel.
    int cells = rigidCells(s);
    CHECK(cells > 20 * 12 * 0.9 && cells < 20 * 12 * 1.1);
    // And it did not eat the floor.
    CHECK(s.engine.world().cellPtr(128, 181)->material == s.id("rock"));
}

void testBodyRestsOnSand() {
    Sandbox s;
    s.basin();
    s.fill(8, 150, 247, 179, "sand");
    int sandBefore = s.count("sand");
    PixelBody* box = s.engine.physics().createBox(128.0f, 60.0f, 20, 12, s.id("steel"), 0.0f);
    CHECK(box != nullptr);
    if (!box) return;
    s.run(500);
    Vec2 p = s.engine.physics().position(*box);
    CHECK(p.y < 150.0f);                     // powder holds even a heavy body up
    CHECK(s.count("sand") == sandBefore);    // and nothing was lost under it
}

void testWoodFloatsSteelSinks() {
    Sandbox s;
    s.basin();
    s.fill(8, 120, 247, 179, "water");  // surface at y = 120, floor at y = 180
    int waterBefore = s.count("water");
    PixelBody* wood = s.engine.physics().createBox(80.0f, 90.0f, 24, 16, s.id("wood"), 0.1f);
    PixelBody* steel = s.engine.physics().createBox(170.0f, 90.0f, 14, 14, s.id("steel"), 0.1f);
    CHECK(wood && steel);
    if (!wood || !steel) return;
    s.run(900);
    float woodY = s.engine.physics().position(*wood).y;
    float steelY = s.engine.physics().position(*steel).y;
    CHECK(woodY > 105.0f && woodY < 140.0f);   // bobbing at the surface
    CHECK(steelY > 165.0f);                    // on the bottom
    // Displaced water went somewhere else; it did not vanish.
    CHECK(s.count("water") == waterBefore);
}

void testBodySplitsWhenCut() {
    Sandbox s;
    s.basin();
    PixelBody* plank = s.engine.physics().createBox(128.0f, 170.0f, 60, 8, s.id("wood"), 0.0f);
    CHECK(plank != nullptr);
    if (!plank) return;
    s.run(200);
    CHECK(s.engine.physics().bodyCount() == 1);
    // Saw through the middle by erasing grid cells, as a digging tool would.
    for (int y = 150; y < 180; ++y) {
        for (int x = 126; x <= 130; ++x) {
            const Cell* c = s.engine.world().cellPtr(x, y);
            if (c && c->rigid()) s.engine.world().setCell(x, y, Cell{});
        }
    }
    s.run(5);
    CHECK(s.engine.physics().bodyCount() == 2);
    s.run(200);
    int cells = rigidCells(s);
    CHECK(cells > (60 - 5) * 8 * 0.9 && cells < (60 - 5) * 8 * 1.1);
}

void testBodyBurnsAway() {
    Sandbox s;
    s.basin();
    PixelBody* crate = s.engine.physics().createBox(128.0f, 170.0f, 16, 12, s.id("wood"), 0.0f);
    CHECK(crate != nullptr);
    s.run(120);  // let it land: it now sits on the floor, top edge at y = 168
    s.fill(112, 160, 143, 179, "fire");  // flames all around it
    s.run(1500);
    // Fire is ordinary cell simulation; the body just notices its pixels going.
    CHECK(s.engine.physics().bodyCount() == 0);
    CHECK(rigidCells(s) == 0);
}

void testPouredSandKeepsFalling() {
    // Hold a brush still and pour, the way the sandbox does. The stream
    // crosses chunk borders and lands on its own pile.
    Sandbox s(2);
    s.basin();
    MaterialId sand = s.id("sand");
    for (int tick = 0; tick < 150; ++tick) {
        for (int dy = -4; dy <= 4; ++dy) {
            for (int dx = -4; dx <= 4; ++dx) {
                if (dx * dx + dy * dy > 16) continue;
                const Cell* c = s.engine.world().cellPtr(126 + dx, 20 + dy);
                if (c && c->material == 0) s.engine.world().paint(126 + dx, 20 + dy, sand);
            }
        }
        s.engine.step();
    }
    int poured = s.count("sand");
    // A second after the pour stops, nothing may still be hanging in the air:
    // free fall from the brush to the pile takes less than half that.
    s.run(60);
    int hanging = 0;
    for (int y = 0; y < 110; ++y) {
        for (int x = 0; x < kWidth; ++x) {
            if (s.engine.world().cellPtr(x, y)->material == sand) ++hanging;
        }
    }
    CHECK(hanging == 0);
    CHECK(s.count("sand") == poured);
    // And the pile is a pile, not a spike: wider than it is tall.
    s.run(400);
    int top = kHeight, left = kWidth, right = 0;
    for (int y = 0; y < 180; ++y) {
        for (int x = 8; x < kWidth - 8; ++x) {
            if (s.engine.world().cellPtr(x, y)->material != sand) continue;
            top = std::min(top, y);
            left = std::min(left, x);
            right = std::max(right, x);
        }
    }
    CHECK(right - left > 180 - top);
    CHECK(s.engine.sim().activeChunks() == 0);
}

void testSplashFansOut() {
    Sandbox s;
    s.basin();
    s.fill(8, 130, 247, 179, "water");
    CHECK(s.engine.physics().createBox(128.0f, 10.0f, 22, 16, s.id("wood"), 0.2f) != nullptr);
    // Find the moment the crate hits and throws water up.
    size_t most = 0;
    int columns = 0;
    for (int tick = 0; tick < 90; ++tick) {
        s.engine.step();
        const auto& particles = s.engine.particles().particles();
        if (particles.size() <= most) continue;
        most = particles.size();
        std::vector<char> seen(kWidth, 0);
        columns = 0;
        for (const Particle& p : particles) {
            int x = static_cast<int>(p.x);
            if (x >= 0 && x < kWidth && !seen[x]) {
                seen[x] = 1;
                ++columns;
            }
        }
    }
    CHECK(most > 100);
    // The splash leaves the surface across a wide band on both sides of the
    // crate, not from one or two columns.
    CHECK(columns >= 20);
}

uint64_t runMixedScene(unsigned threads) {
    Sandbox s(threads);
    s.basin();
    s.fill(20, 20, 110, 90, "water");
    s.fill(130, 10, 190, 70, "sand");
    s.fill(200, 100, 240, 140, "lava");
    s.fill(40, 140, 120, 147, "wood");
    s.fill(60, 130, 70, 139, "fire");
    s.fill(150, 150, 220, 179, "oil");
    s.engine.physics().createBox(100.0f, 100.0f, 20, 14, s.id("wood"), 0.3f);
    s.run(400);
    return s.hash();
}

void testThreadsDoNotChangeTheResult() {
    // The checkerboard update must give the same world whether its chunks run
    // on one thread or many.
    uint64_t single = runMixedScene(1);
    CHECK(runMixedScene(4) == single);
    CHECK(runMixedScene(8) == single);
}

}  // namespace

int main() {
    struct Test {
        const char* name;
        std::function<void()> run;
    };
    const std::vector<Test> tests = {
        {"materials load", testMaterialsLoad},
        {"sand settles and sleeps", testSandSettlesAndSleeps},
        {"water levels and sleeps", testWaterLevelsAndSleeps},
        {"liquids and powders layer by density", testDensityLayering},
        {"lava boils water and freezes", testLavaBoilsWater},
        {"wood burns", testWoodBurns},
        {"water puts out flames", testWaterPutsOutFlames},
        {"contour tracing", testContours},
        {"body rests on terrain", testBodyRestsOnTerrain},
        {"body rests on sand", testBodyRestsOnSand},
        {"wood floats, steel sinks", testWoodFloatsSteelSinks},
        {"body splits when cut", testBodySplitsWhenCut},
        {"body burns away", testBodyBurnsAway},
        {"poured sand keeps falling", testPouredSandKeepsFalling},
        {"splash fans out", testSplashFansOut},
        {"threads do not change the result", testThreadsDoNotChangeTheResult},
    };

    int failedTests = 0;
    for (const Test& test : tests) {
        int before = g_failures;
        test.run();
        bool ok = g_failures == before;
        std::printf("[%s] %s\n", ok ? " ok " : "FAIL", test.name);
        if (!ok) ++failedTests;
    }
    std::printf("%zu tests, %d failed\n", tests.size(), failedTests);
    return failedTests == 0 ? 0 : 1;
}
