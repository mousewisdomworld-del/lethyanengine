#pragma once

#include <string>

#include "game/canvas.h"
#include "game/inventory.h"

namespace game {

// The inventory on screen: the hotbar at the bottom of the view, see-through
// while you play. Opening the inventory draws it solid and shows the bow's
// arrow slot (its quiver) just above the bow.
namespace hud {

constexpr int kViewW = 480, kViewH = 270;
constexpr int kSlot = 20;  // slot size in pixels, border included
constexpr int kHotbarX = (kViewW - Inventory::kHotbar * kSlot) / 2;
constexpr int kHotbarY = kViewH - kSlot - 3;
constexpr float kClosedOpacity = 0.55f;

// Top-left corner of a slot on screen (a hotbar slot, or Inventory::kQuiver,
// which sits above the bow). False if the slot is not on screen.
bool slotOrigin(const Inventory& inventory, int index, int& x, int& y);
// The slot under a point of the view, or -1. The quiver only counts when
// the inventory is open.
int slotAt(const Inventory& inventory, float x, float y, bool open);

// A 3 x 5 capital-letter pixel font, 4 pixels per character.
int textWidth(const std::string& text);
void drawText(Canvas& canvas, int x, int y, const std::string& text, uint32_t colour, bool shadow = true);

// A 16 x 16 picture of an item with its top-left corner at (x, y).
void drawIcon(Canvas& canvas, int x, int y, Item item, float time);

// Hotbar, storage when open, the item being dragged and the tooltip of the
// slot under the pointer. `scratch` is a view-sized canvas to draw in
// before the see-through hotbar is blended over the frame.
void drawInventory(Canvas& frame, Canvas& scratch, const Inventory& inventory, bool open, bool pointerInView,
                   float pointerX, float pointerY, float time);

}  // namespace hud
}  // namespace game
