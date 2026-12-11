// Headless tests for the game demo: the Game class has no window or graphics
// dependency, so it can be driven tick by tick with scripted input.

#include <cmath>
#include <cstdio>
#include <fstream>
#include <functional>
#include <sstream>
#include <string>
#include <vector>

#include "game/game.h"

using namespace game;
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

std::string readFile(const std::string& path) {
    std::ifstream file(path, std::ios::binary);
    std::stringstream text;
    text << file.rdbuf();
    return text.str();
}

const MaterialTable& materials() {
    static MaterialTable table;
    static bool loaded = false;
    if (!loaded) {
        std::string error;
        std::string text = readFile(std::string(LETHYAN_DATA_DIR) + "/materials.ini") + "\n" +
                           readFile(std::string(LETHYAN_GAME_DATA_DIR) + "/game_materials.ini");
        if (!table.loadFromString(text, &error)) {
            std::printf("could not load materials: %s\n", error.c_str());
            std::exit(2);
        }
        loaded = true;
    }
    return table;
}

void run(Game& game, int ticks, const Input& held = {}) {
    for (int i = 0; i < ticks; ++i) game.update(held);
}

void press(Game& game, const Input& once) {
    game.update(once);
}

// Walks the rider to the horse and gets on.
void mountUp(Game& game) {
    Input right;
    right.right = true;
    for (int i = 0; i < 400 && std::fabs(game.playerPosition().x - game.horsePosition().x) > 8.0f; ++i) game.update(right);
    Input mount;
    mount.mount = true;
    press(game, mount);
    run(game, 40);
}

int countCells(Game& game, const char* name, bool includeParticles = true) {
    MaterialId m = game.engine().materials().find(name);
    int n = 0;
    for (int y = 0; y < kWorldH; ++y) {
        for (int x = 0; x < kWorldW; ++x) {
            const Cell* c = game.engine().world().cellPtr(x, y);
            if (c && c->material == m) ++n;
        }
    }
    if (includeParticles) {
        for (const Particle& p : game.engine().particles().particles()) n += p.cell.material == m ? 1 : 0;
    }
    return n;
}

// ---------------------------------------------------------------------------

void testMountAndDismount() {
    Game game(materials());
    run(game, 10);
    CHECK(!game.mounted());

    // Too far from the horse: E does nothing.
    Input mount;
    mount.mount = true;
    press(game, mount);
    run(game, 40);
    CHECK(!game.mounted());

    mountUp(game);
    CHECK(game.mounted());

    // Mounted, the movement keys ride the horse, and the rider goes with it.
    float startX = game.horsePosition().x;
    Input right;
    right.right = true;
    right.run = true;
    run(game, 60, right);
    CHECK(game.horsePosition().x > startX + 80.0f);
    CHECK(std::fabs(game.playerPosition().x - game.horsePosition().x) < 0.5f);
    run(game, 60);  // let the horse stop

    press(game, mount);
    run(game, 40);
    CHECK(!game.mounted());
    CHECK(std::fabs(game.playerPosition().x - game.horsePosition().x) < 10.0f);

    // On foot again, the horse stays where it was left.
    float horseX = game.horsePosition().x;
    Input left;
    left.left = true;
    run(game, 60, left);
    CHECK(game.playerPosition().x < horseX - 30.0f);
    CHECK(std::fabs(game.horsePosition().x - horseX) < 0.5f);
}

void testRiderPassesThroughTheHall() {
    Game game(materials());
    mountUp(game);
    Input left;
    left.left = true;
    left.run = true;
    run(game, 420, left);
    // The hall spans x = 262..457; the rider started to the right of it.
    CHECK(game.horsePosition().x < 230.0f);
}

void testVialBreaksOnHardGround() {
    Game game(materials());
    run(game, 30);
    int waterBefore = countCells(game, "water"), glassBefore = countCells(game, "glass");

    Input toss;
    toss.throwVial = true;
    toss.aimed = true;
    toss.aimX = game.playerPosition().x - 70.0f;
    toss.aimY = static_cast<float>(kGroundY - 2);
    press(game, toss);
    run(game, 20);
    CHECK(game.vialsInFlight() == 1);  // released partway through the throw
    run(game, 120);
    CHECK(game.vialsBroken() == 1);
    CHECK(game.vialsInFlight() == 0);
    // The water that was in it and the shards of glass are now real cells.
    CHECK(countCells(game, "water") + countCells(game, "steam") == waterBefore + 30);
    CHECK(countCells(game, "glass") == glassBefore + 10);
}

