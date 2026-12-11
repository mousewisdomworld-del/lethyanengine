#include "game/rig.h"

#include <algorithm>
#include <cmath>

namespace game {

namespace {

constexpr float kPi = 3.14159265f;
constexpr float kTau = 6.2831853f;

float fract(float v) {
    return v - std::floor(v);
}

float smooth(float t) {
    t = std::clamp(t, 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

float lerp(float a, float b, float t) {
    return a + (b - a) * t;
}

// Middle joint of a two-bone limb from a to b. `bendX` picks the side the
// joint sticks out on: positive = toward +x.
Vec2 twoBone(Vec2 a, Vec2 b, float l1, float l2, float bendX) {
    float dx = b.x - a.x, dy = b.y - a.y;
    float d = std::clamp(std::sqrt(dx * dx + dy * dy), 0.001f, l1 + l2 - 0.001f);
    float base = std::atan2(dy, dx);
    float cosA = std::clamp((l1 * l1 + d * d - l2 * l2) / (2.0f * l1 * d), -1.0f, 1.0f);
    float a1 = base - std::acos(cosA), a2 = base + std::acos(cosA);
    Vec2 k1{a.x + l1 * std::cos(a1), a.y + l1 * std::sin(a1)};
    Vec2 k2{a.x + l1 * std::cos(a2), a.y + l1 * std::sin(a2)};
    return ((k1.x - k2.x) * bendX >= 0.0f) ? k1 : k2;
}

// Where a foot is in its step. Stance: planted, sliding back under the body.
// Swing: lifted and carried forward. Returns the offset along the direction
// of travel and the lift off the ground.
void stepCycle(float p, float duty, float stride, float lift, float& along, float& up) {
    p = fract(p);
    if (p < duty) {
        along = stride * (0.5f - p / duty);
        up = 0.0f;
    } else {
        float u = (p - duty) / (1.0f - duty);
        along = stride * (-0.5f + u);
        up = lift * std::sin(kPi * u);
    }
}

// Gait weights from the blended gait number: walk, trot, gallop.
struct Gait {
    float walk, trot, gallop;
    float duty, stride, lift;
};

Gait gaitOf(float g) {
    Gait gait;
    gait.walk = std::clamp(1.0f - g, 0.0f, 1.0f);
    gait.gallop = std::clamp(g - 1.0f, 0.0f, 1.0f);
    gait.trot = 1.0f - gait.walk - gait.gallop;
    gait.duty = gait.walk * 0.62f + gait.trot * 0.50f + gait.gallop * 0.36f;
    gait.stride = gait.walk * 9.0f + gait.trot * 13.0f + gait.gallop * 20.0f;
    gait.lift = gait.walk * 2.5f + gait.trot * 4.0f + gait.gallop * 5.5f;
    return gait;
}

// Footfall order. Legs: 0 near hind, 1 near fore, 2 far hind, 3 far fore.
// Walk is four evenly spaced beats, trot moves diagonal pairs together,
// gallop bunches the hind pair then the fore pair. Blending happens on the
// unit circle so offsets wrap correctly.
float legOffset(int leg, const Gait& gait) {
    static const float walk[4] = {0.00f, 0.25f, 0.50f, 0.75f};
    static const float trot[4] = {0.00f, 0.50f, 0.50f, 0.00f};
    static const float gallop[4] = {0.00f, 0.45f, 0.12f, 0.57f};
    float sx = gait.walk * std::cos(kTau * walk[leg]) + gait.trot * std::cos(kTau * trot[leg]) +
               gait.gallop * std::cos(kTau * gallop[leg]);
    float sy = gait.walk * std::sin(kTau * walk[leg]) + gait.trot * std::sin(kTau * trot[leg]) +
               gait.gallop * std::sin(kTau * gallop[leg]);
    return std::atan2(sy, sx) / kTau;
}

// Shared body placement for horsePose and drawHorse.
struct HorseFrame {
    Gait gait;
    float moving;       // 0 standing .. 1 in motion
    float bob, pitch;   // vertical bounce and rocking
    Vec2 chest, haunch; // centres of the two body masses
    float backY;        // top of the back at the saddle
    Vec2 neckBase, neckTop, muzzle;
};

HorseFrame frameOf(const HorseState& h) {
    HorseFrame fr;
    const float f = static_cast<float>(h.facing);
    fr.gait = gaitOf(h.gait);
    fr.moving = std::clamp(h.speed / 18.0f, 0.0f, 1.0f);
    float p = h.phase;
    fr.bob = fr.moving * (fr.gait.walk * 0.5f * std::sin(2.0f * kTau * p) + fr.gait.trot * 1.2f * std::sin(2.0f * kTau * p) +
                          fr.gait.gallop * 2.0f * std::sin(kTau * p));
    fr.pitch = fr.moving * fr.gait.gallop * 1.4f * std::cos(kTau * p);
    float breath = (1.0f - fr.moving) * 0.35f * std::sin(h.time * 1.7f);
    float baseY = h.y - 17.0f + fr.bob - breath;
    // On a slope the chest and haunch follow the ground under them.
    float tilt = std::clamp(h.slope, -0.8f, 0.8f) * 8.0f * f;
    fr.chest = Vec2{h.x + 8.0f * f, baseY - fr.pitch + tilt};
    fr.haunch = Vec2{h.x - 8.0f * f, baseY - 0.5f + fr.pitch - tilt};
    fr.backY = baseY - 4.5f;

    float nod = fr.moving * fr.gait.walk * 1.0f * std::sin(2.0f * kTau * p + 1.0f);
    float reach = fr.moving * fr.gait.gallop;
    fr.neckBase = Vec2{fr.chest.x + 2.0f * f, fr.chest.y - 3.0f};
    fr.neckTop = Vec2{h.x + (15.0f + 2.0f * reach + 2.0f * h.headDip) * f,
                      fr.chest.y - 9.5f + nod + 2.5f * reach + 10.0f * h.headDip};
    fr.muzzle = Vec2{fr.neckTop.x + (7.0f - 1.5f * h.headDip) * f, fr.neckTop.y + 4.5f + 3.0f * h.headDip};
    return fr;
}

}  // namespace

// ---------------------------------------------------------------------------
// Horse
// ---------------------------------------------------------------------------

float horseStrideLength(float gait) {
    Gait g = gaitOf(gait);
    return g.stride / g.duty;
}

HorsePose horsePose(const HorseState& h) {
    HorseFrame fr = frameOf(h);
    HorsePose pose;
    pose.saddle = Vec2{h.x - 1.0f * static_cast<float>(h.facing), fr.backY - 1.0f};
    pose.muzzle = fr.muzzle;
    return pose;
}

void drawHorse(Canvas& canvas, const HorseState& h, Vec2 camera, const GroundFn& ground) {
    const float f = static_cast<float>(h.facing);
    const HorseFrame fr = frameOf(h);
    const float ox = -camera.x, oy = -camera.y;

    const uint32_t coat = rgb(214, 205, 186);
    const uint32_t coatShade = rgb(182, 172, 152);
    const uint32_t coatFar = rgb(150, 141, 124);
    const uint32_t dark = rgb(72, 62, 54);
    const uint32_t hoof = rgb(46, 40, 36);

    // --- Legs ---------------------------------------------------------------
    struct Leg {
        Vec2 hip, knee, foot;
        bool fore, farSide;
    };
    Leg legs[4];
    for (int i = 0; i < 4; ++i) {
        Leg& leg = legs[i];
        leg.fore = (i % 2) == 1;
        leg.farSide = i >= 2;
        const Vec2& mass = leg.fore ? fr.chest : fr.haunch;
        leg.hip = Vec2{mass.x + (leg.fore ? -1.0f : 0.0f) * f + (leg.farSide ? 1.5f * f : 0.0f), mass.y + 3.5f};

        float along = 0.0f, up = 0.0f;
        stepCycle(h.phase + legOffset(i, fr.gait), fr.gait.duty, fr.gait.stride, fr.gait.lift, along, up);
        float neutral = leg.hip.x + (leg.fore ? 0.5f : -1.0f) * f;
        float fx = neutral + along * f * fr.moving;
        float gy = ground(fx, h.y);
        // Never ask a leg to reach further than it is long.
        gy = std::clamp(gy, leg.hip.y + 6.0f, leg.hip.y + 13.6f);
        leg.foot = Vec2{fx, gy - 0.5f - up * fr.moving};
        if (h.air > 0.0f) {
            // Jumping: fore legs fold up under the chest, hind legs trail.
            Vec2 tucked = leg.fore ? Vec2{leg.hip.x + 3.5f * f, leg.hip.y + 8.0f} : Vec2{leg.hip.x - 5.0f * f, leg.hip.y + 11.0f};
            leg.foot = Vec2{leg.foot.x + (tucked.x - leg.foot.x) * h.air, leg.foot.y + (tucked.y - leg.foot.y) * h.air};
        }
        // Fore legs fold forward at the knee, hind legs back at the hock.
        leg.knee = twoBone(leg.hip, leg.foot, 7.0f, 7.0f, leg.fore ? f : -f);
    }
    auto drawLeg = [&](const Leg& leg) {
        uint32_t c = leg.farSide ? coatFar : coatShade;
        canvas.line(leg.hip.x + ox, leg.hip.y + oy, leg.knee.x + ox, leg.knee.y + oy, c, 2);
        canvas.line(leg.knee.x + ox, leg.knee.y + oy, leg.foot.x + ox, leg.foot.y + oy, c, 1);
        canvas.line(leg.knee.x + ox + f, leg.knee.y + oy, leg.foot.x + ox + f, leg.foot.y + oy - 2.0f, c, 1);
        canvas.rect(static_cast<int>(std::floor(leg.foot.x + ox)), static_cast<int>(std::floor(leg.foot.y + oy)), 2, 1,
                    hoof);
    };
    drawLeg(legs[2]);
    drawLeg(legs[3]);

    // --- Tail: streams out behind at speed, sways when standing -------------
    {
        float lag = std::clamp(h.speed / 170.0f, 0.0f, 1.0f);
        float sway = (1.0f - lag) * 1.3f * std::sin(h.time * 2.3f);
        Vec2 root{fr.haunch.x - 5.0f * f, fr.haunch.y - 3.0f};
        Vec2 a{root.x - (2.0f + 3.0f * lag) * f, root.y + 3.0f - lag};
        Vec2 b{root.x - (3.0f + 6.0f * lag) * f + sway, root.y + 8.0f - 4.0f * lag};
        Vec2 c{root.x - (3.0f + 9.0f * lag) * f + 1.6f * sway, root.y + 12.0f - 7.0f * lag};
        canvas.line(root.x + ox, root.y + oy, a.x + ox, a.y + oy, dark, 2);
        canvas.line(a.x + ox, a.y + oy, b.x + ox, b.y + oy, dark, 2);
        canvas.line(b.x + ox, b.y + oy, c.x + ox, c.y + oy, dark, 1);
    }

    // --- Body: barrel between a chest and a haunch --------------------------
    Vec2 mid{(fr.chest.x + fr.haunch.x) * 0.5f, (fr.chest.y + fr.haunch.y) * 0.5f};
    canvas.ellipse(mid.x + ox, mid.y + oy + 0.5f, 10.5f, 4.6f, coat);
    canvas.disc(fr.chest.x + ox, fr.chest.y + oy, 5.0f, coat);
    canvas.disc(fr.haunch.x + ox, fr.haunch.y + oy, 5.3f, coat);
    // Belly in shadow.
    canvas.line(fr.haunch.x + ox + 2.0f * f, mid.y + oy + 4.0f, fr.chest.x + ox - 3.0f * f, mid.y + oy + 4.0f, coatShade);

    // --- Neck and head --------------------------------------------------------
    // The neck is a wedge: deep where it meets the chest, slim at the poll.
    canvas.line(fr.neckBase.x + ox - 3.0f * f, fr.neckBase.y + oy + 1.0f, fr.neckTop.x + ox - f, fr.neckTop.y + oy + 1.0f,
                coat, 3);
    canvas.line(fr.neckBase.x + ox, fr.neckBase.y + oy, fr.neckTop.x + ox, fr.neckTop.y + oy, coat, 3);
    canvas.line(fr.neckBase.x + ox + f, fr.neckBase.y + oy + 4.0f, fr.neckTop.x + ox + f, fr.neckTop.y + oy + 2.0f, coat, 3);
    canvas.line(fr.neckBase.x + ox + 2.0f * f, fr.neckBase.y + oy + 6.0f, fr.neckTop.x + ox + f, fr.neckTop.y + oy + 4.0f,
                coatShade, 1);
    // Head: a broad cheek tapering to the muzzle.
    canvas.disc(fr.neckTop.x + ox + 1.0f * f, fr.neckTop.y + oy + 1.0f, 2.9f, coat);
    canvas.line(fr.neckTop.x + ox + f, fr.neckTop.y + oy, fr.muzzle.x + ox, fr.muzzle.y + oy, coat, 3);
    canvas.line(fr.neckTop.x + ox + 2.0f * f, fr.neckTop.y + oy + 3.0f, fr.muzzle.x + ox - f, fr.muzzle.y + oy + 2.0f, coatShade);
    // Ear, eye, nostril.
    canvas.line(fr.neckTop.x + ox - f, fr.neckTop.y + oy - 2.0f, fr.neckTop.x + ox - f, fr.neckTop.y + oy - 4.0f, coat);
    canvas.set(static_cast<int>(std::floor(fr.neckTop.x + ox + 2.0f * f)), static_cast<int>(std::floor(fr.neckTop.y + oy)),
               dark);
    canvas.set(static_cast<int>(std::floor(fr.muzzle.x + ox + f)), static_cast<int>(std::floor(fr.muzzle.y + oy + 1.0f)),
               dark);
    // Mane along the crest, and a forelock.
    canvas.line(fr.neckBase.x + ox - 4.0f * f, fr.neckBase.y + oy - 1.0f, fr.neckTop.x + ox - 3.0f * f,
                fr.neckTop.y + oy - 1.0f, dark, 2);
    canvas.set(static_cast<int>(std::floor(fr.neckTop.x + ox + f)), static_cast<int>(std::floor(fr.neckTop.y + oy - 2.0f)),
               dark);

    drawLeg(legs[0]);
    drawLeg(legs[1]);

    // --- Tack -----------------------------------------------------------------
    {
        const uint32_t blanket = rgb(150, 44, 40), blanketTrim = rgb(212, 172, 78), leather = rgb(96, 62, 38);
        int bx = static_cast<int>(std::floor(h.x + ox - 4.5f)), by = static_cast<int>(std::floor(fr.backY + oy));
        canvas.rect(bx, by, 9, 5, blanket);
        canvas.rect(bx, by + 4, 9, 1, blanketTrim);
        canvas.rect(bx + 1, by - 1, 7, 2, leather);
        canvas.rect(bx + (f > 0 ? 0 : 7), by - 2, 2, 1, leather);  // cantle
        // Girth and bridle.
        canvas.line(h.x + ox + 2.0f * f, fr.backY + oy + 5.0f, h.x + ox + 2.0f * f, fr.backY + oy + 9.0f, leather);
        canvas.line(fr.neckTop.x + ox + 3.0f * f, fr.neckTop.y + oy - 1.0f, fr.neckTop.x + ox + 3.0f * f,
                    fr.neckTop.y + oy + 3.0f, leather);
    }
}

// ---------------------------------------------------------------------------
// Rider
// ---------------------------------------------------------------------------

float personStrideLength(float speed) {
    float run = std::clamp((speed - 55.0f) / 40.0f, 0.0f, 1.0f);
    float stride = 6.0f + 3.5f * run;
    return stride / 0.58f;
}

float swingAngle(float s) {
    // Wind up over the shoulder, cut down through the front, recover.
    const float ready = -1.1f, top = -2.5f, low = 1.05f, rest = 0.5f;
    if (s < 0.18f) return lerp(ready, top, smooth(s / 0.18f));
    if (s < 0.55f) return lerp(top, low, smooth((s - 0.18f) / 0.37f));
    return lerp(low, rest, smooth((s - 0.55f) / 0.45f));
}

PersonPose personPose(const PersonState& p) {
    PersonPose pose;
    const float f = static_cast<float>(p.facing);
    float moving = (p.mounted || p.airborne) ? 0.0f : std::clamp(p.speed / 25.0f, 0.0f, 1.0f);
    float run = std::clamp((p.speed - 55.0f) / 40.0f, 0.0f, 1.0f) * moving;

    if (p.mounted) {
        pose.hip = Vec2{p.x, p.y};
        pose.shoulder = Vec2{p.x + 0.5f * f, p.y - 6.5f};
    } else {
        float dip = moving * 0.8f * std::fabs(std::sin(kTau * p.phase));
        float breath = (1.0f - moving) * 0.3f * std::sin(p.time * 2.0f);
        pose.hip = Vec2{p.x, p.y - 8.5f + dip};
        pose.shoulder = Vec2{p.x + (0.6f * moving + 1.0f * run) * f, pose.hip.y - 6.5f - breath};
    }
    pose.head = Vec2{pose.shoulder.x + 0.5f * f, pose.shoulder.y - 3.0f};

    // Arms. The off arm swings against the legs, or holds the reins.
    float armSwing = std::sin(kTau * p.phase) * 2.8f * moving;
    pose.handBack = p.mounted ? Vec2{pose.hip.x + 4.0f * f, pose.hip.y - 2.0f}
                              : Vec2{pose.shoulder.x - armSwing * f - 0.5f * f, pose.shoulder.y + 6.0f};
    pose.handFront = Vec2{pose.shoulder.x + armSwing * f + 1.0f * f, pose.shoulder.y + 6.0f};
    pose.swordTip = pose.handFront;
    pose.swordOut = false;
    pose.bowGrip = pose.handFront;

    if (p.held == Held::Bow && p.bowDraw >= 0.0f) {
        // Bow arm straight out along the aim, string hand pulled back to the cheek.
        Vec2 dir{std::cos(p.aim), std::sin(p.aim)};
        Vec2 root{pose.shoulder.x, pose.shoulder.y + 0.5f};
        pose.handFront = Vec2{root.x + dir.x * 6.5f, root.y + dir.y * 6.5f};
        float pull = 5.5f - 5.0f * smooth(p.bowDraw);
        pose.handBack = Vec2{root.x + dir.x * pull - dir.y * 0.5f * f, root.y + dir.y * pull - 0.5f};
        pose.bowGrip = pose.handFront;
        pose.swordTip = pose.handFront;
    } else if (p.swing >= 0.0f) {
        float a = swingAngle(p.swing);
        Vec2 dir{std::cos(a) * f, std::sin(a)};
        pose.handFront = Vec2{pose.shoulder.x + dir.x * 6.0f, pose.shoulder.y + 1.0f + dir.y * 6.0f};
        float b = a + 0.18f;
        pose.swordTip = Vec2{pose.handFront.x + std::cos(b) * f * 11.0f, pose.handFront.y + std::sin(b) * 11.0f};
        pose.swordOut = true;
    } else if (p.throwing >= 0.0f) {
        // Arm goes back, whips forward, follows through.
        float a = p.throwing < 0.3f ? lerp(-0.6f, -2.9f, smooth(p.throwing / 0.3f))
                                    : lerp(-2.9f, 0.2f, smooth((p.throwing - 0.3f) / 0.35f));
        Vec2 dir{std::cos(a) * f, std::sin(a)};
        pose.handFront = Vec2{pose.shoulder.x + dir.x * 6.5f, pose.shoulder.y + 1.0f + dir.y * 6.5f};
        pose.swordTip = pose.handFront;
    }
    return pose;
}

void drawPerson(Canvas& canvas, const PersonState& p, const PersonPose& pose, Vec2 camera, const GroundFn& ground) {
    const float f = static_cast<float>(p.facing);
    const float ox = -camera.x, oy = -camera.y;
    float moving = (p.mounted || p.airborne) ? 0.0f : std::clamp(p.speed / 25.0f, 0.0f, 1.0f);
    float run = std::clamp((p.speed - 55.0f) / 40.0f, 0.0f, 1.0f) * moving;

    const uint32_t skin = rgb(226, 178, 142);
    const uint32_t steel = rgb(150, 160, 172), steelDark = rgb(104, 114, 128);
    const uint32_t plume = rgb(196, 58, 46);
    const uint32_t tunic = rgb(47, 84, 148), tunicDark = rgb(34, 60, 108);
    const uint32_t hose = rgb(84, 64, 46), hoseDark = rgb(60, 46, 34);
    const uint32_t boot = rgb(40, 31, 25);
    const uint32_t cape = rgb(138, 46, 42), capeDark = rgb(104, 34, 34);
    const uint32_t blade = rgb(226, 232, 240), hilt = rgb(206, 166, 62);
    const uint32_t leather = rgb(74, 50, 32);

    auto P = [&](Vec2 v) { return Vec2{v.x + ox, v.y + oy}; };
    auto limb = [&](Vec2 a, Vec2 b, uint32_t c, int thickness = 1) {
        Vec2 pa = P(a), pb = P(b);
        canvas.line(pa.x, pa.y, pb.x, pb.y, c, thickness);
    };
    auto dot = [&](Vec2 v, uint32_t c) {
        Vec2 s = P(v);
        canvas.set(static_cast<int>(std::floor(s.x)), static_cast<int>(std::floor(s.y)), c);
    };

    // --- Cape: a short chain that trails behind the shoulders ---------------
    limb(Vec2{pose.shoulder.x - f, pose.shoulder.y + 0.5f}, p.cape[0], cape, 2);
    for (int i = 0; i + 1 < 4; ++i) limb(p.cape[i], p.cape[i + 1], i < 2 ? cape : capeDark, 2);

    // --- Legs -----------------------------------------------------------------
    Vec2 feet[2], knees[2];
    for (int i = 0; i < 2; ++i) {
        if (p.mounted) {
            // Seated: thigh forward along the horse's flank, shin hanging in the stirrup.
            knees[i] = Vec2{pose.hip.x + 2.6f * f, pose.hip.y + 3.4f};
            feet[i] = Vec2{knees[i].x - 0.6f * f, knees[i].y + 4.6f};
        } else if (p.airborne) {
            feet[i] = Vec2{pose.hip.x + (i ? 2.0f : -1.5f) * f, pose.hip.y + 5.5f};
            knees[i] = twoBone(pose.hip, feet[i], 4.2f, 4.2f, f);
        } else {
            float along = 0.0f, up = 0.0f;
            stepCycle(p.phase + (i ? 0.5f : 0.0f), 0.58f, 6.0f + 3.5f * run, 2.0f + 1.2f * run, along, up);
            float fx = pose.hip.x + along * f * moving + (i ? 0.8f : -0.8f) * (1.0f - moving);
            float gy = std::clamp(ground(fx, p.y), pose.hip.y + 4.0f, pose.hip.y + 8.3f);
            feet[i] = Vec2{fx, gy - 0.5f - up * moving};
            knees[i] = twoBone(pose.hip, feet[i], 4.2f, 4.2f, f);
        }
    }
    auto drawLeg = [&](int i, uint32_t c) {
        limb(pose.hip, knees[i], c, 2);
        limb(knees[i], feet[i], c, 1);
        Vec2 s = P(feet[i]);
        canvas.rect(static_cast<int>(std::floor(s.x)) - (f > 0 ? 0 : 1), static_cast<int>(std::floor(s.y)), 2, 1, boot);
    };

    // Far-side limbs first.
    {
        Vec2 elbow = twoBone(pose.shoulder, pose.handBack, 3.6f, 3.6f, -f);
        limb(pose.shoulder, elbow, tunicDark);
        limb(elbow, pose.handBack, tunicDark);
        dot(pose.handBack, skin);
    }
    drawLeg(0, hoseDark);

    // --- Torso ----------------------------------------------------------------
    limb(pose.hip, pose.shoulder, tunic, 3);
    {
        Vec2 s = P(pose.hip);
        canvas.rect(static_cast<int>(std::floor(s.x)) - 1, static_cast<int>(std::floor(s.y)), 3, 1, leather);  // belt
    }
    drawLeg(1, hose);

    // --- Head: helmet, face, plume --------------------------------------------
    {
        Vec2 s = P(pose.head);
        canvas.disc(s.x + 0.5f, s.y + 0.5f, 2.4f, steel);
        int hx = static_cast<int>(std::floor(s.x)), hy = static_cast<int>(std::floor(s.y));
        canvas.rect(hx + (f > 0 ? 1 : -1), hy, 2, 2, skin);      // face
        canvas.rect(hx - 2, hy - 2, 5, 1, steelDark);            // brim shadow
        float flutter = std::sin(p.time * 9.0f) * (0.3f + 0.7f * std::clamp(p.speed / 80.0f, 0.0f, 1.0f));
        canvas.line(s.x, s.y - 3.0f, s.x - 3.0f * f, s.y - 3.5f + flutter, plume, 1);
        canvas.set(hx, hy - 3, plume);
        canvas.set(hx, hy - 4, plume);
    }

    // --- Scabbard, or the sword itself ----------------------------------------
    if (!pose.swordOut) {
        limb(Vec2{pose.hip.x - 0.5f * f, pose.hip.y}, Vec2{pose.hip.x - 5.0f * f, pose.hip.y + 4.5f}, leather);
        dot(Vec2{pose.hip.x + 0.5f * f, pose.hip.y - 0.5f}, hilt);
    }

    // --- Bow ---------------------------------------------------------------------
    if (p.held == Held::Bow) {
        const uint32_t wood = rgb(150, 98, 52), woodDark = rgb(104, 66, 36), string = rgb(222, 216, 198);
        Vec2 grip = pose.bowGrip;
        Vec2 dir = p.bowDraw >= 0.0f ? Vec2{std::cos(p.aim), std::sin(p.aim)} : Vec2{f * 0.15f, -0.99f};
        Vec2 side{-dir.y, dir.x};  // along the limbs
        float bend = p.bowDraw >= 0.0f ? 1.4f + 2.4f * smooth(p.bowDraw) : 1.4f;
        if (p.bowDraw < 0.0f) {
            // Carried low in the bow hand, limbs up and down.
            dir = Vec2{f, 0.0f};
            side = Vec2{0.0f, 1.0f};
        }
        Vec2 tips[2], mids[2];
        for (int i = 0; i < 2; ++i) {
            float s = i ? 1.0f : -1.0f;
            mids[i] = Vec2{grip.x + side.x * 3.3f * s - dir.x * bend * 0.3f, grip.y + side.y * 3.3f * s - dir.y * bend * 0.3f};
            tips[i] = Vec2{grip.x + side.x * 6.0f * s - dir.x * bend, grip.y + side.y * 6.0f * s - dir.y * bend};
        }
        Vec2 nock = p.bowDraw >= 0.0f ? pose.handBack : Vec2{(tips[0].x + tips[1].x) * 0.5f, (tips[0].y + tips[1].y) * 0.5f};
        limb(tips[0], nock, string);
        limb(nock, tips[1], string);
        if (p.bowDraw >= 0.0f && p.nocked) {
            Vec2 head{grip.x + dir.x * 2.5f, grip.y + dir.y * 2.5f};
            limb(nock, head, rgb(156, 112, 66));
            dot(head, rgb(210, 216, 226));
        }
        for (int i = 0; i < 2; ++i) {
            limb(grip, mids[i], wood);
            limb(mids[i], tips[i], i ? woodDark : wood);
        }
    }
    if (p.vialInHand) drawVial(canvas, pose.handFront.x, pose.handFront.y - 2.0f, 0.0f, camera);

    // --- Sword arm --------------------------------------------------------------
    {
        Vec2 elbow = twoBone(pose.shoulder, pose.handFront, 3.6f, 3.6f, -f);
        limb(pose.shoulder, elbow, tunic);
        limb(elbow, pose.handFront, tunic);
        if (pose.swordOut) {
            limb(pose.handFront, pose.swordTip, blade);
            // Crossguard, at right angles to the blade.
            float bx = pose.swordTip.x - pose.handFront.x, by = pose.swordTip.y - pose.handFront.y;
            float len = std::max(std::sqrt(bx * bx + by * by), 0.001f);
            Vec2 g{pose.handFront.x + bx / len * 1.5f, pose.handFront.y + by / len * 1.5f};
            limb(Vec2{g.x - by / len * 1.6f, g.y + bx / len * 1.6f}, Vec2{g.x + by / len * 1.6f, g.y - bx / len * 1.6f}, hilt);
        }
        dot(pose.handFront, skin);
    }
}

// ---------------------------------------------------------------------------
// Vial
// ---------------------------------------------------------------------------

void drawVial(Canvas& canvas, float x, float y, float angle, Vec2 camera) {
    const uint32_t glass = rgb(206, 236, 242), water = rgb(70, 132, 214), cork = rgb(142, 98, 60);
    const float c = std::cos(angle), s = std::sin(angle);
    // A 3 x 6 bottle: cork, neck, then a body of water inside glass.
    // Sampled at half-pixel steps so rotation leaves no holes.
    for (float ly = -3.0f; ly < 3.0f; ly += 0.5f) {
        for (float lx = -1.5f; lx < 1.5f; lx += 0.5f) {
            int row = static_cast<int>(std::floor(ly + 3.0f)), col = static_cast<int>(std::floor(lx + 1.5f));
            uint32_t colour = 0;
            if (row == 0) colour = col == 1 ? cork : 0;
            else if (row == 1) colour = col == 1 ? glass : 0;
            else colour = (col == 1 && row < 5) ? water : glass;
            if (!colour) continue;
            float wx = x + c * lx - s * ly, wy = y + s * lx + c * ly;
            canvas.set(static_cast<int>(std::floor(wx - camera.x)), static_cast<int>(std::floor(wy - camera.y)), colour);
        }
    }
}

}  // namespace game
