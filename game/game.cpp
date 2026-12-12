#include "game/game.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>

#include "engine/render/cell_color.h"
#include "game/hud.h"

namespace game {

#ifdef LETHYAN_PROFILE
struct ProfileClock {
    const char* name;
    std::chrono::steady_clock::time_point start = std::chrono::steady_clock::now();
    ~ProfileClock() {
        static double total[8] = {};
        static int calls[8] = {};
        static const char* names[8] = {};
        int i = 0;
        while (names[i] && names[i] != name) ++i;
        names[i] = name;
        total[i] += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
        if (++calls[i] % 300 == 0) std::fprintf(stderr, "%s %.3f ms\n", name, total[i] / calls[i]);
    }
};
#define PROFILE(n) ProfileClock profileClock_{n}
#else
#define PROFILE(n)
#endif

using namespace lethyan;

namespace {

constexpr float kPi = 3.14159265f;
constexpr float kCameraFeet = 205.0f;   // the view keeps the rider's feet this far from its top
constexpr float kGravity = 520.0f;      // for the rider, the horse, vials and arrows
constexpr float kBreakSpeed = 80.0f;    // a vial hitting something hard faster than this shatters
constexpr size_t kMaxVials = 48;
constexpr size_t kMaxArrows = 96;

// Collision boxes. The rider on foot is about 5 x 20 cells; the horse is
// as long as its body (head and tail stick out a little) and, ridden, as
// tall as the rider's helmet.
constexpr int kFootHalfWidth = 2, kFootHeight = 20, kFootLegsHalfWidth = 1, kFootLegs = 6;
constexpr int kHorseHalfWidth = 13, kHorseHeight = 26, kRiddenHeight = 34, kHorseLegsHalfWidth = 3, kHorseLegs = 13;
constexpr int kFootStep = 4, kHorseStep = 6;  // ledges this high are stepped onto without jumping
constexpr float kFootJump = 165.0f;           // about 26 cells high
constexpr float kHorseJump = 172.0f;          // about 28 cells high

constexpr float kBowDrawTime = 0.55f;
// Most push a rider on foot or a horse can give a prop in one tick, as an
// impulse. For scale: a barrel weighs about 120, the hall about 9000.
constexpr float kFootPush = 1000.0f, kHorsePush = 2500.0f;
constexpr int kBlastRadius = 13;

float smooth(float t) {
    t = std::clamp(t, 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

float approach(float value, float target, float step) {
    return value < target ? std::min(target, value + step) : std::max(target, value - step);
}

Vec2 rotate(Vec2 v, float angle) {
    float c = std::cos(angle), s = std::sin(angle);
    return Vec2{v.x * c - v.y * s, v.x * s + v.y * c};
}

}  // namespace

Game::Game(const MaterialTable& materials, Layout layout)
    : engine_(materials),
      sky_(kViewW, kViewH),
      farLayer_(640, kViewH),
      midLayer_(960, kViewH),
      hudScratch_(kViewW, kViewH) {
    const MaterialTable& mats = engine_.materials();
    water_ = mats.find("water");
    glass_ = mats.find("glass");
    flame_ = mats.find("flame");
    smoke_ = mats.find("woodsmoke");
    grass_ = mats.find("grass");
    chaff_ = mats.find("chaff");
    ash_ = mats.find("ash");
    clothRed_ = mats.find("cloth_red");
    clothCream_ = mats.find("cloth_cream");
    clothBlue_ = mats.find("cloth_blue");
    door_ = mats.find("door");
    glowcap_ = mats.find("glowcap");
    stoneStairs_ = mats.find("stairs_stone");
    woodStairs_ = mats.find("stairs_wood");
    darkStairs_ = mats.find("stairs_dark");

    // What every material is to the rider and to light.
    backing_.assign(mats.size(), false);
    for (const char* name : {"wall_plank", "lamplight", "back_stone", "back_lime", "back_daub", "back_glass", "back_clay",
                             "back_green", "back_cloth", "back_iron", "back_tufa"}) {
        MaterialId m = mats.find(name);
        if (m != MaterialTable::kNotFound) backing_[m] = true;
    }
    lightClass_.assign(mats.size(), kLightAir);
    emitColor_.assign(mats.size(), Rgb{});
    for (size_t i = 0; i < mats.size(); ++i) {
        const MaterialDef& def = mats[static_cast<MaterialId>(i)];
        if (i == 0) continue;
        if (backing_[i]) lightClass_[i] = kLightBacking;
        else if (def.phase == Phase::Liquid) lightClass_[i] = kLightLiquid;
        else if (def.phase == Phase::Solid || def.phase == Phase::Powder) lightClass_[i] = kLightSolid;
        if (static_cast<MaterialId>(i) == glowcap_) lightClass_[i] = kLightAir;  // small plants do not block light
        if (def.light) {
            float k = def.lightPower / 100.0f;
            emitColor_[i] = Rgb{((def.light >> 16) & 255) / 255.0f * k, ((def.light >> 8) & 255) / 255.0f * k, (def.light & 255) / 255.0f * k};
        }
    }

    opacity_.assign(mats.size(), 255);
    for (size_t i = 0; i < mats.size(); ++i) {
        const MaterialDef& def = mats[static_cast<MaterialId>(i)];
        if (def.phase != Phase::Gas) continue;
        bool burning = def.initTemp >= 200;  // flames glow, smoke and steam are thin
        opacity_[i] = burning ? 235 : 120;
    }

    if (layout == Layout::Review) buildReviewScene(engine_, scene_);
    else buildScene(engine_, scene_);
    paintBackdrops(sky_, farLayer_, midLayer_);
    refreshChestCells();

    player_.x = scene_.playerStartX;
    horse_.x = scene_.horseStartX;
    horse_.facing = -1;
    auto startHeight = [&](float x) { return static_cast<float>(scene_.surface[static_cast<size_t>(x)] - 30); };
    player_.y = dropTo(player_.x, startHeight(player_.x), Box{kFootHalfWidth, kFootHeight, kFootLegsHalfWidth, kFootLegs});
    horse_.y = dropTo(horse_.x, startHeight(horse_.x), Box{kHorseHalfWidth, kHorseHeight, kHorseLegsHalfWidth, kHorseLegs});
    player_.drawY = player_.y;
    horse_.drawY = horse_.y;
    camX_ = std::clamp(player_.x - kViewW * 0.5f, 0.0f, static_cast<float>(scene_.width - kViewW));
    camY_ = std::clamp(player_.y - kCameraFeet, 0.0f, static_cast<float>(kWorldH - kViewH));
}

void Game::placePlayer(float x, float y) {
    mounted_ = false;
    player_.x = x;
    player_.vx = player_.vy = 0.0f;
    player_.y = dropTo(x, y, Box{kFootHalfWidth, kFootHeight, kFootLegsHalfWidth, kFootLegs});
    player_.drawY = player_.y;
    player_.grounded = true;
    camX_ = std::clamp(player_.x - kViewW * 0.5f, 0.0f, static_cast<float>(scene_.width - kViewW));
    camY_ = std::clamp(player_.y - kCameraFeet, 0.0f, static_cast<float>(kWorldH - kViewH));
}

Vec2 Game::camera() const {
    return Vec2{std::floor(camX_), std::floor(camY_)};
}

size_t Game::vialsInFlight() const {
    size_t n = 0;
    for (const Vial& v : vials_) n += v.resting ? 0 : 1;
    return n;
}

size_t Game::arrowsFlying() const {
    size_t n = 0;
    for (const Arrow& a : arrows_) n += a.stuck ? 0 : 1;
    return n;
}

// ---------------------------------------------------------------------------
// The world as the rider and the horse feel it
// ---------------------------------------------------------------------------

void Game::refreshChestCells() {
    chestCells_.clear();
    for (const auto& body : engine_.physics().bodies()) {
        if (body->tag != kChestTag || !body->stamped) continue;
        for (const PixelBody::Stamp& s : body->stamps) {
            chestCells_.push_back(static_cast<uint32_t>(s.y) * kWorldW + static_cast<uint32_t>(s.x));
        }
    }
    std::sort(chestCells_.begin(), chestCells_.end());
}

bool Game::inChest(int x, int y) const {
    if (x < 0 || y < 0) return false;
    uint32_t key = static_cast<uint32_t>(y) * kWorldW + static_cast<uint32_t>(x);
    return std::binary_search(chestCells_.begin(), chestCells_.end(), key);
}

// Everything solid stops the rider and the horse: ground, the hall, the
// brazier and every loose prop, except the chest. Liquids, smoke and fire
// do not, nor do blades of grass or litter lying on the ground.
bool Game::solidAt(int x, int y, bool legs) const {
    const World& world = engine_.world();
    const Cell* cell = world.cellPtr(x, y);
    if (!cell) return true;
    if (cell->material == 0 || backing(cell->material)) return false;
    if (isStairs(cell->material)) {
        // Stairs: you stand on them, but walk under them, and through their
        // foot, unless you are climbing. They hold you up when they are
        // under your feet; the step in front of you stops your legs (and so
        // is stepped up onto) while you are on the stairs, or holding up
        // and walking toward where they rise. Holding down drops through.
        if (!legs) return false;
        if (stairFeet_ == kNoStairRule) return true;
        if (stairDrop_) return false;
        if (y >= stairFeet_) return true;
        if (y < stairFeet_ - 4) return false;
        return stairClimb_ || (upHeld_ && stairsRise(x, y, stairDir_));
    }
    // Hanging cloth (banners, flags) is pushed aside, and small plants are walked through.
    if (cell->material == clothRed_ || cell->material == clothCream_ || cell->material == clothBlue_ || cell->material == glowcap_) return false;
    if (cell->rigid()) return !inChest(x, y);
    Phase phase = engine_.materials()[cell->material].phase;
    if (phase == Phase::Liquid || phase == Phase::Gas) return false;
    if (cell->material == chaff_ || cell->material == glass_ || cell->material == ash_) return false;
    if (cell->material == grass_) {
        // Turf is ground; blades of grass standing up out of it are not.
        const Cell* below = world.cellPtr(x, y + 2);
        return below && below->material != 0 && below->material != grass_;
    }
    return true;
}

bool Game::stairsRise(int x, int y, int dir) const {
    if (dir == 0) return false;
    const World& world = engine_.world();
    auto stairAt = [&](int cx, int cy) {
        const Cell* c = world.cellPtr(cx, cy);
        return c && isStairs(c->material);
    };
    int top = y;
    while (stairAt(x, top - 1)) --top;
    for (int dx = 2; dx <= 3; ++dx) {
        for (int yy = top - 4; yy <= top - 2; ++yy) {
            if (stairAt(x + dir * dx, yy)) return true;
        }
    }
    return false;
}

bool Game::boxFree(float x, float y, Box box) const {
    const int cx = static_cast<int>(std::floor(x)), cy = static_cast<int>(std::floor(y));
    for (int yy = cy - box.height; yy < cy; ++yy) {
        bool legs = yy >= cy - box.footHeight;
        int hw = legs ? box.footHalfWidth : box.halfWidth;
        for (int xx = cx - hw; xx <= cx + hw; ++xx) {
            if (solidAt(xx, yy, legs)) return false;
        }
    }
    return true;
}

PixelBody* Game::bodyInBox(float x, float y, Box box, Vec2& contact) {
    const int cx = static_cast<int>(std::floor(x)), cy = static_cast<int>(std::floor(y));
    for (int yy = cy - box.height; yy < cy; ++yy) {
        bool legs = yy >= cy - box.footHeight;
        int hw = legs ? box.footHalfWidth : box.halfWidth;
        for (int xx = cx - hw; xx <= cx + hw; ++xx) {
            const Cell* cell = engine_.world().cellPtr(xx, yy);
            if (!cell || !cell->rigid() || !solidAt(xx, yy, legs)) continue;
            if (PixelBody* body = engine_.physics().bodyAt(xx, yy)) {
                contact = Vec2{xx + 0.5f, yy + 0.5f};
                return body;
            }
        }
    }
    return nullptr;
}

// Height of the ground near (x, yHint), for planting feet and hooves: the
// median over a few columns of the first solid cell found scanning down
// from `up` above the hint.
float Game::groundUnder(float x, float yHint, int up, int down, int halfWidth) const {
    int heights[9];
    int count = 0;
    halfWidth = std::clamp(halfWidth, 0, 4);
    const int baseX = static_cast<int>(std::floor(x)), baseY = static_cast<int>(std::floor(yHint));
    for (int dx = -halfWidth; dx <= halfWidth; ++dx) {
        int found = baseY + down + 1000;
        for (int y = baseY - up; y <= baseY + down; ++y) {
            if (solidAt(baseX + dx, y)) {
                found = y;
                break;
            }
        }
        heights[count++] = found;
    }
    // Insertion sort: at most nine values.
    for (int i = 1; i < count; ++i) {
        int value = heights[i], j = i - 1;
        for (; j >= 0 && heights[j] > value; --j) heights[j + 1] = heights[j];
        heights[j + 1] = value;
    }
    return static_cast<float>(heights[count / 2]);
}

float Game::dropTo(float x, float fromY, Box box) const {
    int y = static_cast<int>(std::floor(fromY));
    while (y < kWorldH && boxFree(x, static_cast<float>(y + 1), box)) ++y;
    return static_cast<float>(y);
}

void Game::steer(Mover& m, int dir, float maxSpeed, float accel, float brake, float dt) {
    if (dir != 0) {
        m.facing = dir;
        m.vx = approach(m.vx, dir * maxSpeed, accel * dt);
    } else {
        m.vx = approach(m.vx, 0.0f, brake * dt);
    }
}

PixelBody* Game::move(Mover& m, Box box, int stepUp, float dt, Vec2& contact) {
    PixelBody* blockedBy = nullptr;

    // Stair rules for this move: what is under the feet now holds, and the
    // steps ahead are climbed if already on the stairs.
    struct StairRule {
        Game& g;
        ~StairRule() { g.stairFeet_ = kNoStairRule; }
    } stairRule{*this};
    {
        const int cx = static_cast<int>(std::floor(m.x)), cy = static_cast<int>(std::floor(m.y));
        bool onStairs = false;
        for (int xx = cx - box.footHalfWidth; xx <= cx + box.footHalfWidth && !onStairs; ++xx) {
            const Cell* c = engine_.world().cellPtr(xx, cy);
            onStairs = c && isStairs(c->material);
        }
        stairFeet_ = cy;
        stairDir_ = m.vx > 0.0f ? 1 : (m.vx < 0.0f ? -1 : 0);
        stairClimb_ = onStairs;
        stairDrop_ = onStairs && downHeld_;
    }

    // Something moved into the body (a prop rolled onto it): climb out of
    // it if that is close, otherwise let it walk out on its own.
    bool embedded = !boxFree(m.x, m.y, box);
    if (embedded) {
        for (int k = 1; k <= 8; ++k) {
            if (boxFree(m.x, m.y - k, box)) {
                m.y -= static_cast<float>(k);
                embedded = false;
                break;
            }
        }
    }

    // Across, one cell at a time: walk on, step up a small ledge, or stop.
    const float target = std::clamp(m.x + m.vx * dt, 24.0f, static_cast<float>(scene_.width - 24));
    while (m.x != target) {
        float nx = std::fabs(target - m.x) <= 1.0f ? target : m.x + (target > m.x ? 1.0f : -1.0f);
        if (embedded || boxFree(nx, m.y, box)) {
            m.x = nx;
            continue;
        }
        int up = 0;
        if (m.grounded || m.vy >= 0.0f) {
            for (int k = 1; k <= stepUp && !up; ++k) {
                if (boxFree(nx, m.y - k, box)) up = k;
            }
        }
        if (up) {
            m.x = nx;
            m.y -= static_cast<float>(up);
            continue;
        }
        blockedBy = bodyInBox(nx, m.y, box, contact);
        m.vx = 0.0f;
        break;
    }

    // Down: follow the ground down small steps, or start to fall.
    if (m.grounded && boxFree(m.x, m.y + 1.0f, box)) {
        int down = 0;
        for (int k = 2; k <= stepUp + 1 && !down; ++k) {
            if (!boxFree(m.x, m.y + k, box)) down = k - 1;
        }
        if (down) m.y += static_cast<float>(down);
        else m.grounded = false;
    }
    if (!m.grounded) {
        m.vy = std::min(m.vy + kGravity * dt, 600.0f);
        float remaining = m.vy * dt;
        while (remaining != 0.0f) {
            float step = std::clamp(remaining, -1.0f, 1.0f);
            float ny = m.y + step;
            if (embedded || boxFree(m.x, ny, box)) {
                m.y = ny;
                remaining -= step;
                continue;
            }
            if (step > 0.0f) {
                m.y = std::floor(m.y);  // landed
                m.grounded = true;
            }
            m.vy = 0.0f;  // landed, or hit its head
            break;
        }
    }

    if (m.grounded) m.drawY += (m.y - m.drawY) * 0.45f;
    else m.drawY = m.y;
    return blockedBy;
}

// Walking into a loose prop leans on it: it is pushed toward walking pace,
// with no more force than a person (or a horse) has, so light things slide
// or tip over and heavy ones, such as the hall, do not move.
void Game::push(PixelBody* body, Vec2 contact, float speed) {
    if (!body || speed == 0.0f) return;
    PhysicsWorld& physics = engine_.physics();
    float want = std::clamp(speed, -70.0f, 70.0f);
    float dv = want - physics.velocity(*body).x;
    if (dv * want <= 0.0f) return;  // already moving away at least that fast
    const float strength = mounted_ ? kHorsePush : kFootPush;
    float impulse = std::clamp(physics.mass(*body) * dv * 0.2f, -strength, strength);
    physics.applyImpulse(*body, Vec2{impulse, 0.0f}, contact);
}

// ---------------------------------------------------------------------------
// Rider and horse
// ---------------------------------------------------------------------------

HorseState Game::horseState() const {
    HorseState h;
    h.x = horse_.x;
    h.y = horse_.drawY;
    h.facing = horse_.facing;
    h.speed = std::fabs(horse_.vx);
    h.phase = horsePhase_;
    h.gait = horseGait_;
    h.time = time_;
    h.headDip = headDip_;
    h.air = horseAir_;
    h.slope = horseSlope_;
    h.ridden = mounted_;
    return h;
}

PersonState Game::personState() const {
    PersonState s;
    s.time = time_;
    s.swing = swing_;
    s.throwing = throwing_;
    for (int i = 0; i < 4; ++i) s.cape[i] = cape_[i];

    switch (inventory_.held()) {
        case Item::Sword: s.held = Held::Sword; break;
        case Item::Bow: s.held = Held::Bow; break;
        case Item::Vial: s.held = Held::Vial; break;
        default: s.held = Held::None; break;
    }
    s.bowDraw = bowDraw_;
    s.aim = aim_;
    s.nocked = !inventory_.quiver().empty();
    s.vialInHand = s.held == Held::Vial && (throwing_ < 0.0f || !vialReleased_);

    if (hop_ >= 0.0f) {
        // An arc between the ground and the saddle.
        float e = smooth(hop_);
        s.x = hopFrom_.x + (hopTo_.x - hopFrom_.x) * e;
        s.y = hopFrom_.y + (hopTo_.y - hopFrom_.y) * e - 7.0f * std::sin(kPi * hop_);
        s.facing = player_.facing;
        s.airborne = true;
    } else if (mounted_) {
        HorsePose pose = horsePose(horseState());
        s.x = pose.saddle.x;
        s.y = pose.saddle.y;
        s.facing = horse_.facing;
        s.speed = std::fabs(horse_.vx);
        s.mounted = true;
    } else {
        s.x = player_.x;
        s.y = player_.drawY;
        s.facing = player_.facing;
        s.speed = std::fabs(player_.vx);
        s.phase = walkPhase_;
        s.airborne = !player_.grounded;
    }
    return s;
}

// ---------------------------------------------------------------------------
// Doors
// ---------------------------------------------------------------------------

const Door* Game::doorInReach() const {
    const Mover& actor = mounted_ ? horse_ : player_;
    const int reach = mounted_ ? kHorseHalfWidth + 6 : kFootHalfWidth + 7;
    const int height = mounted_ ? kRiddenHeight : kFootHeight;
    const World& world = engine_.world();
    const Door* best = nullptr;
    float bestDistance = 1e9f;
    for (const Door& door : scene_.doors) {
        // Standing beside the doorway, at its height.
        float centre = door.x0 + door.w * 0.5f;
        float gap = std::fabs(centre - actor.x) - door.w * 0.5f;
        if (gap > reach) continue;
        if (actor.y - height > door.y0 + door.h || actor.y < door.y0 + 4) continue;
        // A closed door with nothing left of it is no door.
        if (!door.open) {
            bool any = false;
            for (int y = door.y0; y < door.y0 + door.h && !any; ++y) {
                for (int x = door.x0; x < door.x0 + door.w && !any; ++x) {
                    const Cell* c = world.cellPtr(x, y);
                    any = c && c->material == door_;
                }
            }
            if (!any) continue;
        }
        if (gap < bestDistance) {
            bestDistance = gap;
            best = &door;
        }
    }
    return best;
}

void Game::toggleDoor(Door& door) {
    World& world = engine_.world();
    const int leafX = door.hinge > 0 ? door.x0 + door.w : door.x0 - 1;
    if (!door.open) {
        // Open: take the leaf out of the doorway and fold it against the jamb.
        door.present.assign(size_t(door.w) * door.h, 0);
        Cell leaf{};
        for (int y = door.y0; y < door.y0 + door.h; ++y) {
            for (int x = door.x0; x < door.x0 + door.w; ++x) {
                const Cell* c = world.cellPtr(x, y);
                if (!c || c->material != door_) continue;
                leaf = *c;
                door.present[size_t(y - door.y0) * door.w + (x - door.x0)] = 1;
                world.setCell(x, y, Cell{});
            }
        }
        door.underLeaf.clear();
        const MaterialId wall = engine_.materials().find("wall_plank");
        for (int y = door.y0; y < door.y0 + door.h; ++y) {
            const Cell* c = world.cellPtr(leafX, y);
            if (!c || (c->material != 0 && !backing(c->material))) continue;
            door.underLeaf.push_back({y, *c});
            Cell folded = world.makeCell(wall, world.rng());
            folded.shade = static_cast<uint8_t>(y % 4 == 0 ? 60 : 92);
            world.setCell(leafX, y, folded);
        }
        door.open = true;
        return;
    }
    // Close, unless someone is standing in the doorway.
    for (const Mover* m : {&player_, &horse_}) {
        const int hw = m == &horse_ ? kHorseHalfWidth : kFootHalfWidth;
        const int height = m == &horse_ ? (mounted_ ? kRiddenHeight : kHorseHeight) : kFootHeight;
        if (m == &player_ && mounted_) continue;
        bool overlapX = m->x + hw >= door.x0 && m->x - hw < door.x0 + door.w;
        bool overlapY = m->y > door.y0 && m->y - height < door.y0 + door.h;
        if (overlapX && overlapY) return;
    }
    for (const auto& [y, cell] : door.underLeaf) {
        const Cell* c = world.cellPtr(leafX, y);
        if (c && backing(c->material)) world.setCell(leafX, y, cell);
    }
    const Cell planks = world.makeCell(door_, world.rng());
    for (int y = door.y0; y < door.y0 + door.h; ++y) {
        for (int x = door.x0; x < door.x0 + door.w; ++x) {
            if (!door.present[size_t(y - door.y0) * door.w + (x - door.x0)]) continue;
            const Cell* c = world.cellPtr(x, y);
            if (!c || c->material != 0) continue;
            Cell plank = planks;
            plank.shade = static_cast<uint8_t>((x - door.x0) % 3 == 0 ? 70 : 104);
            world.setCell(x, y, plank);
        }
    }
    door.open = false;
}

Rgb Game::lightAt(int x, int y) const {
    return light_.at(static_cast<float>(x - lightX0_) + 0.5f, static_cast<float>(y - lightY0_) + 0.5f);
}

void Game::toggleMount() {
    HorsePose pose = horsePose(horseState());
    // The rider's ground point that puts the hips exactly on the saddle.
    Vec2 seat{pose.saddle.x, pose.saddle.y + 8.5f};
    const Box foot{kFootHalfWidth, kFootHeight, kFootLegsHalfWidth, kFootLegs};
    if (mounted_) {
        if (!horse_.grounded) return;
        // Step down behind the saddle, or wherever there is room.
        const float f = static_cast<float>(horse_.facing);
        for (float offset : {-3.0f, 3.0f, -12.0f, 12.0f, -20.0f, 20.0f}) {
            float landX = horse_.x + offset * f;
            if (!boxFree(landX, horse_.y, foot)) continue;
            mounted_ = false;
            hopMounting_ = false;
            hop_ = 0.0f;
            hopFrom_ = seat;
            hopTo_ = Vec2{landX, dropTo(landX, horse_.y, foot)};
            player_.facing = horse_.facing;
            player_.vx = 0.0f;
            return;
        }
    } else if (player_.grounded && horse_.grounded && std::fabs(player_.x - horse_.x) < 20.0f &&
               std::fabs(player_.y - horse_.y) < 14.0f) {
        hopMounting_ = true;
        hop_ = 0.0f;
        hopFrom_ = Vec2{player_.x, player_.y};
        hopTo_ = seat;
        player_.vx = 0.0f;
        player_.facing = horse_.facing;
    }
}

// The cape is four points, each easing toward a spot behind the shoulders.
// The faster the rider moves, the further back that spot is, and a ripple
// runs down it, so it hangs, trails and flutters without any keyframes.
void Game::updateCape(const PersonPose& pose, float vx) {
    const float f = static_cast<float>(mounted_ ? horse_.facing : player_.facing);
    float speed = std::fabs(vx);
    float stream = std::clamp(speed / 160.0f, 0.0f, 1.0f);
    Vec2 root{pose.shoulder.x - f, pose.shoulder.y + 0.5f};
    for (int i = 0; i < 4; ++i) {
        float k = static_cast<float>(i + 1);
        float ripple = std::sin(time_ * (5.0f + 6.0f * stream) - k * 1.2f) * (0.15f + 0.5f * stream) * k;
        Vec2 rest{root.x - f * (0.6f + 0.35f * k + 1.3f * stream * k) - vx * 0.003f * k,
                  root.y + (1.9f - 0.9f * stream) * k + ripple};
        if (!capeReady_) cape_[i] = rest;
        cape_[i].x += (rest.x - cape_[i].x) * 0.35f;
        cape_[i].y += (rest.y - cape_[i].y) * 0.35f;
    }
    capeReady_ = true;
}

// ---------------------------------------------------------------------------
// Inventory
// ---------------------------------------------------------------------------

void Game::handleInventory(const Input& input) {
    pointerInView_ = input.pointerInView;
    if (input.pointerInView) {
        pointerX_ = input.pointerX;
        pointerY_ = input.pointerY;
    }
    if (input.inventory) {
        inventoryOpen_ = !inventoryOpen_;
        if (!inventoryOpen_) inventory_.cancelDrag();
    }
    if (input.scroll != 0) inventory_.scroll(input.scroll);
    if (!inventoryOpen_) return;

    int slot = input.pointerInView ? hud::slotAt(inventory_, input.pointerX, input.pointerY, true) : -1;
    if (input.pointerPressed && slot >= 0) inventory_.beginDrag(slot);
    // Let go: drop it where the pointer is. (Also if the button came up
    // somewhere the release was not seen, such as outside the window.)
    if (inventory_.dragging() && (input.pointerReleased || !input.useHeld)) inventory_.drop(slot);
}

// ---------------------------------------------------------------------------
// Sword
// ---------------------------------------------------------------------------

// One cell touched by the blade.
void Game::sweepBladeCell(int x, int y, Vec2 tipVelocity) {
    World& world = engine_.world();
    Cell* cell = world.cellPtr(x, y);
    if (!cell || cell->material == 0 || backing(cell->material)) return;
    Rng& rng = world.rng();

    if (cell->rigid()) {
        // Knock the prop, once per swing.
        PixelBody* body = engine_.physics().bodyAt(x, y);
        if (!body || std::find(struck_.begin(), struck_.end(), body) != struck_.end()) return;
        struck_.push_back(body);
        float mass = engine_.physics().mass(*body);
        Vec2 push{std::clamp(tipVelocity.x * 0.4f, -150.0f, 150.0f), std::min(tipVelocity.y * 0.3f, 0.0f) - 60.0f};
        engine_.physics().applyImpulse(*body, Vec2{mass * push.x, mass * push.y}, Vec2{x + 0.5f, y + 0.5f});
        return;
    }

    MaterialId material = cell->material;
    Phase phase = engine_.materials()[material].phase;
    bool cuttable = material == grass_ || material == clothRed_ || material == clothCream_ || material == clothBlue_;
    bool loose = phase == Phase::Liquid || phase == Phase::Powder;
    if (!cuttable && !loose) return;

    // Grass and cloth are cut, water and sand are flung: either way the cell
    // leaves the grid and flies off along the stroke.
    Cell flying = material == grass_ ? world.makeCell(chaff_, rng) : *cell;
    world.setCell(x, y, Cell{});
    engine_.particles().spawn(x + 0.5f, y + 0.5f, tipVelocity.x * 0.3f + rng.range(-35.0f, 35.0f),
                              std::min(tipVelocity.y * 0.3f, 40.0f) - rng.range(20.0f, 90.0f), flying,
                              tipVelocity.x >= 0.0f ? 1 : -1);
}

void Game::applySword(const PersonPose& pose) {
    Vec2 hand = pose.handFront, tip = pose.swordTip;
    if (!bladeMoving_) {
        prevHand_ = hand;
        prevTip_ = tip;
        bladeMoving_ = true;
    }
    Vec2 tipVelocity{(tip.x - prevTip_.x) / kTick, (tip.y - prevTip_.y) / kTick};
    // The blade moves several cells per tick, so sweep the area between
    // where it was and where it is now.
    for (int j = 1; j <= 4; ++j) {
        float t = static_cast<float>(j) / 4.0f;
        Vec2 a{prevHand_.x + (hand.x - prevHand_.x) * t, prevHand_.y + (hand.y - prevHand_.y) * t};
        Vec2 b{prevTip_.x + (tip.x - prevTip_.x) * t, prevTip_.y + (tip.y - prevTip_.y) * t};
        for (float s = 0.2f; s <= 1.0f; s += 0.06f) {
            sweepBladeCell(static_cast<int>(std::floor(a.x + (b.x - a.x) * s)),
                           static_cast<int>(std::floor(a.y + (b.y - a.y) * s)), tipVelocity);
        }
    }
    prevHand_ = hand;
    prevTip_ = tip;
}

// ---------------------------------------------------------------------------
// Using what is in hand
// ---------------------------------------------------------------------------

void Game::useItems(const Input& input) {
    Mover& actor = mounted_ ? horse_ : player_;
    const Vec2 cam = camera();
    // Where the pointer is in the world. Without a pointer (J pressed with
    // the mouse outside the window), aim a little ahead and up.
    Vec2 target = pointerInView_ ? Vec2{cam.x + pointerX_, cam.y + pointerY_}
                                 : Vec2{actor.x + actor.facing * 120.0f, actor.y - 40.0f};
    auto faceTarget = [&](float fromX) {
        if (std::fabs(target.x - fromX) > 3.0f) actor.facing = target.x >= fromX ? 1 : -1;
        if (mounted_) player_.facing = horse_.facing;
    };
    const Item held = inventory_.held();

    // The bow stays drawn while the button is held and shoots when it is let go.
    if (bowDraw_ >= 0.0f) {
        if (inventoryOpen_ || hop_ >= 0.0f || held != Item::Bow) {
            bowDraw_ = -1.0f;  // put away without shooting
        } else {
            PersonPose pose = personPose(personState());
            faceTarget(pose.shoulder.x);
            aim_ = std::atan2(target.y - pose.shoulder.y, target.x - pose.shoulder.x);
            bowDraw_ = std::min(1.0f, bowDraw_ + kTick / kBowDrawTime);
            if (!input.useHeld) {
                if (bowDraw_ >= 0.2f) shootArrow(personPose(personState()));
                bowDraw_ = -1.0f;
            }
        }
    }

    bool busy = swing_ >= 0.0f || throwing_ >= 0.0f || bowDraw_ >= 0.0f;
    if (!input.use || inventoryOpen_ || hop_ >= 0.0f || busy) return;
    switch (held) {
        case Item::Sword:
            faceTarget(actor.x);
            swing_ = 0.0f;
            struck_.clear();
            bladeMoving_ = false;
            break;
        case Item::Vial:
            faceTarget(actor.x);
            throwing_ = 0.0f;
            vialReleased_ = false;
            throwAim_ = target;
            break;
        case Item::Bow: {
            faceTarget(actor.x);
            PersonPose pose = personPose(personState());
            aim_ = std::atan2(target.y - pose.shoulder.y, target.x - pose.shoulder.x);
            bowDraw_ = 0.0f;
            break;
        }
        default: break;  // arrows and empty hands do nothing on their own
    }
}

// ---------------------------------------------------------------------------
// Vials
// ---------------------------------------------------------------------------

void Game::throwVial(const PersonPose& pose) {
    vialReleased_ = true;
    const Mover& mover = mounted_ ? horse_ : player_;
    const float f = static_cast<float>(mover.facing);
    Vial v{};
    Vec2 start = launchPoint(pose.shoulder, pose.handFront);
    v.x = start.x;
    v.y = start.y;
    // Lob it so that it comes down on the point under the pointer.
    float dx = throwAim_.x - v.x, dy = throwAim_.y - v.y;
    float flight = std::clamp(std::sqrt(dx * dx + dy * dy) / 250.0f, 0.28f, 0.95f);
    v.vx = dx / flight;
    v.vy = dy / flight - 0.5f * kGravity * flight;
    float speed = std::sqrt(v.vx * v.vx + v.vy * v.vy);
    if (speed > 430.0f) {
        v.vx *= 430.0f / speed;
        v.vy *= 430.0f / speed;
    }
    v.angle = 0.0f;
    v.spin = f * 13.0f;
    if (vials_.size() >= kMaxVials) vials_.erase(vials_.begin());
    vials_.push_back(v);
}

// The glass breaks: the water inside and the shards become free particles,
// which the engine turns back into ordinary cells wherever they land.
void Game::shatter(const Vial& vial, int hitX, int hitY) {
    World& world = engine_.world();
    Rng& rng = world.rng();
    ++vialsBroken_;
    // Everything bounces back a little from what was hit.
    float bx = -vial.vx * 0.14f, by = -vial.vy * 0.14f;
    for (int i = 0; i < 30; ++i) {
        engine_.particles().spawn(vial.x + rng.range(-1.0f, 1.0f), vial.y + rng.range(-1.0f, 1.0f),
                                  bx + rng.range(-120.0f, 120.0f), by + rng.range(-170.0f, 20.0f),
                                  world.makeCell(water_, rng), rng.coin() ? 1 : -1);
    }
    for (int i = 0; i < 10; ++i) {
        engine_.particles().spawn(vial.x + rng.range(-1.0f, 1.0f), vial.y + rng.range(-1.0f, 1.0f),
                                  bx + rng.range(-160.0f, 160.0f), by + rng.range(-200.0f, 0.0f),
                                  world.makeCell(glass_, rng), rng.coin() ? 1 : -1);
    }
    if (PixelBody* body = engine_.physics().bodyAt(hitX, hitY)) {
        engine_.physics().applyImpulse(*body, Vec2{vial.vx * 8.0f, vial.vy * 8.0f}, Vec2{hitX + 0.5f, hitY + 0.5f});
    }
}

void Game::updateVials() {
    const World& world = engine_.world();
    const MaterialTable& mats = engine_.materials();
    size_t kept = 0;
    for (size_t i = 0; i < vials_.size(); ++i) {
        Vial v = vials_[i];
        bool alive = true;

        if (v.resting) {
            // Lies where it stopped until whatever holds it up is gone.
            const Cell* below = world.cellPtr(static_cast<int>(std::floor(v.x)), static_cast<int>(std::floor(v.y)) + 2);
            if (!below || below->material != 0) {
                vials_[kept++] = v;
                continue;
            }
            v.resting = false;
        }

        v.vy += kGravity * kTick;
        float dx = v.vx * kTick, dy = v.vy * kTick;
        int steps = std::max(1, static_cast<int>(std::ceil(std::max(std::fabs(dx), std::fabs(dy)))));
        bool inLiquid = false;
        for (int s = 0; s < steps; ++s) {
            float nx = v.x + dx / steps, ny = v.y + dy / steps;
            int cx = static_cast<int>(std::floor(nx)), cy = static_cast<int>(std::floor(ny));
            const Cell* cell = world.cellPtr(cx, cy);
            if (!cell) {
                alive = false;  // out of the world
                break;
            }
            Phase phase = mats[cell->material].phase;
            bool soft = cell->material == 0 || backing(cell->material) ||
                        (!cell->rigid() && (phase == Phase::Gas || phase == Phase::Liquid));
            if (soft) {
                inLiquid = inLiquid || phase == Phase::Liquid;
                v.x = nx;
                v.y = ny;
                continue;
            }
            // Something hard: terrain, powder or a rigid body.
            if (std::sqrt(v.vx * v.vx + v.vy * v.vy) > kBreakSpeed) {
                shatter(v, cx, cy);
                alive = false;
            } else {
                v.resting = true;
                v.vx = v.vy = v.spin = 0.0f;
                v.angle = kPi * 0.5f;
            }
            break;
        }
        if (inLiquid) {
            // Liquid does not break glass. It slows the vial right down.
            v.vx *= 0.86f;
            v.vy *= 0.86f;
            v.spin *= 0.9f;
        }
        v.angle += v.spin * kTick;
        if (alive) vials_[kept++] = v;
    }
    vials_.resize(kept);
}

// ---------------------------------------------------------------------------
// Bow and arrows
// ---------------------------------------------------------------------------

Vec2 Game::launchPoint(Vec2 from, Vec2 to) const {
    float dx = to.x - from.x, dy = to.y - from.y;
    int steps = std::max(1, static_cast<int>(std::ceil(std::max(std::fabs(dx), std::fabs(dy)) * 2.0f)));
    Vec2 last = from;
    for (int i = 1; i <= steps; ++i) {
        Vec2 p{from.x + dx * i / steps, from.y + dy * i / steps};
        if (arrowStopsAt(static_cast<int>(std::floor(p.x)), static_cast<int>(std::floor(p.y)))) return last;
        last = p;
    }
    return to;
}

void Game::shootArrow(const PersonPose& pose) {
    Item kind = inventory_.takeArrow();
    if (kind == Item::None) return;  // nothing in the bow: the string just snaps back
    const Mover& mover = mounted_ ? horse_ : player_;
    Vec2 dir{std::cos(aim_), std::sin(aim_)};
    float speed = 170.0f + 330.0f * smooth(bowDraw_);
    Arrow a{};
    Vec2 start = launchPoint(pose.shoulder, Vec2{pose.bowGrip.x + dir.x * 3.0f, pose.bowGrip.y + dir.y * 3.0f});
    a.x = start.x;
    a.y = start.y;
    a.vx = dir.x * speed + mover.vx * 0.5f;
    a.vy = dir.y * speed;
    a.angle = aim_;
    a.kind = kind;
    a.burning = kind == Item::FireArrow ? 5.0f : 0.0f;
    if (arrows_.size() >= kMaxArrows) {
        // Forget the oldest arrow lying around, or failing that the oldest one.
        auto oldest = std::find_if(arrows_.begin(), arrows_.end(), [](const Arrow& x) { return x.stuck; });
        arrows_.erase(oldest != arrows_.end() ? oldest : arrows_.begin());
    }
    arrows_.push_back(a);
    ++arrowsShot_;
}

// What an arrow cannot fly through: anything solid or piled up, except
// blades of grass and loose litter.
bool Game::arrowStopsAt(int x, int y) const {
    const World& world = engine_.world();
    const Cell* cell = world.cellPtr(x, y);
    if (!cell) return true;
    if (cell->material == 0 || backing(cell->material)) return false;
    if (cell->rigid()) return true;
    Phase phase = engine_.materials()[cell->material].phase;
    if (phase == Phase::Liquid || phase == Phase::Gas) return false;
    if (cell->material == chaff_ || cell->material == glowcap_) return false;
    if (cell->material == grass_) {
        const Cell* below = world.cellPtr(x, y + 2);
        return below && below->material != 0 && below->material != grass_;
    }
    return true;
}

// Sets a flammable cell burning, whatever its temperature.
void Game::ignite(int x, int y) {
    World& world = engine_.world();
    const Cell* cell = world.cellPtr(x, y);
    if (!cell || cell->material == 0 || cell->burning()) return;
    const MaterialDef& def = engine_.materials()[cell->material];
    if (!def.igniteAt) return;
    Cell lit = *cell;
    lit.flags |= kFlagBurning;
    lit.life = std::max<uint8_t>(def.burnTime, 1);
    lit.temp = static_cast<uint8_t>(std::max<int>(lit.temp, std::min(255, def.igniteAt + 20)));
    world.setCell(x, y, lit);
}

void Game::explode(float x, float y) {
    World& world = engine_.world();
    Rng& rng = world.rng();
    const MaterialTable& mats = engine_.materials();
    PhysicsWorld& physics = engine_.physics();
    ++explosions_;
    flashes_.push_back(Flash{x, y, 0.0f});
    const int cx = static_cast<int>(std::floor(x)), cy = static_cast<int>(std::floor(y));
    const float r = static_cast<float>(kBlastRadius);

    // The blast throws nearby props away from it.
    for (const auto& body : physics.bodies()) {
        Vec2 p = physics.position(*body);
        float dx = p.x - x, dy = p.y - y, d = std::sqrt(dx * dx + dy * dy);
        if (d > r * 3.0f) continue;
        float k = 1.0f - d / (r * 3.0f);
        Vec2 dir = d > 0.01f ? Vec2{dx / d, dy / d} : Vec2{0.0f, -1.0f};
        float m = physics.mass(*body);
        physics.applyImpulse(*body, Vec2{dir.x * m * 260.0f * k, (dir.y * 260.0f - 120.0f) * k * m},
                             Vec2{p.x - dir.x * 2.0f, p.y - dir.y * 2.0f});
    }

    // Blow a hole. Dense material holds out better: the crater is narrower
    // in stone and iron than in earth, and wider still in wood and straw.
    for (int dy = -kBlastRadius; dy <= kBlastRadius; ++dy) {
        for (int dx = -kBlastRadius; dx <= kBlastRadius; ++dx) {
            float d = std::sqrt(static_cast<float>(dx * dx + dy * dy));
            if (d > r) continue;
            Cell* cell = world.cellPtr(cx + dx, cy + dy);
            if (!cell || cell->material == 0) continue;
            const MaterialDef& def = mats[cell->material];
            if (def.phase == Phase::Gas) continue;
            float reach = r * (def.density >= 240 ? 0.35f : def.density >= 200 ? 0.5f : def.density >= 150 ? 0.7f : 1.0f);
            if (d > reach * (0.8f + 0.3f * rng.unit())) continue;
            Cell debris = *cell;
            debris.flags &= static_cast<uint8_t>(~(kFlagRigid | kFlagMoved | kFlagWaiting));
            world.setCell(cx + dx, cy + dy, Cell{});
            if (rng.unit() < 0.35f) {
                float speed = rng.range(90.0f, 260.0f) * (1.15f - d / r);
                Vec2 dir = d > 0.5f ? Vec2{dx / d, dy / d} : Vec2{0.0f, -1.0f};
                debris.temp = static_cast<uint8_t>(std::max<int>(debris.temp, 140));
                engine_.particles().spawn(cx + dx + 0.5f, cy + dy + 0.5f, dir.x * speed + rng.range(-30.0f, 30.0f),
                                          dir.y * speed - rng.range(30.0f, 90.0f), debris, dx >= 0 ? 1 : -1);
            }
        }
    }
    // Fire and smoke in the hole, and flammable things around it catch.
    for (int dy = -kBlastRadius - 3; dy <= kBlastRadius + 3; ++dy) {
        for (int dx = -kBlastRadius - 3; dx <= kBlastRadius + 3; ++dx) {
            float d = std::sqrt(static_cast<float>(dx * dx + dy * dy));
            const Cell* cell = world.cellPtr(cx + dx, cy + dy);
            if (!cell) continue;
            if (cell->material == 0 && d <= r * 0.75f) {
                float roll = rng.unit();
                if (roll < 0.2f) world.setCell(cx + dx, cy + dy, world.makeCell(flame_, rng));
                else if (roll < 0.34f) world.setCell(cx + dx, cy + dy, world.makeCell(smoke_, rng));
            } else if (cell->material != 0 && d <= r + 3.0f && rng.unit() < 0.35f) {
                ignite(cx + dx, cy + dy);
            }
        }
    }
}

void Game::updateArrows() {
    World& world = engine_.world();
    Rng& rng = world.rng();
    const MaterialTable& mats = engine_.materials();
    PhysicsWorld& physics = engine_.physics();
    size_t kept = 0;
    for (size_t i = 0; i < arrows_.size(); ++i) {
        Arrow a = arrows_[i];
        bool alive = true;
        if (a.burning > 0.0f) a.burning = std::max(0.0f, a.burning - kTick);

        if (a.stuck && a.body) {
            // Stuck in a prop: ride along with it, for as long as it lasts.
            const PixelBody* live = nullptr;
            for (const auto& body : physics.bodies()) {
                if (body.get() == a.body && !body->dead) live = body.get();
            }
            a.body = live;
            if (live) {
                Vec2 p = physics.position(*live);
                float turn = physics.angle(*live);
                Vec2 w = rotate(a.local, turn);
                a.x = p.x + w.x;
                a.y = p.y + w.y;
                a.angle = a.localAngle + turn;
                a.anchorX = static_cast<int>(std::floor(a.x));
                a.anchorY = static_cast<int>(std::floor(a.y));
            } else {
                a.anchorX = a.anchorY = -1;  // the prop broke up: let go
            }
        }
        if (a.stuck) {
            bool holds = a.anchorX >= 0 && arrowStopsAt(a.anchorX, a.anchorY);
            if (holds && a.burning > 0.0f && rng.unit() < 0.2f) {
                // The burning head lights what it is stuck in, and licks of
                // flame come off it.
                ignite(a.anchorX, a.anchorY);
                int d = static_cast<int>(rng.range(4u));
                static const int kDx[4] = {1, -1, 0, 0}, kDy[4] = {0, 0, 1, -1};
                int nx = a.anchorX + kDx[d], ny = a.anchorY + kDy[d];
                const Cell* n = world.cellPtr(nx, ny);
                if (n && n->material == 0) world.setCell(nx, ny, world.makeCell(flame_, rng));
                else ignite(nx, ny);
            }
            if (holds) {
                arrows_[kept++] = a;
                continue;
            }
            // Whatever held it is gone: it falls.
            a.stuck = false;
            a.spent = true;
            a.body = nullptr;
            a.vx = a.vy = 0.0f;
        }

        a.vy += kGravity * kTick;
        float dx = a.vx * kTick, dy = a.vy * kTick;
        int steps = std::max(1, static_cast<int>(std::ceil(std::max(std::fabs(dx), std::fabs(dy)))));
        bool inLiquid = false;
        for (int s = 0; s < steps; ++s) {
            float nx = a.x + dx / steps, ny = a.y + dy / steps;
            int cx = static_cast<int>(std::floor(nx)), cy = static_cast<int>(std::floor(ny));
            const Cell* cell = world.cellPtr(cx, cy);
            if (!cell) {
                alive = false;  // out of the world
                break;
            }
            if (cell->material != 0 && !cell->rigid() && mats[cell->material].phase == Phase::Liquid) {
                if (a.kind == Item::BombArrow && !a.spent) {
                    explode(a.x, a.y);
                    alive = false;
                    break;
                }
                inLiquid = true;
                a.burning = 0.0f;  // doused
            }
            if (!arrowStopsAt(cx, cy)) {
                a.x = nx;
                a.y = ny;
                continue;
            }
            // Hit something.
            if (a.kind == Item::BombArrow && !a.spent) {
                explode(a.x, a.y);
                alive = false;
                break;
            }
            if (a.burning > 0.0f) {
                ignite(cx, cy);
                ignite(cx + (a.vx >= 0.0f ? -1 : 1), cy);
                ignite(cx, cy - 1);
            }
            if (cell->rigid() && !a.spent) {
                // A prop takes the knock, and the arrow stays in it.
                if (PixelBody* body = physics.bodyAt(cx, cy)) {
                    physics.applyImpulse(*body, Vec2{a.vx * 1.5f, a.vy * 1.5f}, Vec2{cx + 0.5f, cy + 0.5f});
                    float speed = std::max(std::sqrt(a.vx * a.vx + a.vy * a.vy), 1.0f);
                    Vec2 tip{nx + a.vx / speed, ny + a.vy / speed};  // head a cell deep
                    Vec2 p = physics.position(*body);
                    float turn = physics.angle(*body);
                    a.body = body;
                    a.local = rotate(Vec2{tip.x - p.x, tip.y - p.y}, -turn);
                    a.localAngle = a.angle - turn;
                    a.x = tip.x;
                    a.y = tip.y;
                    a.anchorX = static_cast<int>(std::floor(tip.x));
                    a.anchorY = static_cast<int>(std::floor(tip.y));
                    a.stuck = true;
                    a.vx = a.vy = 0.0f;
                    break;
                }
            }
            // Lodges where it hit: a flying arrow with its head buried, a
            // falling one lying where it landed.
            a.stuck = true;
            a.anchorX = cx;
            a.anchorY = cy;
            if (!a.spent) {
                a.x = nx;
                a.y = ny;
            } else {
                a.angle = a.vx >= 0.0f ? 0.12f : kPi - 0.12f;
            }
            a.vx = a.vy = 0.0f;
            break;
        }
        if (alive && !a.stuck) {
            if (inLiquid) {
                a.vx *= 0.8f;
                a.vy *= 0.8f;
            }
            if (a.spent) a.angle += (a.vx >= 0.0f ? 1.0f : -1.0f) * 0.35f;  // tumbling
            else a.angle = std::atan2(a.vy, a.vx);
        }
        if (alive) arrows_[kept++] = a;
    }
    arrows_.resize(kept);
}

// ---------------------------------------------------------------------------
// Fire sources
// ---------------------------------------------------------------------------

void Game::feedFires() {
    World& world = engine_.world();
    Rng& rng = world.rng();
    for (const FireSource& src : scene_.fires) {
        int count = static_cast<int>(src.perTick) + (rng.unit() < src.perTick - std::floor(src.perTick) ? 1 : 0);
        for (int i = 0; i < count; ++i) {
            int x = src.x0 + static_cast<int>(rng.range(static_cast<uint32_t>(src.x1 - src.x0 + 1)));
            int y = src.y0 + static_cast<int>(rng.range(static_cast<uint32_t>(src.y1 - src.y0 + 1)));
            const Cell* cell = world.cellPtr(x, y);
            if (cell && cell->material == 0) world.setCell(x, y, world.makeCell(flame_, rng));
        }
    }
}

// ---------------------------------------------------------------------------
// One tick
// ---------------------------------------------------------------------------

void Game::update(const Input& input) {
    const float dt = kTick;
    time_ += dt;
    handleInventory(input);
    upHeld_ = input.up;
    downHeld_ = input.down;

    int dir = (input.right ? 1 : 0) - (input.left ? 1 : 0);
    bool busy = swing_ >= 0.0f || throwing_ >= 0.0f;
    if (input.mount && hop_ < 0.0f && !busy) {
        // E works the nearest door if there is one in reach, and the horse otherwise.
        if (const Door* door = doorInReach()) {
            toggleDoor(scene_.doors[static_cast<size_t>(door - scene_.doors.data())]);
        } else {
            bowDraw_ = -1.0f;
            toggleMount();
        }
    }

    // --- Movement ---------------------------------------------------------------
    if (hop_ >= 0.0f) {
        hop_ += dt / 0.34f;
        dir = 0;
        if (hop_ >= 1.0f) {
            hop_ = -1.0f;
            if (hopMounting_) {
                mounted_ = true;
            } else {
                player_.x = hopTo_.x;
                player_.y = player_.drawY = hopTo_.y;
                player_.vy = 0.0f;
                player_.grounded = true;
            }
        }
    }

    // Jumping. A press just before landing still counts, and so does one
    // just after running off an edge.
    Mover& actor = mounted_ ? horse_ : player_;
    jumpBuffer_ = input.jump ? 0.12f : std::max(0.0f, jumpBuffer_ - dt);
    coyote_ = actor.grounded ? 0.09f : std::max(0.0f, coyote_ - dt);
    if (jumpBuffer_ > 0.0f && coyote_ > 0.0f && hop_ < 0.0f) {
        actor.vy = mounted_ ? -kHorseJump : -kFootJump;
        actor.grounded = false;
        jumpBuffer_ = coyote_ = 0.0f;
    }

    const float horseTop = input.run ? 205.0f : 100.0f, footTop = input.run ? 92.0f : 50.0f;
    if (mounted_) {
        steer(horse_, dir, horseTop, 320.0f, 420.0f, dt);
    } else {
        steer(horse_, 0, 0.0f, 0.0f, 420.0f, dt);
        if (hop_ < 0.0f) steer(player_, dir, footTop, 600.0f, 700.0f, dt);
    }
    Vec2 contact{};
    PixelBody* bumped = move(horse_, Box{kHorseHalfWidth, mounted_ ? kRiddenHeight : kHorseHeight, kHorseLegsHalfWidth, kHorseLegs}, kHorseStep, dt, contact);
    if (mounted_) {
        push(bumped, contact, static_cast<float>(dir) * horseTop);
        player_.x = horse_.x;
        player_.y = player_.drawY = horse_.y;
        player_.facing = horse_.facing;
        player_.vx = horse_.vx;
        player_.grounded = horse_.grounded;
    } else if (hop_ < 0.0f) {
        bumped = move(player_, Box{kFootHalfWidth, kFootHeight, kFootLegsHalfWidth, kFootLegs}, kFootStep, dt, contact);
        push(bumped, contact, static_cast<float>(dir) * footTop);
    }

    // --- Animation clocks -------------------------------------------------------
    {
        float speed = std::fabs(horse_.vx);
        float targetGait = speed < 48.0f ? 0.0f : (speed < 135.0f ? 1.0f : 2.0f);
        horseGait_ += (targetGait - horseGait_) * 0.1f;
        horsePhase_ += speed * dt / horseStrideLength(horseGait_);
        horsePhase_ -= std::floor(horsePhase_);
        horseAir_ = approach(horseAir_, horse_.grounded ? 0.0f : 1.0f, 0.2f);
        // How the ground slopes under the horse, to tilt its body along it.
        if (horse_.grounded) {
            float ahead = groundUnder(horse_.x + 9.0f, horse_.y, 14, 14, 1), behind = groundUnder(horse_.x - 9.0f, horse_.y, 14, 14, 1);
            float slope = std::clamp((ahead - behind) / 18.0f, -1.0f, 1.0f);
            horseSlope_ += (slope - horseSlope_) * 0.2f;
        }
        // Left alone and standing, the horse lowers its head to graze now and then.
        bool idle = speed < 1.0f && !mounted_ && hop_ < 0.0f;
        horseIdle_ = idle ? horseIdle_ + dt : 0.0f;
        bool grazing = idle && horseIdle_ > 2.5f && std::fmod(horseIdle_, 9.0f) < 4.5f;
        headDip_ += ((grazing ? 1.0f : 0.0f) - headDip_) * 0.05f;
    }
    {
        float speed = std::fabs(player_.vx);
        if (!mounted_) walkPhase_ += speed * dt / personStrideLength(speed);
        walkPhase_ -= std::floor(walkPhase_);
    }

    // --- Sword, vial and bow ---------------------------------------------------
    useItems(input);
    if (swing_ >= 0.0f) {
        swing_ += dt / 0.36f;
        if (swing_ >= 1.0f) swing_ = -1.0f;
    }
    if (throwing_ >= 0.0f) {
        throwing_ += dt / 0.40f;
        if (throwing_ >= 1.0f) throwing_ = -1.0f;
    }

    PersonPose pose = personPose(personState());
    if (swing_ >= 0.16f && swing_ <= 0.6f) applySword(pose);
    else bladeMoving_ = false;
    if (throwing_ >= 0.5f && !vialReleased_) throwVial(pose);
    updateCape(pose, mounted_ ? horse_.vx : player_.vx);

    // --- World --------------------------------------------------------------------
    updateVials();
    updateArrows();
    feedFires();
    {
        PROFILE("engine step");
        engine_.step();
    }
    refreshChestCells();
    for (Flash& f : flashes_) f.age += dt;
    flashes_.erase(std::remove_if(flashes_.begin(), flashes_.end(), [](const Flash& f) { return f.age > 0.35f; }),
                   flashes_.end());

    // --- Camera: follows whoever is being controlled, looking a little ahead ----
    {
        const Mover& focus = mounted_ ? horse_ : player_;
        float focusX = hop_ >= 0.0f ? hopFrom_.x + (hopTo_.x - hopFrom_.x) * smooth(hop_) : focus.x;
        float focusY = hop_ >= 0.0f ? hopFrom_.y + (hopTo_.y - hopFrom_.y) * smooth(hop_) : focus.drawY;
        lookAhead_ += (focus.facing * 34.0f - lookAhead_) * 0.03f;
        float target = focusX + lookAhead_ - kViewW * 0.5f;
        camX_ += (target - camX_) * 0.1f;
        camX_ = std::clamp(camX_, 0.0f, static_cast<float>(scene_.width - kViewW));
        // Vertically the camera lags less while falling, so it never loses the rider.
        float targetY = focusY - kCameraFeet;
        camY_ += (targetY - camY_) * (targetY > camY_ ? 0.16f : 0.08f);
        camY_ = std::clamp(camY_, 0.0f, static_cast<float>(kWorldH - kViewH));
    }
}

// ---------------------------------------------------------------------------
// Drawing
// ---------------------------------------------------------------------------

void Game::drawCells(Canvas& frame, int camX, int camY) {
    const World& world = engine_.world();
    const MaterialTable& mats = engine_.materials();
    for (int cy = World::chunkCoord(camY); cy <= World::chunkCoord(camY + kViewH - 1); ++cy) {
        for (int cx = World::chunkCoord(camX); cx <= World::chunkCoord(camX + kViewW - 1); ++cx) {
            const Chunk* chunk = world.findChunk(cx, cy);
            int ox = cx * kChunkSize, oy = cy * kChunkSize;
            int x0 = std::max(camX, ox), x1 = std::min(camX + kViewW - 1, ox + kChunkMask);
            int y0 = std::max(camY, oy), y1 = std::min(camY + kViewH - 1, oy + kChunkMask);
            if (!chunk) {
                // Outside the created band: open sky above the ground, solid rock below it.
                for (int y = y0; y <= y1; ++y) {
                    for (int x = x0; x <= x1; ++x) {
                        if (x < 0 || x >= kWorldW || y <= scene_.surface[static_cast<size_t>(x)]) continue;
                        size_t i = size_t(y - camY) * kViewW + (x - camX);
                        frame.px[i] = scaled(rgb(52, 50, 56), 0.85f + 0.3f * noise2(x / 5, y / 3, 401));
                        mask_[i] = kMaskLit;
                    }
                }
                continue;
            }
            for (int y = y0; y <= y1; ++y) {
                const Cell* row = &chunk->at(0, y - oy);
                size_t base = size_t(y - camY) * kViewW;
                for (int x = x0; x <= x1; ++x) {
                    const Cell& cell = row[x - ox];
                    if (cell.material == 0) continue;
                    size_t i = base + (x - camX);
                    uint8_t alpha = opacity_[cell.material];
                    uint32_t colour = cellColor(cell, mats);
                    frame.px[i] = alpha == 255 ? colour : mixed(frame.px[i], colour, alpha / 255.0f);
                    mask_[i] = glows(cell.material) ? kMaskEmissive : kMaskLit;
                }
            }
        }
    }
}

void Game::drawArrows(Canvas& frame, int camX, int camY) {
    const uint32_t shaft = rgb(150, 108, 64), steel = rgb(206, 212, 222), charred = rgb(44, 34, 28);
    for (size_t i = 0; i < arrows_.size(); ++i) {
        const Arrow& a = arrows_[i];
        Vec2 dir{std::cos(a.angle), std::sin(a.angle)};
        Vec2 side{-dir.y, dir.x};
        float tx = a.x - camX, ty = a.y - camY;
        bool buried = a.stuck && !a.spent;  // head is inside what it hit
        float headBack = buried ? 2.0f : 1.0f;
        frame.line(tx - dir.x * 7.0f, ty - dir.y * 7.0f, tx - dir.x * headBack, ty - dir.y * headBack, shaft);
        uint32_t feather = a.kind == Item::Arrow ? rgb(236, 234, 228) : a.kind == Item::FireArrow ? rgb(200, 60, 44) : rgb(70, 70, 80);
        frame.set(static_cast<int>(std::floor(tx - dir.x * 7.0f + side.x)), static_cast<int>(std::floor(ty - dir.y * 7.0f + side.y)), feather);
        frame.set(static_cast<int>(std::floor(tx - dir.x * 7.0f - side.x)), static_cast<int>(std::floor(ty - dir.y * 7.0f - side.y)), feather);
        if (buried) continue;
        int hx = static_cast<int>(std::floor(tx)), hy = static_cast<int>(std::floor(ty));
        switch (a.kind) {
            case Item::BombArrow: frame.rect(hx - 1, hy - 1, 2, 2, rgb(40, 38, 46)); break;
            case Item::FireArrow: frame.set(hx, hy, a.burning > 0.0f ? rgb(120, 60, 30) : charred); break;
            default: frame.set(hx, hy, steel); break;
        }
    }
}

// The flames on burning arrow heads: drawn after the lighting, as they are
// light themselves.
void Game::drawArrowFlames(Canvas& frame, int camX, int camY) {
    for (size_t i = 0; i < arrows_.size(); ++i) {
        const Arrow& a = arrows_[i];
        if (a.burning <= 0.0f) continue;
        int hx = static_cast<int>(std::floor(a.x)) - camX, hy = static_cast<int>(std::floor(a.y)) - camY;
        float flicker = noise2(static_cast<int>(time_ * 20.0f), static_cast<int>(i), 7);
        frame.set(hx, hy - 1, rgb(255, 214, 90));
        frame.set(hx + (flicker < 0.5f ? 1 : -1), hy - 1, rgb(250, 140, 40));
        frame.set(hx, hy - 2 - (flicker < 0.3f ? 1 : 0), rgb(236, 96, 34));
    }
}

// City skylines: painted layers behind a city's stretch of the world,
// fading in and out at its ends, scrolling slower than the world.
void Game::drawSkylines(Canvas& frame, Vec2 cam) {
    const float centre = cam.x + kViewW * 0.5f;
    for (const Skyline& s : scene_.skylines) {
        float fade = std::clamp(std::min(centre - s.x0, s.x1 - centre) / 200.0f, 0.0f, 1.0f);
        if (fade <= 0.0f) continue;
        const int groundRow = s.groundY - static_cast<int>(cam.y);  // screen row of the ground under it
        for (const auto& [layer, parallax] : {std::pair<const Canvas*, float>{&s.far, 0.3f}, {&s.near, 0.6f}}) {
            int shift = static_cast<int>(std::floor((cam.x - s.x0) * parallax));
            int top = groundRow - layer->h;
            for (int y = std::max(0, top); y < kViewH; ++y) {
                int row = std::min(y - top, layer->h - 1);
                for (int x = 0; x < kViewW; ++x) {
                    int lx = ((x + shift) % layer->w + layer->w) % layer->w;
                    uint32_t c = layer->px[size_t(row) * layer->w + lx];
                    if (!(c >> 24)) continue;
                    size_t i = size_t(y) * kViewW + x;
                    frame.px[i] = fade >= 1.0f ? c : mixed(frame.px[i], c, fade);
                }
            }
        }
    }
}

// ---------------------------------------------------------------------------
// Light
// ---------------------------------------------------------------------------

void Game::computeLight(int camX, int camY) {
    const World& world = engine_.world();
    const int m = kLightMargin, w = kViewW + 2 * m, h = kViewH + 2 * m;
    const int wx0 = camX - m, wy0 = camY - m;
    lightX0_ = wx0;
    lightY0_ = wy0;
    lightOpacity_.assign(size_t(w) * h, kLightAir);
    lightEmitters_.clear();
    skyTop_.assign(size_t(w), h);

    // What every cell in the window is, chunk by chunk.
    for (int cy = World::chunkCoord(wy0); cy <= World::chunkCoord(wy0 + h - 1); ++cy) {
        for (int cx = World::chunkCoord(wx0); cx <= World::chunkCoord(wx0 + w - 1); ++cx) {
            const Chunk* chunk = world.findChunk(cx, cy);
            int ox = cx * kChunkSize, oy = cy * kChunkSize;
            int x0 = std::max(wx0, ox), x1 = std::min(wx0 + w - 1, ox + kChunkMask);
            int y0 = std::max(wy0, oy), y1 = std::min(wy0 + h - 1, oy + kChunkMask);
            for (int y = y0; y <= y1; ++y) {
                size_t base = size_t(y - wy0) * w;
                for (int x = x0; x <= x1; ++x) {
                    size_t i = base + (x - wx0);
                    if (!chunk) {
                        bool rock = x >= 0 && x < kWorldW && y > scene_.surface[static_cast<size_t>(x)];
                        lightOpacity_[i] = rock ? kLightSolid : kLightAir;
                        continue;
                    }
                    const Cell& cell = chunk->at(x - ox, y - oy);
                    if (cell.material == 0) continue;
                    lightOpacity_[i] = lightClass_[cell.material];
                    if (cell.burning()) lightEmitters_.push_back({x - wx0, y - wy0, emitColor_[flame_]});
                    else if (glows(cell.material)) lightEmitters_.push_back({x - wx0, y - wy0, emitColor_[cell.material]});
                }
            }
        }
    }
    for (const Particle& p : engine_.particles().particles()) {
        if (p.cell.burning() || glows(p.cell.material)) {
            lightEmitters_.push_back({static_cast<int>(p.x) - wx0, static_cast<int>(p.y) - wy0,
                                      emitColor_[p.cell.burning() ? flame_ : p.cell.material]});
        }
    }
    // Burning arrow heads and the flash of a blast.
    for (const Arrow& a : arrows_) {
        if (a.burning > 0.0f) lightEmitters_.push_back({static_cast<int>(a.x) - wx0, static_cast<int>(a.y) - 1 - wy0, emitColor_[flame_]});
    }
    for (const Flash& f : flashes_) {
        float k = 1.0f - f.age / 0.35f;
        Rgb c{2.8f * k, 2.2f * k, 1.4f * k};
        for (int dy = -8; dy <= 8; dy += 2) {
            for (int dx = -8; dx <= 8; dx += 2) {
                if (dx * dx + dy * dy <= 64) lightEmitters_.push_back({static_cast<int>(f.x) + dx - wx0, static_cast<int>(f.y) + dy - wy0, c});
            }
        }
    }

    // Sky light: open columns, unless something solid roofs them over
    // above the window.
    for (int x = 0; x < w; ++x) {
        int wx = wx0 + x;
        bool roofed = false;
        // Up through the chunks above the window, a chunk at a time.
        for (int y = wy0 - 1; y >= std::max(0, wy0 - 200) && !roofed;) {
            const Chunk* chunk = world.findChunk(World::chunkCoord(wx), World::chunkCoord(y));
            int chunkTop = World::chunkCoord(y) * kChunkSize;
            if (!chunk) {
                roofed = wx >= 0 && wx < kWorldW && y > scene_.surface[static_cast<size_t>(wx)];
                y = chunkTop - 1;
                continue;
            }
            const int lx = wx & kChunkMask;
            for (; y >= chunkTop && y >= wy0 - 200; --y) {
                if (lightClass_[chunk->at(lx, y - chunkTop).material] == kLightSolid) {
                    roofed = true;
                    break;
                }
            }
        }
        if (roofed) {
            skyTop_[size_t(x)] = -1;
            continue;
        }
        int top = h;
        for (int y = 0; y < h; ++y) {
            if (lightOpacity_[size_t(y) * w + x] == kLightSolid) {
                top = y;
                break;
            }
        }
        skyTop_[size_t(x)] = top;
    }
    groundTop_.resize(size_t(w));
    for (int x = 0; x < w; ++x) {
        int wx = std::clamp(wx0 + x, 0, kWorldW - 1);
        groundTop_[size_t(x)] = scene_.surface[static_cast<size_t>(wx)] - wy0;
    }
    light_.compute(w, h, lightOpacity_, lightEmitters_, skyTop_, groundTop_, kSkyLight);
}

// Lit pixels take the light where they are; background pixels (sky,
// backdrops) only pick up the glow of nearby fires and lamps.
void Game::applyLight(Canvas& frame) {
    for (int y = 0; y < kViewH; ++y) {
        light_.row(y + kLightMargin, kLightMargin, kViewW, rowLight_, rowGlow_);
        for (int x = 0; x < kViewW; ++x) {
            size_t i = size_t(y) * kViewW + x;
            uint8_t kind = mask_[i];
            if (kind == kMaskEmissive) continue;
            uint32_t c = frame.px[i];
            int r = (c >> 16) & 255, g = (c >> 8) & 255, b = c & 255;
            if (kind == kMaskLit) {
                const Rgb& l = rowLight_[size_t(x)];
                r = static_cast<int>(r * l.r);
                g = static_cast<int>(g * l.g);
                b = static_cast<int>(b * l.b);
            } else {
                const Rgb& l = rowGlow_[size_t(x)];
                r += static_cast<int>(l.r * 46.0f);
                g += static_cast<int>(l.g * 46.0f);
                b += static_cast<int>(l.b * 46.0f);
            }
            frame.px[i] = 0xFF000000u | (uint32_t(std::min(r, 255)) << 16) | (uint32_t(std::min(g, 255)) << 8) | uint32_t(std::min(b, 255));
        }
    }
}


void Game::render(Canvas& frame) {
    PROFILE("render");
    const Vec2 cam = camera();
    const int camX = static_cast<int>(cam.x), camY = static_cast<int>(cam.y);
    mask_.assign(size_t(kViewW) * kViewH, kMaskBackground);

    // Sky, then two backdrop layers that scroll slower than the world, both
    // across and (less) up and down. Below a layer's bottom row its last row
    // carries on; above its top there is sky.
    frame.px = sky_.px;
    const float referenceY = static_cast<float>(kPlainY) - kCameraFeet;  // camera height on the plains
    auto backdrop = [&](const Canvas& layer, float parallax) {
        int shift = static_cast<int>(camX * parallax);
        int lift = static_cast<int>(std::lround((cam.y - referenceY) * parallax * 0.6f));
        for (int y = 0; y < kViewH; ++y) {
            int row = std::min(y + lift, layer.h - 1);
            if (row < 0) continue;
            for (int x = 0; x < kViewW; ++x) {
                uint32_t c = layer.px[size_t(row) * layer.w + (x + shift) % layer.w];
                if (c >> 24) frame.px[size_t(y) * kViewW + x] = c;
            }
        }
    };
    backdrop(farLayer_, 0.12f);
    backdrop(midLayer_, 0.4f);
    drawSkylines(frame, cam);

    // Painted scenery that sits right behind the simulated world (around the camp).
    for (int y = 0; y < kViewH; ++y) {
        int dy = camY + y - scene_.decorY;
        if (dy < 0 || dy >= scene_.decor.h) continue;
        for (int x = 0; x < kViewW; ++x) {
            uint32_t c = scene_.decor.get(camX + x - scene_.decorX, dy);
            if (c >> 24) {
                frame.px[size_t(y) * kViewW + x] = c;
                mask_[size_t(y) * kViewW + x] = kMaskLit;
            }
        }
    }

    // The simulated world: ground, buildings, props, fire, water, everything.
    drawCells(frame, camX, camY);
    const MaterialTable& mats = engine_.materials();
    for (const Particle& p : engine_.particles().particles()) {
        int x = static_cast<int>(std::floor(p.x)) - camX, y = static_cast<int>(std::floor(p.y)) - camY;
        if (x < 0 || y < 0 || x >= kViewW || y >= kViewH) continue;
        frame.px[size_t(y) * kViewW + x] = cellColor(p.cell, mats);
        mask_[size_t(y) * kViewW + x] = glows(p.cell.material) ? kMaskEmissive : kMaskLit;
    }

    // Horse, rider, vials and arrows: whatever they change is lit like the world.
    beforeFigures_ = frame.px;
    GroundFn footing = [this](float x, float yHint) { return groundUnder(x, yHint, 8, 10, 1); };
    HorseState horse = horseState();
    PersonState person = personState();
    PersonPose pose = personPose(person);
    drawHorse(frame, horse, cam, footing);
    if (mounted_ && bowDraw_ < 0.0f) {
        // Reins from the bit to the rider's hand.
        HorsePose hp = horsePose(horse);
        frame.line(hp.muzzle.x - cam.x - horse.facing, hp.muzzle.y - cam.y, pose.handBack.x - cam.x, pose.handBack.y - cam.y,
                   rgb(74, 50, 32));
    }
    drawPerson(frame, person, pose, cam, footing);
    for (const Vial& v : vials_) drawVial(frame, v.x, v.y, v.angle, cam);
    drawArrows(frame, camX, camY);

    // Blades of grass stand in front of hooves and boots.
    const World& world = engine_.world();
    for (int x = 0; x < kViewW; ++x) {
        const int wx = camX + x;
        if (wx < 0 || wx >= kWorldW) continue;
        const int top = scene_.surface[static_cast<size_t>(wx)];
        for (int wy = std::max(top - 14, camY); wy <= std::min(top + 6, camY + kViewH - 1); ++wy) {
            const Cell* cell = world.cellPtr(wx, wy);
            if (!cell || cell->material != grass_) continue;
            const Cell* b1 = world.cellPtr(wx, wy + 1);
            const Cell* b2 = world.cellPtr(wx, wy + 2);
            if (b1 && b2 && b1->material == grass_ && b2->material == grass_) {
                frame.set(x, wy - camY, cellColor(*cell, mats));
            }
        }
    }
    for (size_t i = 0; i < frame.px.size(); ++i) {
        if (frame.px[i] != beforeFigures_[i]) mask_[i] = kMaskLit;
    }

    {
        PROFILE("computeLight");
        computeLight(camX, camY);
    }
    {
        PROFILE("applyLight");
        applyLight(frame);
    }
    drawArrowFlames(frame, camX, camY);

    // The trail of the blade through the fast part of a swing.
    if (swing_ >= 0.2f && swing_ <= 0.62f) {
        // An arc swept by the outer part of the blade, fading with age.
        const float f = static_cast<float>(person.facing);
        int lastX = 0, lastY = 0;
        bool haveLast = false;
        for (int i = 0; i <= 28; ++i) {
            float s = swing_ - i * 0.006f;
            if (s < 0.18f) break;
            float a = swingAngle(s) + 0.18f;
            int x = static_cast<int>(std::floor(pose.shoulder.x + std::cos(a) * f * 16.0f - cam.x));
            int y = static_cast<int>(std::floor(pose.shoulder.y + 1.0f + std::sin(a) * 16.0f - cam.y));
            if (haveLast && x == lastX && y == lastY) continue;
            int glow = std::max(0, 90 - i * 3);
            frame.add(x, y, glow, glow, glow);
            lastX = x;
            lastY = y;
            haveLast = true;
        }
    }

    // A small "E" key over whatever E would act on: a door or the horse.
    auto keyHint = [&](int kx, int ky) {
        ky += static_cast<int>(std::lround(std::sin(time_ * 4.0f)));
        frame.rect(kx, ky, 7, 8, rgb(40, 36, 34));
        frame.rect(kx + 1, ky, 5, 7, rgb(232, 226, 208));
        const uint32_t ink = rgb(40, 36, 34);
        frame.rect(kx + 2, ky + 1, 1, 5, ink);
        frame.rect(kx + 2, ky + 1, 3, 1, ink);
        frame.rect(kx + 2, ky + 3, 2, 1, ink);
        frame.rect(kx + 2, ky + 5, 3, 1, ink);
    };
    if (const Door* door = doorInReach(); door && hop_ < 0.0f) {
        keyHint(door->x0 + door->w / 2 - camX - 3, door->y0 - camY - 11);
    } else if (!mounted_ && hop_ < 0.0f && std::fabs(player_.x - horse_.x) < 20.0f) {
        keyHint(static_cast<int>(horse_.x) - camX - 3, static_cast<int>(horse_.drawY) - camY - 40);
    }

    hud::drawInventory(frame, hudScratch_, inventory_, inventoryOpen_, pointerInView_, pointerX_, pointerY_, time_);
}

}  // namespace game
