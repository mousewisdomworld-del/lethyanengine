// Lethyan Engine game demo: a rider, a horse and a camp made of simulated pixels.
// Built with LETHYAN_REVIEW defined, it is the building review instead: a
// street of the Ordaran and Levencord buildings under their skylines.
//
//   A / D or arrows   walk, or ride when mounted        Shift  run / gallop
//   Space             jump (the horse jumps when mounted)
//   E                 open or close the door in reach; otherwise get on or
//                     off the horse (stand next to it to mount)
//   W / Up            held while walking into the foot of a stair: climb it
//   S / Down          held on a stair: drop off it
//   Mouse wheel       pick a hotbar slot: sword, bow, water vial...
//   Left mouse or J   use it: swing the sword, throw the vial at the pointer,
//                     or hold to draw the bow and let go to shoot
//   I                 open the inventory: hover for details, drag to move,
//                     drop arrows on the bow to load them
//   R                 start over                        Esc    quit

#include <algorithm>
#include <memory>
#include <string>

#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>

#include "game/game.h"
#include "game_materials.h"

using namespace game;

namespace {

bool loadMaterials(lethyan::MaterialTable& table) {
    // The engine's materials first, then the game's own, as one file.
    std::string text = std::string(kEngineMaterials) + "\n" + kGameMaterials;
    std::string error;
    if (table.loadFromString(text, &error)) return true;
    SDL_Log("materials: %s", error.c_str());
    SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "Lethyan Engine", error.c_str(), nullptr);
    return false;
}

}  // namespace

