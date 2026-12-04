#pragma once
#include <vector>

namespace heroroad {
// gameActorDate.mapArray: the map ids bigmapdealer.initBigMap may reveal.
// creatRoleMc starts with ["1"]; fightMain.checkNewMap appends ids from the
// cleared level's levelDate.nextMap. The port only draws the two maps it
// implements, but keeps every id the original would store.
inline bool hasMapId(const std::vector<int>& maps, int id) {
    for (int value : maps) {
        if (value == id) { return true; }
    }
    return false;
}

// levelDate.as nextMap. Levels 11..14 clear to [""], which unlocks nothing.
inline std::vector<int> nextMapsForLevel(int level) {
    switch (level) {
        case 1: return {2};
        case 2: return {3, 11, 12};
        case 3: return {4};
        case 4: return {5};
        case 5: return {6};
        case 6: return {7};
        case 7: return {8};
        case 8: return {9};
        case 9: return {10};
        case 10: return {13};
        case 11: case 12: case 13: case 14: return {0};
        default: return {0};
    }
}

// A save written before nextMap existed has no mapArray; rebuild the two maps
// the port can enter from its cleared flag.
inline std::vector<int> defaultMaps(bool level1Cleared) {
    std::vector<int> maps{1};
    if (level1Cleared) { maps.push_back(2); }
    return maps;
}

// fightMain.checkNewMap. The source reuses _loc4_ for every entry (it starts
// true and is overwritten by each non-empty id), so only the last entry
// decides whether showTip("nmt") runs; an already-known last id suppresses the
// banner even when an earlier entry was new. 0 stands for the empty string.
inline bool revealMaps(std::vector<int>& maps, const std::vector<int>& next) {
    bool reveal = true;
    for (int id : next) {
        reveal = true;
        if (id != 0) {
            if (!hasMapId(maps, id)) { maps.push_back(id); }
            else { reveal = false; }
        } else {
            reveal = false;
        }
    }
    return reveal;
}
} // namespace heroroad
