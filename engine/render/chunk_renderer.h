#pragma once

#include <cstdint>
#include <unordered_map>
#include <vector>

#include "engine/sim/particles.h"
#include "engine/world/world.h"

struct SDL_Renderer;
struct SDL_Texture;

namespace lethyan {

struct Camera {
    float x = 0.0f, y = 0.0f;  // world position of the top-left corner of the view
    float zoom = 2.0f;         // screen pixels per cell
};

// Draws the world with one texture per chunk. Only the part of a chunk that
// changed since the last frame (its renderRect) is converted and uploaded.
// Rigid bodies need no drawing of their own: they are stamped into the grid.
class ChunkRenderer {
public:
    explicit ChunkRenderer(SDL_Renderer* renderer);
    ~ChunkRenderer();

    ChunkRenderer(const ChunkRenderer&) = delete;
    ChunkRenderer& operator=(const ChunkRenderer&) = delete;

    void draw(World& world, const ParticleSystem& particles, const Camera& camera, int viewWidth, int viewHeight);

    // Drops all textures. Call when the world is replaced.
    void reset();

private:
    SDL_Renderer* renderer_;
    std::unordered_map<const Chunk*, SDL_Texture*> textures_;
    std::vector<uint32_t> scratch_;
};

}  // namespace lethyan
