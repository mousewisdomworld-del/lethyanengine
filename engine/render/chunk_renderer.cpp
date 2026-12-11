#include "engine/render/chunk_renderer.h"

#include <cmath>

#include <SDL3/SDL.h>

#include "engine/render/cell_color.h"

namespace lethyan {

ChunkRenderer::ChunkRenderer(SDL_Renderer* renderer) : renderer_(renderer) {
    scratch_.resize(kChunkCells);
}

ChunkRenderer::~ChunkRenderer() {
    reset();
}

void ChunkRenderer::reset() {
    for (auto& entry : textures_) SDL_DestroyTexture(entry.second);
    textures_.clear();
}

void ChunkRenderer::draw(World& world, const ParticleSystem& particles, const Camera& camera, int viewWidth,
                         int viewHeight) {
    const MaterialTable& materials = world.materials();
    const float size = kChunkSize * camera.zoom;

    for (Chunk* chunk : world.chunks()) {
        SDL_FRect dst;
        dst.x = std::floor((chunk->cx * kChunkSize - camera.x) * camera.zoom);
        dst.y = std::floor((chunk->cy * kChunkSize - camera.y) * camera.zoom);
        dst.w = size;
        dst.h = size;
        // Off-screen chunks keep collecting their dirty box until seen again.
        if (dst.x + dst.w < 0 || dst.y + dst.h < 0 || dst.x > viewWidth || dst.y > viewHeight) continue;

        SDL_Texture*& texture = textures_[chunk];
        DirtyRect dirty = chunk->renderRect;
        if (!texture) {
            texture = SDL_CreateTexture(renderer_, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, kChunkSize,
                                        kChunkSize);
            if (!texture) continue;
            SDL_SetTextureScaleMode(texture, SDL_SCALEMODE_NEAREST);
            SDL_SetTextureBlendMode(texture, SDL_BLENDMODE_BLEND);
            dirty = DirtyRect{0, 0, kChunkMask, kChunkMask};  // first upload is the whole chunk
        }

        if (!dirty.empty()) {
            int w = dirty.x1 - dirty.x0 + 1, h = dirty.y1 - dirty.y0 + 1;
            for (int y = 0; y < h; ++y) {
                const Cell* row = &chunk->at(dirty.x0, dirty.y0 + y);
                uint32_t* out = &scratch_[size_t(y) * w];
                for (int x = 0; x < w; ++x) out[x] = cellColor(row[x], materials);
            }
            SDL_Rect area{dirty.x0, dirty.y0, w, h};
            SDL_UpdateTexture(texture, &area, scratch_.data(), w * static_cast<int>(sizeof(uint32_t)));
            chunk->renderRect.clear();
        }

        SDL_RenderTexture(renderer_, texture, nullptr, &dst);
    }

    // Free-flying cells are not in the grid, so they are drawn on top.
    for (const Particle& p : particles.particles()) {
        uint32_t color = cellColor(p.cell, materials);
        SDL_SetRenderDrawColor(renderer_, (color >> 16) & 0xFF, (color >> 8) & 0xFF, color & 0xFF, 255);
        SDL_FRect dot{std::floor((std::floor(p.x) - camera.x) * camera.zoom),
                      std::floor((std::floor(p.y) - camera.y) * camera.zoom), camera.zoom, camera.zoom};
        SDL_RenderFillRect(renderer_, &dot);
    }
}

}  // namespace lethyan
