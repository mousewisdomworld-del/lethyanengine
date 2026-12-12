// Headless tests for the game demo: the Game class has no window or graphics
// dependency, so it can be driven tick by tick with scripted input.

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <functional>
#include <sstream>
#include <string>
#include <vector>

#include "game/game.h"
#include "game/hud.h"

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

// Camp x to world x.
float C(float campX) {
    return static_cast<float>(kCampX) + campX;
}

// Holds a direction until x passes targetX, jumping whenever the way is
// blocked (the brazier, a log, a barrel), the way a player would.
void travel(Game& game, int dir, float targetX, int maxTicks, bool run = false) {
    Input hold;
    hold.right = dir > 0;
    hold.left = dir < 0;
    hold.run = run;
    int stuck = 0;
    for (int i = 0; i < maxTicks; ++i) {
        float x = game.playerPosition().x;
        if ((dir > 0 && x >= targetX) || (dir < 0 && x <= targetX)) return;
        Input step = hold;
        if (stuck >= 3 && game.playerOnGround()) {
            step.jump = true;
            stuck = 0;
        }
        game.update(step);
        stuck = std::fabs(game.playerPosition().x - x) < 0.2f ? stuck + 1 : 0;
    }
}

// Input with the pointer over a point of the world.
Input pointerAt(Game& game, float worldX, float worldY) {
    Input in;
    Vec2 cam = game.camera();
    in.pointerInView = true;
    in.pointerX = worldX - cam.x;
    in.pointerY = worldY - cam.y;
    return in;
}

void selectItem(Game& game, Item item) {
    for (int i = 0; i < Inventory::kHotbar; ++i) {
        if (game.inventory().slot(i).item == item) game.inventory().select(i);
    }
}

// Draws the bow at a point for `ticks`, then lets go.
void shootAt(Game& game, float worldX, float worldY, int ticks = 40) {
    for (int i = 0; i < ticks; ++i) {
        Input in = pointerAt(game, worldX, worldY);
        in.use = i == 0;
        in.useHeld = true;
        game.update(in);
    }
    game.update(pointerAt(game, worldX, worldY));  // released
}

// Drags whatever is in one inventory slot onto another with the pointer.
void dragSlot(Game& game, int from, int to) {
    int x = 0, y = 0;
    hud::slotOrigin(game.inventory(), from, x, y);
    Input press;
    press.pointerInView = true;
    press.pointerX = x + 10.0f;
    press.pointerY = y + 10.0f;
    press.pointerPressed = press.use = press.useHeld = true;
    game.update(press);
    hud::slotOrigin(game.inventory(), to, x, y);
    Input release;
    release.pointerInView = true;
    release.pointerX = x + 10.0f;
    release.pointerY = y + 10.0f;
    release.pointerReleased = true;
    game.update(release);
}

// Walks the rider to the horse and gets on.
void mountUp(Game& game) {
    travel(game, game.horsePosition().x > game.playerPosition().x ? 1 : -1, game.horsePosition().x - 6.0f, 600);
    run(game, 10);
    Input mount;
    mount.mount = true;
    press(game, mount);
    run(game, 40);
}

// The camp and a margin around it, where everything in these tests happens.
constexpr int kAreaX0 = kCampX - 300, kAreaX1 = kCampX + kCampW + 300, kAreaY0 = kCampY - 200, kAreaY1 = kCampY + 420;

int countBurning(Game& game) {
    int n = 0;
    for (int y = kAreaY0; y < kAreaY1; ++y) {
        for (int x = kAreaX0; x < kAreaX1; ++x) {
            const Cell* c = game.engine().world().cellPtr(x, y);
            if (c && c->burning()) ++n;
        }
    }
    return n;
}

