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

// The rider's inventory: a hotbar of nine slots that the scroll wheel picks
// from. Items move between slots by dragging. The bow has a slot of its own
// for arrows (the quiver): dropping a stack of arrows on the bow moves it in
// there, which frees the hotbar slot it came from, and the bow shoots
// whatever is in it.
class Inventory {
public:
    static constexpr int kHotbar = 9;
    static constexpr int kSize = kHotbar;
    static constexpr int kQuiver = kSize;  // index of the bow's arrow slot in drag and drop

    Inventory();  // the starting kit

    // 0..8 are the hotbar, kQuiver is the bow's arrow slot.
    const Slot& slot(int index) const { return index == kQuiver ? quiver_ : slots_[static_cast<size_t>(index)]; }
    Slot& slot(int index) { return index == kQuiver ? quiver_ : slots_[static_cast<size_t>(index)]; }
    const Slot& quiver() const { return quiver_; }
    int bowSlot() const;  // hotbar slot holding the bow, or -1

    int selected() const { return selected_; }
    void select(int index);
    void scroll(int steps);  // positive = to the right, wrapping round
    Item held() const { return slots_[static_cast<size_t>(selected_)].item; }

    // The kind of arrow in the bow (None when it is empty), and taking one
    // out to shoot it.
    Item bowArrow() const { return quiver_.item; }
    Item takeArrow();  // None if the bow is empty
    int count(Item item) const;  // everywhere: hotbar, quiver, in hand

    bool dragging() const { return dragFrom_ >= 0; }
    int dragFrom() const { return dragFrom_; }
    const Slot& dragged() const { return drag_; }
    // Picks up what is in `index` (a hotbar slot or kQuiver). Does nothing
    // for an empty slot.
    void beginDrag(int index);
    // Lets go over slot `target` (-1: over nothing, which puts it back).
    // Arrows let go over the bow, or over its quiver, go into the quiver.
    void drop(int target);
    void cancelDrag() { drop(-1); }

private:
    std::array<Slot, kSize> slots_{};
    Slot quiver_;
    int selected_ = 0;
    Slot drag_;
    int dragFrom_ = -1;
};

}  // namespace game
