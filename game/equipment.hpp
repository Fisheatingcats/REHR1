#pragma once

#include <array>
#include <cstddef>
#include <vector>

namespace heroroad {

// mrEquipDealer.ALL_EQUIP_PRO. Index order is pAtt, mAtt, pDef, mDef, hp, mp,
// matching the named ranPro slots in the original table.
enum class EquipStat : int { PAtt = 0, MAtt = 1, PDef = 2, MDef = 3, Hp = 4, Mp = 5, None = 6 };

struct EquipStats {
    std::array<int, 6> values{};
    int& operator[](EquipStat stat) { return values[size_t(stat)]; }
    int operator[](EquipStat stat) const { return values[size_t(stat)]; }
};

// mrEquipDealer.dealEachEquip consumes [id, enhance, randomProps, count].
// The count field is not part of the stat calculation.
struct Equipment {
    int id = 0;
    int enhance = 0;
    std::vector<EquipStat> randomProps;
};

struct EquipDefinition {
    int id;
    std::array<int, 6> rootPro;
    std::array<int, 6> addPro;
    std::array<int, 6> ranPro;
};

inline constexpr std::array<EquipDefinition, 54> kEquipDefinitions{{
    {101, {20, 0, 0, 0, 0, 0}, {3, 0, 0, 0, 0, 0}, {2, 2, 1, 1, 5, 2}},
    {102, {40, 0, 0, 0, 0, 0}, {5, 0, 0, 0, 0, 0}, {3, 3, 1, 1, 7, 4}},
    {103, {60, 0, 0, 0, 0, 0}, {8, 0, 0, 0, 0, 0}, {4, 4, 2, 2, 10, 6}},
    {104, {80, 0, 0, 0, 0, 0}, {10, 0, 0, 0, 0, 0}, {6, 6, 2, 2, 15, 8}},
    {105, {100, 0, 0, 0, 0, 0}, {15, 0, 0, 0, 0, 0}, {8, 8, 3, 3, 20, 10}},
    {106, {130, 0, 0, 0, 0, 0}, {20, 0, 0, 0, 0, 0}, {10, 10, 3, 3, 30, 12}},
    {201, {40, 0, 0, 0, 0, 0}, {5, 0, 0, 0, 0, 0}, {4, 4, 2, 2, 10, 3}},
    {202, {60, 0, 0, 0, 0, 0}, {10, 0, 0, 0, 0, 0}, {6, 6, 2, 2, 15, 5}},
    {203, {90, 0, 0, 0, 0, 0}, {15, 0, 0, 0, 0, 0}, {8, 8, 4, 4, 20, 8}},
    {204, {120, 0, 0, 0, 0, 0}, {20, 0, 0, 0, 0, 0}, {12, 12, 4, 4, 30, 12}},
    {205, {160, 0, 0, 0, 0, 0}, {25, 0, 0, 0, 0, 0}, {16, 16, 6, 6, 40, 16}},
    {206, {200, 0, 0, 0, 0, 0}, {30, 0, 0, 0, 0, 0}, {20, 20, 6, 6, 60, 20}},
    {301, {0, 0, 0, 0, 30, 10}, {0, 0, 0, 0, 0, 10}, {2, 2, 1, 1, 5, 3}},
    {302, {0, 0, 0, 0, 45, 20}, {0, 0, 0, 0, 0, 20}, {2, 2, 1, 1, 7, 5}},
    {303, {0, 0, 0, 0, 75, 30}, {0, 0, 0, 0, 0, 30}, {3, 3, 2, 2, 10, 8}},
    {304, {0, 0, 0, 0, 100, 50}, {0, 0, 0, 0, 0, 50}, {3, 3, 2, 2, 15, 12}},
    {305, {0, 0, 0, 0, 150, 75}, {0, 0, 0, 0, 0, 75}, {4, 4, 3, 3, 20, 16}},
    {306, {0, 0, 0, 0, 200, 100}, {0, 0, 0, 0, 0, 100}, {4, 4, 3, 3, 30, 20}},
    {401, {0, 0, 2, 0, 100, 0}, {0, 0, 0, 0, 10, 0}, {2, 2, 1, 1, 20, 2}},
    {402, {0, 0, 4, 0, 200, 0}, {0, 0, 0, 0, 20, 0}, {2, 2, 1, 1, 30, 4}},
    {403, {0, 0, 7, 0, 300, 0}, {0, 0, 0, 0, 35, 0}, {3, 3, 2, 2, 40, 6}},
    {404, {0, 0, 10, 0, 450, 0}, {0, 0, 0, 0, 50, 0}, {3, 3, 2, 2, 50, 8}},
    {405, {0, 0, 15, 0, 600, 0}, {0, 0, 0, 0, 75, 0}, {4, 4, 3, 3, 60, 10}},
    {406, {0, 0, 20, 0, 800, 0}, {0, 0, 0, 0, 100, 0}, {4, 4, 3, 3, 70, 12}},
    {501, {0, 20, 0, 0, 0, 0}, {0, 3, 0, 0, 0, 0}, {2, 2, 1, 1, 5, 2}},
    {502, {0, 40, 0, 0, 0, 0}, {0, 5, 0, 0, 0, 0}, {3, 3, 1, 1, 7, 4}},
    {503, {0, 60, 0, 0, 0, 0}, {0, 8, 0, 0, 0, 0}, {4, 4, 2, 2, 10, 6}},
    {504, {0, 80, 0, 0, 0, 0}, {0, 10, 0, 0, 0, 0}, {6, 6, 2, 2, 15, 8}},
    {505, {0, 100, 0, 0, 0, 0}, {0, 15, 0, 0, 0, 0}, {8, 8, 3, 3, 20, 10}},
    {506, {0, 130, 0, 0, 0, 0}, {0, 20, 0, 0, 0, 0}, {10, 10, 3, 3, 30, 12}},
    {601, {0, 40, 0, 0, 0, 0}, {0, 5, 0, 0, 0, 0}, {4, 4, 2, 2, 10, 3}},
    {602, {0, 60, 0, 0, 0, 0}, {0, 10, 0, 0, 0, 0}, {6, 6, 2, 2, 15, 5}},
    {603, {0, 90, 0, 0, 0, 0}, {0, 15, 0, 0, 0, 0}, {8, 8, 4, 4, 20, 8}},
    {604, {0, 120, 0, 0, 0, 0}, {0, 20, 0, 0, 0, 0}, {12, 12, 4, 4, 30, 12}},
    {605, {0, 160, 0, 0, 0, 0}, {0, 25, 0, 0, 0, 0}, {16, 16, 6, 6, 40, 16}},
    {606, {0, 200, 0, 0, 0, 0}, {0, 30, 0, 0, 0, 0}, {20, 20, 6, 6, 60, 20}},
    {701, {0, 0, 0, 0, 20, 20}, {0, 0, 0, 0, 0, 3}, {2, 2, 1, 1, 5, 3}},
    {702, {0, 0, 0, 0, 25, 40}, {0, 0, 0, 0, 0, 5}, {2, 2, 1, 1, 7, 5}},
    {703, {0, 0, 0, 0, 35, 70}, {0, 0, 0, 0, 0, 8}, {3, 3, 2, 2, 10, 8}},
    {704, {0, 0, 0, 0, 50, 100}, {0, 0, 0, 0, 0, 10}, {3, 3, 2, 2, 15, 12}},
    {705, {0, 0, 0, 0, 75, 150}, {0, 0, 0, 0, 0, 15}, {4, 4, 3, 3, 20, 16}},
    {706, {0, 0, 0, 0, 100, 200}, {0, 0, 0, 0, 0, 20}, {4, 4, 3, 3, 30, 20}},
    {801, {0, 0, 0, 2, 100, 0}, {0, 0, 0, 0, 10, 0}, {2, 2, 1, 1, 20, 2}},
    {802, {0, 0, 0, 4, 200, 0}, {0, 0, 0, 0, 20, 0}, {2, 2, 1, 1, 30, 4}},
    {803, {0, 0, 0, 7, 300, 0}, {0, 0, 0, 0, 35, 0}, {3, 3, 2, 2, 40, 6}},
    {804, {0, 0, 0, 10, 450, 0}, {0, 0, 0, 0, 50, 0}, {3, 3, 2, 2, 50, 8}},
    {805, {0, 0, 0, 15, 600, 0}, {0, 0, 0, 0, 75, 0}, {4, 4, 3, 3, 60, 10}},
    {806, {0, 0, 0, 20, 800, 0}, {0, 0, 0, 0, 100, 0}, {4, 4, 3, 3, 70, 12}},
    {901, {0, 0, 10, 10, 0, 0}, {0, 0, 1, 1, 0, 0}, {2, 2, 1, 1, 5, 2}},
    {902, {0, 0, 20, 20, 0, 0}, {0, 0, 2, 2, 0, 0}, {2, 2, 2, 2, 7, 4}},
    {903, {0, 0, 30, 30, 0, 0}, {0, 0, 3, 3, 0, 0}, {3, 3, 3, 3, 10, 6}},
    {904, {0, 0, 45, 45, 0, 0}, {0, 0, 4, 4, 0, 0}, {3, 3, 4, 4, 15, 8}},
    {905, {0, 0, 60, 60, 0, 0}, {0, 0, 6, 6, 0, 0}, {4, 4, 5, 5, 20, 10}},
    {906, {0, 0, 80, 80, 0, 0}, {0, 0, 8, 8, 0, 0}, {4, 4, 6, 6, 30, 12}},
}};

inline const EquipDefinition* equipmentDefinition(int id) {
    for (const auto& definition : kEquipDefinitions) {
        if (definition.id == id) { return &definition; }
    }
    return nullptr;
}

// itemEquip.randomPro: Math.floor(Math.random() * 10); 0-5 are stats, 6-9
// produce an empty result and are discarded.
inline EquipStat rollEquipmentProperty(unsigned value) {
    switch (value % 10u) {
        case 0: return EquipStat::PAtt;
        case 1: return EquipStat::MAtt;
        case 2: return EquipStat::PDef;
        case 3: return EquipStat::MDef;
        case 4: return EquipStat::Hp;
        case 5: return EquipStat::Mp;
        default: return EquipStat::None;
    }
}

// itemEquip.randomPro(param2): every attempt rolls once; empty rolls are not
// stored, so an item can end up with fewer random properties than attempts.
template <typename NextRandom>
void rollEquipmentProperties(Equipment& item, int attempts, NextRandom nextRandom) {
    for (int i = 0; i < attempts; ++i) {
        const EquipStat stat = rollEquipmentProperty(nextRandom());
        if (stat != EquipStat::None) { item.randomProps.push_back(stat); }
    }
}

// mrEquipDealer.dealPro: root stats + addPro * enhance + every random property.
inline EquipStats equipmentStats(const std::vector<Equipment>& equipment) {
    EquipStats total;
    for (const auto& item : equipment) {
        const EquipDefinition* definition = equipmentDefinition(item.id);
        if (!definition) { continue; }
        for (int stat = 0; stat < 6; ++stat) {
            total.values[size_t(stat)] += definition->rootPro[size_t(stat)] +
                definition->addPro[size_t(stat)] * item.enhance;
        }
        for (EquipStat stat : item.randomProps) {
            if (stat != EquipStat::None) {
                total[stat] += definition->ranPro[size_t(stat)];
            }
        }
    }
    return total;
}

// Consolidate/GoodsConsolidate.hasEquipage: only equipment ids below 1000 and
// enhancement levels below five can be combined.
inline bool equipmentEnhanceable(const Equipment& item) {
    return item.id > 100 && item.id < 1000 && item.enhance < 5;
}

// Item ids ending in 1-4 combine with gem 2001; ids ending in 5-9 use 2002.
inline int equipmentGemKind(int id) { return id % 100 < 5 ? 2001 : 2002; }
inline int equipmentWrongGemKind(int id) { return id % 100 < 5 ? 2002 : 2001; }

struct EnhanceCheck {
    bool allowed = false;
    int rate = 0; // GoodsConsolidate.successRate percentage
};

// rate = floor(matchingGems * 20 / (itemEnhanceLevel + 1)) + (luckGem ? 20 : 0).
// A wrong or missing gem, or a maxed item, gives rate 0.
inline EnhanceCheck equipmentEnhanceCheck(const Equipment& item, int matchingGems,
                                          bool wrongGemPresent, bool luckGem) {
    EnhanceCheck check;
    if (!equipmentEnhanceable(item) || wrongGemPresent || matchingGems <= 0) { return check; }
    check.allowed = true;
    check.rate = matchingGems * 20 / (item.enhance + 1) + (luckGem ? 20 : 0);
    return check;
}

struct EnhanceResult {
    bool attempted = false;
    bool success = false;
    bool destroyed = false;
    int rate = 0;
};

// GoodsConsolidate.consolidateHandle. Materials are managed by the caller:
// matching gems are consumed on success and, without the 2004 protect gem, on
// failure. Without the 2005 wish gem a failed item is destroyed; the wish gem
// preserves it. roll is an already-generated 0..99 value.
inline EnhanceResult enhanceEquipment(Equipment& item, int matchingGems, bool wrongGemPresent,
                                      bool luckGem, bool wishGem, unsigned roll) {
    EnhanceResult result;
    const EnhanceCheck check = equipmentEnhanceCheck(item, matchingGems, wrongGemPresent, luckGem);
    result.rate = check.rate;
    if (!check.allowed) { return result; }
    result.attempted = true;
    if (int(roll % 100u) < check.rate) {
        ++item.enhance;
        result.success = true;
    } else if (!wishGem) {
        result.destroyed = true;
    }
    return result;
}

} // namespace heroroad
