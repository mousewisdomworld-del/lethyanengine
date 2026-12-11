#include "engine/physics/physics_world.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>

#include <box2d/box2d.h>

#include "engine/physics/contour.h"

namespace lethyan {

namespace {

constexpr float kPixelsPerMeter = 16.0f;  // tells Box2D how big a pixel is
constexpr int kSubSteps = 4;
constexpr int kMinBodyPixels = 10;        // smaller fragments crumble into loose pixels
constexpr float kBodyOutlineEpsilon = 1.0f;
constexpr float kTerrainOutlineEpsilon = 0.75f;
constexpr float kTerrainMargin = 16.0f;   // build colliders this far around each body
constexpr int kMaxDigSteps = 160;         // how far displaced material may travel to open space
constexpr float kSplashSpeed = 120.0f;    // cells/s above which displaced material is thrown up

b2Pos toPos(float x, float y) {
    return b2ToPos(b2Vec2{x, y});
}

RectI expanded(const RectI& r, int by) {
    return RectI{r.x0 - by, r.y0 - by, r.x1 + by, r.y1 + by};
}

}  // namespace

PhysicsWorld::PhysicsWorld(World& world, ParticleSystem& particles, float gravity)
    : world_(world), particles_(particles), gravity_(gravity) {
    b2SetLengthUnitsPerMeter(kPixelsPerMeter);
    b2WorldDef def = b2DefaultWorldDef();
    def.gravity = b2Vec2{0.0f, gravity};  // y grows downward, like the grid
    b2world_ = b2CreateWorld(&def);
}

PhysicsWorld::~PhysicsWorld() {
    if (B2_IS_NON_NULL(b2world_)) b2DestroyWorld(b2world_);
}

Vec2 PhysicsWorld::position(const PixelBody& body) const {
    b2Pos p = b2Body_GetPosition(body.id);
    return Vec2{static_cast<float>(p.x), static_cast<float>(p.y)};
}

float PhysicsWorld::angle(const PixelBody& body) const {
    return b2Rot_GetAngle(b2Body_GetRotation(body.id));
}

bool PhysicsWorld::awake(const PixelBody& body) const {
    return b2Body_IsAwake(body.id);
}

Vec2 PhysicsWorld::velocity(const PixelBody& body) const {
    b2Vec2 v = b2Body_GetLinearVelocity(body.id);
    return Vec2{v.x, v.y};
}

float PhysicsWorld::mass(const PixelBody& body) const {
    return b2Body_GetMass(body.id);
}

PixelBody* PhysicsWorld::bodyAt(int x, int y) {
    const Cell* cell = world_.cellPtr(x, y);
    if (!cell || !cell->rigid()) return nullptr;
    for (auto& body : bodies_) {
        const RectI& b = body->stampBounds;
        if (!body->stamped || x < b.x0 || x > b.x1 || y < b.y0 || y > b.y1) continue;
        for (const PixelBody::Stamp& s : body->stamps) {
            if (s.x == x && s.y == y) return body.get();
        }
    }
    return nullptr;
}

void PhysicsWorld::applyImpulse(PixelBody& body, Vec2 impulse, Vec2 point) {
    b2Body_ApplyLinearImpulse(body.id, b2Vec2{impulse.x, impulse.y}, toPos(point.x, point.y), true);
}

// ---------------------------------------------------------------------------
// Creation
// ---------------------------------------------------------------------------

PixelBody* PhysicsWorld::createBody(int w, int h, std::vector<Cell> pixels, float x, float y, float angle,
                                    Vec2 velocity, float angularVelocity) {
    if (w <= 0 || h <= 0 || pixels.size() != size_t(w) * h) return nullptr;

    auto body = std::make_unique<PixelBody>();
    body->width = w;
    body->height = h;
    body->pixels = std::move(pixels);
    for (Cell& p : body->pixels) {
        p.flags &= kFlagBurning;
        p.vx = p.vy = 0;
        if (p.material != 0) ++body->pixelCount;
    }
    if (body->pixelCount == 0) return nullptr;

    b2BodyDef def = b2DefaultBodyDef();
    def.type = b2_dynamicBody;
    def.position = toPos(x, y);
    def.rotation = b2MakeRot(angle);
    def.linearVelocity = b2Vec2{velocity.x, velocity.y};
    def.angularVelocity = angularVelocity;
    body->id = b2CreateBody(b2world_, &def);

    if (!rebuildShapes(*body)) {
        b2DestroyBody(body->id);
        return nullptr;
    }
    bodies_.push_back(std::move(body));
    return bodies_.back().get();
}

PixelBody* PhysicsWorld::createBox(float x, float y, int w, int h, MaterialId material, float angle) {
    std::vector<Cell> pixels(size_t(std::max(w, 0)) * std::max(h, 0));
    for (Cell& p : pixels) p = world_.makeCell(material, world_.rng());
    return createBody(w, h, std::move(pixels), x, y, angle);
}

// Replaces the body's Box2D shapes with triangles traced from its bitmap.
bool PhysicsWorld::rebuildShapes(PixelBody& body) {
    int oldCount = b2Body_GetShapeCount(body.id);
    if (oldCount > 0) {
        std::vector<b2ShapeId> old(oldCount);
        oldCount = b2Body_GetShapes(body.id, old.data(), oldCount);
        for (int i = 0; i < oldCount; ++i) b2DestroyShape(old[i], false);
    }

    const MaterialTable& mats = world_.materials();
    std::vector<uint8_t> mask(body.pixels.size());
    float densitySum = 0.0f;
    int count = 0;
    for (size_t i = 0; i < body.pixels.size(); ++i) {
        mask[i] = body.pixels[i].material != 0;
        if (mask[i]) {
            densitySum += mats[body.pixels[i].material].density;
            ++count;
        }
    }
    if (count == 0) return false;

    b2ShapeDef shapeDef = b2DefaultShapeDef();
    shapeDef.density = std::max(densitySum / static_cast<float>(count), 1.0f) / 100.0f;
    shapeDef.material.friction = 0.6f;
    shapeDef.material.restitution = 0.05f;
    shapeDef.updateBodyMass = false;

    const float hw = body.width * 0.5f, hh = body.height * 0.5f;
    int created = 0;
    for (const Loop& loop : traceContours(mask, body.width, body.height)) {
        if (signedArea(loop) <= 0.0f) continue;  // holes do not matter for collision
        std::vector<Triangle> triangles = triangulate(simplifyLoop(loop, kBodyOutlineEpsilon));
        if (triangles.empty()) triangles = triangulate(loop);
        for (const Triangle& t : triangles) {
            b2Vec2 points[3] = {{t.a.x - hw, t.a.y - hh}, {t.b.x - hw, t.b.y - hh}, {t.c.x - hw, t.c.y - hh}};
            b2Hull hull = b2ComputeHull(points, 3);
            if (hull.count < 3) continue;  // sliver
            b2Polygon polygon = b2MakePolygon(&hull, 0.0f);
            b2CreatePolygonShape(body.id, &shapeDef, &polygon);
            ++created;
        }
    }
    b2Body_UpdateMassFromShapes(body.id);
    return created > 0;
}

// ---------------------------------------------------------------------------
// Grid coupling
// ---------------------------------------------------------------------------

// Reads back what the simulation did to the body's cells since it was
// stamped. Surviving cells hand their temperature and fire state to the
// bitmap; a cell that is gone or no longer rigid means that pixel was
// destroyed (burned, dissolved, dug out).
void PhysicsWorld::syncFromGrid(PixelBody& body) {
    if (!body.stamped) return;
    for (const PixelBody::Stamp& s : body.stamps) {
        const Cell* grid = world_.cellPtr(s.x, s.y);
        Cell& pixel = body.pixels[s.index];
        if (grid && grid->rigid() && pixel.material != 0 && grid->material == pixel.material) {
            pixel.temp = grid->temp;
            pixel.life = grid->life;
            pixel.flags = grid->flags & kFlagBurning;
        } else {
            if (pixel.material != 0) {
                pixel = Cell{};
                --body.pixelCount;
            }
            body.damaged = true;
        }
    }
}

void PhysicsWorld::unstamp(PixelBody& body) {
    if (!body.stamped) return;
    for (const PixelBody::Stamp& s : body.stamps) {
        Cell* grid = world_.cellPtr(s.x, s.y);
        if (grid && grid->rigid()) *grid = Cell{};
    }
    world_.wakeRect(expanded(body.stampBounds, 2));
    body.stamps.clear();
    body.rows.clear();
    body.stamped = false;
}

// Moves (x, y), an empty cell resting on a surface, up to `steps` cells in
// direction dir along that surface, following it up or down by one cell at
// a time. Returns how far it got.
int PhysicsWorld::walkAlongSurface(int& x, int& y, int dir, int steps) const {
    int walked = 0;
    for (; walked < steps; ++walked) {
        int nx = x + dir, ny = y;
        const Cell* next = world_.cellPtr(nx, ny);
        if (!next) break;
        if (next->material != 0) {
            // The surface rises here: step up onto it if there is room.
            const Cell* above = world_.cellPtr(nx, ny - 1);
            if (!above || above->material != 0) break;
            --ny;
        } else {
            const Cell* below = world_.cellPtr(nx, ny + 1);
            if (below && below->material == 0) {
                // The surface drops: follow it down one cell, or stop at an edge.
                const Cell* floor = world_.cellPtr(nx, ny + 2);
                if (!floor || floor->material == 0) break;
                ++ny;
            }
        }
        x = nx;
        y = ny;
    }
    return walked;
}

// Writes the body into the grid at its current transform. Grid cells are
// mapped back into the bitmap (not the other way round) so a rotated body
// has no holes. Loose material in the way is moved aside.
void PhysicsWorld::stamp(PixelBody& body) {
    const MaterialTable& mats = world_.materials();
    b2WorldTransform xf = b2Body_GetTransform(body.id);
    const float px = static_cast<float>(xf.p.x), py = static_cast<float>(xf.p.y);
    const float c = xf.q.c, s = xf.q.s;
    const float hw = body.width * 0.5f, hh = body.height * 0.5f;

    const float ex = std::fabs(c) * hw + std::fabs(s) * hh;
    const float ey = std::fabs(s) * hw + std::fabs(c) * hh;
    RectI bounds{static_cast<int>(std::floor(px - ex)), static_cast<int>(std::floor(py - ey)),
                 static_cast<int>(std::ceil(px + ex)), static_cast<int>(std::ceil(py + ey))};

    b2Vec2 velocity = b2Body_GetLinearVelocity(body.id);
    float spin = b2Body_GetAngularVelocity(body.id);
    b2Pos center = b2Body_GetWorldCenter(body.id);
    Rng& rng = world_.rng();

    body.stamps.clear();
    body.rows.assign(size_t(bounds.y1 - bounds.y0 + 1), PixelBody::Row{});

    struct Displaced {
        int x, y;
        Cell cell;
    };
    std::vector<Displaced> displaced;

    for (int gy = bounds.y0; gy <= bounds.y1; ++gy) {
        for (int gx = bounds.x0; gx <= bounds.x1; ++gx) {
            float dx = gx + 0.5f - px, dy = gy + 0.5f - py;
            float lx = c * dx + s * dy + hw;
            float ly = -s * dx + c * dy + hh;
            if (lx < 0.0f || ly < 0.0f) continue;
            int ix = static_cast<int>(lx), iy = static_cast<int>(ly);
            if (ix >= body.width || iy >= body.height) continue;
            int index = iy * body.width + ix;
            const Cell& pixel = body.pixels[index];
            if (pixel.material == 0) continue;

            Cell* grid = world_.cellPtr(gx, gy);
            if (!grid) continue;
            if (grid->material != 0) {
                if (grid->rigid()) continue;  // another body got there first
                Phase phase = mats[grid->material].phase;
                if (phase == Phase::Solid) continue;  // overlapping terrain: leave it alone
                if (phase == Phase::Powder) world_.markCollidersDirty(gx, gy);
                if (phase != Phase::Gas) displaced.push_back(Displaced{gx, gy, *grid});
            }

            Cell out = pixel;
            out.flags = static_cast<uint8_t>((pixel.flags & kFlagBurning) | kFlagRigid);
            *grid = out;
            body.stamps.push_back(PixelBody::Stamp{gx, gy, index});

            PixelBody::Row& row = body.rows[size_t(gy - bounds.y0)];
            if (row.count == 0) {
                row.minX = row.maxX = gx;
            } else {
                row.minX = std::min(row.minX, gx);
                row.maxX = std::max(row.maxX, gx);
            }
            ++row.count;
            row.sumX += gx;
        }
    }

    // Whatever the body now sits on top of is moved to the nearest open
    // space: out of the body by its nearer side, then up to the surface.
    // That is what makes the level rise around something lowered into water.
    // A fast body throws the material up as a splash instead.
    for (Displaced& d : displaced) {
        float rx = d.x + 0.5f - static_cast<float>(center.x);
        float ry = d.y + 0.5f - static_cast<float>(center.y);
        float vx = velocity.x - spin * ry, vy = velocity.y + spin * rx;
        float speed = std::sqrt(vx * vx + vy * vy);
        int dir = rx > 0.0f ? 1 : (rx < 0.0f ? -1 : (rng.coin() ? 1 : -1));

        d.cell.flags &= kFlagBurning;
        d.cell.vx = d.cell.vy = 0;

        int x = d.x, y = d.y;
        Dig result = digToOpenSpace(world_, x, y, dir, kMaxDigSteps);
        if (result != Dig::Found) {
            // No room nearby right now: let it keep looking as a particle.
            particles_.spawn(x + 0.5f, y + 0.5f, 0.0f, 0.0f, d.cell, dir);
            continue;
        }
        // Everything pushed out on one side surfaces in the same column.
        // Spread it outward along the surface so it comes up as a swell,
        // not a one-pixel spike.
        bool splash = speed > kSplashSpeed;
        int spread = static_cast<int>(rng.range(splash ? 12u : 7u));
        int walked = walkAlongSurface(x, y, dir, spread);
        if (splash) {
            // A crown: drops that leave further out fly flatter and further,
            // each with its own speed.
            float reach = static_cast<float>(walked) / 12.0f;
            float up = speed * rng.range(0.15f, 0.55f) * (1.0f - 0.5f * reach) + rng.range(10.0f, 40.0f);
            float out = speed * rng.range(0.05f, 0.35f) * (0.4f + reach) + rng.range(0.0f, 30.0f);
            particles_.spawn(x + 0.5f, y + 0.5f, dir * out + vx * 0.15f, -up, d.cell, dir);
        } else {
            world_.setCell(x, y, d.cell);
        }
    }

    body.stampBounds = bounds;
    body.stamped = true;
    body.stampX = px;
    body.stampY = py;
    body.stampCos = c;
    body.stampSin = s;
    world_.wakeRect(expanded(bounds, 2));
}

// Buoyancy and drag from the liquid a body sits in. The liquid surface is
// sampled in a few columns left and right of the body; every body pixel
// below the line between those two levels is pushed up with the weight of
// the liquid it displaces. Light bodies float, heavy ones sink.
void PhysicsWorld::applyBuoyancy(PixelBody& body) {
    if (!body.stamped || body.stamps.empty()) return;
    const MaterialTable& mats = world_.materials();
    const RectI& bounds = body.stampBounds;

    auto liquidDensity = [&](int x, int y) -> int {
        const Cell* cell = world_.cellPtr(x, y);
        if (!cell || cell->material == 0 || cell->rigid()) return 0;
        const MaterialDef& def = mats[cell->material];
        return def.phase == Phase::Liquid ? def.density : 0;
    };
    // Top of the liquid in one column: the first liquid cell with a few more
    // under it, so that drops and thin streams do not count as a surface.
    auto columnSurface = [&](int x, int& level, int& density) -> bool {
        for (int y = bounds.y0 - 4; y <= bounds.y1 + 1; ++y) {
            int d = liquidDensity(x, y);
            if (d && liquidDensity(x, y + 1) && liquidDensity(x, y + 2) && liquidDensity(x, y + 3)) {
                level = y;
                density = d;
                return true;
            }
        }
        return false;
    };
    // Surface beside the body: the average of the lower half of up to six
    // liquid columns a little way out. Several columns give a level finer
    // than one pixel; skipping the nearest ones and dropping the highest
    // ignores the swell and splash the body itself raises next to it.
    struct Side {
        bool found = false;
        double level = 0.0, density = 0.0;
    };
    auto surface = [&](int x, int step) -> Side {
        int levels[6], densities[6], count = 0;
        for (int k = 2; k <= 16 && count < 6; ++k) {
            int y = 0, d = 0;
            if (!columnSurface(x + step * k, y, d)) continue;
            levels[count] = y;
            densities[count] = d;
            ++count;
        }
        Side side;
        if (count == 0) return side;
        // Insertion sort, lowest surface (largest y) first.
        for (int i = 1; i < count; ++i) {
            for (int j = i; j > 0 && levels[j] > levels[j - 1]; --j) {
                std::swap(levels[j], levels[j - 1]);
                std::swap(densities[j], densities[j - 1]);
            }
        }
        int used = (count + 1) / 2;
        for (int i = 0; i < used; ++i) {
            side.level += levels[i];
            side.density += densities[i];
        }
        side.level /= used;
        side.density /= used;
        side.found = true;
        return side;
    };

    Side left = surface(bounds.x0, -1);
    Side right = surface(bounds.x1, 1);

    double submerged = 0.0, weight = 0.0, weightedX = 0.0, weightedY = 0.0;
    if (left.found || right.found) {
        // With liquid on one side only, assume a level surface.
        if (!left.found) left = right;
        if (!right.found) right = left;
        const double density = 0.5 * (left.density + right.density) / 100.0;
        const double span = std::max(1, bounds.x1 - bounds.x0 + 2);
        // Grid rows are whole pixels but the body is not: shift the rows by
        // the body's sub-pixel position so the force changes smoothly as it
        // moves, instead of jumping one full row at a time.
        const double top = static_cast<double>(body.stampY) - body.height * 0.5 + 0.5;
        const double subPixel = top - std::floor(top) - 0.5;
        for (size_t i = 0; i < body.rows.size(); ++i) {
            const PixelBody::Row& row = body.rows[i];
            if (row.count == 0) continue;
            int gy = bounds.y0 + static_cast<int>(i);
            double cx = static_cast<double>(row.sumX) / row.count + 0.5;
            double t = (cx - (bounds.x0 - 1)) / span;
            double level = left.level + (right.level - left.level) * t;
            // Share of this row that is below the surface.
            double under = std::clamp(gy + 1.0 + subPixel - level, 0.0, 1.0);
            if (under <= 0.0) continue;
            submerged += under * row.count;
            double w = density * under * row.count;
            weight += w;
            weightedX += w * cx;
            weightedY += w * (gy + 0.5);
        }
    }

    float fraction = static_cast<float>(submerged) / static_cast<float>(body.stamps.size());
    b2Body_SetLinearDamping(body.id, 0.05f + 5.0f * fraction);
    b2Body_SetAngularDamping(body.id, 0.05f + 5.0f * fraction);

    // A sleeping body must notice when what it floats in drains away or rises.
    int nowSubmerged = static_cast<int>(submerged);
    int tolerance = std::max(2, static_cast<int>(body.stamps.size()) / 50);
    if (std::abs(nowSubmerged - body.submerged) > tolerance) {
        b2Body_SetAwake(body.id, true);
        body.submerged = nowSubmerged;
    }

    if (weight > 0.0) {
        b2Vec2 force{0.0f, -gravity_ * static_cast<float>(weight)};
        b2Pos point = toPos(static_cast<float>(weightedX / weight), static_cast<float>(weightedY / weight));
        b2Body_ApplyForce(body.id, force, point, false);
    }
}

// Releases one bitmap pixel into the world as a loose particle.
void PhysicsWorld::dissolvePixel(PixelBody& body, int px, int py) {
    Cell& pixel = body.pixels[size_t(py) * body.width + px];
    if (pixel.material == 0) return;
    b2Vec2 local{px + 0.5f - body.width * 0.5f, py + 0.5f - body.height * 0.5f};
    b2Pos point = b2Body_GetWorldPoint(body.id, local);
    b2Vec2 v = b2Body_GetWorldPointVelocity(body.id, point);
    Rng& rng = world_.rng();
    Cell cell = pixel;
    cell.flags &= kFlagBurning;
    particles_.spawn(static_cast<float>(point.x), static_cast<float>(point.y), v.x + rng.range(-20.0f, 20.0f),
                     v.y + rng.range(-20.0f, 20.0f), cell);
    pixel = Cell{};
    --body.pixelCount;
}

// Called for a body that lost pixels (already removed from the grid).
// Re-traces its collider, or splits it if it is now in several pieces.
void PhysicsWorld::resolveDamage(PixelBody& body) {
    body.damaged = false;
    if (body.pixelCount <= 0) {
        body.dead = true;
        return;
    }

    const int w = body.width, h = body.height;
    std::vector<uint8_t> mask(body.pixels.size());
    for (size_t i = 0; i < mask.size(); ++i) mask[i] = body.pixels[i].material != 0;
    std::vector<int> labels;
    int pieces = labelComponents(mask, w, h, labels);

    struct Piece {
        int x0, y0, x1, y1, count;
    };
    std::vector<Piece> info(size_t(pieces) + 1, Piece{w, h, -1, -1, 0});
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            int label = labels[size_t(y) * w + x];
            if (!label) continue;
            Piece& p = info[label];
            p.x0 = std::min(p.x0, x);
            p.y0 = std::min(p.y0, y);
            p.x1 = std::max(p.x1, x);
            p.y1 = std::max(p.y1, y);
            ++p.count;
        }
    }

    // Fragments too small to be worth a body crumble into loose pixels.
    int bigPieces = 0;
    for (int label = 1; label <= pieces; ++label) {
        if (info[label].count >= kMinBodyPixels) {
            ++bigPieces;
            continue;
        }
        for (int y = info[label].y0; y <= info[label].y1; ++y) {
            for (int x = info[label].x0; x <= info[label].x1; ++x) {
                if (labels[size_t(y) * w + x] == label) dissolvePixel(body, x, y);
            }
        }
    }

    if (bigPieces == 0) {
        body.dead = true;
        return;
    }
    if (bigPieces == 1) {
        // Still one piece: keep the body, just re-trace it.
        if (!rebuildShapes(body)) body.dead = true;
        b2Body_SetAwake(body.id, true);
        return;
    }

    // Several pieces: each becomes its own body, carrying on with the motion
    // the old body had at that spot.
    float angle = b2Rot_GetAngle(b2Body_GetRotation(body.id));
    float spin = b2Body_GetAngularVelocity(body.id);
    for (int label = 1; label <= pieces; ++label) {
        const Piece& p = info[label];
        if (p.count < kMinBodyPixels) continue;
        int pw = p.x1 - p.x0 + 1, ph = p.y1 - p.y0 + 1;
        std::vector<Cell> pixels(size_t(pw) * ph);
        for (int y = 0; y < ph; ++y) {
            for (int x = 0; x < pw; ++x) {
                size_t src = size_t(p.y0 + y) * w + (p.x0 + x);
                if (labels[src] == label) pixels[size_t(y) * pw + x] = body.pixels[src];
            }
        }
        b2Vec2 local{p.x0 + pw * 0.5f - w * 0.5f, p.y0 + ph * 0.5f - h * 0.5f};
        b2Pos point = b2Body_GetWorldPoint(body.id, local);
        b2Vec2 v = b2Body_GetWorldPointVelocity(body.id, point);
        PixelBody* piece = createBody(pw, ph, std::move(pixels), static_cast<float>(point.x),
                                      static_cast<float>(point.y), angle, Vec2{v.x, v.y}, spin);
        if (piece) piece->tag = body.tag;
    }
    body.dead = true;
}

