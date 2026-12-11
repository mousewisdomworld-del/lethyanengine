#include "game/hud.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <vector>

namespace game {
namespace hud {

namespace {

// Each glyph is five rows of three pixels, one octal digit per row
// (4 = left pixel, 2 = middle, 1 = right).
const char* glyph(char c) {
    switch (c) {
        case 'A': return "25755";
        case 'B': return "65656";
        case 'C': return "34443";
        case 'D': return "65556";
        case 'E': return "74647";
        case 'F': return "74644";
        case 'G': return "34553";
        case 'H': return "55755";
        case 'I': return "72227";
        case 'J': return "11152";
        case 'K': return "55655";
        case 'L': return "44447";
        case 'M': return "57755";
        case 'N': return "65555";
        case 'O': return "25552";
        case 'P': return "65644";
        case 'Q': return "25563";
        case 'R': return "65655";
        case 'S': return "34216";
        case 'T': return "72222";
        case 'U': return "55557";
        case 'V': return "55552";
        case 'W': return "55575";
        case 'X': return "55255";
        case 'Y': return "55222";
        case 'Z': return "71247";
        case '0': return "75557";
        case '1': return "26227";
        case '2': return "61247";
        case '3': return "61216";
        case '4': return "55711";
        case '5': return "74616";
        case '6': return "34757";
        case '7': return "71222";
        case '8': return "75757";
        case '9': return "75716";
        case '.': return "00002";
        case ',': return "00024";
        case ':': return "02020";
        case '-': return "00700";
        case '\'': return "22000";
        case '(': return "12221";
        case ')': return "42224";
        case '/': return "11244";
        case '!': return "22202";
        case '?': return "61202";
        case '+': return "02720";
        default: return "00000";
    }
}

void outlineRect(Canvas& c, int x, int y, int w, int h, uint32_t colour) {
    c.rect(x, y, w, 1, colour);
    c.rect(x, y + h - 1, w, 1, colour);
    c.rect(x, y, 1, h, colour);
    c.rect(x + w - 1, y, 1, h, colour);
}

void drawSlot(Canvas& c, int x, int y) {
    c.rect(x, y, kSlot, kSlot, rgb(30, 24, 20));
    c.rect(x + 1, y + 1, kSlot - 2, kSlot - 2, rgb(68, 57, 47));
    // Sunk into the panel: shadow on the top and left, light on the bottom and right.
    c.rect(x + 1, y + 1, kSlot - 2, 1, rgb(42, 34, 28));
    c.rect(x + 1, y + 1, 1, kSlot - 2, rgb(42, 34, 28));
    c.rect(x + 1, y + kSlot - 2, kSlot - 2, 1, rgb(96, 83, 68));
    c.rect(x + kSlot - 2, y + 1, 1, kSlot - 2, rgb(96, 83, 68));
}

uint32_t arrowColour(Item item) {
    switch (item) {
        case Item::FireArrow: return rgb(246, 140, 40);
        case Item::BombArrow: return rgb(60, 58, 66);
        default: return rgb(226, 230, 236);
    }
}

// Count in the bottom-right corner of a slot.
void drawCount(Canvas& c, int x, int y, int count, uint32_t colour) {
    std::string text = std::to_string(count);
    drawText(c, x + kSlot - 2 - textWidth(text), y + kSlot - 7, text, colour);
}

void drawSlotContents(Canvas& c, int x, int y, const Inventory& inv, const Slot& slot, float time) {
    if (slot.empty()) return;
    drawIcon(c, x + 2, y + 2, slot.item, time);
    if (maxStack(slot.item) > 1) drawCount(c, x, y, slot.count, rgb(250, 248, 240));
    if (slot.item == Item::Bow) {
        // Which arrows it is loaded with, and how many of those are left.
        c.rect(x + 2, y + 2, 4, 4, rgb(24, 20, 18));
        c.rect(x + 3, y + 3, 2, 2, arrowColour(inv.bowArrow()));
        int left = inv.count(inv.bowArrow());
        drawCount(c, x, y, left, left > 0 ? rgb(250, 248, 240) : rgb(236, 92, 76));
    }
}

std::vector<std::string> wrap(const std::string& text, size_t width) {
    std::vector<std::string> lines;
    std::string line, word;
    auto flushWord = [&]() {
        if (word.empty()) return;
        if (!line.empty() && line.size() + 1 + word.size() > width) {
            lines.push_back(line);
            line.clear();
        }
        line += (line.empty() ? "" : " ") + word;
        word.clear();
    };
    for (char ch : text) {
        if (ch == ' ') flushWord();
        else word += ch;
    }
    flushWord();
    if (!line.empty()) lines.push_back(line);
    return lines;
}

void drawTooltip(Canvas& c, const Inventory& inv, Item item, int px, int py) {
    struct Line {
        std::string text;
        uint32_t colour;
    };
    std::vector<Line> lines;
    const uint32_t titleColour = item == Item::FireArrow  ? rgb(255, 170, 70)
                                 : item == Item::BombArrow ? rgb(232, 120, 110)
                                 : item == Item::Vial      ? rgb(140, 196, 255)
                                                           : rgb(255, 250, 236);
    lines.push_back({itemName(item), titleColour});
    for (const std::string& l : wrap(itemDescription(item), 30)) lines.push_back({l, rgb(196, 190, 204)});
    if (item == Item::Bow) {
        std::string loaded = std::string("Loaded: ") + itemName(inv.bowArrow()) + " (" +
                             std::to_string(inv.count(inv.bowArrow())) + ")";
        lines.push_back({loaded, rgb(250, 220, 110)});
    } else if (isArrow(item)) {
        lines.push_back({"Drop on the bow to load", rgb(150, 144, 160)});
    }

    int w = 0;
    for (const Line& l : lines) w = std::max(w, textWidth(l.text));
    w += 7;
    int h = static_cast<int>(lines.size()) * 7 + 6;
    int x = std::clamp(px + 9, 1, kViewW - w - 1);
    int y = std::clamp(py - 6, 1, kViewH - h - 1);
    if (px + 9 + w > kViewW) x = std::max(1, px - 6 - w);  // flip to the left of the pointer at the edge

    c.rect(x, y, w, h, rgb(22, 15, 30));
    outlineRect(c, x + 1, y + 1, w - 2, h - 2, rgb(76, 44, 120));
    int ty = y + 3;
    for (size_t i = 0; i < lines.size(); ++i) {
        drawText(c, x + 4, ty, lines[i].text, lines[i].colour);
        ty += 7 + (i == 0 ? 1 : 0);
    }
}

}  // namespace

void slotOrigin(int index, int& x, int& y) {
    if (index < Inventory::kHotbar) {
        x = kHotbarX + index * kSlot;
        y = kHotbarY;
    } else {
        int i = index - Inventory::kHotbar;
        x = kHotbarX + (i % Inventory::kHotbar) * kSlot;
        y = kStorageY + (i / Inventory::kHotbar) * kSlot;
    }
}

int slotAt(float px, float py, bool open) {
    for (int i = 0; i < (open ? Inventory::kSize : Inventory::kHotbar); ++i) {
        int x = 0, y = 0;
        slotOrigin(i, x, y);
        if (px >= x && px < x + kSlot && py >= y && py < y + kSlot) return i;
    }
    return -1;
}

int textWidth(const std::string& text) {
    return text.empty() ? 0 : static_cast<int>(text.size()) * 4 - 1;
}

void drawText(Canvas& canvas, int x, int y, const std::string& text, uint32_t colour, bool shadow) {
    for (int pass = shadow ? 0 : 1; pass < 2; ++pass) {
        uint32_t c = pass == 0 ? rgb(16, 12, 10) : colour;
        int o = pass == 0 ? 1 : 0;
        int cx = x;
        for (char ch : text) {
            const char* g = glyph(static_cast<char>(std::toupper(static_cast<unsigned char>(ch))));
            for (int row = 0; row < 5; ++row) {
                int bits = g[row] - '0';
                for (int col = 0; col < 3; ++col) {
                    if (bits & (4 >> col)) canvas.set(cx + col + o, y + row + o, c);
                }
            }
            cx += 4;
        }
    }
}

void drawIcon(Canvas& c, int x, int y, Item item, float time) {
    auto px = [&](int dx, int dy, uint32_t colour) { c.set(x + dx, y + dy, colour); };
    switch (item) {
        case Item::Sword: {
            const uint32_t edge = rgb(232, 238, 246), flat = rgb(150, 162, 178), gold = rgb(214, 172, 66);
            for (int i = 1; i <= 8; ++i) {
                px(5 + i, 10 - i, edge);
                px(5 + i, 11 - i, flat);
            }
            px(14, 1, edge);
            for (int i = 0; i < 5; ++i) px(3 + i, 9 + i, gold);  // crossguard
            px(4, 12, rgb(96, 62, 38));
            px(3, 13, rgb(96, 62, 38));
            px(2, 14, gold);
            break;
        }
        case Item::Bow: {
            const uint32_t wood = rgb(158, 104, 56), dark = rgb(98, 62, 34);
            c.line(static_cast<float>(x + 4), static_cast<float>(y + 2), static_cast<float>(x + 4), static_cast<float>(y + 13),
                   rgb(224, 218, 200));
            for (float t = -1.0f; t <= 1.0f; t += 0.04f) {
                int bx = x + static_cast<int>(std::lround(4.0f + 7.0f * (1.0f - t * t)));
                int by = y + static_cast<int>(std::lround(7.5f + 6.5f * t));
                c.set(bx, by, wood);
                c.set(bx + 1, by, dark);
            }
            c.rect(x + 10, y + 6, 2, 3, rgb(66, 42, 26));  // grip
            break;
        }
        case Item::Vial: {
            const uint32_t outline = rgb(54, 70, 86), glass = rgb(206, 236, 242), water = rgb(70, 132, 214);
            c.rect(x + 6, y + 1, 4, 4, outline);
            c.rect(x + 7, y + 1, 2, 2, rgb(150, 104, 62));  // cork
            c.rect(x + 7, y + 3, 2, 2, glass);
            c.rect(x + 4, y + 5, 8, 10, outline);
            c.rect(x + 5, y + 5, 6, 9, glass);
            c.rect(x + 6, y + 7, 4, 6, water);
            c.rect(x + 6, y + 7, 4, 1, rgb(126, 176, 238));
            c.rect(x + 6, y + 8, 1, 3, rgb(176, 214, 246));
            break;
        }
        case Item::Arrow:
        case Item::FireArrow:
        case Item::BombArrow: {
            const uint32_t shaft = rgb(156, 112, 66);
            for (int i = 0; i <= 8; ++i) px(3 + i, 12 - i, shaft);
            // Fletching.
            uint32_t feather = item == Item::Arrow ? rgb(236, 234, 228) : item == Item::FireArrow ? rgb(200, 60, 44) : rgb(70, 70, 80);
            px(1, 12, feather);
            px(2, 12, feather);
            px(2, 11, feather);
            px(3, 14, feather);
            px(3, 13, feather);
            px(4, 13, feather);
            if (item == Item::Arrow) {
                const uint32_t steel = rgb(210, 216, 226), shadow = rgb(128, 136, 150);
                px(12, 3, steel);
                px(13, 2, steel);
                px(14, 1, steel);
                px(11, 3, shadow);
                px(12, 2, steel);
                px(12, 4, shadow);
                px(13, 3, shadow);
            } else if (item == Item::FireArrow) {
                // A rag head with a flickering flame on it.
                px(12, 3, rgb(90, 52, 30));
                px(13, 2, rgb(90, 52, 30));
                px(12, 2, rgb(120, 70, 36));
                int f = static_cast<int>(time * 10.0f) % 3;
                const uint32_t yellow = rgb(255, 222, 96), orange = rgb(250, 136, 36), red = rgb(206, 64, 32);
                px(13, 1, orange);
                px(14, 0 + (f == 1), yellow);
                px(14, 2, orange);
                px(13, 0, f == 0 ? yellow : red);
                px(15, 1, f == 2 ? orange : red);
                px(12, 1, red);
            } else {
                // A round black charge with a fuse.
                c.disc(static_cast<float>(x) + 12.5f, static_cast<float>(y) + 3.5f, 2.4f, rgb(42, 40, 48));
                px(12, 2, rgb(110, 108, 120));
                px(14, 1, rgb(160, 130, 90));
                px(15, 0, (static_cast<int>(time * 8.0f) % 2) ? rgb(255, 210, 90) : rgb(250, 120, 40));
            }
            break;
        }
        case Item::None: break;
    }
}

void drawInventory(Canvas& frame, Canvas& scratch, const Inventory& inv, bool open, bool pointerInView, float pointerX,
                   float pointerY, float time) {
    int sx = 0, sy = 0;
    if (!open) {
        // Just the hotbar, drawn off to the side and blended over the world.
        const int x0 = kHotbarX - 1, y0 = kHotbarY - 1, w = Inventory::kHotbar * kSlot + 2, h = kSlot + 2;
        for (int y = y0; y < y0 + h; ++y) {
            for (int x = x0; x < x0 + w; ++x) scratch.set(x, y, 0);
        }
        for (int i = 0; i < Inventory::kHotbar; ++i) {
            slotOrigin(i, sx, sy);
            drawSlot(scratch, sx, sy);
            drawSlotContents(scratch, sx, sy, inv, inv.slot(i), time);
        }
        slotOrigin(inv.selected(), sx, sy);
        outlineRect(scratch, sx - 1, sy - 1, kSlot + 2, kSlot + 2, rgb(244, 232, 196));
        outlineRect(scratch, sx, sy, kSlot, kSlot, rgb(170, 148, 104));
        for (int y = y0; y < y0 + h; ++y) {
            for (int x = x0; x < x0 + w; ++x) {
                uint32_t c = scratch.get(x, y);
                if (c >> 24) frame.set(x, y, mixed(frame.get(x, y), c, kClosedOpacity));
            }
        }
        return;
    }

    // Open: a solid panel with storage above the hotbar.
    const int px0 = kHotbarX - 6, py0 = kStorageY - 14, pw = Inventory::kHotbar * kSlot + 12, ph = kViewH - py0;
    frame.rect(px0, py0, pw, ph, rgb(30, 24, 20));
    frame.rect(px0 + 1, py0 + 1, pw - 2, ph - 1, rgb(104, 86, 66));
    frame.rect(px0 + 1, py0 + 1, pw - 2, 1, rgb(146, 124, 96));
    frame.rect(px0 + 1, py0 + 1, 1, ph - 1, rgb(146, 124, 96));
    drawText(frame, px0 + 6, py0 + 5, "Inventory", rgb(240, 228, 200));
    drawText(frame, px0 + pw - 6 - textWidth("I to close"), py0 + 5, "I to close", rgb(190, 172, 140));
    frame.rect(kHotbarX, kHotbarY - 3, Inventory::kHotbar * kSlot, 1, rgb(74, 60, 46));  // divider above the hotbar
    for (int i = 0; i < Inventory::kSize; ++i) {
        slotOrigin(i, sx, sy);
        drawSlot(frame, sx, sy);
        drawSlotContents(frame, sx, sy, inv, inv.slot(i), time);
    }
    slotOrigin(inv.selected(), sx, sy);
    outlineRect(frame, sx - 1, sy - 1, kSlot + 2, kSlot + 2, rgb(244, 232, 196));
    outlineRect(frame, sx, sy, kSlot, kSlot, rgb(170, 148, 104));
    if (!pointerInView) return;

    const int mx = static_cast<int>(std::floor(pointerX)), my = static_cast<int>(std::floor(pointerY));
    int hover = slotAt(pointerX, pointerY, true);
    if (inv.dragging()) {
        if (hover >= 0) {
            slotOrigin(hover, sx, sy);
            frame.rect(sx + 2, sy + 2, kSlot - 4, kSlot - 4, rgb(120, 104, 86));
            drawSlotContents(frame, sx, sy, inv, inv.slot(hover), time);
        }
        // The item follows the pointer.
        Slot held = inv.dragged();
        drawIcon(frame, mx - 8, my - 8, held.item, time);
        if (maxStack(held.item) > 1) drawCount(frame, mx - 10, my - 10, held.count, rgb(250, 248, 240));
        return;
    }
    if (hover >= 0 && !inv.slot(hover).empty()) {
        slotOrigin(hover, sx, sy);
        outlineRect(frame, sx + 1, sy + 1, kSlot - 2, kSlot - 2, rgb(200, 186, 150));
        drawTooltip(frame, inv, inv.slot(hover).item, mx, my);
    }
}

}  // namespace hud
}  // namespace game
