#pragma once
#include <array>
#include <cstddef>

namespace heroroad {
// Enemy type codes used by gameDate.enemyArr. littlerole1 ids keep their source
// numbering 1..15; bigrole ids move above a base so l4 can never collide with
// b1. specialrole ids are the wild-pet entries fightMain.specialEn may append.
constexpr int kBigRoleBase = 100;
constexpr int kSpecialRoleBase = 200;
constexpr int kMaxWaveTypes = 32; // lvDate4 already queues 26 enemies

inline bool isBigRoleType(int type) { return type >= kBigRoleBase && type < kSpecialRoleBase; }
inline int bigRoleFromType(int type) { return type - kBigRoleBase; }
inline bool isSpecialType(int type) { return type >= kSpecialRoleBase; }
inline int specialFamilyFromType(int type) { return type - kSpecialRoleBase; }
inline int bigRoleType(int index) { return kBigRoleBase + index; }
inline int specialType(int family) { return kSpecialRoleBase + family; }

// fightMain.checkMASite/creatEnemyActor/dealLock wave tables. `types` keeps the
// order of gameDate.enemyArr. A wave triggers when the camera reaches the
// trigger column; both lock columns are set for the waves that pin the camera.
struct EnemyWave {
    int trigger, lockLeft, lockRight;
    std::array<int, kMaxWaveTypes> types;
    int count;
};

// lvDate1 enemyArr.
constexpr EnemyWave level1Waves[] = {
    {3, 3, 27, {1, 1, 1}, 3},
    {12, 0, 0, {1, 1, 1}, 3},
    {20, 20, 44, {2, 2, 2, 2, 2, 2}, 6},
    {30, 0, 0, {1, 1, 2}, 3},
    {45, 0, 0, {1, 1, 2, 2}, 4},
    {51, 51, 75, {1, 1, 2, 2, 1, 1, 2, 2, 3}, 9},
};
constexpr EnemyWave level2Waves[] = {
    {3, 3, 27, {1, 1, 1, 2, 2}, 5},
    {12, 0, 0, {1, 1, 2, 2}, 4},
    {20, 20, 44, {2, 2, 3, 2, 2, 3}, 6},
    {30, 0, 0, {1, 1, 2, 3}, 4},
    {45, 0, 0, {1, 1, 2, 2, 3, 3}, 6},
    {51, 51, 75, {1, 1, 2, 3, 1, 1, 2, 3}, 8},
    {68, 68, 92, {1, 2, 3, 1, 2, 3, kBigRoleBase + 1}, 7},
};
// lvDate3: l4/l5 waves, then the b2 boss in the locked 51..75 arena.
constexpr EnemyWave level3Waves[] = {
    {3, 3, 27, {4, 4, 5, 5}, 4},
    {10, 0, 0, {4, 4, 5}, 3},
    {20, 20, 44, {4, 4, 5, 4, 4, 5}, 6},
    {30, 0, 0, {4, 5}, 2},
    {40, 0, 0, {4, 5}, 2},
    {45, 0, 0, {4, 5, 4, 5}, 4},
    {51, 51, 75, {4, 4, 5, 5, kBigRoleBase + 2}, 5},
};
// lvDate11: l3/l15 plus the b8 support boss.
constexpr EnemyWave level11Waves[] = {
    {3, 3, 27, {3, 3, 3, 3, 15, 15}, 6},
    {10, 0, 0, {3, 3, 3, 3}, 4},
    {17, 17, 41, {15, 15, 15, 15, 15, 15, kBigRoleBase + 8,
                  15, 15, 15, 15, 15, 15}, 13},
};
// lvDate12: l3/l6 plus the b9 dash boss.
constexpr EnemyWave level12Waves[] = {
    {3, 3, 27, {3, 3, 3, 6, 6, 6}, 6},
    {10, 0, 0, {6, 6, 6, 6}, 4},
    {17, 17, 41, {6, 6, 6, 6, 6, 6, kBigRoleBase + 9}, 7},
};

struct LevelWaveSet {
    const EnemyWave* waves = nullptr;
    int count = 0;
};
inline LevelWaveSet levelWaveSet(int levelId) {
    switch (levelId) {
        case 2: return {level2Waves, int(std::size(level2Waves))};
        case 3: return {level3Waves, int(std::size(level3Waves))};
        case 11: return {level11Waves, int(std::size(level11Waves))};
        case 12: return {level12Waves, int(std::size(level12Waves))};
        case 1: return {level1Waves, int(std::size(level1Waves))};
        default: return {};
    }
}

// gameDate.specialEn from levelDate.as. fightMain.checkMASite consumes one id
// per successful 30% roll, first entry first, so these stay FIFO.
struct LevelSpecialSet {
    const int* ids = nullptr;
    int count = 0;
};
constexpr int level3Special[] = {kSpecialRoleBase + 1};
constexpr int level11Special[] = {kSpecialRoleBase + 3};
constexpr int level12Special[] = {kSpecialRoleBase + 2};
inline LevelSpecialSet levelSpecialSet(int levelId) {
    switch (levelId) {
        case 3: return {level3Special, int(std::size(level3Special))};
        case 11: return {level11Special, int(std::size(level11Special))};
        case 12: return {level12Special, int(std::size(level12Special))};
        default: return {};
    }
}

class LevelWaves {
public:
    LevelWaves() { reset(levelWaveSet(1), levelSpecialSet(1)); }
    explicit LevelWaves(LevelWaveSet set, LevelSpecialSet specials = {}) { reset(set, specials); }
    void reset(LevelWaveSet set, LevelSpecialSet specials = {}) {
        set_ = set; specials_ = specials; specialNext_ = 0;
        next_ = 0; active_ = -1; pending_ = 0; activeCount_ = 0; left_ = 0; right_ = 0; locked_ = false;
        for (auto& entry : activeTypes_) { entry = {}; }
    }
    // Called once per logical frame before spawning, with original camera x.
    // Returns true when a new wave became active this frame.
    bool checkCamera(int cameraX) {
        if (next_ >= set_.count) { return false; }
        const EnemyWave& wave = set_.waves[next_];
        if (cameraX > -(wave.trigger * 40 + 10)) { return false; }
        if (wave.lockLeft && wave.lockRight) { locked_ = true; left_ = wave.lockLeft; right_ = wave.lockRight; }
        active_ = next_++;
        pending_ = 0;
        for (int i = 0; i < wave.count && i < kMaxWaveTypes; ++i) { activeTypes_[std::size_t(i)] = wave.types[std::size_t(i)]; }
        activeCount_ = wave.count;
        return true;
    }
    // fightMain.specialEn push: appended last in that wave's spawn queue.
    void appendSpecial(int type) {
        if (active_ < 0 || activeCount_ >= kMaxWaveTypes) { return; }
        activeTypes_[std::size_t(activeCount_++)] = type;
    }
    bool hasSpecial() const { return specialNext_ < specials_.count; }
    // Take only after a successful 30% roll, leaving the id available to later
    // waves if the roll fails (fightMain.specialEn.shift).
    int takeSpecial() {
        if (specialNext_ >= specials_.count) { return 0; }
        return specials_.ids[specialNext_++];
    }
    // Return enemy type code or zero; caller tracks locked enemies until deletion.
    int spawn(int tick, int lockedEnemies) {
        if (active_ < 0 || pending_ >= activeCount_ || lockedEnemies >= 12 || tick % 10) { return 0; }
        return activeTypes_[std::size_t(pending_++)];
    }
    void updateLock(int lockedEnemies) {
        if (lockedEnemies == 0 && pending() == 0) { locked_ = false; }
    }
    int pending() const { return active_ < 0 ? 0 : activeCount_ - pending_; }
    int count() const { return set_.count; }
    bool locked() const { return locked_; }
    bool allTriggered() const { return next_ == set_.count; }
    int left() const { return left_; }
    int right() const { return right_; }
    int nextIndex() const { return next_; }
    int activeIndex() const { return active_; }
    int spawnedInActive() const { return pending_; }

