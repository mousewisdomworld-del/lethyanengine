#pragma once

#include <cstdint>
#include <vector>

namespace lethyan {

// Turning pixels into physics shapes: trace the outline of a bitmap, thin the
// outline down to a few points, then cut it into triangles.

struct Pt {
    float x = 0, y = 0;
};
using Loop = std::vector<Pt>;

struct Triangle {
    Pt a, b, c;
};

// Traces the boundaries of the non-zero pixels of a w*h mask along pixel
// edges. Pixels that only touch at a corner are treated as separate.
// Outer boundaries come out with positive signedArea, holes with negative.
// Either way the solid side is on the same hand, which is the winding Box2D
// chain shapes expect. Points are pixel-corner coordinates; only corners are
// emitted.
std::vector<Loop> traceContours(const std::vector<uint8_t>& mask, int w, int h);

float signedArea(const Loop& loop);

// Douglas-Peucker on a closed loop: drops points that are within epsilon of
// the simplified outline. Returns the input unchanged if it would collapse.
Loop simplifyLoop(const Loop& loop, float epsilon);

// Ear clipping. Expects a loop with positive signedArea.
std::vector<Triangle> triangulate(const Loop& loop);

// Labels the 4-connected groups of non-zero pixels 1..n (0 = no pixel) and
// returns n.
int labelComponents(const std::vector<uint8_t>& mask, int w, int h, std::vector<int>& labels);

}  // namespace lethyan
