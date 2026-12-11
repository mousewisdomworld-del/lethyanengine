#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

namespace game {

enum class Item : uint8_t { None, Sword, Bow, Vial, Arrow, FireArrow, BombArrow };

inline bool isArrow(Item item) {
    return item == Item::Arrow || item == Item::FireArrow || item == Item::BombArrow;
}

const char* itemName(Item item);
const char* itemDescription(Item item);
int maxStack(Item item);  // 1 for tools, more for ammunition

struct Slot {
    Item item = Item::None;
    int count = 0;
    bool empty() const { return item == Item::None; }
};

// The rider's inventory, laid out like Minecraft's: a hotbar of nine slots
// (0..8) that the scroll wheel picks from, and three rows of storage
// (9..35) that only show when the inventory is open. Items move between
// slots by dragging. The bow is loaded by dropping arrows onto it: that
// chooses which kind it shoots, and the arrows stay where they were.
class Inventory {
public:
    static constexpr int kHotbar = 9;
    static constexpr int kSize = 36;

    Inventory();  // the starting kit

    const Slot& slot(int index) const { return slots_[static_cast<size_t>(index)]; }
    Slot& slot(int index) { return slots_[static_cast<size_t>(index)]; }

    int selected() const { return selected_; }
    void select(int index);
    void scroll(int steps);  // positive = to the right, wrapping round
    Item held() const { return slots_[static_cast<size_t>(selected_)].item; }

    // The kind of arrow the bow shoots, and how many of it are carried.
    Item bowArrow() const { return bowArrow_; }
    int count(Item item) const;
    bool takeOne(Item item);  // false if there is none left

    bool dragging() const { return dragFrom_ >= 0; }
    int dragFrom() const { return dragFrom_; }
    const Slot& dragged() const { return drag_; }
    // Picks up what is in `index`. Does nothing for an empty slot.
    void beginDrag(int index);
    // Lets go over slot `target` (-1: over nothing, which puts it back).
    void drop(int target);
    void cancelDrag() { drop(-1); }

private:
    std::array<Slot, kSize> slots_{};
    int selected_ = 0;
    Item bowArrow_ = Item::Arrow;
    Slot drag_;
    int dragFrom_ = -1;
};

}  // namespace game
