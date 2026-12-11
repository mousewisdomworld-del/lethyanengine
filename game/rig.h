#pragma once

#include <functional>

#include "engine/core/types.h"
#include "game/canvas.h"

namespace game {

using lethyan::Vec2;

// Procedural animation for the horse and the rider. Nothing here is a sprite
// or a stored frame: every limb is placed each tick from a handful of
// numbers (speed, gait phase, time) with two-bone inverse kinematics, and
// each foot is planted on the actual ground under it.

// Height of the ground surface (the y of the first solid cell) under world x.
using GroundFn = std::function<float(float x, float yHint)>;

// --- Horse -------------------------------------------------------------------

struct HorseState {
    float x = 0, y = 0;    // ground point under the middle of the body
    int facing = 1;        // +1 right, -1 left
    float speed = 0;       // horizontal speed, cells per second
    float phase = 0;       // position in the stride cycle, 0..1
    float gait = 0;        // 0 walk, 1 trot, 2 gallop, blended in between
    float time = 0;        // seconds, drives breathing and the tail
    float headDip = 0;     // 0..1, lowers the head to graze
    float air = 0;         // 0..1, legs tucked up for a jump
    float slope = 0;       // how the ground falls away to the right (dy/dx), to tilt the body
    bool ridden = false;
};

struct HorsePose {
    Vec2 saddle;  // where a rider's hips go
    Vec2 muzzle;  // for the reins
};

// Ground covered in one full stride cycle at the given gait.
float horseStrideLength(float gait);

HorsePose horsePose(const HorseState& horse);
void drawHorse(Canvas& canvas, const HorseState& horse, Vec2 camera, const GroundFn& ground);

// --- Rider ---------------------------------------------------------------------

// What the rider has in hand.
enum class Held { None, Sword, Bow, Vial };

struct PersonState {
    float x = 0, y = 0;    // on foot: ground point under the body. Mounted: the saddle.
    int facing = 1;
    bool mounted = false;
    bool airborne = false; // mid-hop on or off the horse
    float speed = 0;
    float phase = 0;       // walk cycle, 0..1
    float time = 0;
    float swing = -1;      // 0..1 while swinging the sword, negative otherwise
    float throwing = -1;   // 0..1 while throwing, negative otherwise
    Held held = Held::Sword;
    float bowDraw = -1;    // 0..1 while drawing the bow, negative otherwise
    float aim = 0;         // direction of the drawn bow, radians in world space
    bool nocked = false;   // an arrow on the string
    bool vialInHand = false;
    Vec2 cape[4];          // trailing cloth, simulated by the game
};

struct PersonPose {
    Vec2 hip, shoulder, head;
    Vec2 handFront, handBack;
    Vec2 swordTip;
    bool swordOut = false;
    Vec2 bowGrip;          // where an arrow leaves the bow
};

float personStrideLength(float speed);

// Sword-arm angle for a swing at progress s (radians, 0 = straight ahead,
// negative = up). Exposed so the game can draw the trail of a swing.
float swingAngle(float s);

PersonPose personPose(const PersonState& person);
void drawPerson(Canvas& canvas, const PersonState& person, const PersonPose& pose, Vec2 camera,
                const GroundFn& ground);

// A vial at world position (x, y), rotated by `angle`.
void drawVial(Canvas& canvas, float x, float y, float angle, Vec2 camera);

}  // namespace game
