// Lethyan Engine sandbox: paint materials, drop rigid bodies, watch them interact.
//
//   Left mouse     paint the selected material
//   Right mouse    erase (also carves rigid bodies)
//   Mouse wheel    brush size
//   1-9, 0         select material          [ and ]  previous / next material
//   B / N / M      drop a wood crate / steel block / rock block at the cursor
//   Space          pause                    R  reset the scene
//   Arrows, WASD   move the camera          Esc  quit

#include <algorithm>
#include <cstdio>
#include <memory>
#include <string>
#include <vector>

#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>

#include "embedded_materials.h"
#include "engine/app/demo_scene.h"
#include "engine/engine.h"
#include "engine/render/chunk_renderer.h"

using namespace lethyan;

namespace {

bool loadMaterials(MaterialTable& table) {
    std::vector<std::string> candidates;
    if (const char* base = SDL_GetBasePath()) candidates.push_back(std::string(base) + "data/materials.ini");
    candidates.push_back("data/materials.ini");
    candidates.push_back(std::string(LETHYAN_DATA_DIR) + "/materials.ini");

    std::string error;
    for (const std::string& path : candidates) {
        MaterialTable loaded;
        if (loaded.loadFromFile(path, &error)) {
            table = std::move(loaded);
            return true;
        }
        // A file that exists but does not parse is a real error; report it.
        if (error.rfind("cannot open", 0) != 0) {
            SDL_Log("%s: %s", path.c_str(), error.c_str());
            return false;
        }
    }
    // No file anywhere: use the copy built into the executable.
    MaterialTable builtIn;
    if (!builtIn.loadFromString(kEmbeddedMaterials, &error)) {
        SDL_Log("built-in materials: %s", error.c_str());
        return false;
    }
    table = std::move(builtIn);
    return true;
}

std::unique_ptr<Engine> makeEngine(const MaterialTable& materials) {
    auto engine = std::make_unique<Engine>(materials);
    buildDemoScene(*engine);
    return engine;
}

void paintBrush(Engine& engine, int cx, int cy, int radius, MaterialId material, bool erase) {
    World& world = engine.world();
    const bool solid = !erase && engine.materials()[material].phase == Phase::Solid;
    for (int dy = -radius; dy <= radius; ++dy) {
        for (int dx = -radius; dx <= radius; ++dx) {
            if (dx * dx + dy * dy > radius * radius) continue;
            int x = cx + dx, y = cy + dy;
            const Cell* cell = world.cellPtr(x, y);
            if (!cell) continue;
            if (erase) {
                // Erasing a rigid-body pixel is fine: the body notices and re-traces itself.
                if (cell->material != 0) world.setCell(x, y, Cell{});
            } else if (cell->material == 0 || (solid && !cell->rigid())) {
                // Loose materials only fill empty space; solids replace what is there.
                world.paint(x, y, material);
            }
        }
    }
}

}  // namespace

