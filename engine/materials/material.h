#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "engine/core/types.h"
#include "engine/world/cell.h"

namespace lethyan {

enum class Phase : uint8_t { Empty, Powder, Liquid, Gas, Solid };

// Everything the simulation knows about a material. There is no per-material
// code anywhere: behaviour comes from these numbers and the generic rules in
// CellSim (movement by phase and density, heat flow, phase change, burning).
struct MaterialDef {
    std::string name;
    Phase phase = Phase::Solid;

    // Drives all displacement, and the mass and buoyancy of rigid bodies.
    uint8_t density = 100;
    // How many cells a liquid or gas may slide sideways in one tick.
    uint8_t dispersion = 0;

    // Heat.
    uint8_t conductivity = 30;        // 0..255, share of a temperature gap exchanged per contact
    uint8_t initTemp = kAmbientTemp;  // temperature of freshly created cells
    uint8_t heatAt = 0;               // becomes heatTo when temp >= heatAt (0 = never)
    MaterialId heatTo = 0;
    uint8_t coolAt = 0;               // becomes coolTo when temp <= coolAt (0 = never)
    MaterialId coolTo = 0;

    // Fire.
    uint8_t igniteAt = 0;      // can catch fire when temp >= igniteAt (0 = not flammable)
    uint8_t flammability = 0;  // chance out of 255 per tick to ignite once hot enough
    uint8_t burnTime = 0;      // fuel, in units of roughly 4 ticks
    MaterialId burnsTo = 0;    // what is left when the fuel runs out...
    uint8_t residueChance = 255;  // ...with this chance out of 255, otherwise nothing
    MaterialId burnEmit = 0;   // spawned into neighbouring air while burning (flames)

    // Lifetime.
    uint8_t lifetime = 0;      // average ticks before turning into expiresTo (0 = forever)
    MaterialId expiresTo = 0;

    // Look.
    uint32_t color = 0xFFFF00FF;  // 0xAARRGGBB
    uint8_t colorVariation = 10;  // per-pixel brightness noise

    // Light given off (0 = none), for renderers that light the world.
    // lightPower is in percent: 100 is the colour as given, more reaches further.
    uint32_t light = 0;
    uint8_t lightPower = 100;
};

// When cells of materials a and b touch, with probability chance/255 per
// contact a turns into aOut and b into bOut.
struct Reaction {
    MaterialId a = 0, b = 0;
    MaterialId aOut = 0, bOut = 0;
    uint8_t chance = 255;
};

class MaterialTable {
public:
    MaterialTable();  // starts with material 0 = "empty"

    MaterialId add(MaterialDef def);
    void addReaction(const Reaction& reaction);

    // Returns kNotFound when no material has that name.
    static constexpr MaterialId kNotFound = 0xFFFF;
    MaterialId find(std::string_view name) const;

    size_t size() const { return defs_.size(); }
    const MaterialDef& operator[](MaterialId id) const { return defs_[id]; }
    MaterialDef& mutableDef(MaterialId id) { return defs_[id]; }

    // Reaction for a cell of material a touching material b, or nullptr.
    // The returned reaction is oriented so that its `a` is the first argument.
    const Reaction* reaction(MaterialId a, MaterialId b) const {
        uint16_t slot = reactionIndex_[size_t(a) * stride_ + b];
        return slot ? &oriented_[slot - 1] : nullptr;
    }

    // Loads materials and reactions from the text format described in
    // data/materials.ini. On failure returns false and fills `error`.
    bool loadFromFile(const std::string& path, std::string* error);
    bool loadFromString(std::string_view text, std::string* error);

private:
    void rebuildIndex();

    std::vector<MaterialDef> defs_;
    std::vector<Reaction> reactions_;
    std::vector<Reaction> oriented_;       // both orientations of every reaction
    std::vector<uint16_t> reactionIndex_;  // stride_ x stride_, 0 = none
    size_t stride_ = 0;
};

}  // namespace lethyan
