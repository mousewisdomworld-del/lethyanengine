// Renders the building catalog for the two cities to PNG sheets, so the
// designs can be reviewed before any of them go into the game.
//
//   lethyan_building_catalog [output directory]     (default: catalog)
//
// Each building is drawn exactly as the game would draw its cells, at 3x,
// on a night backdrop in the mood of the city's concept art.

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#include "engine/render/cell_color.h"
#include "game/buildings.h"
#include "game/canvas.h"
#include "game/hud.h"
#include "game/rig.h"
#include "tools/png_writer.h"

using namespace game;

namespace {

std::string slurp(const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    std::stringstream s;
    s << f.rdbuf();
    return s.str();
}

struct Mood {
    uint32_t skyTop, skyLow, ground, groundEdge, title, text, note;
    bool stars;
    float moonX, moonY, moonR;
    bool crescent;
};

std::vector<std::string> wrap(const std::string& text, size_t width) {
    std::vector<std::string> lines;
    std::string line, word;
    auto flush = [&]() {
        if (word.empty()) return;
        if (!line.empty() && line.size() + 1 + word.size() > width) {
            lines.push_back(line);
            line.clear();
        }
        line += (line.empty() ? "" : " ") + word;
        word.clear();
    };
    for (char c : text) {
        if (c == ' ') flush();
        else word += c;
    }
    flush();
    if (!line.empty()) lines.push_back(line);
    return lines;
}

void sheet(const std::string& path, const std::string& title, const std::vector<Blueprint>& buildings,
           const lethyan::MaterialTable& mats, const Mood& mood) {
    // Lay the buildings out in rows no wider than this.
    const int maxRowWidth = 760, gap = 22, labelH = 54, top = 34;
    struct Slot {
        const Blueprint* bp;
        int x, groundY, w;
    };
    std::vector<Slot> slots;
    int x = gap, rowTop = top, rowH = 0, width = 0;
    std::vector<std::pair<size_t, int>> rows;  // first slot of each row, its height
    size_t rowStart = 0;
    for (const Blueprint& bp : buildings) {
        int w = std::max(bp.w + 14, 80);  // room for the rider standing beside it
        if (x + w + gap > maxRowWidth && x > gap) {
            rows.push_back({rowStart, rowH});
            rowTop += rowH + labelH + gap;
            x = gap;
            rowH = 0;
            rowStart = slots.size();
        }
        slots.push_back({&bp, x, 0, w});
        rowH = std::max(rowH, bp.h);
        x += w + gap;
        width = std::max(width, x);
    }
    rows.push_back({rowStart, rowH});
    // Ground line of every row.
    int y = top;
    for (size_t r = 0; r < rows.size(); ++r) {
        size_t end = r + 1 < rows.size() ? rows[r + 1].first : slots.size();
        for (size_t i = rows[r].first; i < end; ++i) slots[i].groundY = y + rows[r].second;
        y += rows[r].second + labelH + gap;
    }
    const int height = y;

    Canvas c(width, height);
    for (int py = 0; py < height; ++py) {
        uint32_t row = mixed(mood.skyTop, mood.skyLow, static_cast<float>(py) / height);
        for (int px = 0; px < width; ++px) c.set(px, py, row);
    }
    if (mood.stars) {
        for (int i = 0; i < width * height / 90; ++i) {
            int sx = static_cast<int>(noise2(i, 1, 501) * width), sy = static_cast<int>(noise2(i, 2, 502) * height);
            int b = 60 + static_cast<int>(noise2(i, 3, 503) * 150);
            c.add(sx, sy, b, b, b + 10);
        }
    }
    // The moon: full and hazy for Ordaran, a crescent for Levencord.
    for (int py = 0; py < height; ++py) {
        for (int px = 0; px < width; ++px) {
            float dx = px - mood.moonX * width, dy = py - mood.moonY * height, d = std::sqrt(dx * dx + dy * dy);
            if (d < mood.moonR) {
                bool cut = mood.crescent && std::hypot(dx + mood.moonR * 0.45f, dy - mood.moonR * 0.25f) < mood.moonR * 0.9f;
                if (!cut) c.set(px, py, rgb(222, 228, 236));
            } else if (d < mood.moonR * 4.0f && !mood.crescent) {
                float k = 1.0f - (d - mood.moonR) / (mood.moonR * 3.0f);
                c.add(px, py, static_cast<int>(40 * k * k), static_cast<int>(44 * k * k), static_cast<int>(52 * k * k));
            }
        }
    }

    hud::drawText(c, gap, 10, title, mood.title);
    hud::drawText(c, gap, 19, "Stone becomes terrain. Timber and planks become rigid bodies. The rider is shown for scale.", mood.note);

    for (const Slot& s : slots) {
        const Blueprint& bp = *s.bp;
        int x0 = s.x + s.w - bp.w, y0 = s.groundY - bp.h;
        // A dark strip behind the labels.
        const std::vector<std::string> noteLines = wrap(bp.note, static_cast<size_t>(std::max(18, s.w / 4)));
        const int stripH = 4 + 7 * (static_cast<int>(noteLines.size()) + 2) + 4;
        for (int py = s.groundY + 4; py < s.groundY + 4 + stripH; ++py) {
            for (int px = s.x - 8; px < s.x + s.w + 8; ++px) c.set(px, py, mixed(c.get(px, py), rgb(10, 12, 20), 0.6f));
        }
        // Ground under it.
        c.rect(s.x - 8, s.groundY, s.w + 16, 4, mood.ground);
        c.rect(s.x - 8, s.groundY, s.w + 16, 1, mood.groundEdge);
        for (int py = 0; py < bp.h; ++py) {
            for (int px = 0; px < bp.w; ++px) {
                const lethyan::Cell& cell = bp.at(px, py);
                if (cell.material) c.set(x0 + px, y0 + py, lethyan::cellColor(cell, mats));
            }
        }
        // Lit windows glow.
        const lethyan::MaterialId lamp = mats.find("lamplight");
        for (int py = 0; py < bp.h; ++py) {
            for (int px = 0; px < bp.w; ++px) {
                if (bp.at(px, py).material != lamp) continue;
                for (int gy = -4; gy <= 4; ++gy) {
                    for (int gx = -4; gx <= 4; ++gx) {
                        float k = 1.0f - std::sqrt(static_cast<float>(gx * gx + gy * gy)) / 4.5f;
                        if (k > 0.0f) c.add(x0 + px + gx, y0 + py + gy, static_cast<int>(7 * k), static_cast<int>(4 * k), static_cast<int>(1 * k));
                    }
                }
            }
        }
        // The rider beside it, for scale.
        {
            PersonState person;
            person.x = static_cast<float>(x0 - 7);
            person.y = static_cast<float>(s.groundY);
            person.facing = 1;
            person.held = Held::None;
            PersonPose pose = personPose(person);
            for (int i = 0; i < 4; ++i) {
                float k = static_cast<float>(i + 1);
                person.cape[i] = Vec2{pose.shoulder.x - (0.6f + 0.35f * k), pose.shoulder.y + 0.5f + 1.9f * k};
            }
            const float groundY = static_cast<float>(s.groundY);
            drawPerson(c, person, pose, Vec2{0.0f, 0.0f}, [groundY](float, float) { return groundY; });
        }
        int ty = s.groundY + 7;
        hud::drawText(c, s.x, ty, bp.name, mood.text);
        for (const std::string& line : noteLines) {
            ty += 7;
            hud::drawText(c, s.x, ty, line, mood.note);
        }
        char size[32];
        std::snprintf(size, sizeof size, "%d x %d cells", bp.w, bp.h);
        hud::drawText(c, s.x, ty + 7, size, scaled(mood.note, 0.75f));
    }

    // 3x, nearest neighbour.
    const int k = 3;
    std::vector<uint8_t> rgbBytes(size_t(width) * k * height * k * 3);
    for (int py = 0; py < height * k; ++py) {
        for (int px = 0; px < width * k; ++px) {
            uint32_t p = c.get(px / k, py / k);
            uint8_t* o = &rgbBytes[(size_t(py) * width * k + px) * 3];
            o[0] = static_cast<uint8_t>(p >> 16);
            o[1] = static_cast<uint8_t>(p >> 8);
            o[2] = static_cast<uint8_t>(p);
        }
    }
    if (pngw::write(path, width * k, height * k, rgbBytes)) std::printf("wrote %s (%d x %d)\n", path.c_str(), width * k, height * k);
    else std::printf("could not write %s\n", path.c_str());
}

}  // namespace

