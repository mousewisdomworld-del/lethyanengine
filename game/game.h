#pragma once

#include <cstdint>
#include <vector>

#include "engine/engine.h"
#include "game/canvas.h"
#include "game/inventory.h"
#include "game/rig.h"
#include "game/scene.h"

namespace game {

// What the player did during one tick. "Pressed" fields are true only on
// the tick that saw the press; "held" fields describe the current state.
struct Input {
    bool left = false, right = false, run = false;
    bool jump = false;           // pressed
    bool mount = false;          // pressed: get on or off the horse
    bool use = false;            // pressed: use the item in hand (left mouse or J)
    bool useHeld = false;        // still held: keeps the bow drawn
    bool inventory = false;      // pressed: open or close the inventory
    int scroll = 0;              // wheel notches; positive picks the next hotbar slot

    // The pointer, in view pixels (0..kViewW, 0..kViewH). It aims the bow
    // and the vial, and works the inventory when that is open.
    bool pointerInView = false;
    float pointerX = 0, pointerY = 0;
    bool pointerPressed = false, pointerReleased = false;  // left button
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
    bool playerOnGround() const { return (mounted_ ? horse_ : player_).grounded; }
    size_t vialsInFlight() const;
    int vialsBroken() const { return vialsBroken_; }

    Inventory& inventory() { return inventory_; }
    bool inventoryOpen() const { return inventoryOpen_; }
    int arrowsShot() const { return arrowsShot_; }
    int explosions() const { return explosions_; }
    size_t arrowsFlying() const;

private:
    struct Mover {
        float x = 0, y = 0;      // ground point under the middle of the body
        float vx = 0, vy = 0;
        int facing = 1;
        bool grounded = true;
        float drawY = 0;         // y smoothed for drawing, so small steps do not jitter
    };
    // The space a body takes up above its ground point: legs (columns
    // x-footHalfWidth..x+footHalfWidth, the bottom footHeight rows) under
    // a wider body (x-halfWidth..x+halfWidth, up to `height` rows). Narrow
    // legs let it stand on a slope without hovering on its downhill corner.
    struct Box {
        int halfWidth, height, footHalfWidth, footHeight;
    };
    struct Vial {
        float x, y, vx, vy;
        float angle, spin;
        bool resting = false;
    };
    struct Arrow {
        float x, y, vx, vy;      // position of the tip
        float angle;
        Item kind;
        bool stuck = false;      // lodged in the world
        bool spent = false;      // has hit something already; it only falls now
        int anchorX = 0, anchorY = 0;  // the cell its head is in, while stuck
        // Stuck in a prop: which one, and where on it (body space).
        const lethyan::PixelBody* body = nullptr;
        Vec2 local{};
        float localAngle = 0;
        float burning = 0;       // seconds the head of a fire arrow keeps burning
    };
    struct Flash {
        float x, y, age;
    };

    // --- The world as the rider and the horse feel it -----------------------
    void refreshChestCells();
    bool inChest(int x, int y) const;
    bool solidAt(int x, int y) const;
    // The far walls of buildings: cells that everything in the game passes in front of.
    bool backing(lethyan::MaterialId m) const { return m == wallPlank_ || m == lamplight_; }
    bool boxFree(float x, float y, Box box) const;
    // First solid cell of a rigid body inside the box, for pushing it.
    lethyan::PixelBody* bodyInBox(float x, float y, Box box, Vec2& contact);
    float groundUnder(float x, float yHint, int up, int down, int halfWidth) const;
    float dropTo(float x, float fromY, Box box) const;  // ground point found by falling straight down
    // Moves by vx/vy, sliding along walls, stepping up small ledges and
    // falling under gravity. Returns the prop it walked into, if any.
    lethyan::PixelBody* move(Mover& m, Box box, int stepUp, float dt, Vec2& contact);
    void steer(Mover& m, int dir, float maxSpeed, float accel, float brake, float dt);
    void push(lethyan::PixelBody* body, Vec2 contact, float speed);

    void toggleMount();
    PersonState personState() const;
    HorseState horseState() const;
    void updateCape(const PersonPose& pose, float vx);

    // --- Items --------------------------------------------------------------
    void handleInventory(const Input& input);
    void useItems(const Input& input);
    void applySword(const PersonPose& pose);
    void sweepBladeCell(int x, int y, Vec2 tipVelocity);
    void throwVial(const PersonPose& pose);
    void updateVials();
    void shatter(const Vial& vial, int hitX, int hitY);
    // The furthest point from `from` toward `to` that a thrown or shot
    // thing can start at without having passed through a wall.
    Vec2 launchPoint(Vec2 from, Vec2 to) const;
    void shootArrow(const PersonPose& pose);
    bool arrowStopsAt(int x, int y) const;
    void updateArrows();
    void ignite(int x, int y);
    void explode(float x, float y);
    void feedFires();

    void drawCells(Canvas& frame, int camX, int camY);
    void drawArrows(Canvas& frame, int camX, int camY);
    void drawLights(Canvas& frame, int camX, int camY);

    lethyan::Engine engine_;
    Scene scene_;
    Canvas sky_, farLayer_, midLayer_, hudScratch_;

    Mover player_, horse_;
    bool mounted_ = false;
    float time_ = 0;
    float jumpBuffer_ = 0, coyote_ = 0;

    // Rider animation state.
    float walkPhase_ = 0;
    float swing_ = -1, throwing_ = -1;
    bool vialReleased_ = false;
    Vec2 throwAim_{};
    float bowDraw_ = -1;      // 0..1 while drawing
    float aim_ = 0;
    float hop_ = -1;          // 0..1 while hopping on or off the horse
    bool hopMounting_ = false;
    Vec2 hopFrom_{}, hopTo_{};
    Vec2 cape_[4];
    bool capeReady_ = false;
    Vec2 prevHand_{}, prevTip_{};
    bool bladeMoving_ = false;
    std::vector<const lethyan::PixelBody*> struck_;  // bodies already hit by this swing

    // Horse animation state.
    float horsePhase_ = 0, horseGait_ = 0, horseIdle_ = 0, headDip_ = 0, horseAir_ = 0, horseSlope_ = 0;

    Inventory inventory_;
    bool inventoryOpen_ = false;
    bool pointerInView_ = false;
    float pointerX_ = 0, pointerY_ = 0;

    std::vector<Vial> vials_;
    int vialsBroken_ = 0;
    std::vector<Arrow> arrows_;
    int arrowsShot_ = 0, explosions_ = 0;
    std::vector<Flash> flashes_;
    std::vector<uint32_t> chestCells_;  // sorted y * kWorldW + x
    float camX_ = 0, camY_ = 0;
    float lookAhead_ = 0;

    lethyan::MaterialId water_, glass_, flame_, smoke_, grass_, chaff_, ash_, clothRed_, clothCream_, clothBlue_;
    lethyan::MaterialId wallPlank_, lamplight_;
    // How solidly each material is drawn, 0..255. Gases are see-through.
    std::vector<uint8_t> opacity_;
};

}  // namespace game
