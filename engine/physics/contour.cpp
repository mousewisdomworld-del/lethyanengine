#include "engine/physics/contour.h"

#include <cmath>
#include <utility>

namespace lethyan {

namespace {

// Directions: 0 = +x, 1 = +y, 2 = -x, 3 = -y.
constexpr int kDirX[4] = {1, 0, -1, 0};
constexpr int kDirY[4] = {0, 1, 0, -1};

float cross(Pt a, Pt b, Pt c) {
    return (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x);
}

float segmentDistance(Pt p, Pt a, Pt b) {
    float dx = b.x - a.x, dy = b.y - a.y;
    float len2 = dx * dx + dy * dy;
    float t = len2 > 0.0f ? ((p.x - a.x) * dx + (p.y - a.y) * dy) / len2 : 0.0f;
    t = t < 0.0f ? 0.0f : (t > 1.0f ? 1.0f : t);
    float ex = p.x - (a.x + t * dx), ey = p.y - (a.y + t * dy);
    return std::sqrt(ex * ex + ey * ey);
}

bool samePoint(Pt a, Pt b) {
    return a.x == b.x && a.y == b.y;
}

// Inclusive: points on the border count as inside.
bool pointInTriangle(Pt p, Pt a, Pt b, Pt c) {
    return cross(a, b, p) >= 0.0f && cross(b, c, p) >= 0.0f && cross(c, a, p) >= 0.0f;
}

}  // namespace

std::vector<Loop> traceContours(const std::vector<uint8_t>& mask, int w, int h) {
    std::vector<Loop> loops;
    if (w <= 0 || h <= 0) return loops;

    auto solid = [&](int x, int y) {
        return x >= 0 && y >= 0 && x < w && y < h && mask[size_t(y) * w + x] != 0;
    };

    // Every exposed pixel side becomes one directed edge, stored as a bit on
    // the lattice vertex it starts from. Edges run so that walking around a
    // single pixel visits (x,y) -> (x+1,y) -> (x+1,y+1) -> (x,y+1).
    const int vw = w + 1;
    std::vector<uint8_t> all(size_t(vw) * (h + 1), 0);
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            if (!solid(x, y)) continue;
            if (!solid(x, y - 1)) all[size_t(y) * vw + x] |= 1 << 0;
            if (!solid(x + 1, y)) all[size_t(y) * vw + x + 1] |= 1 << 1;
            if (!solid(x, y + 1)) all[size_t(y + 1) * vw + x + 1] |= 1 << 2;
            if (!solid(x - 1, y)) all[size_t(y + 1) * vw + x] |= 1 << 3;
        }
    }
    std::vector<uint8_t> left = all;  // edges not yet used by a loop

    for (int vy = 0; vy <= h; ++vy) {
        for (int vx = 0; vx <= w; ++vx) {
            while (left[size_t(vy) * vw + vx]) {
                int startDir = 0;
                while (!(left[size_t(vy) * vw + vx] & (1 << startDir))) ++startDir;

                Loop loop;
                int x = vx, y = vy, d = startDir, prev = -1;
                for (;;) {
                    if (d != prev) loop.push_back(Pt{float(x), float(y)});
                    left[size_t(y) * vw + x] &= static_cast<uint8_t>(~(1 << d));
                    x += kDirX[d];
                    y += kDirY[d];
                    prev = d;
                    // Where two pixels meet only at this corner there are two
                    // ways on. Turning toward our own pixel first keeps the
                    // two outlines apart.
                    uint8_t here = all[size_t(y) * vw + x];
                    int next = (d + 1) & 3;
                    if (!(here & (1 << next))) next = d;
                    if (!(here & (1 << next))) next = (d + 3) & 3;
                    if (x == vx && y == vy && next == startDir) break;
                    d = next;
                }
                // The starting vertex is not a corner if the loop arrives
                // travelling in the same direction it set out in.
                if (prev == startDir && loop.size() > 1) loop.erase(loop.begin());
                loops.push_back(std::move(loop));
            }
        }
    }
    return loops;
}

float signedArea(const Loop& loop) {
    float sum = 0.0f;
    for (size_t i = 0, n = loop.size(); i < n; ++i) {
        const Pt& a = loop[i];
        const Pt& b = loop[(i + 1) % n];
        sum += a.x * b.y - b.x * a.y;
    }
    return 0.5f * sum;
}