int main(int argc, char** argv) {
    std::string out = argc > 1 ? argv[1] : "catalog";
    lethyan::MaterialTable mats;
    std::string error;
    if (!mats.loadFromString(slurp(LETHYAN_DATA_DIR "/materials.ini") + "\n" + slurp(LETHYAN_GAME_DATA_DIR "/game_materials.ini"), &error)) {
        std::fprintf(stderr, "materials: %s\n", error.c_str());
        return 1;
    }
    const Mood ordaran{rgb(14, 17, 26), rgb(52, 58, 70), rgb(40, 38, 44), rgb(70, 68, 74), rgb(226, 222, 212),
                       rgb(200, 196, 190), rgb(140, 146, 156), false, 0.82f, 0.12f, 26.0f, false};
    const Mood levencord{rgb(8, 14, 44), rgb(30, 52, 78), rgb(150, 142, 124), rgb(196, 188, 168), rgb(236, 230, 210),
                         rgb(232, 224, 200), rgb(150, 166, 190), true, 0.2f, 0.17f, 18.0f, true};
    sheet(out + "/ordaran.png", "Ordaran - buildings", ordaranBuildings(mats), mats, ordaran);
    sheet(out + "/levencord.png", "Levencord - buildings", levencordBuildings(mats), mats, levencord);
    return 0;
}
