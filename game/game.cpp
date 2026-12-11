#include "game/game.h"

#include <algorithm>
#include <cmath>

#include "engine/render/cell_color.h"

namespace game {

using namespace lethyan;

namespace {

constexpr float kPi = 3.14159265f;
constexpr int kCameraY = 45;            // the view is fixed vertically
constexpr float kGravity = 520.0f;      // for the rider, the horse and thrown vials
constexpr float kBreakSpeed = 80.0f;    // a vial hitting something hard faster than this shatters
constexpr size_t kMaxVials = 48;

float smooth(float t) {
    t = std::clamp(t, 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

float approach(float value, float target, float step) {
    return value < target ? std::min(target, value + step) : std::max(target, value - step);
}

}  // namespace

Game::Game(const MaterialTable& materials)
    : engine_(materials),
      sky_(kViewW, kViewH),
      farLayer_(640, kViewH),
      midLayer_(960, kViewH) {
    const MaterialTable& mats = engine_.materials();
    water_ = mats.find("water");
    glass_ = mats.find("glass");
    flame_ = mats.find("flame");
    grass_ = mats.find("grass");
    chaff_ = mats.find("chaff");
    clothRed_ = mats.find("cloth_red");
    clothCream_ = mats.find("cloth_cream");
    clothBlue_ = mats.find("cloth_blue");

    opacity_.assign(mats.size(), 255);
    for (size_t i = 0; i < mats.size(); ++i) {
        const MaterialDef& def = mats[static_cast<MaterialId>(i)];
        if (def.phase != Phase::Gas) continue;
        bool burning = def.initTemp >= 200;  // flames glow, smoke and steam are thin
        opacity_[i] = burning ? 235 : 120;
    }

    buildScene(engine_, scene_);
    paintBackdrops(sky_, farLayer_, midLayer_);

    player_.x = scene_.playerStartX;
    horse_.x = scene_.horseStartX;
    horse_.facing = -1;
    for (Mover* m : {&player_, &horse_}) {
        m->y = groundUnder(m->x, static_cast<float>(kGroundY), 20, 40, 4);
        m->drawY = m->y;
    }
    camX_ = std::clamp(player_.x - kViewW * 0.5f, 0.0f, static_cast<float>(kWorldW - kViewW));
}

Vec2 Game::camera() const {
    return Vec2{std::floor(camX_), static_cast<float>(kCameraY)};
}

size_t Game::vialsInFlight() const {
    size_t n = 0;
    for (const Vial& v : vials_) n += v.resting ? 0 : 1;
    return n;
}

// ---------------------------------------------------------------------------
// Terrain, as the rider and the horse see it
// ---------------------------------------------------------------------------

// Solid ground and powder hold them up. Rigid bodies do not: they walk past
// barrels and crates rather than being blocked by every loose prop.
bool Game::blocks(int x, int y) const {
    const Cell* cell = engine_.world().cellPtr(x, y);
    if (!cell) return true;
    if (cell->material == 0 || cell->rigid()) return false;
    Phase phase = engine_.materials()[cell->material].phase;
    return phase == Phase::Solid || phase == Phase::Powder;
}

// Height of the ground near (x, yHint): the median over a few columns of the
// first blocking cell found scanning down from `up` above the hint. Using the
// median means posts, poles and blades of grass narrower than the sample do
// not count as ground or as walls. A wall taller than `up` shows up as
// ground far above the hint, which callers treat as "cannot go there".
float Game::groundUnder(float x, float yHint, int up, int down, int halfWidth) const {
    int heights[9];
    int count = 0;
    halfWidth = std::clamp(halfWidth, 0, 4);
    const int baseX = static_cast<int>(std::floor(x)), baseY = static_cast<int>(std::floor(yHint));
    for (int dx = -halfWidth; dx <= halfWidth; ++dx) {
        int found = baseY + down + 1000;
        for (int y = baseY - up; y <= baseY + down; ++y) {
            if (blocks(baseX + dx, y)) {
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

void Game::steer(Mover& m, int dir, float maxSpeed, float accel, float brake, float dt) {
    if (dir != 0) {
        m.facing = dir;
        m.vx = approach(m.vx, dir * maxSpeed, accel * dt);
    } else {
        m.vx = approach(m.vx, 0.0f, brake * dt);
    }
}

void Game::moveOnGround(Mover& m, float dt, int maxStep) {
    if (m.vx != 0.0f) {
        float nx = std::clamp(m.x + m.vx * dt, 28.0f, static_cast<float>(kWorldW - 28));
        float ahead = groundUnder(nx, m.y, maxStep + 6, 4, 4);
        if (ahead < m.y - maxStep) m.vx = 0.0f;  // a wall, or a step too high to take
        else m.x = nx;
    }
    float ground = groundUnder(m.x, m.y, maxStep + 6, 80, 4);
    if (m.grounded && ground <= m.y + 2.5f) {
        m.y = ground;  // follow the ground up and down small steps
        m.vy = 0.0f;
    } else {
        m.grounded = false;
        m.vy += kGravity * dt;
        m.y += m.vy * dt;
        if (m.y >= ground) {
            m.y = ground;
            m.vy = 0.0f;
            m.grounded = true;
        }
    }
    m.drawY += (m.y - m.drawY) * 0.45f;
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
    h.ridden = mounted_;
    return h;
}

PersonState Game::personState() const {
    PersonState s;
    s.time = time_;
    s.swing = swing_;
    s.throwing = throwing_;
    for (int i = 0; i < 4; ++i) s.cape[i] = cape_[i];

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
    }
    return s;
}

void Game::toggleMount() {
    HorsePose pose = horsePose(horseState());
    // The rider's ground point that puts the hips exactly on the saddle.
    Vec2 seat{pose.saddle.x, pose.saddle.y + 8.5f};
    if (mounted_) {
        mounted_ = false;
        hopMounting_ = false;
        hop_ = 0.0f;
        hopFrom_ = seat;
        float landX = horse_.x - 3.0f * static_cast<float>(horse_.facing);
        hopTo_ = Vec2{landX, groundUnder(landX, horse_.y, 14, 40, 4)};
        player_.facing = horse_.facing;
        player_.vx = 0.0f;
    } else if (std::fabs(player_.x - horse_.x) < 20.0f && std::fabs(player_.y - horse_.y) < 14.0f) {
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
// Sword
// ---------------------------------------------------------------------------

// One cell touched by the blade.
void Game::sweepBladeCell(int x, int y, Vec2 tipVelocity) {
    World& world = engine_.world();
    Cell* cell = world.cellPtr(x, y);
    if (!cell || cell->material == 0) return;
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
// Vials
// ---------------------------------------------------------------------------

void Game::throwVial(const PersonPose& pose) {
    vialReleased_ = true;
    const Mover& mover = mounted_ ? horse_ : player_;
    const float f = static_cast<float>(mover.facing);
    Vial v{};
    v.x = pose.handFront.x;
    v.y = pose.handFront.y;
    if (throwAimed_) {
        // Lob it so that it comes down on the point that was clicked.
        float dx = throwAim_.x - v.x, dy = throwAim_.y - v.y;
        float flight = std::clamp(std::sqrt(dx * dx + dy * dy) / 250.0f, 0.28f, 0.95f);
        v.vx = dx / flight;
        v.vy = dy / flight - 0.5f * kGravity * flight;
        float speed = std::sqrt(v.vx * v.vx + v.vy * v.vy);
        if (speed > 430.0f) {
            v.vx *= 430.0f / speed;
            v.vy *= 430.0f / speed;
        }
    } else {
        v.vx = f * 200.0f + mover.vx * 0.6f;
        v.vy = -185.0f;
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
            bool soft = cell->material == 0 || (!cell->rigid() && (phase == Phase::Gas || phase == Phase::Liquid));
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
    int dir = (input.right ? 1 : 0) - (input.left ? 1 : 0);
    bool busy = swing_ >= 0.0f || throwing_ >= 0.0f;

    if (input.mount && hop_ < 0.0f && !busy) toggleMount();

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
                player_.grounded = true;
            }
        }
    }
    if (mounted_) {
        steer(horse_, dir, input.run ? 205.0f : 100.0f, 320.0f, 420.0f, dt);
    } else {
        steer(horse_, 0, 0.0f, 0.0f, 420.0f, dt);
        if (hop_ < 0.0f) steer(player_, dir, input.run ? 92.0f : 50.0f, 600.0f, 700.0f, dt);
    }
    moveOnGround(horse_, dt, 7);
    if (mounted_) {
        player_.x = horse_.x;
        player_.y = player_.drawY = horse_.y;
        player_.facing = horse_.facing;
        player_.vx = horse_.vx;
    } else if (hop_ < 0.0f) {
        moveOnGround(player_, dt, 6);
    }

    // --- Animation clocks -------------------------------------------------------
    {
        float speed = std::fabs(horse_.vx);
        float targetGait = speed < 48.0f ? 0.0f : (speed < 135.0f ? 1.0f : 2.0f);
        horseGait_ += (targetGait - horseGait_) * 0.1f;
        horsePhase_ += speed * dt / horseStrideLength(horseGait_);
        horsePhase_ -= std::floor(horsePhase_);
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

    // --- Sword and vial ---------------------------------------------------------
    if (hop_ < 0.0f && !busy && (input.swing || input.throwVial)) {
        Mover& actor = mounted_ ? horse_ : player_;
        if (input.aimed && std::fabs(input.aimX - actor.x) > 3.0f) actor.facing = input.aimX >= actor.x ? 1 : -1;
        if (mounted_) player_.facing = horse_.facing;
        if (input.swing) {
            swing_ = 0.0f;
            struck_.clear();
            bladeMoving_ = false;
        } else {
            throwing_ = 0.0f;
            vialReleased_ = false;
            throwAimed_ = input.aimed;
            throwAim_ = Vec2{input.aimX, input.aimY};
        }
    }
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
    feedFires();
    engine_.step();

    // --- Camera: follows whoever is being controlled, looking a little ahead ----
    {
        const Mover& focus = mounted_ ? horse_ : player_;
        float focusX = hop_ >= 0.0f ? hopFrom_.x + (hopTo_.x - hopFrom_.x) * smooth(hop_) : focus.x;
        lookAhead_ += (focus.facing * 34.0f - lookAhead_) * 0.03f;
        float target = focusX + lookAhead_ - kViewW * 0.5f;
        camX_ += (target - camX_) * 0.1f;
        camX_ = std::clamp(camX_, 0.0f, static_cast<float>(kWorldW - kViewW));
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
            if (!chunk) continue;
            int ox = cx * kChunkSize, oy = cy * kChunkSize;
            int x0 = std::max(camX, ox), x1 = std::min(camX + kViewW - 1, ox + kChunkMask);
            int y0 = std::max(camY, oy), y1 = std::min(camY + kViewH - 1, oy + kChunkMask);
            for (int y = y0; y <= y1; ++y) {
                const Cell* row = &chunk->at(0, y - oy);
                uint32_t* out = &frame.px[size_t(y - camY) * kViewW];
                for (int x = x0; x <= x1; ++x) {
                    const Cell& cell = row[x - ox];
                    if (cell.material == 0) continue;
                    uint8_t alpha = opacity_[cell.material];
                    uint32_t colour = cellColor(cell, mats);
                    if (alpha == 255) {
                        out[x - camX] = colour;
                        continue;
                    }
                    out[x - camX] = mixed(out[x - camX], colour, alpha / 255.0f);
                    if (alpha > 200) {
                        // Flames light the air right around them, which joins
                        // separate cells of fire into one body of flame.
                        int sx = x - camX, sy = y - camY;
                        frame.add(sx - 1, sy, 70, 34, 6);
                        frame.add(sx + 1, sy, 70, 34, 6);
                        frame.add(sx, sy - 1, 70, 34, 6);
                        frame.add(sx, sy + 1, 70, 34, 6);
                    }
                }
            }
        }
    }
}

// Warm light around the fires and the lantern. A fire's glow follows how
// much flame is actually burning there, so dousing it dims the camp.
void Game::drawLights(Canvas& frame, int camX, int camY) {
    const World& world = engine_.world();
    for (size_t i = 0; i < scene_.lights.size(); ++i) {
        const Light& light = scene_.lights[i];
        float strength = 1.0f;
        if (light.fromFire) {
            int flames = 0;
            for (int y = light.fy0; y <= light.fy1; ++y) {
                for (int x = light.fx0; x <= light.fx1; ++x) {
                    const Cell* cell = world.cellPtr(x, y);
                    if (cell && cell->material == flame_) ++flames;
                }
            }
            float full = static_cast<float>((light.fx1 - light.fx0 + 1) * (light.fy1 - light.fy0 + 1)) * 0.08f;
            strength = std::clamp(static_cast<float>(flames) / full, 0.12f, 1.0f);
        }
        strength *= 0.88f + 0.12f * std::sin(time_ * 13.0f + static_cast<float>(i) * 2.1f) * std::sin(time_ * 7.3f);

        int lx = static_cast<int>(light.x) - camX, ly = static_cast<int>(light.y) - camY;
        int r = static_cast<int>(light.radius);
        for (int y = std::max(0, ly - r); y <= std::min(kViewH - 1, ly + r); ++y) {
            for (int x = std::max(0, lx - r); x <= std::min(kViewW - 1, lx + r); ++x) {
                float d = std::sqrt(static_cast<float>((x - lx) * (x - lx) + (y - ly) * (y - ly))) / light.radius;
                if (d >= 1.0f) continue;
                float k = (1.0f - d) * (1.0f - d) * strength;
                frame.add(x, y, static_cast<int>(light.r * k), static_cast<int>(light.g * k), static_cast<int>(light.b * k));
            }
        }
    }
}

void Game::render(Canvas& frame) {
    const int camX = static_cast<int>(std::floor(camX_)), camY = kCameraY;
    const Vec2 cam{static_cast<float>(camX), static_cast<float>(camY)};

    // Sky, then two backdrop layers that scroll slower than the world.
    frame.px = sky_.px;
    auto backdrop = [&](const Canvas& layer, float parallax) {
        int shift = static_cast<int>(camX * parallax);
        for (int y = 0; y < kViewH; ++y) {
            for (int x = 0; x < kViewW; ++x) {
                uint32_t c = layer.px[size_t(y) * layer.w + (x + shift) % layer.w];
                if (c >> 24) frame.px[size_t(y) * kViewW + x] = c;
            }
        }
    };
    backdrop(farLayer_, 0.12f);
    backdrop(midLayer_, 0.4f);

    // Painted scenery that sits right behind the simulated world.
    for (int y = 0; y < kViewH; ++y) {
        for (int x = 0; x < kViewW; ++x) {
            uint32_t c = scene_.decor.get(camX + x, camY + y);
            if (c >> 24) frame.px[size_t(y) * kViewW + x] = c;
        }
    }

    // The simulated world: ground, hall, props, fire, water, everything.
    drawCells(frame, camX, camY);
    const MaterialTable& mats = engine_.materials();
    for (const Particle& p : engine_.particles().particles()) {
        frame.set(static_cast<int>(std::floor(p.x)) - camX, static_cast<int>(std::floor(p.y)) - camY, cellColor(p.cell, mats));
    }

    // Horse and rider.
    GroundFn footing = [this](float x, float yHint) { return groundUnder(x, yHint, 8, 10, 1); };
    HorseState horse = horseState();
    PersonState person = personState();
    PersonPose pose = personPose(person);
    drawHorse(frame, horse, cam, footing);
    if (mounted_) {
        // Reins from the bit to the rider's hand.
        HorsePose hp = horsePose(horse);
        frame.line(hp.muzzle.x - cam.x - horse.facing, hp.muzzle.y - cam.y, pose.handBack.x - cam.x, pose.handBack.y - cam.y,
                   rgb(74, 50, 32));
    }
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
            int glow = std::max(0, 120 - i * 4);
            frame.add(x, y, glow, glow, glow);
            lastX = x;
            lastY = y;
            haveLast = true;
        }
    }
    drawPerson(frame, person, pose, cam, footing);
    for (const Vial& v : vials_) drawVial(frame, v.x, v.y, v.angle, cam);

    // Blades of grass stand in front of hooves and boots.
    const World& world = engine_.world();
    for (int wy = kGroundY - 14; wy <= kGroundY + 6; ++wy) {
        for (int x = 0; x < kViewW; ++x) {
            const Cell* cell = world.cellPtr(camX + x, wy);
            if (!cell || cell->material != grass_) continue;
            const Cell* b1 = world.cellPtr(camX + x, wy + 1);
            const Cell* b2 = world.cellPtr(camX + x, wy + 2);
            if (b1 && b2 && b1->material == grass_ && b2->material == grass_) {
                frame.set(x, wy - camY, cellColor(*cell, mats));
            }
        }
    }

    drawLights(frame, camX, camY);

    // A small "E" key over the saddle when the rider can mount.
    if (!mounted_ && hop_ < 0.0f && std::fabs(player_.x - horse_.x) < 20.0f) {
        int kx = static_cast<int>(horse_.x) - camX - 3;
        int ky = static_cast<int>(horse_.drawY) - camY - 40 + static_cast<int>(std::lround(std::sin(time_ * 4.0f)));
        frame.rect(kx, ky, 7, 8, rgb(40, 36, 34));
        frame.rect(kx + 1, ky, 5, 7, rgb(232, 226, 208));
        const uint32_t ink = rgb(40, 36, 34);
        frame.rect(kx + 2, ky + 1, 1, 5, ink);
        frame.rect(kx + 2, ky + 1, 3, 1, ink);
        frame.rect(kx + 2, ky + 3, 2, 1, ink);
        frame.rect(kx + 2, ky + 5, 3, 1, ink);
    }
}

}  // namespace game
