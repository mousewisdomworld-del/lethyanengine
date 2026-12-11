#pragma once

#include <cstdint>
#include <memory>
#include <map>
#include <utility>
#include <vector>

#include <box2d/id.h>

#include "engine/core/types.h"
#include "engine/sim/particles.h"
#include "engine/world/world.h"

namespace lethyan {

// A rigid body made of pixels. The bitmap is the source of truth for what the
// body is made of; Box2D only sees a handful of triangles traced from it.
struct PixelBody {
    b2BodyId id = b2_nullBodyId;

    // Bitmap in body space. The body origin is the centre of the bitmap.
    int width = 0, height = 0;
    std::vector<Cell> pixels;  // material 0 = no pixel
    int pixelCount = 0;

    // Where the body currently sits in the grid.
    struct Stamp {
        int x, y;   // grid cell
        int index;  // pixel in the bitmap
    };
    struct Row {
        int minX = 0, maxX = -1, count = 0;
        long long sumX = 0;
    };
    std::vector<Stamp> stamps;
    std::vector<Row> rows;  // one per grid row of stampBounds
    RectI stampBounds;
    bool stamped = false;
    float stampX = 0, stampY = 0, stampCos = 1, stampSin = 0;

    // Free for the application to label bodies with. Pieces of a body that
    // breaks apart keep the label of the body they came from.
    uint32_t tag = 0;

    bool damaged = false;  // the simulation destroyed some of its pixels
    bool dead = false;
    int submerged = 0;     // stamped pixels below the liquid surface
};

// Rigid bodies and their coupling to the pixel grid.
//
// Per tick: preStep() reads back what the simulation did to body pixels,
// rebuilds or splits damaged bodies and refreshes terrain colliders; step()
// advances Box2D; postStep() moves every body that moved to its new place in
// the grid and pushes aside whatever was there.
class PhysicsWorld {
public:
    PhysicsWorld(World& world, ParticleSystem& particles, float gravity);
    ~PhysicsWorld();

    PhysicsWorld(const PhysicsWorld&) = delete;
    PhysicsWorld& operator=(const PhysicsWorld&) = delete;

    // Creates a body from a w*h bitmap (material 0 = hole) whose centre is
    // placed at (x, y). Returns nullptr if the bitmap has no usable shape.
    // If the pixels are not all connected the body splits on the next tick.
    PixelBody* createBody(int w, int h, std::vector<Cell> pixels, float x, float y, float angle = 0.0f,
                          Vec2 velocity = {}, float angularVelocity = 0.0f);
    // A solid rectangle of one material.
    PixelBody* createBox(float x, float y, int w, int h, MaterialId material, float angle = 0.0f);

    void preStep();
    void step(float dt);
    void postStep();

    const std::vector<std::unique_ptr<PixelBody>>& bodies() const { return bodies_; }
    size_t bodyCount() const { return bodies_.size(); }
    size_t terrainColliderCount() const { return terrain_.size(); }

    Vec2 position(const PixelBody& body) const;
    float angle(const PixelBody& body) const;
    bool awake(const PixelBody& body) const;
    Vec2 velocity(const PixelBody& body) const;
    float mass(const PixelBody& body) const;

    // The body that owns the rigid cell at (x, y), or nullptr.
    PixelBody* bodyAt(int x, int y);
    // A sudden push at a world point: impulse = mass x change of velocity.
    void applyImpulse(PixelBody& body, Vec2 impulse, Vec2 point);

    // Removes every body (and its pixels from the grid).
    void clear();

private:
    void syncFromGrid(PixelBody& body);
    void unstamp(PixelBody& body);
    void stamp(PixelBody& body);
    int walkAlongSurface(int& x, int& y, int dir, int steps) const;
    void applyBuoyancy(PixelBody& body);
    void resolveDamage(PixelBody& body);
    bool rebuildShapes(PixelBody& body);
    void dissolvePixel(PixelBody& body, int px, int py);
    void removeDeadBodies();
    void updateTerrainColliders(float dt);
    void buildTerrainCollider(Chunk& chunk);

    World& world_;
    ParticleSystem& particles_;
    float gravity_;
    float lastDt_ = 1.0f / 60.0f;
    b2WorldId b2world_ = b2_nullWorldId;
    std::vector<std::unique_ptr<PixelBody>> bodies_;
    // One static Box2D body per chunk that has a collider, keyed by chunk
    // coordinates (cy, cx). A null id means the chunk was traced and has
    // nothing to collide with. An ordered map keeps the order in which
    // colliders are rebuilt, and so the whole simulation, reproducible.
    struct TerrainCollider {
        Chunk* chunk = nullptr;
        b2BodyId body = b2_nullBodyId;
    };
    std::map<std::pair<int, int>, TerrainCollider> terrain_;
};

}  // namespace lethyan