int main(int, char**) {
    if (!SDL_Init(SDL_INIT_VIDEO)) {
        SDL_Log("SDL_Init failed: %s", SDL_GetError());
        return 1;
    }

    MaterialTable materials;
    if (!loadMaterials(materials)) {
        SDL_Quit();
        return 1;
    }

    Camera camera;
    camera.zoom = 2.0f;
    const int windowWidth = static_cast<int>(kDemoWidth * camera.zoom);
    const int windowHeight = static_cast<int>(kDemoHeight * camera.zoom);

    SDL_Window* window = nullptr;
    SDL_Renderer* sdlRenderer = nullptr;
    if (!SDL_CreateWindowAndRenderer("Lethyan Engine", windowWidth, windowHeight, SDL_WINDOW_RESIZABLE, &window,
                                     &sdlRenderer)) {
        SDL_Log("Could not create the window: %s", SDL_GetError());
        SDL_Quit();
        return 1;
    }
    SDL_SetRenderVSync(sdlRenderer, 1);

    std::unique_ptr<Engine> engine = makeEngine(materials);
    ChunkRenderer chunkRenderer(sdlRenderer);

    // Everything except "empty" can be painted.
    std::vector<MaterialId> palette;
    for (size_t i = 1; i < materials.size(); ++i) palette.push_back(static_cast<MaterialId>(i));
    size_t selected = 0;
    int brush = 4;
    bool paused = false;
    bool running = true;

    const MaterialId wood = materials.find("wood");
    const MaterialId steel = materials.find("steel");
    const MaterialId rock = materials.find("rock");

    Uint64 lastTime = SDL_GetTicksNS();
    double accumulator = 0.0;
    double titleTimer = 0.0, simSeconds = 0.0;
    int frames = 0, steps = 0;

    while (running) {
        float mouseX = 0.0f, mouseY = 0.0f;
        SDL_MouseButtonFlags buttons = SDL_GetMouseState(&mouseX, &mouseY);
        int cellX = static_cast<int>(camera.x + mouseX / camera.zoom);
        int cellY = static_cast<int>(camera.y + mouseY / camera.zoom);

        SDL_Event event;
        while (SDL_PollEvent(&event)) {
            if (event.type == SDL_EVENT_QUIT) {
                running = false;
            } else if (event.type == SDL_EVENT_MOUSE_WHEEL) {
                brush = std::clamp(brush + (event.wheel.y > 0 ? 1 : -1), 1, 24);
            } else if (event.type == SDL_EVENT_KEY_DOWN && !event.key.repeat) {
                SDL_Keycode key = event.key.key;
                auto dropBox = [&](MaterialId material, int w, int h) {
                    if (material == MaterialTable::kNotFound) return;
                    float angle = engine->world().rng().range(-0.5f, 0.5f);
                    engine->physics().createBox(static_cast<float>(cellX), static_cast<float>(cellY), w, h, material,
                                                angle);
                };
                if (key == SDLK_ESCAPE) running = false;
                else if (key == SDLK_SPACE) paused = !paused;
                else if (key == SDLK_R) {
                    chunkRenderer.reset();
                    engine = makeEngine(materials);
                } else if (key == SDLK_B) dropBox(wood, 24, 18);
                else if (key == SDLK_N) dropBox(steel, 14, 14);
                else if (key == SDLK_M) dropBox(rock, 18, 18);
                else if (key == SDLK_LEFTBRACKET) selected = (selected + palette.size() - 1) % palette.size();
                else if (key == SDLK_RIGHTBRACKET) selected = (selected + 1) % palette.size();
                else if (key >= SDLK_0 && key <= SDLK_9) {
                    size_t index = key == SDLK_0 ? 9 : static_cast<size_t>(key - SDLK_1);
                    if (index < palette.size()) selected = index;
                }
            }
        }

        Uint64 now = SDL_GetTicksNS();
        double frameSeconds = static_cast<double>(now - lastTime) * 1e-9;
        lastTime = now;

        // Camera.
        const bool* keys = SDL_GetKeyboardState(nullptr);
        float pan = 300.0f * static_cast<float>(frameSeconds);
        if (keys[SDL_SCANCODE_LEFT] || keys[SDL_SCANCODE_A]) camera.x -= pan;
        if (keys[SDL_SCANCODE_RIGHT] || keys[SDL_SCANCODE_D]) camera.x += pan;
        if (keys[SDL_SCANCODE_UP] || keys[SDL_SCANCODE_W]) camera.y -= pan;
        if (keys[SDL_SCANCODE_DOWN] || keys[SDL_SCANCODE_S]) camera.y += pan;

        // Painting works while paused too.
        if (buttons & SDL_BUTTON_LMASK) paintBrush(*engine, cellX, cellY, brush, palette[selected], false);
        if (buttons & SDL_BUTTON_RMASK) paintBrush(*engine, cellX, cellY, brush, 0, true);

        // Fixed time step: the simulation always advances in 1/60 s ticks,
        // however fast or slow the display is.
        accumulator = std::min(accumulator + frameSeconds, 3.0 * Engine::kTimeStep);
        while (accumulator >= Engine::kTimeStep) {
            accumulator -= Engine::kTimeStep;
            if (paused) continue;
            Uint64 t0 = SDL_GetTicksNS();
            engine->step();
            simSeconds += static_cast<double>(SDL_GetTicksNS() - t0) * 1e-9;
            ++steps;
        }

        int viewWidth = windowWidth, viewHeight = windowHeight;
        SDL_GetRenderOutputSize(sdlRenderer, &viewWidth, &viewHeight);
        SDL_SetRenderDrawColor(sdlRenderer, 18, 18, 22, 255);
        SDL_RenderClear(sdlRenderer);
        chunkRenderer.draw(engine->world(), engine->particles(), camera, viewWidth, viewHeight);
        SDL_RenderPresent(sdlRenderer);

        ++frames;
        titleTimer += frameSeconds;
        if (titleTimer >= 0.5) {
            char title[256];
            std::snprintf(title, sizeof(title),
                          "Lethyan Engine | %s, brush %d | %.0f fps | sim %.2f ms | awake chunks %d/%zu | bodies %zu | "
                          "particles %zu%s",
                          materials[palette[selected]].name.c_str(), brush, frames / titleTimer,
                          steps ? simSeconds * 1000.0 / steps : 0.0, engine->sim().activeChunks(),
                          engine->world().chunks().size(), engine->physics().bodyCount(), engine->particles().count(),
                          paused ? " | PAUSED" : "");
            SDL_SetWindowTitle(window, title);
            titleTimer = 0.0;
            simSeconds = 0.0;
            frames = 0;
            steps = 0;
        }
    }

    chunkRenderer.reset();
    engine.reset();
    SDL_DestroyRenderer(sdlRenderer);
    SDL_DestroyWindow(window);
    SDL_Quit();
    return 0;
}