Loop simplifyLoop(const Loop& loop, float epsilon) {
    const int n = static_cast<int>(loop.size());
    if (n <= 4 || epsilon <= 0.0f) return loop;

    // Split the loop at point 0 and the point farthest from it, then run
    // Douglas-Peucker on each half.
    int far = 0;
    float farDist = -1.0f;
    for (int i = 1; i < n; ++i) {
        float dx = loop[i].x - loop[0].x, dy = loop[i].y - loop[0].y;
        float dist = dx * dx + dy * dy;
        if (dist > farDist) {
            farDist = dist;
            far = i;
        }
    }

    std::vector<char> keep(n, 0);
    keep[0] = keep[far] = 1;
    std::vector<std::pair<int, int>> stack;
    stack.emplace_back(0, far);
    stack.emplace_back(far, n);  // indices past n wrap around to the start
    while (!stack.empty()) {
        auto [i0, i1] = stack.back();
        stack.pop_back();
        if (i1 - i0 < 2) continue;
        Pt a = loop[i0 % n], b = loop[i1 % n];
        int worst = -1;
        float worstDist = epsilon;
        for (int i = i0 + 1; i < i1; ++i) {
            float dist = segmentDistance(loop[i % n], a, b);
            if (dist > worstDist) {
                worstDist = dist;
                worst = i;
            }
        }
        if (worst < 0) continue;
        keep[worst % n] = 1;
        stack.emplace_back(i0, worst);
        stack.emplace_back(worst, i1);
    }

    Loop out;
    for (int i = 0; i < n; ++i) {
        if (keep[i]) out.push_back(loop[i]);
    }
    if (out.size() < 3) return loop;
    return out;
}

std::vector<Triangle> triangulate(const Loop& loop) {
    std::vector<Triangle> out;
    std::vector<Pt> pts = loop;
    const float kMinCross = 1e-4f;

    while (pts.size() > 3) {
        const int m = static_cast<int>(pts.size());
        int ear = -1;
        for (int i = 0; i < m && ear < 0; ++i) {
            Pt a = pts[(i + m - 1) % m], b = pts[i], c = pts[(i + 1) % m];
            if (cross(a, b, c) <= kMinCross) continue;  // reflex or flat corner
            bool blocked = false;
            for (int j = 0; j < m; ++j) {
                Pt p = pts[j];
                if (samePoint(p, a) || samePoint(p, b) || samePoint(p, c)) continue;
                if (pointInTriangle(p, a, b, c)) {
                    blocked = true;
                    break;
                }
            }
            if (!blocked) ear = i;
        }

        if (ear < 0) {
            // Degenerate outline (pinched or self-touching after simplifying).
            // Drop the flattest corner so the loop always terminates.
            float best = 0.0f;
            for (int i = 0; i < m; ++i) {
                float c = std::fabs(cross(pts[(i + m - 1) % m], pts[i], pts[(i + 1) % m]));
                if (ear < 0 || c < best) {
                    best = c;
                    ear = i;
                }
            }
            pts.erase(pts.begin() + ear);
            continue;
        }

        out.push_back(Triangle{pts[(ear + m - 1) % m], pts[ear], pts[(ear + 1) % m]});
        pts.erase(pts.begin() + ear);
    }

    if (pts.size() == 3 && cross(pts[0], pts[1], pts[2]) > kMinCross) {
        out.push_back(Triangle{pts[0], pts[1], pts[2]});
    }
    return out;
}

int labelComponents(const std::vector<uint8_t>& mask, int w, int h, std::vector<int>& labels) {
    labels.assign(size_t(w) * h, 0);
    int count = 0;
    std::vector<int> stack;
    for (int start = 0; start < w * h; ++start) {
        if (!mask[start] || labels[start]) continue;
        ++count;
        labels[start] = count;
        stack.push_back(start);
        while (!stack.empty()) {
            int i = stack.back();
            stack.pop_back();
            int x = i % w, y = i / w;
            const int nx[4] = {x + 1, x - 1, x, x};
            const int ny[4] = {y, y, y + 1, y - 1};
            for (int d = 0; d < 4; ++d) {
                if (nx[d] < 0 || ny[d] < 0 || nx[d] >= w || ny[d] >= h) continue;
                int j = ny[d] * w + nx[d];
                if (mask[j] && !labels[j]) {
                    labels[j] = count;
                    stack.push_back(j);
                }
            }
        }
    }
    return count;
}

}  // namespace lethyan