void testVialBreaksOnProps() {
    Game game(materials());
    run(game, 30);
    // The chest is a rigid body standing at x = 702.
    Input toss;
    toss.throwVial = true;
    toss.aimed = true;
    toss.aimX = 702.0f;
    toss.aimY = static_cast<float>(kGroundY - 6);
    press(game, toss);
    run(game, 150);
    CHECK(game.vialsBroken() == 1);
}

void testVialSurvivesWater() {
    Game game(materials());
    run(game, 30);
    // Dig a pond into the ground to the left of the rider and fill it.
    World& world = game.engine().world();
    MaterialId water = materials().find("water");
    const int x0 = 480, x1 = 540, top = kGroundY, bottom = kGroundY + 30;
    for (int y = top - 6; y <= bottom; ++y) {
        for (int x = x0; x <= x1; ++x) world.setCell(x, y, Cell{});
    }
    for (int y = top + 2; y <= bottom; ++y) {
        for (int x = x0; x <= x1; ++x) world.paint(x, y, water);
    }
    run(game, 60);

    Input toss;
    toss.throwVial = true;
    toss.aimed = true;
    toss.aimX = 510.0f;
    toss.aimY = static_cast<float>(top + 4);
    press(game, toss);
    run(game, 400);
    // Water is not hard: the vial plunges in, slows down and settles intact.
    CHECK(game.vialsBroken() == 0);
    CHECK(game.vialsInFlight() == 0);
}

void testSwordKnocksProps() {
    Game game(materials());
    // Walk up to the barrels at x = 742 and 756.
    Input right;
    right.right = true;
    for (int i = 0; i < 600 && game.playerPosition().x < 727.0f; ++i) game.update(right);
    run(game, 20);

    auto nearestBody = [&](float x) {
        const PixelBody* best = nullptr;
        float bestDistance = 1e9f;
        for (const auto& body : game.engine().physics().bodies()) {
            float d = std::fabs(game.engine().physics().position(*body).x - x);
            if (d < bestDistance) {
                bestDistance = d;
                best = body.get();
            }
        }
        return best;
    };
    const PixelBody* barrel = nearestBody(742.0f);
    CHECK(barrel != nullptr);
    if (!barrel) return;
    Vec2 before = game.engine().physics().position(*barrel);
    float angleBefore = game.engine().physics().angle(*barrel);

    Input swing;
    swing.swing = true;
    press(game, swing);
    run(game, 40);
    Vec2 after = game.engine().physics().position(*barrel);
    float angleAfter = game.engine().physics().angle(*barrel);
    CHECK(after.x > before.x + 1.0f || std::fabs(angleAfter - angleBefore) > 0.05f);
}

void testCampDoesNotBurnDownOnItsOwn() {
    Game game(materials());
    int thatch = countCells(game, "thatch"), cloth = countCells(game, "cloth_red") + countCells(game, "cloth_cream");
    run(game, 3600);  // a minute of campfire and torch
    CHECK(countCells(game, "thatch") == thatch);
    CHECK(countCells(game, "cloth_red") + countCells(game, "cloth_cream") == cloth);
    CHECK(countCells(game, "ash") == 0);
    CHECK(countCells(game, "flame") > 20);  // and the fires are still lit
}

void testRenderFillsTheFrame() {
    Game game(materials());
    run(game, 30);
    Canvas frame(Game::kViewW, Game::kViewH);
    game.render(frame);
    size_t opaque = 0;
    for (uint32_t pixel : frame.px) opaque += (pixel >> 24) == 0xFF ? 1 : 0;
    CHECK(opaque == frame.px.size());
}

}  // namespace

int main() {
    struct Test {
        const char* name;
        std::function<void()> run;
    };
    const std::vector<Test> tests = {
        {"mount and dismount", testMountAndDismount},
        {"rider passes through the hall", testRiderPassesThroughTheHall},
        {"vial breaks on hard ground", testVialBreaksOnHardGround},
        {"vial breaks on props", testVialBreaksOnProps},
        {"vial survives water", testVialSurvivesWater},
        {"sword knocks props", testSwordKnocksProps},
        {"camp does not burn down on its own", testCampDoesNotBurnDownOnItsOwn},
        {"render fills the frame", testRenderFillsTheFrame},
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