int countCells(Game& game, const char* name, bool includeParticles = true) {
    MaterialId m = game.engine().materials().find(name);
    int n = 0;
    for (int y = kAreaY0; y < kAreaY1; ++y) {
        for (int x = kAreaX0; x < kAreaX1; ++x) {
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
    travel(game, 1, startX + 200.0f, 240, true);
    CHECK(game.horsePosition().x > startX + 80.0f);
    CHECK(std::fabs(game.playerPosition().x - game.horsePosition().x) < 0.5f);
    run(game, 90);  // let the horse stop

    press(game, mount);
    run(game, 40);
    CHECK(!game.mounted());
    CHECK(std::fabs(game.playerPosition().x - game.horsePosition().x) < 25.0f);

    // On foot again, the horse stays where it was left.
    float horseX = game.horsePosition().x;
    travel(game, -1, horseX - 40.0f, 300);
    CHECK(game.playerPosition().x < horseX - 30.0f);
    CHECK(std::fabs(game.horsePosition().x - horseX) < 0.5f);
}

void testHallWallsBlockTheRider() {
    // The hall spans camp x = 1022..1217. Its end wall stops the rider, on
    // foot and on horseback, however long they keep going and jumping.
    for (bool riding : {false, true}) {
        Game game(materials());
        if (riding) mountUp(game);
        CHECK(game.mounted() == riding);
        travel(game, 1, C(1300.0f), 900, true);
        float x = game.playerPosition().x;
        CHECK(x < C(1022.0f));
        CHECK(x > C(990.0f));  // and it did get all the way to the wall
    }
}

void testChestIsPassable() {
    // The chest (x = 693..711) is the one prop the rider walks through.
    Game game(materials());
    travel(game, 1, C(690.0f), 600);
    float lowest = 1e9f, highest = -1e9f;
    Input right;
    right.right = true;
    for (int i = 0; i < 80 && game.playerPosition().x < C(716.0f); ++i) {
        game.update(right);
        lowest = std::min(lowest, game.playerPosition().y);
        highest = std::max(highest, game.playerPosition().y);
    }
    CHECK(game.playerPosition().x >= C(716.0f));
    CHECK(lowest >= kCampGroundY - 1.0f);  // walked straight through, not over
    CHECK(highest <= kCampGroundY + 1.0f);

    // A barrel is not: walking on leans on it and shoves it along, but the
    // rider never ends up inside it.
    for (int i = 0; i < 90; ++i) {
        game.update(right);
        float nearest = 1e9f;
        for (const auto& body : game.engine().physics().bodies()) {
            float bx = game.engine().physics().position(*body).x;
            if (bx > C(725.0f) && bx < C(800.0f)) nearest = std::min(nearest, bx);
        }
        CHECK(nearest > game.playerPosition().x + 6.0f);  // half a barrel plus half the rider
    }
}

void testJumping() {
    Game game(materials());
    run(game, 20);
    // Without jumping, the brazier at x = 648 is in the way.
    Input right;
    right.right = true;
    run(game, 200, right);
    CHECK(game.playerPosition().x < C(646.0f));

    // A jump goes well over head height, and clears it.
    float ground = game.playerPosition().y, top = ground;
    Input jump = right;
    jump.jump = true;
    press(game, jump);
    for (int i = 0; i < 80; ++i) {
        game.update(right);
        top = std::min(top, game.playerPosition().y);
    }
    CHECK(ground - top > 22.0f);
    CHECK(game.playerPosition().x > C(655.0f));
    CHECK(game.playerOnGround());

    // The horse jumps too when ridden.
    mountUp(game);
    run(game, 30);
    ground = game.playerPosition().y;
    top = ground;
    Input hop;
    hop.jump = true;
    press(game, hop);
    for (int i = 0; i < 60; ++i) {
        game.update(Input{});
        top = std::min(top, game.horsePosition().y);
    }
    CHECK(ground - top > 22.0f);
}

void testHotbarScrolls() {
    Game game(materials());
    CHECK(game.inventory().held() == Item::Sword);
    Input wheel;
    wheel.scroll = 1;
    press(game, wheel);
    CHECK(game.inventory().held() == Item::Bow);
    press(game, wheel);
    CHECK(game.inventory().held() == Item::Vial);
    wheel.scroll = -3;
    press(game, wheel);
    CHECK(game.inventory().selected() == 8);  // wraps round
}

void testInventoryDragAndDrop() {
    Game game(materials());
    Inventory& inv = game.inventory();
    Input toggle;
    toggle.inventory = true;
    const int quiver = Inventory::kQuiver;

    // The bow starts with regular arrows in it; fire and bomb arrows are on the hotbar.
    CHECK(inv.bowArrow() == Item::Arrow && inv.quiver().count == 32);
    CHECK(inv.slot(3).item == Item::FireArrow && inv.slot(4).item == Item::BombArrow);

    // Closed, clicking the slots does nothing.
    dragSlot(game, 0, 5);
    CHECK(inv.slot(0).item == Item::Sword);

    press(game, toggle);
    CHECK(game.inventoryOpen());
    // Fire arrows dropped on the bow go into it; the arrows that were in it
    // come out to where the fire arrows were.
    dragSlot(game, 3, 1);
    CHECK(inv.bowArrow() == Item::FireArrow && inv.quiver().count == 12);
    CHECK(inv.slot(3).item == Item::Arrow && inv.slot(3).count == 32);
    CHECK(inv.slot(1).item == Item::Bow);
    // Dropped on the quiver slot itself: the same.
    dragSlot(game, 3, quiver);
    CHECK(inv.bowArrow() == Item::Arrow);
    CHECK(inv.slot(3).item == Item::FireArrow);
    // Out of the bow onto an empty slot, and back in, which frees the slot.
    dragSlot(game, quiver, 6);
    CHECK(inv.quiver().empty());
    CHECK(inv.slot(6).item == Item::Arrow && inv.slot(6).count == 32);
    dragSlot(game, 6, 1);
    CHECK(inv.bowArrow() == Item::Arrow && inv.quiver().count == 32);
    CHECK(inv.slot(6).empty());
    // Arrows cannot be swapped out of the quiver for something that is not arrows.
    dragSlot(game, quiver, 2);
    CHECK(inv.bowArrow() == Item::Arrow);
    CHECK(inv.slot(2).item == Item::Vial);
    // Two items swap.
    dragSlot(game, 0, 2);
    CHECK(inv.slot(0).item == Item::Vial);
    CHECK(inv.slot(2).item == Item::Sword);
    // Dropped outside the slots: it goes back.
    int x = 0, y = 0;
    hud::slotOrigin(inv, 4, x, y);
    Input grab;
    grab.pointerInView = true;
    grab.pointerX = x + 10.0f;
    grab.pointerY = y + 10.0f;
    grab.pointerPressed = grab.useHeld = true;
    press(game, grab);
    CHECK(inv.dragging());
    Input letGo;
    letGo.pointerInView = true;
    letGo.pointerX = 40.0f;
    letGo.pointerY = 40.0f;
    letGo.pointerReleased = true;
    press(game, letGo);
    CHECK(!inv.dragging());
    CHECK(inv.slot(4).item == Item::BombArrow && inv.slot(4).count == 6);

    // Clicking in the open inventory does not swing the sword.
    selectItem(game, Item::Sword);
    Input click = pointerAt(game, game.playerPosition().x + 50.0f, kCampGroundY - 10.0f);
    click.use = click.pointerPressed = click.useHeld = true;
    press(game, click);
    Canvas frame(Game::kViewW, Game::kViewH);
    hud::slotOrigin(inv, quiver, x, y);
    Input hover;
    hover.pointerInView = true;
    hover.pointerX = x + 10.0f;
    hover.pointerY = y + 10.0f;
    press(game, hover);
    game.render(frame);  // with the inventory open and a tooltip up
    press(game, toggle);
    CHECK(!game.inventoryOpen());
}

void testVialBreaksOnHardGround() {
    Game game(materials());
    run(game, 30);
    selectItem(game, Item::Vial);
    int waterBefore = countCells(game, "water"), glassBefore = countCells(game, "glass");

    Input toss = pointerAt(game, game.playerPosition().x - 70.0f, static_cast<float>(kCampGroundY - 2));
    toss.use = true;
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
    selectItem(game, Item::Vial);
    // The chest is a rigid body standing at x = 702.
    Input toss = pointerAt(game, C(702.0f), static_cast<float>(kCampGroundY - 6));
    toss.use = true;
    press(game, toss);
    run(game, 150);
    CHECK(game.vialsBroken() == 1);
}

void testVialSurvivesWater() {
    Game game(materials());
    run(game, 30);
    selectItem(game, Item::Vial);
    // Dig a pond into the ground to the left of the rider and fill it.
    World& world = game.engine().world();
    MaterialId water = materials().find("water");
    const int x0 = kCampX + 480, x1 = kCampX + 540, top = kCampGroundY, bottom = kCampGroundY + 30;
    for (int y = top - 6; y <= bottom; ++y) {
        for (int x = x0; x <= x1; ++x) world.setCell(x, y, Cell{});
    }
    for (int y = top + 2; y <= bottom; ++y) {
        for (int x = x0; x <= x1; ++x) world.paint(x, y, water);
    }
    run(game, 60);

    Input toss = pointerAt(game, C(510.0f), static_cast<float>(top + 4));
    toss.use = true;
    press(game, toss);
    run(game, 400);
    // Water is not hard: the vial plunges in, slows down and settles intact.
    CHECK(game.vialsBroken() == 0);
    CHECK(game.vialsInFlight() == 0);
}

void testSwordKnocksProps() {
    Game game(materials());
    // Walk up to the barrels at x = 742 and 756.
    travel(game, 1, C(730.0f), 600);
    run(game, 30);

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
    const PixelBody* barrel = nearestBody(C(742.0f));
    CHECK(barrel != nullptr);
    if (!barrel) return;
    Vec2 before = game.engine().physics().position(*barrel);
    float angleBefore = game.engine().physics().angle(*barrel);

    Input swing = pointerAt(game, C(760.0f), kCampGroundY - 10.0f);
    swing.use = true;
    press(game, swing);
    run(game, 40);
    Vec2 after = game.engine().physics().position(*barrel);
    float angleAfter = game.engine().physics().angle(*barrel);
    CHECK(after.x > before.x + 1.0f || std::fabs(angleAfter - angleBefore) > 0.05f);
}

void testBowShootsArrows() {
    Game game(materials());
    run(game, 20);
    selectItem(game, Item::Bow);
    Inventory& inv = game.inventory();
    CHECK(inv.quiver().count == 32);

    // A quick tap barely draws the bow and shoots nothing.
    Input tap = pointerAt(game, C(500.0f), kCampGroundY - 5.0f);
    tap.use = true;
    press(game, tap);
    press(game, pointerAt(game, C(500.0f), kCampGroundY - 5.0f));
    CHECK(game.arrowsShot() == 0);

    shootAt(game, C(520.0f), kCampGroundY - 4.0f);
    CHECK(game.arrowsShot() == 1);
    CHECK(inv.quiver().count == 31);
    CHECK(game.arrowsFlying() == 1);
    run(game, 150);
    CHECK(game.arrowsFlying() == 0);  // stuck in the ground

    // With none of the loaded kind left, the bow does not shoot.
    while (inv.takeArrow() != Item::None) {
    }
    shootAt(game, C(520.0f), kCampGroundY - 4.0f);
    CHECK(game.arrowsShot() == 1);
}

void testBombArrowsExplode() {
    Game game(materials());
    run(game, 20);
    selectItem(game, Item::Bow);
    Input toggle;
    toggle.inventory = true;
    press(game, toggle);
    dragSlot(game, 4, 1);  // bomb arrows into the bow
    press(game, toggle);
    CHECK(game.inventory().bowArrow() == Item::BombArrow);

    int earth = countCells(game, "soil", false) + countCells(game, "grass", false);
    shootAt(game, C(632.0f), static_cast<float>(kCampGroundY));
    for (int i = 0; i < 120 && game.explosions() == 0; ++i) game.update(Input{});
    CHECK(game.explosions() == 1);
    CHECK(game.inventory().count(Item::BombArrow) == 5);
    // It blew a hole in the ground (some of it is flying and will land again).
    CHECK(countCells(game, "soil", false) + countCells(game, "grass", false) < earth - 80);
    run(game, 300);
}

void testFireArrowsSetThingsAlight() {
    Game game(materials());
    // Up against the end wall of the hall, shoot into its timber post.
    travel(game, 1, C(1100.0f), 600);
    selectItem(game, Item::Bow);
    Input toggle;
    toggle.inventory = true;
    press(game, toggle);
    dragSlot(game, 3, 1);  // fire arrows into the bow
    press(game, toggle);
    CHECK(countBurning(game) == 0);
    shootAt(game, C(1023.0f), kCampGroundY - 18.0f, 30);
    run(game, 40);
    CHECK(game.arrowsShot() == 1);
    CHECK(countBurning(game) > 0);
}

const PixelBody* bodyTagged(Game& game, uint32_t tag) {
    for (const auto& body : game.engine().physics().bodies()) {
        if (body->tag == tag) return body.get();
    }
    return nullptr;
}

// Digs a hole in the world (camp coordinates, inclusive).
void dig(Game& game, int x0, int y0, int x1, int y1) {
    World& world = game.engine().world();
    for (int y = kCampY + y0; y <= kCampY + y1; ++y) {
        for (int x = kCampX + x0; x <= kCampX + x1; ++x) {
            const Cell* c = world.cellPtr(x, y);
            if (c && !c->rigid()) world.setCell(x, y, Cell{});
        }
    }
}

void testHallFallsWhenUndermined() {
    // The hall is one rigid body standing on its stone floor.
    Game game(materials());
    run(game, 60);
    const PixelBody* hall = bodyTagged(game, kHallTag);
    CHECK(hall != nullptr);
    if (!hall) return;
    CHECK(std::fabs(game.engine().physics().angle(*hall)) < 0.01f);
    // Pushing on its wall does not move it.
    Vec2 before = game.engine().physics().position(*hall);
    travel(game, 1, C(1100.0f), 600);
    run(game, 120, [] {
        Input in;
        in.right = true;
        return in;
    }());
    CHECK(std::fabs(game.engine().physics().position(*hall).x - before.x) < 1.0f);

    // Take the ground away from under the left two thirds: it tips into the hole.
    dig(game, 990, 250, 1160, 330);
    run(game, 240);
    hall = bodyTagged(game, kHallTag);
    CHECK(hall != nullptr);
    if (hall) CHECK(std::fabs(game.engine().physics().angle(*hall)) > 0.15f);
}

void testFlagFallsWhenUndermined() {
    Game game(materials());
    run(game, 60);
    auto flag = [&]() -> const PixelBody* {
        for (const auto& body : game.engine().physics().bodies()) {
            if (body->width == 22 && body->height == 66) return body.get();
        }
        return nullptr;
    };
    CHECK(flag() != nullptr);
    if (!flag()) return;
    CHECK(std::fabs(game.engine().physics().angle(*flag())) < 0.01f);
    // Dig away the ground under the left of its foot, past the pole.
    dig(game, 1398, 250, 1414, 300);
    run(game, 240);
    CHECK(flag() != nullptr);
    if (flag()) CHECK(std::fabs(game.engine().physics().angle(*flag())) > 0.3f);
}

// Rides the whole world, east to Levencord and west to the harbour of
// Ordaran, at a gallop. Every slope on the way can be ridden.
void testWorldCanBeCrossed() {
    Game game(materials());
    mountUp(game);
    CHECK(game.mounted());
    int ticks = 0;
    auto ride = [&](int dir, float targetX) {
        Input hold;
        hold.right = dir > 0;
        hold.left = dir < 0;
        hold.run = true;
        int stuck = 0;
        for (int i = 0; i < 60 * 240; ++i, ++ticks) {
            float x = game.playerPosition().x;
            if ((dir > 0 && x >= targetX) || (dir < 0 && x <= targetX)) return true;
            Input step = hold;
            if (stuck >= 3 && game.playerOnGround()) {
                step.jump = true;
                stuck = 0;
            }
            game.update(step);
            stuck = std::fabs(game.playerPosition().x - x) < 0.2f ? stuck + 1 : 0;
        }
        return false;
    };
    CHECK(ride(-1, 1400.0f));
    std::printf("      camp to Ordaran harbour at a gallop: %.0f s\n", ticks / 60.0);
    ticks = 0;
    CHECK(ride(1, C(500.0f)));
    std::printf("      and back to the camp: %.0f s\n", ticks / 60.0);
}

void testCampDoesNotBurnDownOnItsOwn() {
    Game game(materials());
    run(game, 30);  // bodies are drawn into the grid from the first tick on
    int thatch = countCells(game, "thatch"), cloth = countCells(game, "cloth_red") + countCells(game, "cloth_cream");
    run(game, 3600);  // a minute of campfire and brazier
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
    Input toggle;
    toggle.inventory = true;
    press(game, toggle);
    game.render(frame);
    opaque = 0;
    for (uint32_t pixel : frame.px) opaque += (pixel >> 24) == 0xFF ? 1 : 0;
    CHECK(opaque == frame.px.size());
}

// --- The building review street ----------------------------------------------

constexpr int kStreetY = kPlainY;  // the review street's ground

bool isBacking(const MaterialTable& mats, MaterialId m) {
    if (m == 0) return true;
    const std::string& name = mats[m].name;
    return name.rfind("back_", 0) == 0 || name == "wall_plank" || name == "lamplight";
}

int doorCells(Game& game, const Door& d) {
    const MaterialId door = materials().find("door");
    int n = 0;
    for (int y = d.y0; y < d.y0 + d.h; ++y) {
        for (int x = d.x0; x < d.x0 + d.w; ++x) {
            const Cell* c = game.engine().world().cellPtr(x, y);
            n += c && c->material == door ? 1 : 0;
        }
    }
    return n;
}

// The first door on the ground, in the left wall of a building (it opens
// into the room), with open street in front of it.
const Door* streetDoor(Game& game) {
    for (const Door& d : game.doors()) {
        if (d.hinge < 0 || d.w > 4 || d.y0 + d.h != kStreetY) continue;
        bool clear = true;
        for (int y = kStreetY - 22; y < kStreetY && clear; ++y) {
            for (int x = d.x0 - 14; x < d.x0 - 1 && clear; ++x) {
                const Cell* c = game.engine().world().cellPtr(x, y);
                clear = c && isBacking(materials(), c->material);
            }
        }
        if (clear) return &d;
    }
    return nullptr;
}

void testReviewStreetBuilds() {
    Game game(materials(), Game::Layout::Review);
    run(game, 60);
    CHECK(game.doors().size() >= 30);
    for (const Door& d : game.doors()) CHECK(!d.open && doorCells(game, d) == d.w * d.h);
    // Wooden parts are rigid bodies: the pier, the crane, the timber floors.
    CHECK(game.engine().physics().bodies().size() >= 4);
    // And they stand where they were put.
    std::vector<Vec2> before;
    for (const auto& body : game.engine().physics().bodies()) before.push_back(game.engine().physics().position(*body));
    run(game, 300);
    size_t i = 0;
    for (const auto& body : game.engine().physics().bodies()) {
        if (i >= before.size()) break;
        Vec2 now = game.engine().physics().position(*body);
        CHECK(std::fabs(now.x - before[i].x) < 2.0f && std::fabs(now.y - before[i].y) < 2.0f);
        ++i;
    }
    Canvas frame(Game::kViewW, Game::kViewH);
    game.render(frame);
    size_t opaque = 0;
    for (uint32_t pixel : frame.px) opaque += (pixel >> 24) == 0xFF ? 1 : 0;
    CHECK(opaque == frame.px.size());
}

void testDoorsOpenAndClose() {
    Game game(materials(), Game::Layout::Review);
    run(game, 10);
    const Door* found = streetDoor(game);
    CHECK(found != nullptr);
    if (!found) return;
    const size_t index = static_cast<size_t>(found - game.doors().data());
    const Door& door = game.doors()[index];
    game.placePlayer(static_cast<float>(door.x0 - 12), static_cast<float>(kStreetY));
    // Closed, it stops the rider.
    Input right;
    right.right = true;
    run(game, 90, right);
    CHECK(game.playerPosition().x < door.x0);
    // E opens it, and he walks in.
    Input e;
    e.mount = true;
    press(game, e);
    CHECK(game.doors()[index].open);
    CHECK(doorCells(game, door) == 0);
    CHECK(!game.mounted());
    travel(game, 1, static_cast<float>(door.x0 + door.w + 5), 60);
    CHECK(game.playerPosition().x > door.x0 + door.w + 4);
    // E again shuts it behind him.
    run(game, 5);
    press(game, e);
    CHECK(!game.doors()[index].open);
    CHECK(doorCells(game, door) == door.w * door.h);
}

void testDoorsCanBeBroken() {
    Game game(materials(), Game::Layout::Review);
    run(game, 10);
    const Door* found = streetDoor(game);
    CHECK(found != nullptr);
    if (!found) return;
    const Door door = *found;
    game.placePlayer(static_cast<float>(door.x0 - 60), static_cast<float>(kStreetY));
    run(game, 10);
    selectItem(game, Item::Bow);
    Input toggle;
    toggle.inventory = true;
    press(game, toggle);
    dragSlot(game, 4, 1);  // bomb arrows into the bow
    press(game, toggle);
    shootAt(game, door.x0 + 1.0f, door.y0 + door.h * 0.5f);
    run(game, 120);
    CHECK(doorCells(game, door) < door.w * door.h / 2);
}

// The foot of a flight of stairs on the street floor that rises to the
// right, with room to stand to its left.
int stairFoot(Game& game) {
    const World& world = game.engine().world();
    auto stairs = [&](int x, int y) {
        const Cell* c = world.cellPtr(x, y);
        if (!c || c->material == 0) return false;
        const std::string& name = materials()[c->material].name;
        return name.rfind("stairs_", 0) == 0;
    };
    for (int x = 30; x < 4000; ++x) {
        if (!stairs(x, kStreetY - 3) || stairs(x - 1, kStreetY - 3) || !stairs(x + 2, kStreetY - 6) || stairs(x, kStreetY - 6)) continue;
        bool clear = true;
        for (int y = kStreetY - 21; y < kStreetY && clear; ++y) {
            for (int xx = x - 4; xx < x && clear; ++xx) {
                const Cell* c = world.cellPtr(xx, y);
                clear = c && isBacking(materials(), c->material);
            }
        }
        if (clear) return x;
    }
    return -1;
}

void testStairsAreClimbed() {
    Game game(materials(), Game::Layout::Review);
    run(game, 10);
    const int foot = stairFoot(game);
    CHECK(foot > 0);
    if (foot < 0) return;
    // Walking on without holding up passes under them.
    game.placePlayer(foot - 2.0f, static_cast<float>(kStreetY));
    Input right;
    right.right = true;
    run(game, 30, right);
    CHECK(game.playerPosition().y == kStreetY);
    CHECK(game.playerPosition().x > foot + 4);
    // Holding up climbs them to the floor above.
    game.placePlayer(foot - 2.0f, static_cast<float>(kStreetY));
    Input climb = right;
    climb.up = true;
    run(game, 150, climb);
    CHECK(game.playerPosition().y <= kStreetY - 27);
    // Down drops off them partway up.
    game.placePlayer(foot - 2.0f, static_cast<float>(kStreetY));
    run(game, 12, climb);
    CHECK(game.playerPosition().y < kStreetY - 6);
    Input down;
    down.down = true;
    run(game, 60, down);
    CHECK(game.playerPosition().y == kStreetY);
}

void testFireLightsTheDark() {
    Game game(materials(), Game::Layout::Review);
    run(game, 60);
    // A hearth in one of the houses: bright by the fire, dim in the earth below.
    const MaterialId ember = materials().find("ember");
    int hx = -1, hy = -1;
    for (int x = 0; x < 4000 && hx < 0; ++x) {
        for (int y = kStreetY - 40; y < kStreetY; ++y) {
            const Cell* c = game.engine().world().cellPtr(x, y);
            if (c && c->material == ember) {
                hx = x;
                hy = y;
                break;
            }
        }
    }
    CHECK(hx > 0);
    if (hx < 0) return;
    game.placePlayer(static_cast<float>(hx - 30), static_cast<float>(kStreetY));
    run(game, 30);
    Canvas frame(Game::kViewW, Game::kViewH);
    game.render(frame);
    Rgb fire = game.lightAt(hx + 2, hy - 3);
    Rgb room = game.lightAt(hx - 30, kStreetY - 40);
    Rgb deep = game.lightAt(hx, kStreetY + 40);
    CHECK(fire.r > 0.9f);
    CHECK(fire.r > room.r);
    CHECK(deep.r < 0.3f);
}

}  // namespace

int main() {
    struct Test {
        const char* name;
        std::function<void()> run;
    };
    const std::vector<Test> tests = {
        {"mount and dismount", testMountAndDismount},
        {"hall walls block the rider", testHallWallsBlockTheRider},
        {"chest is passable, barrels are not", testChestIsPassable},
        {"jumping", testJumping},
        {"hotbar scrolls", testHotbarScrolls},
        {"inventory drag and drop", testInventoryDragAndDrop},
        {"vial breaks on hard ground", testVialBreaksOnHardGround},
        {"vial breaks on props", testVialBreaksOnProps},
        {"vial survives water", testVialSurvivesWater},
        {"sword knocks props", testSwordKnocksProps},
        {"bow shoots arrows", testBowShootsArrows},
        {"hall falls when undermined", testHallFallsWhenUndermined},
        {"flag falls when undermined", testFlagFallsWhenUndermined},
        {"world can be crossed", testWorldCanBeCrossed},
        {"bomb arrows explode", testBombArrowsExplode},
        {"fire arrows set things alight", testFireArrowsSetThingsAlight},
        {"camp does not burn down on its own", testCampDoesNotBurnDownOnItsOwn},
        {"render fills the frame", testRenderFillsTheFrame},
        {"review street builds", testReviewStreetBuilds},
        {"doors open and close", testDoorsOpenAndClose},
        {"doors can be broken", testDoorsCanBeBroken},
        {"stairs are climbed", testStairsAreClimbed},
        {"fire lights the dark", testFireLightsTheDark},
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