void PhysicsWorld::removeDeadBodies() {
    for (size_t i = 0; i < bodies_.size();) {
        PixelBody& body = *bodies_[i];
        if (!body.dead) {
            ++i;
            continue;
        }
        unstamp(body);
        b2DestroyBody(body.id);
        bodies_.erase(bodies_.begin() + static_cast<std::ptrdiff_t>(i));
    }
}

void PhysicsWorld::clear() {
    for (auto& body : bodies_) body->dead = true;
    removeDeadBodies();
}

// ---------------------------------------------------------------------------
// Terrain colliders
// ---------------------------------------------------------------------------

// Traces the terrain and powder cells of one chunk into Box2D chain loops.
void PhysicsWorld::buildTerrainCollider(Chunk& chunk) {
    chunk.solidDirty.store(false, std::memory_order_relaxed);

    // Terrain always collides. Powder collides too, except powder that is
    // lying on top of a rigid body: as a fixed collider it would act as a lid
    // that follows the body down and slowly presses it into the ground.
    const MaterialTable& mats = world_.materials();
    const Chunk* below = chunk.neighbors[2][1];
    std::vector<uint8_t> mask(kChunkCells);
    bool any = false;
    for (int x = 0; x < kChunkSize; ++x) {
        // What does the bottom of this column rest on, just under the chunk?
        bool onBody = false;
        if (below) {
            for (int y = 0; y < 8; ++y) {
                const Cell& cell = below->at(x, y);
                if (cell.rigid()) onBody = true;
                if (cell.rigid() || mats[cell.material].phase != Phase::Powder) break;
            }
        }
        for (int y = kChunkSize - 1; y >= 0; --y) {
            const Cell& cell = chunk.at(x, y);
            bool solid = false;
            if (cell.rigid()) {
                onBody = true;
            } else if (mats[cell.material].phase == Phase::Powder) {
                solid = !onBody;
            } else {
                onBody = false;
                solid = mats[cell.material].phase == Phase::Solid;
            }
            mask[size_t(y) * kChunkSize + x] = solid;
            any = any || solid;
        }
    }
    TerrainCollider& entry = terrain_[{chunk.cy, chunk.cx}];
    entry.chunk = &chunk;
    entry.body = b2_nullBodyId;
    if (!any) return;

    b2BodyDef bodyDef = b2DefaultBodyDef();
    bodyDef.type = b2_staticBody;
    b2BodyId terrainBody = b2CreateBody(b2world_, &bodyDef);

    b2SurfaceMaterial surface = b2DefaultSurfaceMaterial();
    surface.friction = 0.7f;

    const float ox = static_cast<float>(chunk.cx * kChunkSize);
    const float oy = static_cast<float>(chunk.cy * kChunkSize);
    std::vector<b2Vec2> points;
    for (const Loop& loop : traceContours(mask, kChunkSize, kChunkSize)) {
        Loop simple = simplifyLoop(loop, kTerrainOutlineEpsilon);
        points.clear();
        for (const Pt& p : simple) points.push_back(b2Vec2{ox + p.x, oy + p.y});
        b2ChainDef chainDef = b2DefaultChainDef();
        chainDef.points = points.data();
        chainDef.pointCount = static_cast<int>(points.size());
        chainDef.isLoop = true;
        chainDef.materials = &surface;
        chainDef.materialCount = 1;
        b2CreateChain(terrainBody, &chainDef);
    }
    entry.body = terrainBody;

    // The ground under a resting body may just have changed.
    for (auto& body : bodies_) {
        b2AABB box = b2Body_ComputeBounds(body->id);
        if (box.upperBound.x < ox - 4.0f || box.lowerBound.x > ox + kChunkSize + 4.0f ||
            box.upperBound.y < oy - 4.0f || box.lowerBound.y > oy + kChunkSize + 4.0f) {
            continue;
        }
        b2Body_SetAwake(body->id, true);
    }
}

