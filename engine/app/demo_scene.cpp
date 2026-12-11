#include "engine/app/demo_scene.h"

namespace lethyan {

namespace {

void fill(Engine& engine, int x0, int y0, int x1, int y1, const char* material) {
    MaterialId id = engine.materials().find(material);
    if (id == MaterialTable::kNotFound) return;
    for (int y = y0; y <= y1; ++y) {
        for (int x = x0; x <= x1; ++x) engine.world().paint(x, y, id);
    }
}

void box(Engine& engine, float x, float y, int w, int h, const char* material, float angle) {
    MaterialId id = engine.materials().find(material);
    if (id == MaterialTable::kNotFound) return;
    engine.physics().createBox(x, y, w, h, id, angle);
}

}  // namespace

void buildDemoScene(Engine& engine) {
    const int W = kDemoWidth, H = kDemoHeight;
    engine.world().ensureRegion(RectI{0, 0, W - 1, H - 1});

    // Ground and side walls.
    fill(engine, 0, H - 20, W - 1, H - 1, "rock");
    fill(engine, 0, 0, 7, H - 1, "rock");
    fill(engine, W - 8, 0, W - 1, H - 1, "rock");

    // Pool on the left, held in by a low dam.
    fill(engine, 200, 300, 207, H - 21, "rock");
    fill(engine, 8, 322, 199, H - 21, "water");

    // Wooden shelf on the left wall above the pool, with sand on top.
    fill(engine, 8, 232, 118, 238, "wood");
    fill(engine, 36, 196, 84, 231, "sand");

    // Dune in the middle.
    fill(engine, 232, 318, 322, H - 21, "sand");

    // A rock cup of oil on a ledge.
    fill(engine, 338, 284, 424, 290, "rock");
    fill(engine, 338, 268, 343, 283, "rock");
    fill(engine, 419, 268, 424, 283, "rock");
    fill(engine, 344, 272, 418, 283, "oil");

    // Lava pit on the right, with a block of ice hanging above it.
    fill(engine, 436, 322, 443, H - 21, "rock");
    fill(engine, 604, 322, 611, H - 21, "rock");
    fill(engine, 444, 334, 603, H - 21, "lava");
    fill(engine, 500, 236, 540, 258, "ice");

    // Rigid bodies: wood floats, steel sinks, the rest lands on sand and rock.
    box(engine, 150.0f, 280.0f, 26, 18, "wood", 0.25f);
    box(engine, 185.0f, 270.0f, 14, 14, "steel", 0.10f);
    box(engine, 60.0f, 150.0f, 22, 16, "wood", -0.30f);
    box(engine, 270.0f, 240.0f, 28, 18, "wood", 0.40f);
    box(engine, 300.0f, 200.0f, 16, 16, "rock", 0.80f);
    box(engine, 380.0f, 220.0f, 40, 8, "wood", 0.05f);
}

}  // namespace lethyan
