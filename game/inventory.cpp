#include "game/inventory.h"

#include <algorithm>
#include <utility>

namespace game {

const char* itemName(Item item) {
    switch (item) {
        case Item::Sword: return "Sword";
        case Item::Bow: return "Bow";
        case Item::Vial: return "Water vial";
        case Item::Arrow: return "Arrows";
        case Item::FireArrow: return "Fire arrows";
        case Item::BombArrow: return "Bomb arrows";
        case Item::None: break;
    }
    return "";
}

const char* itemDescription(Item item) {
    switch (item) {
        case Item::Sword: return "A plain steel arming sword. Cuts grass and cloth and knocks things over.";
        case Item::Bow: return "A short hunting bow. Hold to draw, let go to shoot. Drop arrows on it to choose what it shoots.";
        case Item::Vial: return "Thin glass full of water. Breaks on anything hard.";
        case Item::Arrow: return "Iron-tipped arrows. They stick in whatever they hit.";
        case Item::FireArrow: return "Pitch-soaked heads, lit as they leave the bow. They set wood, straw and cloth alight.";
        case Item::BombArrow: return "A black-powder charge on the tip. It goes off on impact.";
        case Item::None: break;
    }
    return "";
}

int maxStack(Item item) {
    return isArrow(item) ? 64 : 1;
}

Inventory::Inventory() {
    slots_[0] = Slot{Item::Sword, 1};
    slots_[1] = Slot{Item::Bow, 1};
    slots_[2] = Slot{Item::Vial, 1};
    slots_[9] = Slot{Item::Arrow, 32};
    slots_[10] = Slot{Item::FireArrow, 12};
    slots_[11] = Slot{Item::BombArrow, 6};
}

void Inventory::select(int index) {
    selected_ = std::clamp(index, 0, kHotbar - 1);
}

void Inventory::scroll(int steps) {
    selected_ = ((selected_ + steps) % kHotbar + kHotbar) % kHotbar;
}

int Inventory::count(Item item) const {
    int n = 0;
    for (const Slot& s : slots_) n += s.item == item ? s.count : 0;
    if (drag_.item == item) n += drag_.count;
    return n;
}

bool Inventory::takeOne(Item item) {
    // Take from the smallest stack first, so stacks empty out one at a time.
    Slot* best = nullptr;
    for (Slot& s : slots_) {
        if (s.item == item && s.count > 0 && (!best || s.count < best->count)) best = &s;
    }
    if (!best) return false;
    if (--best->count == 0) *best = Slot{};
    return true;
}

void Inventory::beginDrag(int index) {
    if (dragging() || index < 0 || index >= kSize || slots_[static_cast<size_t>(index)].empty()) return;
    drag_ = slots_[static_cast<size_t>(index)];
    slots_[static_cast<size_t>(index)] = Slot{};
    dragFrom_ = index;
}

void Inventory::drop(int target) {
    if (!dragging()) return;
    Slot held = drag_;
    const size_t from = static_cast<size_t>(dragFrom_);
    drag_ = Slot{};
    dragFrom_ = -1;

    // The slot it came from is empty for as long as the drag lasts, so
    // anything can always go back there.
    if (target < 0 || target >= kSize || static_cast<size_t>(target) == from) {
        slots_[from] = held;
        return;
    }
    Slot& onto = slots_[static_cast<size_t>(target)];
    if (onto.item == Item::Bow && isArrow(held.item)) {
        bowArrow_ = held.item;  // load the bow; the arrows themselves stay put
        slots_[from] = held;
        return;
    }
    if (onto.empty()) {
        onto = held;
        return;
    }
    if (onto.item == held.item && maxStack(held.item) > 1) {
        int moved = std::min(maxStack(held.item) - onto.count, held.count);
        onto.count += moved;
        held.count -= moved;
        if (held.count > 0) slots_[from] = held;
        return;
    }
    std::swap(onto, held);
    slots_[from] = held;
}

}  // namespace game
