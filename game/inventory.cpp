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
    slots_[3] = Slot{Item::FireArrow, 12};
    slots_[4] = Slot{Item::BombArrow, 6};
    quiver_ = Slot{Item::Arrow, 32};
}

void Inventory::select(int index) {
    selected_ = std::clamp(index, 0, kHotbar - 1);
}

void Inventory::scroll(int steps) {
    selected_ = ((selected_ + steps) % kHotbar + kHotbar) % kHotbar;
}

int Inventory::bowSlot() const {
    for (int i = 0; i < kSize; ++i) {
        if (slots_[static_cast<size_t>(i)].item == Item::Bow) return i;
    }
    return drag_.item == Item::Bow ? dragFrom_ : -1;
}

int Inventory::count(Item item) const {
    int n = 0;
    for (const Slot& s : slots_) n += s.item == item ? s.count : 0;
    if (quiver_.item == item) n += quiver_.count;
    if (drag_.item == item) n += drag_.count;
    return n;
}

Item Inventory::takeArrow() {
    Item kind = quiver_.item;
    if (kind == Item::None) return kind;
    if (--quiver_.count <= 0) quiver_ = Slot{};
    return kind;
}

void Inventory::beginDrag(int index) {
    if (dragging() || index < 0 || index > kQuiver || slot(index).empty()) return;
    drag_ = slot(index);
    slot(index) = Slot{};
    dragFrom_ = index;
}

void Inventory::drop(int target) {
    if (!dragging()) return;
    Slot held = drag_;
    const int from = dragFrom_;
    drag_ = Slot{};
    dragFrom_ = -1;

    // The slot it came from is empty for as long as the drag lasts, so
    // anything can always go back there.
    auto back = [&](const Slot& s) {
        if (s.empty()) return;
        Slot& origin = slot(from);
        if (origin.empty()) origin = s;
        else if (origin.item == s.item) origin.count += s.count;
    };
    auto stackOnto = [&](Slot& onto) {  // same kind: fill up the stack, the rest goes back
        int moved = std::min(maxStack(held.item) - onto.count, held.count);
        onto.count += moved;
        held.count -= moved;
        back(held);
    };

    if (target < 0 || target > kQuiver || target == from) {
        back(held);
        return;
    }
    // Into the bow: dropped on the bow itself or on its quiver.
    if (target == kQuiver || slot(target).item == Item::Bow) {
        if (!isArrow(held.item) || from == kQuiver) {
            back(held);
        } else if (quiver_.empty()) {
            quiver_ = held;
        } else if (quiver_.item == held.item) {
            stackOnto(quiver_);
        } else {
            std::swap(quiver_, held);  // the arrows that were in the bow go where these came from
            back(held);
        }
        return;
    }
    Slot& onto = slots_[static_cast<size_t>(target)];
    if (onto.empty()) {
        onto = held;
        return;
    }
    if (onto.item == held.item && maxStack(held.item) > 1) {
        stackOnto(onto);
        return;
    }
    // Swap, unless that would put something other than arrows in the quiver.
    if (from == kQuiver && !isArrow(onto.item)) {
        back(held);
        return;
    }
    std::swap(onto, held);
    back(held);
}

}  // namespace game
