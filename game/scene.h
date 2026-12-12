#pragma once

#include <string>
#include <utility>
#include <vector>

#include "engine/engine.h"
#include "game/canvas.h"

namespace game {

// The world, left to right: the sea and the port of Ordaran, a valley,
// Mount Miyr, a long plain, the cliff city of Levencord, and above its top
// terrace, against the mountains at the end of the world, the camp.
inline constexpr int kWorldW = 16384;  // 256 chunks
inline constexpr int kWorldH = 4096;   // 64 chunks; only a band around the surface is created
inline constexpr int kPlainY = 2400;   // height of the open plains
inline constexpr int kSeaLevel = 2440;

// The camp is built in its own coordinates (x 0..kCampW, ground at
// kGroundY) and placed into the world at this offset. It stands at the end
// of the world, with the hall at its far end, because the hall closes off
// the ground it stands on.
inline constexpr int kCampW = 1440;
inline constexpr int kGroundY = 250;                       // top of the ground, camp coordinates
inline constexpr int kCampHeight = 490;                    // above the plains
inline constexpr int kCampX = 14880;                       // world x of camp x = 0
inline constexpr int kCampY = kPlainY - kCampHeight - kGroundY;  // world y of camp y = 0
inline constexpr int kCampGroundY = kCampY + kGroundY;     // top of the ground in the camp, world y

// PixelBody::tag of the chest: the one prop the rider walks through.
inline constexpr uint32_t kChestTag = 1;
// PixelBody::tag of the hall, and of the pieces it may break into.
inline constexpr uint32_t kHallTag = 2;

// A place where fire keeps being fed into the simulation (campfire, brazier).
// The flames themselves are ordinary fire cells: they rise, give off smoke,
// heat what they touch and can be put out for a moment by water.
struct FireSource {
    int x0, y0, x1, y1;   // cells in which new flames appear
    float perTick;        // average flames per tick
};

// A door in a wall: a block of `door` cells that E opens and closes. Open,
// the doorway is clear and the leaf shows folded back against the jamb, on
// the far wall. Burnt or blown away, it is gone.
struct Door {
    int x0, y0, w, h;  // the doorway, world cells
    int hinge;         // the side the leaf folds to: -1 left, +1 right
    bool open = false;
    std::vector<uint8_t> present;                          // door cells there when it was opened
    std::vector<std::pair<int, lethyan::Cell>> underLeaf;  // far-wall cells the open leaf covers
};

// The skyline of a city, painted behind the stretch of the world it stands
// in so that the few streets built in cells look like part of a larger
// city. Two layers: a far one and a nearer one, scrolling at different speeds.
struct Skyline {
    int x0, x1;          // world columns it shows over (fading in and out at the ends)
    Canvas far, near;    // tile horizontally; bottom row continues downward
    int groundY;         // world y the skyline stands on
};

struct Scene {
    // Picture drawn behind the simulated cells around the camp (fences, the
    // old wall), with its top-left corner at world (decorX, decorY).
    // Everything a body or a vial can hit is made of cells instead.
    Canvas decor;
    int decorX = 0, decorY = 0;
    // Height of the ground as built, per world column. Below the band of
    // created chunks the world is solid rock, drawn from this.
    std::vector<int> surface;
    std::vector<FireSource> fires;
    std::vector<Door> doors;
    std::vector<Skyline> skylines;
    float playerStartX = 0, horseStartX = 0;  // world x
    int width = kWorldW;  // how far the world reaches in x (the review street is shorter)
};

// Creates the world: terrain from end to end, then the camp with its hall,
// campfire, brazier and loose props.
void buildScene(lethyan::Engine& engine, Scene& scene);

// The review street: the Ordaran buildings on a quay by the water, then the
// Levencord buildings on a paved street, each under its city's skyline.
void buildReviewScene(lethyan::Engine& engine, Scene& scene);

// Builds a blueprint into the world with its bottom-left corner on
// (x, groundY): stone as fixed cells, every wooden part as a rigid body,
// doors and hearths registered with the scene.
struct Blueprint;
void placeBlueprint(lethyan::Engine& engine, Scene& scene, const Blueprint& bp, int x, int groundY);

// Paints the skyline layers of a city ("ordaran" or "levencord").
void paintSkyline(Skyline& skyline, const std::string& city);

// Top of the camp's own ground, in camp coordinates.
int campGroundTop(int campX);

// Far and middle backdrop layers (sky is drawn separately). Both tile
// horizontally and scroll slower than the world.
void paintBackdrops(Canvas& sky, Canvas& farLayer, Canvas& midLayer);

}  // namespace game