// Colliders only exist for chunks near a body, and are only re-traced when
// the chunk's solid cells changed.
void PhysicsWorld::updateTerrainColliders(float dt) {
    for (auto it = terrain_.begin(); it != terrain_.end();) {
        if (it->second.chunk->solidDirty.load(std::memory_order_relaxed)) {
            if (B2_IS_NON_NULL(it->second.body)) b2DestroyBody(it->second.body);
            it = terrain_.erase(it);
        } else {
            ++it;
        }
    }

    for (auto& body : bodies_) {
        b2AABB box = b2Body_ComputeBounds(body->id);
        b2Vec2 v = b2Body_GetLinearVelocity(body->id);
        float margin = kTerrainMargin + (std::fabs(v.x) + std::fabs(v.y)) * dt * 2.0f;
        int cx0 = World::chunkCoord(static_cast<int>(std::floor(box.lowerBound.x - margin)));
        int cy0 = World::chunkCoord(static_cast<int>(std::floor(box.lowerBound.y - margin)));
        int cx1 = World::chunkCoord(static_cast<int>(std::floor(box.upperBound.x + margin)));
        int cy1 = World::chunkCoord(static_cast<int>(std::floor(box.upperBound.y + margin)));
        for (int cy = cy0; cy <= cy1; ++cy) {
            for (int cx = cx0; cx <= cx1; ++cx) {
                Chunk* chunk = world_.findChunk(cx, cy);
                if (chunk && terrain_.find({cy, cx}) == terrain_.end()) buildTerrainCollider(*chunk);
            }
        }
    }
}