int main(int, char**) {
    if (!SDL_Init(SDL_INIT_VIDEO)) {
        SDL_Log("SDL_Init failed: %s", SDL_GetError());
        return 1;
    }

    lethyan::MaterialTable materials;
    if (!loadMaterials(materials)) {
        SDL_Quit();
        return 1;
    }

#ifdef LETHYAN_REVIEW
    // The building review: a street of the city buildings, not the demo.
    const Game::Layout layout = Game::Layout::Review;
    const char* title =
        "Lethyan building review  |  A/D move, Shift run, Space jump  |  W at the foot of stairs: climb, S: drop off  |  E: open/close door  |  R restart";
#else
    const Game::Layout layout = Game::Layout::World;
    const char* title =
        "Lethyan Engine demo  |  A/D move, Shift run, Space jump  |  E door / mount  |  W climb stairs  |  Wheel: pick item, Left click: use  |  I inventory  |  R restart";
#endif
    // Open at the largest whole-number scale that fits comfortably on screen.
    int scale = 3;
    SDL_Rect usable;
    if (SDL_GetDisplayUsableBounds(SDL_GetPrimaryDisplay(), &usable)) {
        scale = std::min(usable.w * 9 / 10 / Game::kViewW, usable.h * 9 / 10 / Game::kViewH);
        scale = std::clamp(scale, 1, 6);
    }

    SDL_Window* window = nullptr;
    SDL_Renderer* renderer = nullptr;
    if (!SDL_CreateWindowAndRenderer(title, Game::kViewW * scale, Game::kViewH * scale, SDL_WINDOW_RESIZABLE, &window,
                                     &renderer)) {
        SDL_Log("Could not create the window: %s", SDL_GetError());
        SDL_Quit();
        return 1;
    }
    SDL_SetRenderVSync(renderer, 1);
    // The game draws a 480 x 270 picture; SDL scales it up by a whole number
    // so every pixel stays square and sharp at any window size.
    SDL_SetRenderLogicalPresentation(renderer, Game::kViewW, Game::kViewH, SDL_LOGICAL_PRESENTATION_INTEGER_SCALE);

    SDL_Texture* screen =
        SDL_CreateTexture(renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, Game::kViewW, Game::kViewH);
    if (!screen) {
        SDL_Log("Could not create the screen texture: %s", SDL_GetError());
        SDL_Quit();
        return 1;
    }
    SDL_SetTextureScaleMode(screen, SDL_SCALEMODE_NEAREST);

    auto world = std::make_unique<Game>(materials, layout);
    Canvas frame(Game::kViewW, Game::kViewH);

    // Presses are collected between ticks so that none is lost when the
    // display runs faster or slower than the simulation.
    Input pending;
    float wheel = 0.0f;  // scroll not yet turned into whole slot steps
    bool running = true;
    Uint64 lastTime = SDL_GetTicksNS();
    double accumulator = 0.0;

    while (running) {
        SDL_Event event;
        while (SDL_PollEvent(&event)) {
            if (event.type == SDL_EVENT_QUIT) {
                running = false;
            } else if (event.type == SDL_EVENT_KEY_DOWN && !event.key.repeat) {
                switch (event.key.key) {
                    case SDLK_ESCAPE: running = false; break;
                    case SDLK_E: pending.mount = true; break;
                    case SDLK_SPACE: pending.jump = true; break;
                    case SDLK_I: pending.inventory = true; break;
                    case SDLK_J: pending.use = true; break;
                    case SDLK_R: world = std::make_unique<Game>(materials, layout); break;
                    default: break;
                }
            } else if (event.type == SDL_EVENT_MOUSE_BUTTON_DOWN && event.button.button == SDL_BUTTON_LEFT) {
                pending.use = true;
                pending.pointerPressed = true;
            } else if (event.type == SDL_EVENT_MOUSE_BUTTON_UP && event.button.button == SDL_BUTTON_LEFT) {
                pending.pointerReleased = true;
            } else if (event.type == SDL_EVENT_MOUSE_WHEEL) {
                // Wheel down picks the next slot to the right, as in Minecraft.
                float notches = event.wheel.y * (event.wheel.direction == SDL_MOUSEWHEEL_FLIPPED ? -1.0f : 1.0f);
                wheel -= notches;
                int steps = static_cast<int>(wheel);
                pending.scroll += steps;
                wheel -= static_cast<float>(steps);
            }
        }

        const bool* keys = SDL_GetKeyboardState(nullptr);
        pending.left = keys[SDL_SCANCODE_A] || keys[SDL_SCANCODE_LEFT];
        pending.right = keys[SDL_SCANCODE_D] || keys[SDL_SCANCODE_RIGHT];
        pending.run = keys[SDL_SCANCODE_LSHIFT] || keys[SDL_SCANCODE_RSHIFT];
        pending.up = keys[SDL_SCANCODE_W] || keys[SDL_SCANCODE_UP];
        pending.down = keys[SDL_SCANCODE_S] || keys[SDL_SCANCODE_DOWN];
        // Where the pointer is: window -> 480x270 picture.
        {
            float wx = 0.0f, wy = 0.0f;
            SDL_MouseButtonFlags buttons = SDL_GetMouseState(&wx, &wy);
            float px = 0.0f, py = 0.0f;
            SDL_RenderCoordinatesFromWindow(renderer, wx, wy, &px, &py);
            pending.pointerX = px;
            pending.pointerY = py;
            pending.pointerInView = (SDL_GetWindowFlags(window) & SDL_WINDOW_MOUSE_FOCUS) && px >= 0.0f && py >= 0.0f &&
                                    px < Game::kViewW && py < Game::kViewH;
            pending.useHeld = (buttons & SDL_BUTTON_LMASK) || keys[SDL_SCANCODE_J];
        }

        Uint64 now = SDL_GetTicksNS();
        accumulator = std::min(accumulator + static_cast<double>(now - lastTime) * 1e-9, 4.0 * Game::kTick);
        lastTime = now;
        while (accumulator >= Game::kTick) {
            accumulator -= Game::kTick;
            world->update(pending);
            // One-shot actions are used up by the tick that saw them.
            pending.mount = pending.jump = pending.use = pending.inventory = false;
            pending.pointerPressed = pending.pointerReleased = false;
            pending.scroll = 0;
        }

        world->render(frame);
        SDL_UpdateTexture(screen, nullptr, frame.px.data(), Game::kViewW * static_cast<int>(sizeof(uint32_t)));
        SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255);
        SDL_RenderClear(renderer);
        SDL_RenderTexture(renderer, screen, nullptr, nullptr);
        SDL_RenderPresent(renderer);
    }

    SDL_DestroyTexture(screen);
    SDL_DestroyRenderer(renderer);
    SDL_DestroyWindow(window);
    SDL_Quit();
    return 0;
}
