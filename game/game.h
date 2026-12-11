#pragma once

#include <vector>

#include "engine/engine.h"
#include "game/canvas.h"
#include "game/rig.h"
#include "game/scene.h"

namespace game {

// What the player asked for during one tick.
struct Input {
    bool left = false, right = false, run = false;
    bool mount = false;      // get on or off the horse
    bool swing = false;      // swing the sword
    bool throwVial = false;  // throw a vial of water
    // Set when the action came from the mouse: act toward this world point.
    bool aimed = false;
    float aimX = 0, aimY = 0;
};

// The demo itself: a rider and a horse in a small camp built out of
// simulated cells. No graphics API in here; render() fills a Canvas.
class Game {
public:
    static constexpr int kViewW = 480, kViewH = 270;
    static constexpr float kTick = 1.0f / 60.0f;

    explicit Game(const lethyan::MaterialTable& materials);

    void update(const Input& input);  // one fixed tick
    void render(Canvas& frame);       // frame must be kViewW x kViewH

    // World position of the top-left corner of the view.
    Vec2 camera() const;

    lethyan::Engine& engine() { return engine_; }
    bool mounted() const { return mounted_; }
    Vec2 playerPosition() const { return Vec2{player_.x, player_.y}; }
    Vec2 horsePosition() const { return Vec2{horse_.x, horse_.y}; }
    size_t vialsInFlight() const;
    int vialsBroken() const { return vialsBroken_; }

private:
    struct Mover {
        float x = 0, y = 0;      // ground point under the body
        float vx = 0, vy = 0;
        int facing = 1;
        bool grounded = true;
        float drawY = 0;         // y smoothed for drawing, so small bumps do not jitter
    };
    struct Vial {
        float x, y, vx, vy;
        float angle, spin;
        bool resting = false;
    };

    // Terrain as the rider and horse see it.
    bool blocks(int x, int y) const;
    float groundUnder(float x, float yHint, int up, int down, int halfWidth) const;
    void moveOnGround(Mover& m, float dt, int maxStep);
    void steer(Mover& m, int dir, float maxSpeed, float accel, float brake, float dt);

    void toggleMount();
    PersonState personState() const;
    HorseState horseState() const;
    void updateCape(const PersonPose& pose, float vx);
    void applySword(const PersonPose& pose);
    void sweepBladeCell(int x, int y, Vec2 tipVelocity);
    void throwVial(const PersonPose& pose);
    void updateVials();
    void shatter(const Vial& vial, int hitX, int hitY);
    void feedFires();

    void drawCells(Canvas& frame, int camX, int camY);
    void drawLights(Canvas& frame, int camX, int camY);

    lethyan::Engine engine_;
    Scene scene_;
    Canvas sky_, farLayer_, midLayer_;

    Mover player_, horse_;
    bool mounted_ = false;
    float time_ = 0;

    // Rider animation state.
    float walkPhase_ = 0;
    float swing_ = -1, throwing_ = -1;
    bool vialReleased_ = false;
    bool throwAimed_ = false;
    Vec2 throwAim_{};
    float hop_ = -1;          // 0..1 while hopping on or off the horse
    bool hopMounting_ = false;
    Vec2 hopFrom_{}, hopTo_{};
    Vec2 cape_[4];
    bool capeReady_ = false;
    Vec2 prevHand_{}, prevTip_{};
    bool bladeMoving_ = false;
    std::vector<const lethyan::PixelBody*> struck_;  // bodies already hit by this swing

    // Horse animation state.
    float horsePhase_ = 0, horseGait_ = 0, horseIdle_ = 0, headDip_ = 0;

    std::vector<Vial> vials_;
    int vialsBroken_ = 0;
    float camX_ = 0;
    float lookAhead_ = 0;

    lethyan::MaterialId water_, glass_, flame_, grass_, chaff_, clothRed_, clothCream_, clothBlue_;
    // How solidly each material is drawn, 0..255. Gases are see-through.
    std::vector<uint8_t> opacity_;
};

}  // namespace game