// ---------------------------------------------------------------------------
// Per-tick phases
// ---------------------------------------------------------------------------

void PhysicsWorld::preStep() {
    for (auto& body : bodies_) syncFromGrid(*body);

    // resolveDamage may append new bodies; they are not damaged, so the
    // index loop simply walks past them.
    for (size_t i = 0; i < bodies_.size(); ++i) {
        PixelBody& body = *bodies_[i];
        if (!body.damaged) continue;
        unstamp(body);
        resolveDamage(body);
    }
    removeDeadBodies();

    updateTerrainColliders(lastDt_);
}

void PhysicsWorld::step(float dt) {
    lastDt_ = dt;
    b2World_Step(b2world_, dt, kSubSteps);
}

void PhysicsWorld::postStep() {
    // Lift every body that moved out of the grid first, then put them all
    // back, so no body is stamped around another one's stale pixels.
    for (auto& bodyPtr : bodies_) {
        PixelBody& body = *bodyPtr;
        if (!body.stamped) continue;
        b2WorldTransform xf = b2Body_GetTransform(body.id);
        bool moved = std::fabs(static_cast<float>(xf.p.x) - body.stampX) > 0.02f ||
                     std::fabs(static_cast<float>(xf.p.y) - body.stampY) > 0.02f ||
                     std::fabs(xf.q.c - body.stampCos) > 0.0005f || std::fabs(xf.q.s - body.stampSin) > 0.0005f;
        if (moved) unstamp(body);
    }
    for (auto& bodyPtr : bodies_) {
        PixelBody& body = *bodyPtr;
        if (body.stamped) continue;
        stamp(body);
        // A body that has fallen out of the loaded world is gone for good.
        if (body.stamps.empty() &&
            !world_.findChunk(World::chunkCoord(static_cast<int>(std::floor(body.stampX))),
                              World::chunkCoord(static_cast<int>(std::floor(body.stampY))))) {
            body.dead = true;
        }
    }
    for (auto& body : bodies_) applyBuoyancy(*body);
}

}  // namespace lethyan
