#pragma once

#include <array>
#include <cstdint>
#include <memory>

namespace heroroad {
class SourceScene;
class SourceLevel;
enum class SourceItemKind;

// Original SWF cadence is confirmed as 24 FPS. Rules below are prototype rules,
// not a claim that original collision, damage or animation has been recovered.
constexpr int kLogicHz = 24;
constexpr int kStageWidth = 960;
constexpr int kStageHeight = 600;
constexpr int kWorldWidth = 1920;

struct InputFrame {
    bool left = false;
    bool right = false;
    bool jumpPressed = false;
    bool attackPressed = false;
    bool jumpHeld = false;
    bool attackHeld = false;
    bool up = false;
    bool down = false;
    // keyArr[6] runskill plus keyArr[7..10] fastSkill("1".."4") in fightMain.as.
    bool skillHeld = false;
    bool fast1 = false;
    bool fast2 = false;
    bool fast3 = false;
    bool fast4 = false;
};

struct Rect {
    int x = 0, y = 0, w = 0, h = 0;
};

bool overlaps(const Rect& a, const Rect& b);

enum class ActorState { Idle, Run, Jump, Fall, Attack, Hurt, Dead };

struct Actor {
    Rect box;
    int vx = 0, vy = 0;
    int hp = 100;
    int facing = 1;
    int invulnerableTicks = 0;
    int attackTicks = 0;
    bool grounded = false;
    bool hitThisAttack = false;
    ActorState state = ActorState::Idle;
};

struct Platform {
    Rect box;
    bool oneWay = false;
};

// Swept axis movement: one-way surfaces only stop downward crossings.
void moveActor(Actor& actor, const Platform* platforms, int count);

class Battle {
public:
    Battle();
    ~Battle();
    void useSourceLevel(const SourceLevel& level, bool campaign = false);
    void setMage(bool mage) { mage_ = mage; }
    bool mage() const { return mage_; }
    void tick(const InputFrame& input);
    void reset();
    const Actor& player() const;
    const Actor& enemy() const;
    const std::array<Platform, 4>& platforms() const { return platforms_; }
    Rect attackBox() const;
    bool attackActive() const;
    std::uint64_t stateHash() const;
    std::uint32_t ticks() const;
    int hitEvents() const;
    const SourceScene* sourceScene() const { return source_.get(); }
    SourceScene* sourceScene() { return source_.get(); }
    // Debug/preview entry points for testing high-level skills.
    void applySourceExperience(int amount);
    void fillSourceMp();
    void spawnSourceItem(SourceItemKind kind, int id, int x, int y);
    int worldWidth() const;
    int worldHeight() const;
    int playerMaxHp() const;
    int enemyMaxHp() const { return source_ ? 100 : 60; }

private:
    Actor player_;
    Actor enemy_;
    std::array<Platform, 4> platforms_;
    std::uint32_t ticks_ = 0;
    int hitEvents_ = 0;
    bool mage_ = false;
    std::unique_ptr<SourceScene> source_;
};

const char* stateName(ActorState state);

} // namespace heroroad