    // 快照:恢复波次内部游标(含特殊敌人队列消耗进度),让回滚后出怪顺序一致。
    struct WaveState {
        int specialNext = 0;
        int next = 0, active = -1, pending = 0, left = 0, right = 0;
        std::array<int, kMaxWaveTypes> activeTypes{};
        int activeCount = 0;
        bool locked = false;
    };
    WaveState waveState() const {
        return WaveState{specialNext_, next_, active_, pending_, left_, right_,
                         activeTypes_, activeCount_, locked_};
    }
    bool restoreWaveState(const WaveState& state) {
        if (state.activeCount < 0 || state.activeCount > kMaxWaveTypes) { return false; }
        if (state.next < 0 || state.next > set_.count || state.active >= set_.count ||
            state.specialNext < 0 || state.specialNext > specials_.count ||
            state.pending < 0 || state.pending > state.activeCount) { return false; }
        specialNext_ = state.specialNext;
        next_ = state.next; active_ = state.active; pending_ = state.pending;
        left_ = state.left; right_ = state.right; locked_ = state.locked;
        activeTypes_ = state.activeTypes; activeCount_ = state.activeCount;
        return true;
    }

private:
    LevelWaveSet set_;
    LevelSpecialSet specials_;
    int specialNext_ = 0;
    int next_ = 0, active_ = -1, pending_ = 0, left_ = 0, right_ = 0;
    std::array<int, kMaxWaveTypes> activeTypes_{};
    int activeCount_ = 0;
    bool locked_ = false;
};

using Level1Waves = LevelWaves;
}
