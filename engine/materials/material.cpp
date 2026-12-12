#include "engine/materials/material.h"

#include <charconv>
#include <fstream>
#include <sstream>

namespace lethyan {

MaterialTable::MaterialTable() {
    MaterialDef empty;
    empty.name = "empty";
    empty.phase = Phase::Empty;
    empty.density = 0;
    empty.conductivity = kAirConductivity;
    empty.color = 0x00000000;
    empty.colorVariation = 0;
    defs_.push_back(std::move(empty));
    rebuildIndex();
}

MaterialId MaterialTable::add(MaterialDef def) {
    defs_.push_back(std::move(def));
    rebuildIndex();
    return static_cast<MaterialId>(defs_.size() - 1);
}

void MaterialTable::addReaction(const Reaction& reaction) {
    reactions_.push_back(reaction);
    rebuildIndex();
}

MaterialId MaterialTable::find(std::string_view name) const {
    for (size_t i = 0; i < defs_.size(); ++i) {
        if (defs_[i].name == name) return static_cast<MaterialId>(i);
    }
    return kNotFound;
}

void MaterialTable::rebuildIndex() {
    stride_ = defs_.size();
    reactionIndex_.assign(stride_ * stride_, 0);
    oriented_.clear();
    oriented_.reserve(reactions_.size() * 2);
    for (const Reaction& r : reactions_) {
        if (r.a >= stride_ || r.b >= stride_) continue;
        oriented_.push_back(r);
        reactionIndex_[size_t(r.a) * stride_ + r.b] = static_cast<uint16_t>(oriented_.size());
        if (r.a != r.b) {
            Reaction flipped{r.b, r.a, r.bOut, r.aOut, r.chance};
            oriented_.push_back(flipped);
            reactionIndex_[size_t(r.b) * stride_ + r.a] = static_cast<uint16_t>(oriented_.size());
        }
    }
}

// ---------------------------------------------------------------------------
// Text loader
// ---------------------------------------------------------------------------

namespace {

struct KeyValue {
    std::string key;
    std::string value;
    int line = 0;
};

struct Section {
    std::string kind;  // "material" or "reaction"
    std::string name;  // material name, empty for reactions
    int line = 0;
    std::vector<KeyValue> entries;
};

std::string_view trim(std::string_view s) {
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t' || s.front() == '\r')) s.remove_prefix(1);
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r')) s.remove_suffix(1);
    return s;
}

bool fail(std::string* error, int line, const std::string& message) {
    if (error) *error = "line " + std::to_string(line) + ": " + message;
    return false;
}

bool parseByte(const KeyValue& kv, uint8_t& out, std::string* error) {
    int value = 0;
    const char* begin = kv.value.data();
    const char* end = begin + kv.value.size();
    auto result = std::from_chars(begin, end, value);
    if (result.ec != std::errc() || result.ptr != end || value < 0 || value > 255) {
        return fail(error, kv.line, "'" + kv.key + "' must be a whole number from 0 to 255");
    }
    out = static_cast<uint8_t>(value);
    return true;
}

bool parseColor(const KeyValue& kv, uint32_t& out, std::string* error) {
    std::string_view v = kv.value;
    if (v.size() != 7 || v[0] != '#') return fail(error, kv.line, "color must look like #rrggbb");
    uint32_t rgb = 0;
    auto result = std::from_chars(v.data() + 1, v.data() + 7, rgb, 16);
    if (result.ec != std::errc() || result.ptr != v.data() + 7) {
        return fail(error, kv.line, "color must look like #rrggbb");
    }
    out = 0xFF000000u | rgb;
    return true;
}

bool parsePhase(const KeyValue& kv, Phase& out, std::string* error) {
    if (kv.value == "powder") out = Phase::Powder;
    else if (kv.value == "liquid") out = Phase::Liquid;
    else if (kv.value == "gas") out = Phase::Gas;
    else if (kv.value == "solid") out = Phase::Solid;
    else return fail(error, kv.line, "phase must be powder, liquid, gas or solid");
    return true;
}

}  // namespace

bool MaterialTable::loadFromFile(const std::string& path, std::string* error) {
    std::ifstream file(path, std::ios::binary);
    if (!file) {
        if (error) *error = "cannot open " + path;
        return false;
    }
    std::stringstream buffer;
    buffer << file.rdbuf();
    return loadFromString(buffer.str(), error);
}

bool MaterialTable::loadFromString(std::string_view text, std::string* error) {
    // Pass 0: split the text into sections of key = value lines.
    std::vector<Section> sections;
    int lineNo = 0;
    while (!text.empty()) {
        size_t eol = text.find('\n');
        std::string_view line = trim(text.substr(0, eol));
        text.remove_prefix(eol == std::string_view::npos ? text.size() : eol + 1);
        ++lineNo;
        if (line.empty() || line[0] == '#' || line[0] == ';') continue;

        if (line.front() == '[') {
            if (line.back() != ']') return fail(error, lineNo, "missing ']'");
            std::string_view inner = trim(line.substr(1, line.size() - 2));
            size_t space = inner.find(' ');
            Section section;
            section.kind = std::string(inner.substr(0, space));
            if (space != std::string_view::npos) section.name = std::string(trim(inner.substr(space + 1)));
            section.line = lineNo;
            if (section.kind == "material") {
                if (section.name.empty()) return fail(error, lineNo, "material needs a name: [material sand]");
            } else if (section.kind != "reaction") {
                return fail(error, lineNo, "unknown section '" + section.kind + "'");
            }
            sections.push_back(std::move(section));
            continue;
        }

        size_t eq = line.find('=');
        if (eq == std::string_view::npos) return fail(error, lineNo, "expected key = value");
        if (sections.empty()) return fail(error, lineNo, "key = value outside of a section");
        KeyValue kv;
        kv.key = std::string(trim(line.substr(0, eq)));
        kv.value = std::string(trim(line.substr(eq + 1)));
        kv.line = lineNo;
        sections.back().entries.push_back(std::move(kv));
    }

    // Pass 1: register every material name so sections can refer to each
    // other in any order.
    MaterialTable result;
    for (const Section& s : sections) {
        if (s.kind != "material") continue;
        if (result.find(s.name) != kNotFound) return fail(error, s.line, "material '" + s.name + "' is defined twice");
        MaterialDef def;
        def.name = s.name;
        result.defs_.push_back(std::move(def));
    }

    auto resolve = [&](const KeyValue& kv, MaterialId& out) {
        MaterialId id = result.find(kv.value);
        if (id == kNotFound) return fail(error, kv.line, "unknown material '" + kv.value + "'");
        out = id;
        return true;
    };

    // Pass 2: fill in the fields.
    for (const Section& s : sections) {
        if (s.kind == "material") {
            MaterialDef& d = result.defs_[result.find(s.name)];
            bool hasPhase = false;
            for (const KeyValue& kv : s.entries) {
                bool ok = true;
                if (kv.key == "phase") { ok = parsePhase(kv, d.phase, error); hasPhase = true; }
                else if (kv.key == "density") ok = parseByte(kv, d.density, error);
                else if (kv.key == "dispersion") ok = parseByte(kv, d.dispersion, error);
                else if (kv.key == "conductivity") ok = parseByte(kv, d.conductivity, error);
                else if (kv.key == "init_temp") ok = parseByte(kv, d.initTemp, error);
                else if (kv.key == "heat_at") ok = parseByte(kv, d.heatAt, error);
                else if (kv.key == "heat_to") ok = resolve(kv, d.heatTo);
                else if (kv.key == "cool_at") ok = parseByte(kv, d.coolAt, error);
                else if (kv.key == "cool_to") ok = resolve(kv, d.coolTo);
                else if (kv.key == "ignite_at") ok = parseByte(kv, d.igniteAt, error);
                else if (kv.key == "flammability") ok = parseByte(kv, d.flammability, error);
                else if (kv.key == "burn_time") ok = parseByte(kv, d.burnTime, error);
                else if (kv.key == "burns_to") ok = resolve(kv, d.burnsTo);
                else if (kv.key == "residue_chance") ok = parseByte(kv, d.residueChance, error);
                else if (kv.key == "burn_emit") ok = resolve(kv, d.burnEmit);
                else if (kv.key == "lifetime") ok = parseByte(kv, d.lifetime, error);
                else if (kv.key == "expires_to") ok = resolve(kv, d.expiresTo);
                else if (kv.key == "color") ok = parseColor(kv, d.color, error);
                else if (kv.key == "color_variation") ok = parseByte(kv, d.colorVariation, error);
                else if (kv.key == "light") ok = parseColor(kv, d.light, error);
                else if (kv.key == "light_power") ok = parseByte(kv, d.lightPower, error);
                else ok = fail(error, kv.line, "unknown material key '" + kv.key + "'");
                if (!ok) return false;
            }
            if (!hasPhase) return fail(error, s.line, "material '" + s.name + "' has no phase");
            if (d.dispersion > kMaxDispersion) d.dispersion = kMaxDispersion;
        } else {
            Reaction r;
            bool hasA = false, hasB = false, hasAOut = false, hasBOut = false;
            for (const KeyValue& kv : s.entries) {
                bool ok = true;
                if (kv.key == "a") { ok = resolve(kv, r.a); hasA = true; }
                else if (kv.key == "b") { ok = resolve(kv, r.b); hasB = true; }
                else if (kv.key == "a_out") { ok = resolve(kv, r.aOut); hasAOut = true; }
                else if (kv.key == "b_out") { ok = resolve(kv, r.bOut); hasBOut = true; }
                else if (kv.key == "chance") ok = parseByte(kv, r.chance, error);
                else ok = fail(error, kv.line, "unknown reaction key '" + kv.key + "'");
                if (!ok) return false;
            }
            if (!hasA || !hasB) return fail(error, s.line, "reaction needs both a and b");
            // A side that is not mentioned is left unchanged by the reaction.
            if (!hasAOut) r.aOut = r.a;
            if (!hasBOut) r.bOut = r.b;
            if (r.a == 0 || r.b == 0) return fail(error, s.line, "reactions with empty space are not supported");
            result.reactions_.push_back(r);
        }
    }

    result.rebuildIndex();
    *this = std::move(result);
    return true;
}

}  // namespace lethyan
