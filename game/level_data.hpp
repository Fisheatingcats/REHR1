#pragma once

namespace heroroad {
// levelDate.as gameDate fields the native frontend also needs: the door cell
// used by fightMain.showDoor/dealOutDoor, the level's bgMusic id, and the boss
// name that triggers the bossStaBoard bar.
struct LevelDoorCell { int x, y; };

inline LevelDoorCell levelDoorCell(int levelId) {
    // lvDate1 [70,15], lvDate2 [88,15], lvDate3 [70,14], lvDate11 [39,14],
    // lvDate12 [39,15]. The village (0) shows its door immediately.
    switch (levelId) {
        case 1: return {70, 15};
        case 2: return {88, 15};
        case 3: return {70, 14};
        case 11: return {39, 14};
        case 12: return {39, 15};
        default: return {70, 15};
    }
}

inline const char* levelMusic(int levelId) {
    switch (levelId) {
        case 1: case 11: return "music1";
        case 2: return "music1";
        case 3: return "music2";
        case 12: return "music3";
        default: return "music1";
    }
}

// levelDate.bossName -> bigrole index (b1 = 1). 0 when the level has no boss.
inline int levelBossIndex(int levelId) {
    switch (levelId) {
        case 2: return 1;
        case 3: return 2;
        case 11: return 8;
        case 12: return 9;
        default: return 0;
    }
}

// Which levels the native slice can enter (levelDate enemyArr is ported and
// the sprite/background assets are exported).
inline bool levelImplemented(int levelId) {
    switch (levelId) {
        case 1: case 2: case 3: case 11: case 12: return true;
        default: return false;
    }
}
} // namespace heroroad
