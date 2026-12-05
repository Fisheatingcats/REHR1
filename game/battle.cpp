#include "game/battle.hpp"
#include "game/source_scene.hpp"

#include <algorithm>
#include <cstdlib>

namespace heroroad {

bool overlaps(const Rect& a, const Rect& b) {
    return a.x < b.x + b.w && a.x + a.w > b.x &&
           a.y < b.y + b.h && a.y + a.h > b.y;
}

void Battle::applySourceExperience(int amount) { if (source_) { source_->giveExperience(amount); } }
void Battle::fillSourceMp() { if (source_) { source_->giveMp(9999); } }
void Battle::spawnSourceItem(SourceItemKind kind, int id, int x, int y) { if (source_) { source_->spawnPreviewItem(kind, id, x, y); } }

void moveActor(Actor& actor, const Platform* platforms, int count) {
    const int oldX = actor.box.x;
    actor.box.x += actor.vx;
    for (int i = 0; i < count; ++i) {
        const Rect& p = platforms[i].box;
        if (platforms[i].oneWay || actor.box.y >= p.y + p.h || actor.box.y + actor.box.h <= p.y) {
            continue;
        }
        if (actor.vx > 0 && oldX + actor.box.w <= p.x && actor.box.x + actor.box.w >= p.x) {
            actor.box.x = p.x - actor.box.w;
        } else if (actor.vx < 0 && oldX >= p.x + p.w && actor.box.x <= p.x + p.w) {
            actor.box.x = p.x + p.w;
        }
    }
    actor.box.x = std::clamp(actor.box.x, 0, kWorldWidth - actor.box.w);
    const int oldY = actor.box.y;
    actor.box.y += actor.vy;
    actor.grounded = false;
    for (int i = 0; i < count; ++i) {
        const Rect& p = platforms[i].box;
        if (actor.box.x >= p.x + p.w || actor.box.x + actor.box.w <= p.x) {
            continue;
        }
        if (actor.vy >= 0 && oldY + actor.box.h <= p.y && actor.box.y + actor.box.h >= p.y) {
            actor.box.y = p.y - actor.box.h;
            actor.vy = 0;
            actor.grounded = true;
        } else if (!platforms[i].oneWay && actor.vy < 0 && oldY >= p.y + p.h && actor.box.y <= p.y + p.h) {
            actor.box.y = p.y + p.h;
            actor.vy = 0;
        }
    }
}

Battle::Battle() { reset(); }
Battle::~Battle() = default;
void Battle::useSourceLevel(const SourceLevel& level, bool campaign) { source_ = std::make_unique<SourceScene>(level, campaign, mage_); }
const Actor& Battle::player() const { return source_ ? source_->hero().body : player_; }
const Actor& Battle::enemy() const { return source_ ? source_->target().body : enemy_; }
std::uint32_t Battle::ticks() const { return source_ ? source_->ticks() : ticks_; }
int Battle::hitEvents() const { return source_ ? source_->hits() : hitEvents_; }
int Battle::worldWidth() const { return source_ ? source_->level().pixelWidth() : kWorldWidth; }
int Battle::worldHeight() const { return source_ ? source_->level().pixelHeight() : kStageHeight; }
int Battle::playerMaxHp() const { return source_ ? source_->growth().maxHp() : 100; }

void Battle::tickCoop(const PlayerInputs& inputs) {
    if (source_) { source_->tickCoop(inputs); return; }
    // fallback: 非 source 场景(sdl_main 前置预览)退化为单输入。
    tick(inputs[0]);
}

void Battle::reset() {
    if (source_) { source_->reset(); return; }
    player_ = {};
    player_.box = {100, 496, 32, 44};
    player_.grounded = true;
    enemy_ = {};
    enemy_.box = {620, 502, 36, 38};
    enemy_.hp = 60;
    enemy_.facing = -1;
    enemy_.grounded = true;
    platforms_ = {{{{0, 540, kWorldWidth, 60}, false},
                   {{280, 440, 180, 16}, true},
                   {{850, 400, 180, 16}, true},
                   {{1300, 450, 220, 16}, true}}};
    ticks_ = 0;
    hitEvents_ = 0;
}

bool Battle::attackActive() const {
    if (source_) { return source_->hero().hitTicks > 0; }
    return player_.hp > 0 && player_.attackTicks >= 3 && player_.attackTicks <= 5;
}

Rect Battle::attackBox() const {
    if (source_) { return source_->hero().frozenHit; }
    return {player_.facing > 0 ? player_.box.x + player_.box.w : player_.box.x - 48,
            player_.box.y + 6, 48, player_.box.h - 8};
}

void Battle::tick(const InputFrame& input) {
    if (source_) { source_->tick(input); return; }
    ++ticks_;
    if (player_.invulnerableTicks > 0) { --player_.invulnerableTicks; }
    if (player_.attackTicks > 0) { --player_.attackTicks; }
    player_.vx = 0;
    if (player_.hp > 0) {
        player_.vx = (int(input.right) - int(input.left)) * 5;
        if (player_.vx) { player_.facing = player_.vx > 0 ? 1 : -1; }
        if (input.jumpPressed && player_.grounded) { player_.vy = -22; }
        if (input.attackPressed && player_.attackTicks == 0) {
            player_.attackTicks = 8;
            player_.hitThisAttack = false;
        }
    }
    player_.vy = std::min(player_.vy + 2, 24);
    moveActor(player_, platforms_.data(), int(platforms_.size()));

    if (enemy_.hp > 0) {
        const int dx = player_.box.x - enemy_.box.x;
        enemy_.vx = player_.hp > 0 && std::abs(dx) < 420 && std::abs(dx) > 38 ? (dx > 0 ? 2 : -2) : 0;
        if (enemy_.vx) { enemy_.facing = enemy_.vx > 0 ? 1 : -1; }
        enemy_.vy = std::min(enemy_.vy + 2, 24);
        moveActor(enemy_, platforms_.data(), int(platforms_.size()));
        if (attackActive() && !player_.hitThisAttack && overlaps(attackBox(), enemy_.box)) {
            enemy_.hp = std::max(0, enemy_.hp - 20);
            player_.hitThisAttack = true;
            ++hitEvents_;
        }
        if (enemy_.hp > 0 && player_.hp > 0 && overlaps(player_.box, enemy_.box) && player_.invulnerableTicks == 0) {
            player_.hp = std::max(0, player_.hp - 10);
            player_.invulnerableTicks = 24;
        }
    }

    player_.state = player_.hp <= 0 ? ActorState::Dead :
                    player_.attackTicks ? ActorState::Attack :
                    player_.invulnerableTicks > 20 ? ActorState::Hurt :
                    !player_.grounded ? (player_.vy < 0 ? ActorState::Jump : ActorState::Fall) :
                    player_.vx ? ActorState::Run : ActorState::Idle;
    enemy_.state = enemy_.hp <= 0 ? ActorState::Dead : enemy_.vx ? ActorState::Run : ActorState::Idle;
}

std::uint64_t Battle::stateHash() const {
    if (source_) { return source_->stateHash(); }
    // Encode fields explicitly: no object padding, native-endian or float dependence.
    std::uint64_t hash = 14695981039346656037ull;
    const auto add = [&hash](std::uint32_t value) {
        for (int i = 0; i < 4; ++i) {
            hash = (hash ^ (value & 255)) * 1099511628211ull;
            value >>= 8;
        }
    };
    add(ticks_);
    add(static_cast<std::uint32_t>(hitEvents_));
    for (const Actor* actor : {&player_, &enemy_}) {
        for (int value : {actor->box.x, actor->box.y, actor->box.w, actor->box.h,
                          actor->vx, actor->vy, actor->hp, actor->facing,
                          actor->invulnerableTicks, actor->attackTicks,
                          int(actor->grounded), int(actor->hitThisAttack), int(actor->state)}) {
            add(static_cast<std::uint32_t>(value));
        }
    }
    return hash;
}

const char* stateName(ActorState state) {
    switch (state) {
        case ActorState::Idle: return "idle";
        case ActorState::Run: return "run";
        case ActorState::Jump: return "jump";
        case ActorState::Fall: return "fall";
        case ActorState::Attack: return "attack";
        case ActorState::Hurt: return "hurt";
        case ActorState::Dead: return "dead";
    }
    return "unknown";
}

} // namespace heroroad
