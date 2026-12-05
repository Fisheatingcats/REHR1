#include "game/source_scene.hpp"
#include "game/net_types.hpp"
#include "game/net_protocol.hpp"
#include "game/snapshot_io.hpp"
#include "game/level_data.hpp"
#include "game/tip_frames.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <type_traits>

namespace heroroad {
namespace {
int feetX(const SourceActor& actor) { return actor.body.box.x + actor.body.box.w / 2; }
int feetY(const SourceActor& actor) { return actor.body.box.y + actor.body.box.h; }
bool sourceOverlap(const Rect& a, const Rect& b) {
    // AS beHit uses inclusive comparisons, unlike the prototype AABB helper.
    return a.x <= b.x + b.w && a.x + a.w >= b.x && a.y <= b.y + b.h && a.y + a.h >= b.y;
}
// littlerole1.initThisByName cases l1-l15. l1/l2 have searchX/searchY 0, so
// searchCurTar always returns null and they only freeMove; l4+ acquire within
// their search box and attack inside defAttAreaX + hero beHitRight. defHitArea
// is the attack-box reach and is not always beHitRight (l8 is 200, l13 is 350);
// l10 is the only thisType "m" enemy and attacks with mAtt against mDef.
struct LittleRoleProfile {
    int hp, pAtt, pDef, mAtt, mDef, speed, exp;
    int searchX, searchY;
    int halfWidth;   // beHitRight; the body is 2 * halfWidth wide
    int hitArea;     // defHitArea, attack-box reach
    int attackX;     // defAttAreaX, attack distance
    int attackY;     // defAttAreaY, default 60
    int hitPhase;    // defHitSpd, also the attack action length minus 5
    bool magic;      // thisType == "m"
};
constexpr std::array<LittleRoleProfile, 15> kLittleRoles{{
    {100, 20, 0, 20, 0, 2, 5, 0, 0, 15, 15, 15, 60, 10, false},
    {200, 30, 0, 30, 0, 2, 10, 0, 0, 20, 20, 20, 60, 10, false},
    {500, 50, 0, 50, 0, 3, 20, 100, 40, 25, 30, 30, 60, 6, false},
    {400, 30, 10, 30, 10, 3, 30, 200, 200, 20, 25, 25, 60, 6, false},
    {400, 40, 0, 40, 0, 4, 30, 200, 200, 20, 25, 25, 60, 6, false},
    {1000, 40, 20, 40, 20, 2, 60, 0, 0, 40, 45, 45, 60, 10, false},
    {2000, 50, 0, 50, 0, 3, 70, 200, 200, 25, 30, 30, 60, 5, false},
    {1500, 60, 0, 60, 0, 2, 80, 200, 200, 25, 200, 200, 60, 10, false},
    {400, 70, 0, 70, 0, 5, 20, 300, 200, 10, 30, 80, 60, 3, false},
    {2000, 150, 0, 150, 0, 4, 100, 300, 200, 15, 35, 35, 60, 3, true},
    {2000, 300, 20, 300, 20, 2, 200, 300, 200, 80, 130, 130, 60, 6, false},
    {2000, 150, 0, 150, 0, 4, 150, 300, 200, 20, 80, 80, 60, 3, false},
    {1500, 120, 0, 120, 0, 4, 250, 200, 200, 20, 350, 350, 100, 15, false},
    {2000, 120, 40, 120, 40, 5, 300, 300, 200, 25, 45, 100, 60, 3, false},
    {400, 40, 10, 40, 10, 4, 30, 300, 200, 15, 45, 45, 60, 4, false},
}};
const LittleRoleProfile& littleRoleProfile(int kind) {
    return kLittleRoles[std::size_t(std::clamp(kind, 1, 15) - 1)];
}
// mainrole.checkNewSkill: levels 2/3/5/7/10/15/20 show a "stN" banner. Only
// 5/7/15/20 depend on the career; the other levels share one banner.
SourceTipKind newSkillTip(int level, bool mage) {
    switch (level) {
        case 2: return SourceTipKind::St1;
        case 3: return SourceTipKind::St2;
        case 5: return mage ? SourceTipKind::St8 : SourceTipKind::St3;
        case 7: return mage ? SourceTipKind::St9 : SourceTipKind::St4;
        case 10: return SourceTipKind::St5;
        case 15: return mage ? SourceTipKind::St10 : SourceTipKind::St6;
        case 20: return mage ? SourceTipKind::St11 : SourceTipKind::St7;
        default: return SourceTipKind::None;
    }
}
// specialrole1/2/3.initThis and dealCommond. The three wild pets use the
// stage-two pet pictures (pet1_2/pet2_2/pet3_2), have thisExp 0, no item drop,
// and release id 10101/10201/10301 at the first "dead" picture.
struct SpecialRoleProfile {
    int formIndex;      // pet form picture order: 1 -> 10102, 4 -> 10202, 7 -> 10302
    int hp, pAtt, pDef, mAtt, mDef, speed;
    int searchX, searchY, escapeX, escapeY;
    int attack1Lock, attack2Lock;
};
constexpr std::array<SpecialRoleProfile, 3> kSpecialRoles{{
    {1, 400, 60, 0, 60, 0, 5, 600, 400, 640, 400, 15, 30},
    {4, 500, 50, 10, 50, 10, 5, 600, 400, 640, 400, 10, 30},
    {7, 400, 60, 0, 60, 0, 5, 600, 400, 640, 400, 20, 40},
}};
const SpecialRoleProfile& specialRoleProfile(int family) {
    return kSpecialRoles[std::size_t(std::clamp(family, 1, 3) - 1)];
}
// lineskill.initThisByName: p1mc..p4mc share their speed, timer, multiple and
// knockback for the hero, the battle pet and specialrole enemies.
SourceProjectile lineProjectileShape(int skill) {
    SourceProjectile projectile;
    projectile.skill = skill;
    projectile.magic = true;
    if (skill == 5) {
        // bigrole1.attack2 adds "s1mc": speed 20, 40 ticks, type "m", default
        // +-20 hit box and multiple 1; it keeps hitting until it expires.
        projectile.vx = 20; projectile.ticks = 40; projectile.onceHit = false;
        projectile.multipleTenths = 10; projectile.knockX = 10; projectile.knockY = -20;
    } else if (skill == 6) {
        // skills/tarlineskill.as "tarline" used by bigrole2's s2mc: aimed once
        // at the target then straight; speed 20, 40 ticks, type "p", one hit,
        // default +-20 box, multiple 1, knock 5/-10.
        projectile.vx = 20; projectile.ticks = 40; projectile.onceHit = true;
        projectile.multipleTenths = 10; projectile.knockX = 5; projectile.knockY = -10;
        projectile.magic = false;
    } else if (skill == 7) {
        // bigrole7's s8mc (tarskill): speed 20, 100 ticks, homing "tar".
        projectile.vx = 20; projectile.ticks = 100; projectile.onceHit = true;
        projectile.multipleTenths = 10; projectile.knockX = 5; projectile.knockY = -10;
        projectile.magic = false;
    } else if (skill == 2) {
        projectile.vx = 5; projectile.ticks = 40; projectile.onceHit = false;
        projectile.multipleTenths = 5; projectile.knockX = 5; projectile.knockY = -10;
    } else if (skill == 3) {
        // p3mc: stationary 160 px wide column from -120 to the spawn point.
        projectile.vx = 0; projectile.ticks = 15; projectile.onceHit = false;
        projectile.multipleTenths = 30; projectile.knockX = 10; projectile.knockY = -20;
        projectile.hitWidth = 160; projectile.hitTop = -120; projectile.hitHeight = 120;
    } else {
        projectile.vx = 10; projectile.ticks = 20; projectile.onceHit = true;
        projectile.multipleTenths = 10; projectile.knockX = 5; projectile.knockY = -10;
    }
    return projectile;
}

// bigroleN.initThis values for the bosses the native slice implements. The AI
// branch order and picture tables stay in the boss actions below because every
// boss overrides dealCommond/dealPic differently.
struct BossProfile {
    int hp, pAtt, pDef, mAtt, mDef, speed, jumpSpeed;
    int searchX, searchY, escapeX, escapeY;
    int hurtLeft, hurtRight, hurtTop, hurtBottom;
    int attack1Lock, attack1HitPhase, attack1HitTimer;
    int attack1Left, attack1Right, attack1Top, attack1Bottom;
    int attack1Magic;    // thisMAtt instead of thisPAtt
    int attack1Multiple; // tenths
    int attack2Lock;
    int deadRemovePhase;
    int itemNum;
    int expGranted;      // bigrole8/9 never call leftExp(), so 0
    const int* dropKinds; // SourceItemKind values, parallel to dropIds
    const int* dropIds;
    int dropCount;
    const int* specialDropIds; // equipment ids, always with three random props
    int specialDropCount;
};
// SourceItemKind mirror for the drop tables below.
constexpr int kDropExpMedium = int(SourceItemKind::ExpMedium);
constexpr int kDropExpBig = int(SourceItemKind::ExpBig);
constexpr int kDropMaterial = int(SourceItemKind::Material);

constexpr int kDropsB1Kinds[] = {kDropExpMedium, kDropExpMedium, kDropMaterial, kDropMaterial, kDropMaterial, kDropMaterial};
constexpr int kDropsB1Ids[] = {0, 0, 2001, 2003, 2004, 2005};
constexpr int kSItemsB1[] = {102, 202, 502, 602};
constexpr int kDropsB2Kinds[] = {kDropExpMedium, kDropExpMedium, kDropExpBig, kDropMaterial, kDropMaterial, kDropMaterial, kDropMaterial};
constexpr int kDropsB2Ids[] = {0, 0, 0, 2001, 2003, 2004, 2005};
constexpr int kSItemsB2[] = {402, 802};
constexpr int kDropsB8Kinds[] = {kDropExpMedium, kDropExpBig, kDropExpMedium, kDropMaterial, kDropMaterial, kDropMaterial, kDropMaterial};
constexpr int kDropsB8Ids[] = {0, 0, 0, 2001, 2003, 2004, 2005};
constexpr int kSItemsB8[] = {302, 702};
constexpr int kSItemsB9[] = {902};

// b1..b11; only b1/b2/b8/b9 are ported. (hp, pAtt, pDef, mAtt, mDef, speed,
// jumpSpeed, then search/escape, hurt box, attack1 timing/box, multiple,
// attack2 lock, dead delThis picture, thisItemNum, granted exp, drop table).
constexpr BossProfile kBossB1{1500, 50, 0, 50, 0, 3, -3, 600, 400, 640, 400, -70, 70, -150, -10,
                              30, 8, 3, 0, 250, -250, 20, 0, 10, 50, 15, 10, 200,
                              kDropsB1Kinds, kDropsB1Ids, 6, kSItemsB1, 4};
constexpr BossProfile kBossB2{2000, 60, 10, 60, 10, 4, -30, 600, 400, 640, 400, -25, 25, -70, -10,
                              20, 5, 5, 0, 120, -100, -10, 0, 10, 40, 15, 10, 500,
                              kDropsB2Kinds, kDropsB2Ids, 7, kSItemsB2, 2};
constexpr BossProfile kBossB8{2000, 60, 10, 60, 10, 3, -20, 300, 200, 640, 400, -20, 20, -70, -10,
                              20, 10, 5, 0, 150, -100, -10, 1, 10, 20, 12, 10, 0,
                              kDropsB8Kinds, kDropsB8Ids, 7, kSItemsB8, 2};
constexpr BossProfile kBossB9{2500, 60, 20, 60, 20, 2, 0, 600, 400, 640, 400, -50, 50, -100, -10,
                              10, 8, 5, 0, 150, -100, -10, 0, 10, 30, 12, 10, 0,
                              kDropsB8Kinds, kDropsB8Ids, 7, kSItemsB9, 1};
constexpr const BossProfile& bossProfileFor(int index) {
    switch (index) {
        case 1: return kBossB1;
        case 2: return kBossB2;
        case 8: return kBossB8;
        case 9: return kBossB9;
        default: return kBossB1;
    }
}
} // namespace

SourceScene::SourceScene(const SourceLevel& level, bool campaign, bool mage) :
    level_(level), campaign_(campaign && levelWaveSet(level.id()).count > 0), mage_(mage) { reset(); }

void SourceScene::setCoop(bool enabled) {
    // 鍙屼汉妯″紡涓€娆″惎鐢?涓嶅彲鍏抽棴銆傚垱寤?P2 涓烘垬澹ā鏉?璧风偣鍦?P1 鍙充晶,鐙珛琛€閲?
    // 120(鎴樺＋鍒濆 150 鍋忓己,鍙屼汉棣栫増鐢?120 鏇存帴杩戝钩琛?,鏈濆乏闈㈠ P1銆?
    if (twoPlayer_ == enabled) { return; }
    twoPlayer_ = enabled;
    if (!enabled) { return; }
    hero2_ = {};
    // P2 鎴樺＋鎴愰暱:涓?P1 鍏辩敤绛夌骇鏇茬嚎,浣嗗甫鎴樺＋鍩虹 HP(鏈€澶氬悓姝ュ埌 P1 鍚岀骇)銆?
    growth2_ = HeroGrowth(false);
    if (growth_.level() > 1) { growth2_.setProgress(growth_.level() - 1, 0); }
    hero2_.body.box = {level_.spawnX() + 50 - 15, level_.spawnY() - 70, 30, 70};
    hero2_.body.facing = -1;
    // 鍩虹鎴樺＋灞炴€?鍙傝€?mainrole1 鍒濆):鐗╃悊鏀诲嚮/闃插尽鍙栦綆鍊?鏃?MP銆?
    hero2_.pAtt = 10; hero2_.pDef = 0; hero2_.mAtt = 0; hero2_.mDef = 0;
    hero2_.hitPower = 10;
    hero2_.mp = 0;
    // P2 的独立装备栏:与 P1 相同的战士初始武器/衣服(creatRoleMc 101/401),
    // 之后 P2 捡到的装备只进 inventory2_,换装也只影响 hero2_。
    equipment2_.clear();
    equipment2_.push_back(Equipment{101, 0, {}});
    equipment2_.push_back(Equipment{401, 0, {}});
    inventory2_.clear();
    applyEquipment(1);
    // 装备加成计算完再定初始 HP:战士初始装备(401)提供 +100 HP。
    hero2_.body.hp = growth2_.maxHp();
    hero2_.protectTicks = 20; // 涓庝富鑻遍泟涓€鑷寸殑鏃犳晫绐楀彛
    hero2_.hitLeft = -15; hero2_.hitRight = 15;
    hero2_.hitTop = -70; hero2_.hitBottom = -10;
    reviveTicks_ = 0;
}

void SourceScene::reset() {
    hero_ = {}; target_ = {};
    growth_ = HeroGrowth(mage_);
    hero_.body.box = {level_.spawnX() - 15, level_.spawnY() - 70, 30, 70};
    // creatRoleMc starter [101/501, 0, "", 1] and [401/801, 0, "", 1].
    equipment_.clear();
    equipment_.push_back(Equipment{mage_ ? 501 : 101, 0, {}});
    equipment_.push_back(Equipment{mage_ ? 801 : 401, 0, {}});
    applyEquipment();
    hero_.body.hp = growth_.maxHp();
    hero_.mp = growth_.maxMp();
    target_.body.box = {std::min(level_.spawnX() + 320, (level_.width() - 3) * 40) - 15,
                        level_.spawnY() - 70, 30, 70};
    target_.body.hp = level_.id() == 0 ? 0 : 100;
    target_.body.facing = -1;
    ticks_ = 0; hits_ = 0; random_ = 0x594f4e47;
    waves_.reset(levelWaveSet(level_.id()), levelSpecialSet(level_.id())); enemies_.clear(); enemySerial_ = 0; items_.clear(); inventory_.clear(); inventory2_.clear(); materials_.clear(); projectiles_.clear();
    // 双人场景重开(R / 死亡重来)时 P2 的装备栏也回到战士初始装;单人场景下
    // 这两个容器始终为空,不影响单人回放哈希。
    if (twoPlayer_) {
        equipment2_.clear();
        equipment2_.push_back(Equipment{101, 0, {}});
        equipment2_.push_back(Equipment{401, 0, {}});
        applyEquipment(1);
        hero2_.body.hp = std::min(std::max(hero2_.body.hp, 0), growth2_.maxHp());
    }
    pet_ = {};
    heroLight_ = {}; lights_.clear();
    shakeTimer_ = 0; shakeY_ = 0; shakeHold_ = 0; shakeBaseCameraX_ = 0; shakeStartTick_ = 0;
    cameraX_ = 0; cleared_ = false; winFrames_ = 0;
    heroOver_ = false; defeated_ = false;
    // fightMain.creatMainActor runs on every scene (re)start; pets_, activePet_
    // deliberately survive reset so the working companion rejoins the fight.
    if (campaign_) { spawnBattlePet(); }
}

void SourceScene::setHeroLight(SourceLightKind kind) {
    // allrole.addLight: the previous role light is removed first, and the new
    // clip starts on frame 1.
    heroLight_ = {};
    if (kind == SourceLightKind::None) { return; }
    heroLight_.kind = kind;
    heroLight_.frame = 0;
}

void SourceScene::advanceHeroLight() {
    // allrole.dealLight runs after dealAction: nextFrame, then remove once the
    // clip reaches totalFrames. The final frame is therefore never drawn.
    if (heroLight_.kind == SourceLightKind::None) { return; }
    const int frames = sourceLightFrameData(heroLight_.kind).frames;
    ++heroLight_.frame;
    if (heroLight_.frame >= frames - 1) { heroLight_ = {}; }
}

void SourceScene::setSpecialLight(SourceLight& light, SourceLightKind kind) {
    // allrole.addSpecialLight removes the previous special clip, then attaches
    // the new one at frame 1. It is independent of the attack light.
    light = {};
    if (kind == SourceLightKind::None) { return; }
    light.kind = kind;
    light.frame = 0;
}

void SourceScene::advanceSpecialLight(SourceLight& light) {
    if (light.kind == SourceLightKind::None) { return; }
    const int frames = sourceLightFrameData(light.kind).frames;
    ++light.frame;
    if (light.frame >= frames - 1) { light = {}; }
}

void SourceScene::addWorldLight(SourceLightKind kind) {
    // lightdealer.addLight(name, thisLoader.x, thisLoader.y, thisObj.scaleX).
    SourceLight light;
    light.kind = kind;
    light.x = feetX(hero_);
    light.y = feetY(hero_);
    light.facing = hero_.body.facing;
    light.world = true;
    lights_.push_back(light);
}

void SourceScene::addHitLight(const Rect& attackerHit, const Rect& victimHurt, int light, int facing,
                              int damage, SourceWordStyle style) {
    // allrole.addHitLight averages the intersection of the attacker's hit box
    // and the victim's beHit box, then hands the point to
    // lightdealer.addHitLight, which ignores a second flash within 20 px in
    // the same fight frame. Petrole uses floor for the same centre; the
    // truncating int() here matches allrole/mainrole. wordDealer.addWord runs
    // unconditionally at the same point.
    const int x = int((std::max(attackerHit.x, victimHurt.x) +
                       std::min(attackerHit.x + attackerHit.w, victimHurt.x + victimHurt.w)) / 2);
    const int y = int((std::max(attackerHit.y, victimHurt.y) +
                       std::min(attackerHit.y + attackerHit.h, victimHurt.y + victimHurt.h)) / 2);
    bool flash = true;
    for (const auto& point : hitLightPoints_) {
        if (std::abs(point.first - x) < 20 && std::abs(point.second - y) < 20) { flash = false; break; }
    }
    if (flash) {
        hitLightPoints_.emplace_back(x, y);
        SourceLight spark;
        spark.kind = light == 1 ? SourceLightKind::Lh1 : light == 2 ? SourceLightKind::Lh2 : SourceLightKind::Lh3;
        spark.x = x;
        spark.y = y;
        spark.facing = facing;
        spark.world = true;
        lights_.push_back(spark);
    }
    addHitWord(damage, x, y, style);
}

void SourceScene::addHitWord(int value, int x, int y, SourceWordStyle style) {
    // wordcell: placed at (centre - 80, centre - 100), spdX = floor(rand*2-1)
    // and spdY = floor(-rand*2) are each -1 or 0, and runTime starts at 20.
    auto randomBits = [this]() {
        wordRandom_ = wordRandom_ * 6364136223846793005ull + 1442695040888963407ull;
        return std::uint32_t(wordRandom_ >> 33);
    };
    SourceHitWord word;
    word.value = value;
    word.style = style;
    word.x = x - 80;
    word.y = y - 100;
    word.dx = (randomBits() & 1u) ? 0 : -1;
    word.dy = (randomBits() & 1u) ? 0 : -1;
    int digits = 1;
    for (int rest = value; rest >= 10; rest /= 10) { ++digits; }
    word.digits = std::min(digits, int(word.jitter.size()));
    for (int index = 1; index < word.digits; ++index) {
        word.jitter[size_t(index)] = int(randomBits() % 4u) - 2;
    }
    hitWords_.push_back(word);
}

void SourceScene::tickWords() {
    // worddealer.runThis: a word whose runTime already reached zero is
    // removed, otherwise it drifts and decrements. It therefore stays on
    // screen for 20 fight frames after the hit.
    hitWords_.erase(std::remove_if(hitWords_.begin(), hitWords_.end(),
        [](const SourceHitWord& word) { return word.ticks <= 0; }), hitWords_.end());
    for (auto& word : hitWords_) {
        word.x += word.dx;
        word.y += word.dy;
        --word.ticks;
    }
}

void SourceScene::tickLights() {
    // lightdealer.runThis runs before role updates. A light added later this
    // tick is not advanced until the next tick.
    hitLightPoints_.clear();
    for (auto& light : lights_) {
        if (light.kind == SourceLightKind::None) { continue; }
        const int frames = sourceLightFrameData(light.kind).frames;
        if (light.frame == frames - 1) { light.kind = SourceLightKind::None; }
        else { ++light.frame; }
    }
    lights_.erase(std::remove_if(lights_.begin(), lights_.end(),
        [](const SourceLight& light) { return light.kind == SourceLightKind::None; }), lights_.end());
}

void SourceScene::setShake(int ticks) {
    // fightMain.setShake stores the camera position; shakeStage starts on the
    // next fight frame, before the actor update.
    shakeTimer_ = ticks;
    shakeStartTick_ = ticks_;
    shakeBaseCameraX_ = cameraX_;
    shakeY_ = 0;
    shakeHold_ = 0;
}

unsigned SourceScene::nextRandom() {
    random_ ^= random_ << 13; random_ ^= random_ >> 17; random_ ^= random_ << 5;
    return random_;
}

double SourceScene::randomUnit() { return double(nextRandom() >> 8) / 16777216.0; }

void SourceScene::applyEquipment(int owner) {
    // mrEquipDealer.dealPro: rootPro + addPro * enhance + random properties.
    // 双人:P2 的装备栏独立计算,写回 hero2_ 与 growth2_,互不影响。
    if (owner == 1 && twoPlayer_) {
        const EquipStats stats = heroroad::equipmentStats(equipment2_);
        hero2_.pAtt = stats[EquipStat::PAtt];
        hero2_.pDef = stats[EquipStat::PDef];
        hero2_.mAtt = stats[EquipStat::MAtt];
        hero2_.mDef = stats[EquipStat::MDef];
        growth2_.setEquipmentBonus(stats[EquipStat::Hp], stats[EquipStat::Mp]);
        if (hero2_.body.hp > 0) { hero2_.body.hp = std::min(hero2_.body.hp, growth2_.maxHp()); }
        return;
    }
    const EquipStats stats = heroroad::equipmentStats(equipment_);
    hero_.pAtt = stats[EquipStat::PAtt];
    hero_.pDef = stats[EquipStat::PDef];
    hero_.mAtt = stats[EquipStat::MAtt];
    hero_.mDef = stats[EquipStat::MDef];
    growth_.setEquipmentBonus(stats[EquipStat::Hp], stats[EquipStat::Mp]);
    hero_.body.hp = std::min(hero_.body.hp, growth_.maxHp());
    hero_.mp = std::min(hero_.mp, growth_.maxMp());
}

void SourceScene::giveExperience(int amount) {
    const int levelBefore = growth_.level();
    if (!growth_.addExperience(amount)) { return; }
    // mainrole.levelUp: addSpecialLight("llvup"), addSound("lvup"), then
    // thisCurHp = thisAllHp / thisCurMp = thisAllMp before refreshes.
    hero_.body.hp = growth_.maxHp();
    hero_.mp = growth_.maxMp();
    setSpecialLight(hero_.specialLight, SourceLightKind::Lvup);
    emit(SourceEventType::LevelUp);
    // mainrole.getExp recurses through every crossed level and levelUp calls
    // checkNewSkill each time. Each showTip("stN",1) deletes the previous
    // banner first, so the platform receives them in order and the last wins.
    for (int level = levelBefore + 1; level <= growth_.level(); ++level) {
        const SourceTipKind tip = newSkillTip(level, mage_);
        if (tip != SourceTipKind::None) { emit(SourceEventType::Tip, int(tip)); }
    }
}

void SourceScene::addHero2Experience(int amount) {
    // 鍙屼汉:P2 涓?P1 鍏辩敤缁忛獙鏇茬嚎,浣嗘垚闀跨嫭绔?鍗囩骇鍥炴弧 HP 骞舵寕 llvup 鐏晥銆?
    if (amount <= 0 || !twoPlayer_) { return; }
    const int levelBefore = growth2_.level();
    if (!growth2_.addExperience(amount)) { return; }
    hero2_.body.hp = growth2_.maxHp();
    setSpecialLight(hero2_.specialLight, SourceLightKind::Lvup);
    emit(SourceEventType::LevelUp);
    for (int level = levelBefore + 1; level <= growth2_.level(); ++level) {
        const SourceTipKind tip = newSkillTip(level, false); // P2 涓烘垬澹亴涓?
        if (tip != SourceTipKind::None) { emit(SourceEventType::Tip, int(tip)); }
    }
}

void SourceScene::giveMp(int amount) {
    hero_.mp = std::clamp(hero_.mp + amount, 0, growth_.maxMp());
}

void SourceScene::spawnPreviewItem(SourceItemKind kind, int id, int x, int y) {
    SourceItem item;
    item.kind = kind;
    item.id = id;
    item.x = x;
    item.y = y;
    item.site = TerrainSite::OnFloor;
    if (kind == SourceItemKind::Equipment) { item.equip.id = id; }
    items_.push_back(item);
}

void SourceScene::damageHero(int amount) {
    // Preview/test hook. The damage follows allrole.beHit's guard and hurt
    // reaction; the normal dead state then decides when the death movie starts,
    // so an airborne hero still lands first like the original.
    if (amount <= 0 || hero_.body.hp <= 0 || hero_.body.invulnerableTicks > 0) { return; }
    hero_.body.hp = std::max(0, hero_.body.hp - amount);
    hero_.body.invulnerableTicks = 20;
    hero_.blockTicks = 3;
    setAction(hero_, SourceAction::Hurt, 5, true);
}

int SourceScene::materialCount(int id) const {
    return int(std::count(materials_.begin(), materials_.end(), id));
}

void SourceScene::addMaterial(int id, int count) {
    // Knapsack.MAX_ELSECAPACITY is 50; stack identical gems instead.
    if (id < 2000 || count <= 0) { return; }
    for (int i = 0; i < count && materials_.size() < 50; ++i) { materials_.push_back(id); }
}

bool SourceScene::addToInventory(const Equipment& item, int owner) {
    // Knapsack.MAX_ITEMCAPACITY. 双人时 P2 有独立背包,容量同样 60。
    std::vector<Equipment>& bag = (owner == 1 && twoPlayer_) ? inventory2_ : inventory_;
    if (bag.size() >= 60 || !equipmentDefinition(item.id)) { return false; }
    bag.push_back(item);
    return true;
}

bool SourceScene::equipInventory(std::size_t index, int owner) {
    const bool second = owner == 1 && twoPlayer_;
    std::vector<Equipment>& bag = second ? inventory2_ : inventory_;
    std::vector<Equipment>& worn = second ? equipment2_ : equipment_;
    if (index >= bag.size()) { return false; }
    const Equipment item = bag[index];
    const auto isWeapon = [](int id) { return (id > 100 && id < 300) || (id > 500 && id < 700); };
    const auto isArmor = [](int id) { return (id > 300 && id < 500) || (id > 700 && id < 1000); };
    if (!isWeapon(item.id) && !isArmor(item.id)) { return false; }
    int slot = -1;
    for (std::size_t i = 0; i < worn.size(); ++i) {
        if (isWeapon(worn[i].id) == isWeapon(item.id) &&
            isArmor(worn[i].id) == isArmor(item.id)) { slot = int(i); break; }
    }
    bag.erase(bag.begin() + std::ptrdiff_t(index));
    if (slot >= 0) {
        const Equipment previous = worn[size_t(slot)];
        worn[size_t(slot)] = item;
        bag.push_back(previous);
    } else {
        worn.push_back(item);
    }
    applyEquipment(second ? 1 : 0);
    if (second) {
        if (hero2_.body.hp > 0) { hero2_.body.hp = std::min(hero2_.body.hp, growth2_.maxHp()); }
    } else {
        hero_.body.hp = std::min(hero_.body.hp, growth_.maxHp());
        hero_.mp = std::min(hero_.mp, growth_.maxMp());
    }
    return true;
}

EnhanceResult SourceScene::enhanceInventory(std::size_t index, const EnhanceRequest& request, int owner) {
    EnhanceResult result;
    std::vector<Equipment>& bag = (owner == 1 && twoPlayer_) ? inventory2_ : inventory_;
    if (index >= bag.size()) { return result; }
    Equipment& item = bag[index];
    const int matchingId = equipmentGemKind(item.id);
    const int wrongId = equipmentWrongGemKind(item.id);
    const int matching = materialCount(matchingId);
    const bool available = matching >= request.matchingGems &&
        (!request.wrongGem || materialCount(wrongId) > 0) &&
        (!request.luckGem || materialCount(2003) > 0) &&
        (!request.wishGem || materialCount(2005) > 0) &&
        (!request.protectGem || materialCount(2004) > 0);
    result.rate = equipmentEnhanceCheck(item, matching, request.wrongGem, request.luckGem).rate;
    if (!available) { return result; }
    result = enhanceEquipment(item, request.matchingGems, request.wrongGem, request.luckGem,
                              request.wishGem, nextRandom() % 100u);
    if (!result.attempted) { return result; }
    const auto consume = [this](int id, int count) {
        for (int i = 0; i < count; ++i) {
            const auto found = std::find(materials_.begin(), materials_.end(), id);
            if (found != materials_.end()) { materials_.erase(found); }
        }
    };
    if (result.success) {
        // Success consumes every combined gem, including the special gems.
        consume(matchingId, request.matchingGems);
        if (request.wrongGem) { consume(wrongId, 1); }
        if (request.luckGem) { consume(2003, 1); }
        if (request.wishGem) { consume(2005, 1); }
        if (request.protectGem) { consume(2004, 1); }
    } else if (request.protectGem) {
        // The 2004 gem is consumed and keeps the 2001/2002/2003 gems.
        consume(2004, 1);
        if (request.wishGem) { consume(2005, 1); }
    } else {
        // Matching and wrong gems are consumed; the luck gem is not.
        consume(matchingId, request.matchingGems);
        if (request.wrongGem) { consume(wrongId, 1); }
        if (request.wishGem) { consume(2005, 1); }
    }
    if (result.destroyed) { bag.erase(bag.begin() + std::ptrdiff_t(index)); }
    return result;
}

void SourceScene::dropItem(SourceEnemy& enemy) {
    // allrole.leftItem: thisItemNum is 1 for littlerole1, so a death makes one
    // roll only: below 0.4 drops a random thisItemArr entry, above 0.9 drops a
    // random thisSItemArr equipment, otherwise nothing. Each SItem entry is
    // [id, randomPropertyCount]. The arrays below are the l1-l15 cases of
    // littlerole1.initThisByName.
    struct DropEntry { SourceItemKind kind; int id; };
    struct DropProfile { const DropEntry* items; int itemCount; const int* equipment; int equipmentCount; };
    static const DropEntry kOrdBasic[] = {{SourceItemKind::HealthSmall, 0}, {SourceItemKind::ExpSmall, 0},
        {SourceItemKind::Material, 2001}};
    static const DropEntry kOrd3[] = {{SourceItemKind::HealthMedium, 0}, {SourceItemKind::ExpMedium, 0},
        {SourceItemKind::HealthSmall, 0}, {SourceItemKind::ExpSmall, 0}, {SourceItemKind::Material, 2001}};
    static const DropEntry kOrdMid[] = {{SourceItemKind::HealthMedium, 0}, {SourceItemKind::MpMedium, 0},
        {SourceItemKind::ExpMedium, 0}, {SourceItemKind::HealthSmall, 0}, {SourceItemKind::MpSmall, 0},
        {SourceItemKind::ExpSmall, 0}, {SourceItemKind::Material, 2001}};
    static const DropEntry kOrd8[] = {{SourceItemKind::HealthMedium, 0}, {SourceItemKind::MpMedium, 0},
        {SourceItemKind::ExpMedium, 0}, {SourceItemKind::Material, 2001}};
    static const DropEntry kOrd9[] = {{SourceItemKind::HealthMedium, 0}, {SourceItemKind::ExpMedium, 0},
        {SourceItemKind::Material, 2001}};
    static const DropEntry kOrd10[] = {{SourceItemKind::HealthMedium, 0}, {SourceItemKind::MpMedium, 0},
        {SourceItemKind::ExpMedium, 0}, {SourceItemKind::HealthBig, 0}, {SourceItemKind::MpBig, 0},
        {SourceItemKind::ExpBig, 0}, {SourceItemKind::Material, 2001}};
    static const DropEntry kOrd11[] = {{SourceItemKind::HealthBig, 0}, {SourceItemKind::MpBig, 0},
        {SourceItemKind::ExpBig, 0}, {SourceItemKind::Material, 2001}};
    static const DropEntry kOrd12[] = {{SourceItemKind::HealthMedium, 0}, {SourceItemKind::MpMedium, 0},
        {SourceItemKind::ExpMedium, 0}, {SourceItemKind::HealthBig, 0}, {SourceItemKind::MpBig, 0},
        {SourceItemKind::ExpBig, 0}, {SourceItemKind::Material, 2002}};
    static const DropEntry kOrd13[] = {{SourceItemKind::HealthBig, 0}, {SourceItemKind::MpBig, 0},
        {SourceItemKind::ExpBig, 0}, {SourceItemKind::Material, 2002}};
    static const int kEq2[] = {301, 401, 701, 801};
    static const int kEq3[] = {101, 201, 501, 601, 901};
    static const int kEq7[] = {103, 203, 503, 603};
    static const int kEq8[] = {303, 403, 703, 803, 903};
    static const int kEq10[] = {304, 404, 704, 804, 904};
    static const int kEq11[] = {104, 204, 504, 604};
    static const int kEq12[] = {405, 805, 905};
    static const int kEq13[] = {105, 205, 505, 605};
    static const int kEq14[] = {305, 705};
    static const DropProfile kProfiles[] = {
        {kOrdBasic, 3, nullptr, 0},   // l1
        {kOrdBasic, 3, kEq2, 4},      // l2
        {kOrd3, 5, kEq3, 5},          // l3
        {kOrdMid, 7, nullptr, 0},     // l4
        {kOrdMid, 7, nullptr, 0},     // l5
        {kOrdMid, 7, nullptr, 0},     // l6
        {kOrdMid, 7, kEq7, 4},        // l7
        {kOrd8, 4, kEq8, 5},          // l8
        {kOrd9, 3, nullptr, 0},       // l9
        {kOrd10, 7, kEq10, 5},        // l10
        {kOrd11, 4, kEq11, 4},        // l11
        {kOrd12, 7, kEq12, 3},        // l12
        {kOrd13, 4, kEq13, 4},        // l13
        {kOrd13, 4, kEq14, 2},        // l14
        {kOrdMid, 7, nullptr, 0},     // l15
    };
    if (enemy.itemNum <= 0) { return; }
    --enemy.itemNum;
    const DropProfile& profile = kProfiles[std::size_t(std::clamp(enemy.kind, 1, 15) - 1)];
    const double roll = randomUnit();
    SourceItem item;
    if (roll < 0.4 && profile.itemCount > 0) {
        const DropEntry& drop = profile.items[int(randomUnit() * profile.itemCount)];
        item.kind = drop.kind;
        item.id = drop.id;
    } else if (roll > 0.9 && profile.equipmentCount > 0) {
        item.kind = SourceItemKind::Equipment;
        item.id = profile.equipment[int(randomUnit() * profile.equipmentCount)];
        item.equip.id = item.id;
        // l1-l15 SItem entries all carry one random property.
        rollEquipmentProperties(item.equip, 1, [this] { return nextRandom(); });
    } else {
        return;
    }
    item.x = feetX(enemy.actor); item.y = feetY(enemy.actor);
    const int speed = int(randomUnit() * 10);
    item.vy = -int(randomUnit() * 10 + 25);
    item.vx = randomUnit() < 0.5 ? speed : -speed;
    items_.push_back(item);
}

void SourceScene::collectNearby() {
    for (auto& item : items_) {
        // 鍙屼汉:P1 涓?P2 閮藉彲鎷惧彇,鍏堝埌鍏堝緱(璋佹洿杩戝厛鍒ゅ畾;绛夎窛鏃?P1 浼樺厛)銆?
        const int d1 = std::abs(feetX(hero_) - item.x) + std::abs(feetY(hero_) - item.y);
        bool byHero2 = false;
        if (twoPlayer_ && hero2_.body.hp > 0) {
            const int d2 = std::abs(feetX(hero2_) - item.x) + std::abs(feetY(hero2_) - item.y);
            if (d2 < d1) { byHero2 = true; }
        }
        const int dx = byHero2 ? std::abs(feetX(hero2_) - item.x) : std::abs(feetX(hero_) - item.x);
        const int dy = byHero2 ? std::abs(feetY(hero2_) - item.y) : std::abs(feetY(hero_) - item.y);
        if (item.collected || dx > 30 || dy > 30) { continue; }
        item.collected = true;
        // item.beGet: addSound("get1") on pickup.
        emit(SourceEventType::Pickup);
        switch (item.kind) {
            case SourceItemKind::HealthSmall:
                if (byHero2) { hero2_.body.hp = std::min(growth2_.maxHp(), hero2_.body.hp + 50); }
                else { hero_.body.hp = std::min(growth_.maxHp(), hero_.body.hp + 50); }
                break;
            case SourceItemKind::HealthMedium:
                if (byHero2) { hero2_.body.hp = std::min(growth2_.maxHp(), hero2_.body.hp + 200); }
                else { hero_.body.hp = std::min(growth_.maxHp(), hero_.body.hp + 200); }
                break;
            case SourceItemKind::HealthBig:
                if (byHero2) { hero2_.body.hp = std::min(growth2_.maxHp(), hero2_.body.hp + 500); }
                else { hero_.body.hp = std::min(growth_.maxHp(), hero_.body.hp + 500); }
                break;
            case SourceItemKind::MpSmall: giveMp(20); break;
            case SourceItemKind::MpMedium: giveMp(50); break;
            case SourceItemKind::MpBig: giveMp(100); break;
            // 反编译 itemexp.doThisEffect(param1=getter):经验只给拾取的角色,
            // 不共享。谁先碰到谁得到(getItem 由各角色自己的 getitem 指令触发)。
            case SourceItemKind::ExpSmall:
                if (byHero2) { addHero2Experience(20); } else { giveExperience(20); }
                break;
            case SourceItemKind::ExpMedium:
                if (byHero2) { addHero2Experience(100); } else { giveExperience(100); }
                break;
            case SourceItemKind::ExpBig:
                if (byHero2) { addHero2Experience(500); } else { giveExperience(500); }
                break;
            case SourceItemKind::Material: materials_.push_back(item.id); break;
            case SourceItemKind::Equipment: addToInventory(item.equip, byHero2 ? 1 : 0); break;
        }
    }
}

bool SourceScene::advanceBlock(SourceActor& actor) {
    if (actor.blockTicks <= 0) { return true; }
    const int before = actor.blockTicks--;
    return before == 3;
}

bool SourceScene::setAction(SourceActor& actor, SourceAction action, int duration, bool force) {
    if (!force && (actor.lockTicks > 0 || actor.action == action)) { return false; }
    actor.action = action; actor.phase = 0; actor.lockTicks = duration;
    actor.skill2Falling = false;
    return true;
}

void SourceScene::move(SourceActor& actor) {
    if (actor.climbing) { /* vertical speed is set by the player's climb command */ }
    else if (!actor.body.grounded) { actor.body.vy = std::min(actor.body.vy + 3, 30); }
    else {
        actor.body.vy = 0;
        if (actor.stopKnockbackOnFloor) { actor.body.vx = 0; actor.stopKnockbackOnFloor = false; }
    }
    const auto point = level_.move({feetX(actor), feetY(actor), actor.climbing ? TerrainSite::Climb : actor.body.grounded ? TerrainSite::OnFloor : TerrainSite::Fly},
                                   feetX(actor) + actor.body.vx, feetY(actor) + actor.body.vy);
    // allrole.dealMove.hitStick: the map altered the requested x by more than
    // one pixel, so moveToTar knows the role ran into geometry.
    actor.hitStick = std::abs(point.x - (feetX(actor) + actor.body.vx)) > 1;
    actor.body.box.x = point.x - actor.body.box.w / 2;
    actor.body.box.y = point.y - actor.body.box.h;
    actor.body.grounded = point.site == TerrainSite::OnFloor;
    actor.climbing = point.site == TerrainSite::Climb;
}

Rect SourceScene::hurtRect(const SourceActor& actor) const {
    // allrole.beHit tests beHitObject bounds around thisLoader (the feet point).
    return {feetX(actor) + actor.hitLeft, feetY(actor) + actor.hitTop,
            actor.hitRight - actor.hitLeft, actor.hitBottom - actor.hitTop};
}

void SourceScene::createHit(SourceActor& actor, int duration, int reach, int top, int bottom, int numerator, int knockX, int knockY, int light, bool magic) {
    actor.hitTicks = duration;
    actor.frozenHit = {feetX(actor) + (actor.body.facing > 0 ? 0 : -reach), feetY(actor) + top, reach, bottom - top};
    actor.hitPower = magic ? actor.mAtt : actor.pAtt;
    actor.hitMagic = magic;
    actor.hitLight = light;
    actor.damageNumerator = numerator; actor.knockbackX = knockX; actor.knockbackY = knockY; actor.hitCenter = feetX(actor);
}

void SourceScene::createAreaHit(SourceActor& actor, int duration, int halfWidth, int top, int bottom, int numerator, int knockX, int knockY, int light, bool magic) {
    // allrole.setHitObj with explicit hitLeft/hitRight around the feet point.
    actor.hitTicks = duration;
    actor.frozenHit = {feetX(actor) - halfWidth, feetY(actor) + top, halfWidth * 2, bottom - top};
    actor.hitPower = magic ? actor.mAtt : actor.pAtt;
    actor.hitMagic = magic;
    actor.hitLight = light;
    actor.damageNumerator = numerator; actor.knockbackX = knockX; actor.knockbackY = knockY; actor.hitCenter = feetX(actor);
}

void SourceScene::dealHit() {
    if (hero_.hitTicks <= 0) { return; }
    if (campaign_) {
        for (auto& enemy : enemies_) {
            const bool hit = hitEnemy(enemy.actor, &enemy.acquired);
            if (hit) {
                // allrole.dealHit: tarArray[i].changTar(this) — P1 命中即成为击杀者。
                enemy.killer = 1;
                if (pet_.active && pet_.targetEnemy == 0) {
                    // allrole.dealHit forwards the hero's target to a pet that has
                    // none (mainrole.changTar also forwards through myPet).
                    pet_.targetEnemy = enemy.id;
                }
            }
        }
    } else { hitEnemy(target_, nullptr); }
    --hero_.hitTicks;
}

bool SourceScene::hitEnemy(SourceActor& target, bool* acquired) {
    const Rect hurt = hurtRect(target);
    if (target.body.hp > 0 && target.body.invulnerableTicks == 0 && sourceOverlap(hero_.frozenHit, hurt)) {
        // Seeded native RNG is reproducible. It does not reproduce Flash's hidden RNG state.
        random_ ^= random_ << 13; random_ ^= random_ >> 17; random_ ^= random_ << 5;
        const double uniform = double(random_ >> 8) / 16777216.0;
        // allrole.beHit: (hitPower - defense) * hitMultiple * (random + 10) / 10.
        const int defense = hero_.hitMagic ? target.mDef : target.pDef;
        const int damage = std::max(1, int((hero_.hitPower - defense) * (hero_.damageNumerator / 2.0) * (uniform + 10.0) / 10.0));
        target.body.hp = std::max(0, target.body.hp - damage);
        target.body.invulnerableTicks = target.protectTicks;
        target.blockTicks = 3;
        setAction(target, SourceAction::Hurt, target.hurtActionTicks, true);
        if (hero_.knockbackY < 0) { target.body.vy = hero_.knockbackY; target.body.grounded = false; }
        target.body.vx = feetX(target) >= hero_.hitCenter ? hero_.knockbackX : -hero_.knockbackX;
        target.stopKnockbackOnFloor = true;
        addHitLight(hero_.frozenHit, hurt, hero_.hitLight, target.body.facing, damage, SourceWordStyle::W1);
        if (acquired) { *acquired = true; }
        // allrole.dealHit: changState(thisMpRe, "mp"); mainrole2 sets 2.
        hero_.mp = std::min(growth_.maxMp(), hero_.mp + (mage_ ? 2 : 1));
        hero_.blockTicks = 3;
        ++hits_;
        // allrole.beHit reads the attacker's hitLight for the behit1/behit2
        // pick; hero melee passes mainrole1/mainrole2's lh2/lh3.
        emit(SourceEventType::Hit, 0, hero_.hitLight);
        return true;
    }
    return false;
}

void SourceScene::spawnProjectile() {
    // lineskill ms1mc: spawn at the mage's feet minus 20, fly with the facing
    // direction at 10 px per 24 Hz tick, and expire after 20 ticks.
    SourceProjectile projectile;
    projectile.x = feetX(hero_);
    projectile.y = feetY(hero_) - 20;
    projectile.vx = 10 * hero_.body.facing;
    projectile.facing = hero_.body.facing;
    projectile.ticks = 20;
    // lineskill p1mc-style params: thisAtt = master mAtt, multiple 1, once hit.
    projectile.power = hero_.mAtt;
    projectile.multipleTenths = 10;
    projectiles_.push_back(projectile);
}

int SourceScene::chooseTarTarget() {
    // tarskill.dealTar: the player's curTar stays null, so a tar skill picks
    // a random entry from thisMaster.tarArray (fightMain.enemyArr). The native
    // preview has no enemyArr, so its training target is the sole entry.
    if (!campaign_) { return target_.body.hp > 0 ? -1 : 0; }
    if (enemies_.empty()) { return 0; }
    return enemies_[size_t(nextRandom() % enemies_.size())].id;
}

const SourceActor* SourceScene::tarTargetActor(int id) const {
    if (id == -1) { return target_.body.hp > 0 ? &target_ : nullptr; }
    for (const auto& enemy : enemies_) {
        if (enemy.id == id) {
            // allrole.thisOver becomes true only when the role removes itself;
            // dead-but-present enemies stay in tarArray until then.
            return &enemy.actor;
        }
    }
    return nullptr;
}

void SourceScene::spawnTarProjectile() {
    // tarskill initThisByName: dealTar picks the target before the random
    // initial rotation, then the orb flies at 20 px per tick for 40 ticks.
    SourceProjectile projectile;
    projectile.x = feetX(hero_);
    projectile.y = feetY(hero_) - 20;
    projectile.kind = 1;
    projectile.tarTarget = chooseTarTarget();
    projectile.rotation = int(nextRandom() % 360u);
    projectile.vx = int(std::cos(projectile.rotation * 3.14159265358979 / 180.0) * 20.0);
    projectile.vy = int(std::sin(projectile.rotation * 3.14159265358979 / 180.0) * 20.0);
    projectile.facing = hero_.body.facing;
    projectile.ticks = 40;
    projectile.power = hero_.mAtt;
    projectiles_.push_back(projectile);
}

bool SourceScene::hitWithProjectile(SourceActor& enemy, bool* acquired, const SourceProjectile& projectile) {
    const Rect hurt = hurtRect(enemy);
    // allskill.dealFrame re-arms setHitObj(1, hitLeft, hitRight, hitTop,
    // hitBottom) around thisObj.x/y every tick. The default box is +-20;
    // p3mc is 160x120 from its spawn point.
    const Rect hit{projectile.x - projectile.hitWidth / 2, projectile.y + projectile.hitTop,
                   projectile.hitWidth, projectile.hitHeight};
    if (enemy.body.hp <= 0 || enemy.body.invulnerableTicks != 0 || !sourceOverlap(hit, hurt)) { return false; }
    // allskill thisAtt = thisMaster.thisMAtt/thisPAtt, thisMultiple per skill.
    random_ ^= random_ << 13; random_ ^= random_ >> 17; random_ ^= random_ << 5;
    const double uniform = double(random_ >> 8) / 16777216.0;
    const int defense = projectile.magic ? enemy.mDef : enemy.pDef;
    const int damage = std::max(1, int((projectile.power - defense) * (projectile.multipleTenths / 10.0) *
                                       (uniform + 10.0) / 10.0));
    enemy.body.hp = std::max(0, enemy.body.hp - damage);
    enemy.body.invulnerableTicks = enemy.protectTicks;
    enemy.blockTicks = 3;
    setAction(enemy, SourceAction::Hurt, enemy.hurtActionTicks, true);
    enemy.body.vy = projectile.knockY; enemy.body.grounded = false;
    enemy.body.vx = feetX(enemy) >= projectile.x ? projectile.knockX : -projectile.knockX;
    enemy.stopKnockbackOnFloor = true;
    // allskill.setHitObj omits the light argument, so the flash is always lh1.
    addHitLight(hit, hurt, 1, enemy.body.facing, damage, SourceWordStyle::W1);
    if (acquired) { *acquired = true; }
    // allskill.dealHit grants a flat one MP to the skill's master.
    if (projectile.owner == 1 && pet_.active) {
        pet_.mp = std::min(pet_.maxMp, pet_.mp + 1);
    } else {
        hero_.mp = std::min(growth_.maxMp(), hero_.mp + 1);
    }
    hero_.blockTicks = 3;
    ++hits_;
    emit(SourceEventType::Hit);
    return true;
}

void SourceScene::tickProjectiles() {
    for (auto& projectile : projectiles_) {
        // allskill.runMe: hit, advance frame, move, then decrement its timer.
        const int frames = projectile.skill == 1 ? 4 : projectile.skill == 2 ? 6 :
                           projectile.skill == 3 ? 15 : projectile.skill == 4 ? 1 :
                           projectile.skill == 5 ? 3 : 6;
        projectile.frame = (projectile.frame + 1) % frames;
        bool consumed = false;
        if (projectile.owner == 2) {
            // specialrole skillDealer.addSkill: the line skill's tarArray is
            // fightMain.teamArr, so both the hero and the battle pet can be hit.
            if (hitHeroWithProjectile(projectile) || hitPetWithProjectile(projectile)) { consumed = true; }
        } else if (campaign_) {
            for (auto& enemy : enemies_) {
                // 击杀归属:技能/弹道命中即 changTar 到施法者(owner 0=P1,1=宠物)。
                if (hitWithProjectile(enemy.actor, &enemy.acquired, projectile)) {
                    enemy.killer = 1;
                    consumed = true;
                    break;
                }
            }
        } else if (hitWithProjectile(target_, nullptr, projectile)) { consumed = true; }
        if (projectile.kind == 1) {
            // tarskill.dealMove: reacquire only when the current tar is gone,
            // then steer by at most ten degrees and move 20 px.
            const SourceActor* aim = tarTargetActor(projectile.tarTarget);
            if (!aim) {
                projectile.tarTarget = chooseTarTarget();
                aim = tarTargetActor(projectile.tarTarget);
            }
            if (!aim) {
                projectile.ticks = -1; // thisOver; no target in tarArray
            } else {
                const int dx = feetX(*aim) - projectile.x;
                const int dy = (feetY(*aim) - 40) - projectile.y;
                int desired = 0;
                if (dx == 0) { desired = dy >= 0 ? 90 : 270; }
                else {
                    const double angle = std::atan(double(dy) / double(dx)) * 180.0 / 3.14159265358979;
                    desired = dx >= 0 ? int(std::floor(angle)) : int(std::floor(180.0 + angle));
                }
                desired %= 360; if (desired < 0) { desired += 360; }
                int current = projectile.rotation % 360; if (current < 0) { current += 360; }
                if (desired >= current) {
                    if (desired - current < 10) { projectile.rotation = desired; }
                    else if (desired - current > 180) { projectile.rotation -= 10; }
                    else { projectile.rotation += 10; }
                } else if (current - desired < 10) { projectile.rotation = desired; }
                else if (current - desired <= 180) { projectile.rotation -= 10; }
                else { projectile.rotation += 10; }
                projectile.vx = int(std::cos(projectile.rotation * 3.14159265358979 / 180.0) * 20.0);
                projectile.vy = int(std::sin(projectile.rotation * 3.14159265358979 / 180.0) * 20.0);
                projectile.x += projectile.vx;
                projectile.y += projectile.vy;
            }
        } else {
            projectile.x += projectile.vx;
            // kind 2 is tarlineskill: aimed once at spawn, then straight.
            if (projectile.kind == 2) { projectile.y += projectile.vy; }
        }
        if (consumed && projectile.onceHit) { projectile.ticks = -1; } else { --projectile.ticks; }
    }
    projectiles_.erase(std::remove_if(projectiles_.begin(), projectiles_.end(),
        [](const SourceProjectile& projectile) { return projectile.ticks < 0; }), projectiles_.end());
}

void SourceScene::animate(SourceActor& actor, bool isHero) {
    if (actor.body.hp <= 0) {
        // allrole.dead only starts the death movie on the floor or a ladder;
        // an airborne role keeps its body (and its physics) until it lands.
        if (actor.body.grounded || actor.climbing) { setAction(actor, SourceAction::Dead, 25); }
    } else if (actor.lockTicks <= 0) {
        // mainrole.dealAction: a climbing role keeps walking/waiting so the
        // "climb" picture branch can run instead of the airborne jump frame.
        // actdealer.dealCtrl picks "run" on the floor once |nowSpeedX| reaches
        // 10, which movethis only produces at level 2+ with moveNum > 0.
        setAction(actor, !actor.body.grounded && !actor.climbing ? SourceAction::Jump :
                         actor.body.grounded && std::abs(actor.body.vx) >= 10 ? SourceAction::Run :
                         actor.body.vx ? SourceAction::Walk : SourceAction::Wait, 0);
    }
    actor.displayPhase = actor.phase;
    const bool loop = actor.action == SourceAction::Wait || actor.action == SourceAction::Walk ||
                      actor.action == SourceAction::Run;
    if (loop || actor.lockTicks > 0) { ++actor.phase; }
    if (actor.lockTicks > 0) { --actor.lockTicks; }
    const int phase = actor.displayPhase;
    // mainrole1/mainrole2 DealPic "dead" frame 20 calls delThis(), which marks
    // the role thisOver and removes it from teamArr. fightMain.checkOver sees
    // the empty team on the same frame and starts gameOver(false).
    // 鍙屼汉:鍙湁 P2 涔熷€掍笅(鎴?P1 鏄渶鍚庝竴涓瓨娲昏€?P2 涓嶅瓨鍦?鎵?gameOver銆?
    if (isHero && actor.action == SourceAction::Dead && phase >= 20 && !heroOver_) {
        heroOver_ = true;
        if (!twoPlayer_ || hero2_.body.hp <= 0) {
            defeated_ = true;
            actor.hitTicks = 0;
            emit(SourceEventType::Defeat);
        }
    }
    actor.body.state = actor.body.hp <= 0 ? ActorState::Dead : actor.action == SourceAction::Hurt ? ActorState::Hurt :
        actor.action >= SourceAction::Attack1 && actor.action <= SourceAction::Skill2 ? ActorState::Attack :
        !actor.body.grounded ? actor.body.vy < 0 ? ActorState::Jump : ActorState::Fall :
        actor.body.vx ? ActorState::Run : ActorState::Idle;
    if (!isHero) {
        // P2(第二主角)共用战士帧表:只更新帧索引,不触发 P1 专属的音效/
        // 命中框/光照副作用——P2 的命中判定由 tickSecondHero 独立实现。
        if (&actor == &hero2_ && actor.body.hp > 0) {
            switch (actor.action) {
                case SourceAction::Wait: actor.spriteFrame = phase / 4 % 4; break;
                case SourceAction::Walk: actor.spriteFrame = 4 + phase / 4 % 4; break;
                case SourceAction::Run: actor.spriteFrame = 4 + phase / 2 % 4; break;
                case SourceAction::Jump: actor.spriteFrame = 8; break;
                case SourceAction::Hurt: actor.spriteFrame = 11; break;
                case SourceAction::Attack1:
                    if (phase == 0) { actor.spriteFrame = 12; }
                    else if (phase == 2) { actor.spriteFrame = 13; }
                    break;
                case SourceAction::JumpAttack:
                    if (phase == 0) { actor.spriteFrame = 16; }
                    else if (phase == 2) { actor.spriteFrame = 17; }
                    break;
                default: break;
            }
        }
        return;
    }
    // mainrole1 adds its swing sound at phase 2; mainrole2 waits for staff
    // contact at phase 4 (3 for jumpattack, 6 for attack4). Emitting from the
    // gameplay tick keeps the audio layer from probing action phases.
    const int soundPhase = actor.action == SourceAction::Attack4 ? 6 : mage_ ?
        (actor.action == SourceAction::JumpAttack ? 3 : 4) : 2;
    if (phase == soundPhase) {
        if (actor.action == SourceAction::Attack1) { emit(SourceEventType::Attack1); }
        if (actor.action == SourceAction::Attack2 || actor.action == SourceAction::JumpAttack) { emit(SourceEventType::Attack2); }
        if (actor.action == SourceAction::Attack3 || actor.action == SourceAction::Attack4) { emit(SourceEventType::Attack3); }
    }
    // allrole DealPic "behit": removeLight().
    if (actor.action == SourceAction::Hurt) { heroLight_ = {}; }
    if (mage_) {
        // mainrole2.as DealPic: the mage's staff swing starts later than the
        // warrior's, and phases 6/7 fire the ms1mc orb.
        switch (actor.action) {
            case SourceAction::Wait: actor.spriteFrame = phase / 4 % 4; break;
            case SourceAction::Walk: actor.spriteFrame = 4 + phase / 4 % 4; break;
            // mainrole2 dealPic "run": same 28..31 pictures, every 2 phases.
            case SourceAction::Run: actor.spriteFrame = 4 + phase / 2 % 4; break;
            case SourceAction::Jump: actor.spriteFrame = 8; break;
            case SourceAction::Hurt: actor.spriteFrame = 11; break;
            case SourceAction::Attack1:
                if (phase == 0) { actor.spriteFrame = 12; }
                // mainrole2 attack1 setHitObj(...,"lh3") -> behit2 on the victim.
                if (phase == 4) { actor.spriteFrame = 13; createHit(actor, 3, 100, -40, -10, 2, 0, 0, 3); setHeroLight(SourceLightKind::L6); }
                if (phase == 6) { spawnProjectile(); }
                break;
            case SourceAction::Attack2:
                if (phase == 0) { actor.spriteFrame = 40; }
                if (phase == 4) { actor.spriteFrame = 41; createHit(actor, 5, 100, -100, 10, 2, 0, -5, 2); setHeroLight(SourceLightKind::L2); }
                if (phase == 7) { spawnProjectile(); }
                if (phase == 9) { actor.spriteFrame = 42; }
                break;
            case SourceAction::Attack3:
                if (phase == 0) { actor.spriteFrame = 32; }
                if (phase == 4) { actor.spriteFrame = 33; createHit(actor, 5, 120, -30, -10, 3, 10, -10, 3); setHeroLight(SourceLightKind::L7); }
                if (phase == 7) { spawnProjectile(); }
                if (phase == 9) { actor.spriteFrame = 34; }
                break;
            case SourceAction::Attack4:
                // mainrole2 fastSkill/attack: 20-tick magic burst with three
                // separate hit windows; no projectile is spawned.
                if (phase == 0) { actor.spriteFrame = 16; setHeroLight(SourceLightKind::Ls6); }
                // mainrole2 attack4 setHitObj(...,"m","lh2").
                if (phase == 6) { actor.spriteFrame = 17; createHit(actor, 2, 180, -120, 10, 6, 20, -20, 2, true); }
                if (phase == 8) { createHit(actor, 2, 180, -80, 10, 6, 20, -20, 2, true); }
                if (phase == 10) { createHit(actor, 6, 260, -80, 10, 6, 20, -20, 2, true); }
                break;
            case SourceAction::RollAttack:
                // mainrole2 rollattack: jump+attack spends 20 MP, hits on phase 6.
                if (phase == 0) { actor.spriteFrame = 16; setHeroLight(SourceLightKind::Ls7); }
                // mainrole2 rollattack omits param12, so hitLight stays "lh1".
                if (phase == 6) { createHit(actor, 10, 180, -200, -10, 4, 10, -30, 1, true); }
                break;
            case SourceAction::JumpAttack:
                if (phase == 0) { actor.spriteFrame = 16; }
                if (phase == 3) { actor.spriteFrame = 17; createHit(actor, 3, 100, -100, 10, 2, 10, -10, 2); setHeroLight(SourceLightKind::L8); }
                if (phase == 5) { spawnProjectile(); }
                break;
            case SourceAction::Skill1:
                // mainrole2 skill1: 15 ticks invisible, no hit box; the world
                // light marks both the start and the reappearance.
                if (phase == 0) { addWorldLight(SourceLightKind::LsMove); }
                if (phase == 14) { addWorldLight(SourceLightKind::LsMove); }
                break;
            case SourceAction::Skill2:
                // mainrole2 skill2: holds altitude and fires a tar ms1mc orb
                // every tick from phase 8 through phase 19.
                if (phase == 0) { actor.spriteFrame = 16; setHeroLight(SourceLightKind::Ls8); }
                actor.body.vy = -3;
                if (phase >= 8) { spawnTarProjectile(); }
                break;
            case SourceAction::Dead:
                if (phase == 0) { addWorldLight(SourceLightKind::Dead); }
                break;
        }
        return;
    }
    switch (actor.action) {
        case SourceAction::Wait: actor.spriteFrame = phase / 4 % 4; break;
        case SourceAction::Walk: actor.spriteFrame = 4 + phase / 4 % 4; break;
        // mainrole1 dealPic "run": same 4..7 pictures, every 2 phases.
        case SourceAction::Run: actor.spriteFrame = 4 + phase / 2 % 4; break;
        case SourceAction::Jump: actor.spriteFrame = 8; break;
        case SourceAction::Hurt: actor.spriteFrame = 11; break;
        case SourceAction::Attack1:
            if (phase == 0) { actor.spriteFrame = 12; }
            // mainrole1 attack1 setHitObj(...,"lh3") -> behit2 on the victim.
            if (phase == 2) { actor.spriteFrame = 13; createHit(actor, 3, 100, -40, -10, 2, 0, 0, 3); setHeroLight(SourceLightKind::L6); }
            break;
        case SourceAction::Attack2:
            if (phase == 0) { actor.spriteFrame = 40; }
            if (phase == 2) { actor.spriteFrame = 41; createHit(actor, 5, 100, -100, 10, 2, 0, -5, 2); setHeroLight(SourceLightKind::L2); }
            if (phase == 4) { actor.spriteFrame = 42; }
            break;
        case SourceAction::Attack3:
            if (phase == 0) { actor.spriteFrame = 32; }
            if (phase == 2) { actor.spriteFrame = 33; createHit(actor, 5, 120, -30, -10, 3, 10, -10, 3); setHeroLight(SourceLightKind::L7); }
            if (phase == 4) { actor.spriteFrame = 34; }
            break;
        case SourceAction::JumpAttack:
            if (phase == 0) { actor.spriteFrame = 16; }
            if (phase == 2) { actor.spriteFrame = 17; createHit(actor, 3, 100, -100, 10, 2, 10, -10, 2); setHeroLight(SourceLightKind::L8); }
            break;
        case SourceAction::Attack4:
            // mainrole1 DealPic attack4: 20 ticks, one hit window on phase 6.
            if (phase == 0) { actor.spriteFrame = 16; setHeroLight(SourceLightKind::Ls1); }
            // mainrole1 attack4 setHitObj(...,"lh2").
            if (phase == 6) { actor.spriteFrame = 17; createHit(actor, 10, 180, -120, 10, 6, 20, -20, 2); }
            break;
        case SourceAction::RollAttack:
            // mainrole1: frame 16, then 34 with the roll hit; the roll flips
            // facing every other even phase.
            if (phase == 0) { actor.spriteFrame = 16; }
            if (phase == 2) { actor.spriteFrame = 34; createHit(actor, 26, 180, -70, -10, 1, 3, -10); setHeroLight(SourceLightKind::Ls2); }
            if (phase >= 4 && phase % 2 == 0) {
                // Every other even picture adds "skill2" before the flip.
                actor.body.facing *= -1;
                emit(SourceEventType::Skill2);
            }
            break;
        case SourceAction::Skill1:
            // mainrole1 skill1: 15-tick dash with a refreshed forward hit box.
            if (phase == 0) { actor.spriteFrame = 34; addWorldLight(SourceLightKind::Ls4); emit(SourceEventType::Skill3); }
            if (phase == 2) { setHeroLight(SourceLightKind::Ls3); }
            // mainrole1 skill1 setHitObj(...,"lh3") on every dash tick.
            createHit(actor, 1, 180, -40, -10, 2, 10, -10, 3);
            break;
        case SourceAction::Skill2:
            // mainrole1 skill2_1 (8 ticks, rise) -> skill2_2 (fall until the
            // floor) -> skill2_3 (20 ticks, +-220 px slam).
            if (!actor.skill2Falling) {
                if (phase == 0) { actor.spriteFrame = 16; setHeroLight(SourceLightKind::Ls5_1); }
                if (phase >= 7) {
                    actor.skill2Falling = true;
                    actor.lockTicks = 1000;
                    actor.body.invulnerableTicks = 1000;
                }
            } else if (actor.body.grounded && actor.lockTicks > 100) {
                actor.spriteFrame = 17;
                actor.phase = 0; actor.displayPhase = 0;
                actor.lockTicks = 20;
                actor.body.invulnerableTicks = 20;
                setHeroLight(SourceLightKind::Ls5_2);
                createAreaHit(actor, 18, 220, -150, -10, 6, 20, -20);
                setShake(18);
                emit(SourceEventType::Skill4); // skill2_3 picture 0
            }
            break;
        case SourceAction::Dead:
            if (phase == 0) { addWorldLight(SourceLightKind::Dead); }
            break;
    }
}

void SourceScene::useSkillCommand(const InputFrame& input) {
    // mainrole1.skill / mainrole2.skill: the runskill key only re-enters when
    // the command changes, matching mainrole.dealOnce/changeCommond.
    if (level_.id() == 0) { return; } // village has no fightMain input
    if (mage_) {
        if (input.down && hero_.mp >= 100 && growth_.level() >= 20) {
            if (setAction(hero_, SourceAction::Skill2, 20)) {
                hero_.mp -= 100;
                hero_.body.invulnerableTicks = 15;
            }
        } else if (hero_.mp >= 10 && growth_.level() >= 15 &&
                   setAction(hero_, SourceAction::Skill1, 15)) {
            hero_.mp -= 10;
            hero_.body.vx = 30 * hero_.body.facing;
            hero_.body.invulnerableTicks = 15;
        }
    } else if (input.down && !hero_.body.grounded && hero_.mp >= 60 && growth_.level() >= 20) {
        if (setAction(hero_, SourceAction::Skill2, 8)) {
            hero_.mp -= 60;
            hero_.body.invulnerableTicks = 8;
        }
    } else if (hero_.mp >= 20 && growth_.level() >= 15 &&
               setAction(hero_, SourceAction::Skill1, 15)) {
        hero_.mp -= 20;
        hero_.body.vx = 20 * hero_.body.facing;
    }
}

bool SourceScene::useFastSkill(int slot) {
    // mainrole1.fastSkill / mainrole2.fastSkill; MP is only spent when
    // actDealer.setCtrl succeeds, i.e. while the actor is not locked.
    if (level_.id() == 0) { return false; } // village has no fightMain input
    switch (slot) {
        case 1:
            if (hero_.body.grounded && hero_.mp >= 10 && growth_.level() >= 5 &&
                setAction(hero_, SourceAction::Attack4, 20)) {
                hero_.mp -= 10; hero_.body.vx = 0; return true;
            }
            return false;
        case 2:
            if (hero_.body.grounded && hero_.mp >= 20 && growth_.level() >= 7 &&
                setAction(hero_, SourceAction::RollAttack, mage_ ? 20 : 28)) {
                hero_.mp -= 20; hero_.body.vx = 0;
                hero_.body.invulnerableTicks = mage_ ? 20 : 28;
                return true;
            }
            return false;
        case 3:
            if (growth_.level() >= 15 && hero_.mp >= (mage_ ? 10 : 20) &&
                setAction(hero_, SourceAction::Skill1, 15)) {
                hero_.mp -= mage_ ? 10 : 20;
                hero_.body.vx = (mage_ ? 30 : 20) * hero_.body.facing;
                if (mage_) { hero_.body.invulnerableTicks = 15; }
                return true;
            }
            return false;
        case 4:
            if (growth_.level() >= 20 && hero_.mp >= (mage_ ? 100 : 60)) {
                if (mage_) {
                    if (setAction(hero_, SourceAction::Skill2, 20)) {
                        hero_.mp -= 100; hero_.body.invulnerableTicks = 20; return true;
                    }
                } else if (setAction(hero_, SourceAction::Skill2, 8)) {
                    hero_.mp -= 60; hero_.body.invulnerableTicks = 8; return true;
                }
            }
            return false;
        default:
            return false;
    }
}

void SourceScene::skillMovement() {
    // mainrole1.skill2_2 sets nowSpeedY = 20 while still airborne.
    if (!mage_ && hero_.action == SourceAction::Skill2 && hero_.skill2Falling &&
        hero_.lockTicks > 100 && !hero_.body.grounded) {
        hero_.body.vy = 20;
    }
}

void SourceScene::tick(const InputFrame& input) {
    // fightMain.gameOver removes the dealGame ENTER_FRAME listener, so nothing
    // (hero, enemies, items, lights) advances once the defeat board appears.
    events_.clear();
    if (defeated_) { return; }
    ++ticks_;
    // The restore tick still renders from the restored camera; camera follow
    // resumes on the following fight frame.
    if (shakeHold_ > 0) { --shakeHold_; }
    // fightMain.dealGame: shakeStage (or changeStage) happens before the
    // light and skill dealers advance.
    if (shakeTimer_ > 0 && ticks_ > shakeStartTick_) {
        --shakeTimer_;
        if (shakeTimer_ == 0) {
            cameraX_ = shakeBaseCameraX_;
            shakeY_ = 0;
            shakeHold_ = 1;
        } else {
            cameraX_ += int(nextRandom() % 10u) - 5;
            shakeY_ += int(nextRandom() % 10u) - 5;
        }
    }
    tickLights();
    tickWords();
    if (advanceBlock(hero_)) {
        dealHit();
        if (hero_.body.invulnerableTicks > 0) { --hero_.body.invulnerableTicks; }
        const bool attack = input.attackHeld || input.attackPressed;
        const bool jump = input.jumpHeld || input.jumpPressed;
        // mainrole.dealOnce priority: attack > skill > jump > down.
        const int command = attack ? 1 : input.skillHeld ? 7 : jump ? (input.down ? 6 : 2) : input.down ? 5 : input.left != input.right ? (input.left ? 3 : 4) : 0;
        // fightMain.keyDownmethod calls fastSkill("1".."4") on key-down events,
        // before the actor's next command tick.
        if (hero_.body.hp > 0) {
            if (input.fast1) { useFastSkill(1); }
            else if (input.fast2) { useFastSkill(2); }
            else if (input.fast3) { useFastSkill(3); }
            else if (input.fast4) { useFastSkill(4); }
        }
        if (hero_.body.hp > 0 && command != hero_.command) {
            hero_.command = command;
            if (command == 1) {
                if (!hero_.body.grounded) { setAction(hero_, SourceAction::JumpAttack, mage_ ? 7 : 5); }
                else if ((input.jumpHeld || input.jumpPressed) && hero_.mp >= 20 && growth_.level() >= 7 &&
                         setAction(hero_, SourceAction::RollAttack, mage_ ? 20 : 28)) {
                    // mainrole1/2.attack: jump + attack on the floor spends 20 MP.
                    hero_.mp -= 20;
                    hero_.body.vx = 0;
                    hero_.body.invulnerableTicks = mage_ ? 20 : 28;
                } else if (hero_.moveNum > 0 && growth_.level() >= 3 &&
                           setAction(hero_, SourceAction::Attack3, mage_ ? 11 : 7)) {
                    // mainrole1/2.attack combMoveObj branch: a moving combo
                    // launches with attack3 and -10 vertical speed.
                    hero_.body.vy = -10;
                    hero_.body.grounded = false;
                    hero_.body.vx = 0;
                } else if (input.up && hero_.mp >= 10 && growth_.level() >= 5 &&
                         setAction(hero_, SourceAction::Attack4, 20)) {
                    // mainrole2.attack: runup + 10 MP + level 5 starts attack4.
                    hero_.mp -= 10;
                    hero_.body.vx = 0;
                } else {
                    hero_.body.vx = 0;
                    const auto action = hero_.comboCount < 2 ? SourceAction::Attack1 : hero_.comboCount == 2 ? SourceAction::Attack2 : SourceAction::Attack3;
                    // mainrole2.as attack1/2/3 stop at 12/15/15; mainrole1 uses 7/10/10.
                    if (setAction(hero_, action, mage_ ? (action == SourceAction::Attack1 ? 12 : 15) : (action == SourceAction::Attack1 ? 7 : 10))) {
                        hero_.comboCount = hero_.comboTicks > 0 ? (hero_.comboCount + 1) % 4 : 0;
                        hero_.comboTicks = 20;
                    }
                }
            } else if (command == 2 && hero_.lockTicks <= 0 && (hero_.body.grounded || hero_.climbing)) {
                hero_.body.vy = -30; hero_.body.grounded = false; hero_.climbing = false;
            } else if (command == 6 && hero_.lockTicks <= 0 && (hero_.body.grounded || hero_.climbing)) {
                hero_.body.grounded = false; hero_.climbing = false;
            } else if (command == 3 || command == 4) {
                // mainrole.changeCommond -> dealCmObj only on the floor and
                // while no action is locked.
                if (hero_.body.grounded && hero_.lockTicks <= 0) {
                    const int direction = command == 3 ? -1 : 1;
                    if (hero_.moveTimer > 0 && hero_.moveDirect == direction) { ++hero_.moveNum; }
                    else { hero_.moveNum = 0; }
                    hero_.moveTimer = 10;
                    hero_.moveDirect = direction;
                }
            } else if (command == 7) {
                useSkillCommand(input);
            }
        }
        // mainrole.dealCommond returns as soon as thisCurHp reaches 0, so a
        // dying role keeps falling but never takes another movement command.
        if (hero_.body.hp > 0 && hero_.lockTicks <= 0) {
            // mainrole.movethis: combMoveObj.moveNum doubles run speed at level 2.
            const int speed = hero_.moveNum > 0 && growth_.level() >= 2 ? 10 : 5;
            hero_.body.vx = (int(input.right) - int(input.left)) * speed;
            if (hero_.body.vx) { hero_.body.facing = hero_.body.vx > 0 ? 1 : -1; }
            const int direction = int(input.down) - int(input.up);
            if (direction) {
                if (level_.canClimb(feetX(hero_) + hero_.body.vx, feetY(hero_) + direction * 3)) {
                    hero_.climbing = true; hero_.body.grounded = false;
                } else if (hero_.climbing) {
                    hero_.climbing = false;
                    if (direction < 0) { hero_.body.box.y -= 5; }
                }
            }
            if (hero_.climbing) { hero_.body.vy = direction * 3; }
        }
        skillMovement();
        move(hero_);
        animate(hero_, true);
        // mainrole1/mainrole2 DealPic "climb": picArray[22] on the even quarter
        // of the action counter and picArray[23] on the odd quarter. Frames 1
        // and 3 leave the previous bitmap in place, so each pose holds for two
        // quarters. Attack and hurt actions keep their own frames.
        if (hero_.climbing && (hero_.action == SourceAction::Wait || hero_.action == SourceAction::Walk)) {
            hero_.spriteFrame = (hero_.displayPhase / 4 % 4) < 2 ? 22 : 23;
        }
        advanceHeroLight();
        advanceSpecialLight(hero_.specialLight);
        --hero_.comboTicks;
        if (hero_.moveTimer > 0) { --hero_.moveTimer; }
    }
    // skilldealer.runThis runs every fight frame, independent of hitstop.
    if (mage_ || !projectiles_.empty()) { tickProjectiles(); }
    if (campaign_) { tickCampaign(); }
    else if (advanceBlock(target_)) {
        if (target_.body.invulnerableTicks > 0) { --target_.body.invulnerableTicks; }
        if (target_.lockTicks <= 0) { target_.body.vx = 0; }
        move(target_);
        animate(target_, false);
    }
}

void SourceScene::tickCoop(const PlayerInputs& inputs) {
    // 鍙屼汉妯″紡:鍏堟寜鍗曚汉鐨勫畬鏁磋矾寰勬帹杩?P1(杈撳叆 inputs[0]),鍐嶆帹杩?P2(inputs[1])銆?
    // 鍗曚汉妯″紡(twoPlayer_ == false)娌跨敤鏃х鍚?淇濊瘉 7200-tick 鍥炴斁鍝堝笇涓嶅彉銆?
    tick(inputs[0]);
    if (!twoPlayer_) { return; }
    if (defeated_) { return; } // gameOver 鍚?P2 鍚屾牱涓嶅啀鎺ㄨ繘
    tickSecondHero(inputs[1]);
    // 鍙屼汉:P2 瀛樻椿鏃堕潬杩戝€掑湴鐨?P1 鑷姩澶嶆椿(涓?P2 澶嶆椿瀵圭О,鎭㈠ 30% 琛€)銆?
    if (hero_.body.hp <= 0 && hero2_.body.hp > 0 &&
        std::abs(feetX(hero_) - feetX(hero2_)) < 120 &&
        std::abs(feetY(hero_) - feetY(hero2_)) < 120) {
        hero_.body.hp = std::max(1, growth_.maxHp() * 30 / 100);
        hero_.body.invulnerableTicks = 60;
        setAction(hero_, SourceAction::Wait, 0, true);
        hero_.body.vx = 0; hero_.body.vy = 0;
        heroOver_ = false;
        addWorldLight(SourceLightKind::AddHp);
    }
    // 鎽勫儚鏈?鍙屼汉璺熼殢涓や富瑙掔殑涓偣,闄愬埗鏈€澶ч棿璺濄€傛垬鏂椾粛浠?P1 鎵€鍦ㄥ尯鍩熼攣瀹氥€?
    if (campaign_) {
        const int minX = std::min(feetX(hero_), feetX(hero2_));
        const int maxX = std::max(feetX(hero_), feetX(hero2_));
        const int midX = (minX + maxX) / 2;
        int screenX = midX - cameraX_;
        if (screenX < 300) { cameraX_ += std::max(-10, screenX - 300); }
        else if (screenX > 660) { cameraX_ += std::min(10, screenX - 660); }
        // 闄愬埗涓や富瑙掓按骞抽棿璺濅笉瓒呰繃涓€涓垶鍙板(闃蹭竴浜哄嚭灞?銆?
        if (maxX - minX > kStageWidth - 96) {
            const int overflow = (maxX - minX) - (kStageWidth - 96);
            hero2_.body.box.x -= overflow * (feetX(hero2_) > feetX(hero_) ? 1 : -1) / 2;
            hero2_.body.box.x = std::max(0, std::min(level_.pixelWidth() - hero2_.body.box.w, hero2_.body.box.x));
        }
    }
}

void SourceScene::tickSecondHero(const InputFrame& input) {
    if (!advanceBlock(hero2_)) { return; }
    if (hero2_.body.invulnerableTicks > 0) { --hero2_.body.invulnerableTicks; }
    if (hero2_.body.hp <= 0) {
        // P2 鍊掍笅:杩涘叆鍊掍笅绛夊緟銆侾1 闈犺繎(鑴氱偣 120px 鍐?鑷姩澶嶆椿,鎭㈠ 30% 琛€銆?
        // 澶嶆椿鍚庣粰鐭殏鏃犳晫,閬垮厤鍘熷湴鍐嶆銆?
        if (hero2_.action != SourceAction::Dead) {
            if (hero2_.body.grounded || hero2_.climbing) { setAction(hero2_, SourceAction::Dead, 25, true); }
        } else if (hero2_.displayPhase >= 20) {
            hero2_.body.hp = -1; // 鏍囪绛夊緟澶嶆椿,涓嶅啀鎾浜″姩鐢?
        }
        if (hero2_.body.hp == -1 &&
            std::abs(feetX(hero_) - feetX(hero2_)) < 120 &&
            std::abs(feetY(hero_) - feetY(hero2_)) < 120) {
            hero2_.body.hp = std::max(1, growth2_.maxHp() * 30 / 100);
            hero2_.body.invulnerableTicks = 60;
            setAction(hero2_, SourceAction::Wait, 0, true);
            hero2_.body.vx = 0; hero2_.body.vy = 0;
            addWorldLight(SourceLightKind::AddHp);
        }
        if (hero2_.body.hp <= 0) {
            if (hero2_.lockTicks <= 0) { hero2_.body.vx = 0; }
            move(hero2_);
            animate(hero2_, false);
            --hero2_.comboTicks;
            // 鍙屼汉:涓ゅ悕涓昏閮藉€掍笅鏃?涓嶇鍏堝悗)gameOver銆侾1 姝讳骸鏃惰嫢 P2 宸插€掍笅
            // 鐨勫悓姝ユ儏褰㈢敱 animate 澶勭悊;杩欓噷鍏滃簳 P2 鍚庢鐨勫垎鏀€?
            if (!defeated_ && heroOver_ && hero2_.action == SourceAction::Dead && hero2_.displayPhase >= 20) {
                defeated_ = true;
                hero2_.hitTicks = 0;
                emit(SourceEventType::Defeat);
            }
            return;
        }
    }
    const bool attack = input.attackHeld || input.attackPressed;
    const bool jump = input.jumpHeld || input.jumpPressed;
    const int command = attack ? 1 : jump ? (input.down ? 6 : 2) : input.down ? 5 :
                        input.left != input.right ? (input.left ? 3 : 4) : 0;
    if (command != hero2_.command) {
        hero2_.command = command;
        if (command == 1) {
            if (!hero2_.body.grounded) {
                setAction(hero2_, SourceAction::JumpAttack, 5);
            } else {
                const auto action = SourceAction::Attack1; // 鍙屼汉棣栫増:鏅€氭敾鍑?
                if (setAction(hero2_, action, 7)) {
                    hero2_.comboCount = hero2_.comboTicks > 0 ? (hero2_.comboCount + 1) % 4 : 0;
                    hero2_.comboTicks = 20;
                }
            }
        } else if (command == 2 && hero2_.lockTicks <= 0 && (hero2_.body.grounded || hero2_.climbing)) {
            hero2_.body.vy = -30; hero2_.body.grounded = false; hero2_.climbing = false;
        } else if (command == 3 || command == 4) {
            if (hero2_.body.grounded && hero2_.lockTicks <= 0) {
                const int direction = command == 3 ? -1 : 1;
                if (hero2_.moveTimer > 0 && hero2_.moveDirect == direction) { ++hero2_.moveNum; }
                else { hero2_.moveNum = 0; }
                hero2_.moveTimer = 10;
                hero2_.moveDirect = direction;
            }
        }
    }
    if (hero2_.body.hp > 0 && hero2_.lockTicks <= 0) {
        const int speed = hero2_.moveNum > 0 ? 10 : 5;
        hero2_.body.vx = (int(input.right) - int(input.left)) * speed;
        if (hero2_.body.vx) { hero2_.body.facing = hero2_.body.vx > 0 ? 1 : -1; }
        const int direction = int(input.down) - int(input.up);
        if (direction) {
            if (level_.canClimb(feetX(hero2_) + hero2_.body.vx, feetY(hero2_) + direction * 3)) {
                hero2_.climbing = true; hero2_.body.grounded = false;
            } else if (hero2_.climbing) {
                hero2_.climbing = false;
                if (direction < 0) { hero2_.body.box.y -= 5; }
            }
        }
        if (hero2_.climbing) { hero2_.body.vy = direction * 3; }
    }
    move(hero2_);
    animate(hero2_, false);
    // P2 鐨勬櫘鏀诲懡涓:鎴樺＋鏀诲嚮1 鍦?phase 2 寤虹珛鍛戒腑鍖洪棿(涓?P1 鐨?
    // animate(...,true) 鍒嗘敮涓€鑷?浣嗙嫭绔嬪疄鐜颁互閬垮厤鏀瑰姩鍗曚汉琛岃繘鐨勫搱甯?銆?
    if (hero2_.action == SourceAction::Attack1 && hero2_.displayPhase == 2) {
        hero2_.frozenHit = {feetX(hero2_) + (hero2_.body.facing > 0 ? 0 : -100),
                            feetY(hero2_) - 40, 100, 30};
        hero2_.hitTicks = 3;
        hero2_.hitPower = hero2_.pAtt;
        hero2_.hitMagic = false;
        hero2_.hitLight = 3; // 涓?mainrole1 涓€鑷?lh3
        hero2_.damageNumerator = 2;
        hero2_.knockbackX = 0; hero2_.knockbackY = 0;
        hero2_.hitCenter = feetX(hero2_);
    }
    --hero2_.comboTicks;
    if (hero2_.moveTimer > 0) { --hero2_.moveTimer; }
    // P2 鐨勬櫘鏀诲懡涓晫浜?浠?P2 涓烘敾鍑绘柟,鍛戒腑鍚庢晫浜鸿幏寰楃粡楠岀敱鍑绘潃缁熶竴鍙戞斁銆?
    if (hero2_.hitTicks > 0) {
        if (campaign_) {
            for (auto& enemy : enemies_) {
                // changTar: P2 命中后成为该敌人的击杀者(经验归它)。
                if (hitEnemyWithP2(enemy.actor, &enemy.acquired)) { enemy.killer = 2; }
            }
        } else { hitEnemyWithP2(target_, nullptr); }
        --hero2_.hitTicks;
    }
}

void SourceScene::damageHero2(int amount) {
    // 鍙屼汉瑙勫垯:鏁屼汉瀵?P2 鐨勫彈鍑诲弽搴?涓?damageHero 涓€鑷翠絾鐙珛,閬垮厤鏀瑰崟浜哄搱甯屻€?
    if (amount <= 0 || hero2_.body.hp <= 0 || hero2_.body.invulnerableTicks > 0) { return; }
    hero2_.body.hp = std::max(0, hero2_.body.hp - amount);
    hero2_.body.invulnerableTicks = 20;
    hero2_.blockTicks = 3;
    setAction(hero2_, SourceAction::Hurt, 5, true);
}

bool SourceScene::enemyTargetsSecondHero(const SourceEnemy& entry) const {
    // 鍙屼汉:鏁屼汉浼樺厛鏀诲嚮鏇磋繎鐨勪富瑙?浠呭弻浜哄惎鐢?涓?P2 瀛樻椿)銆傝窛绂绘寜鑴氱偣绠椼€?
    if (!twoPlayer_ || hero2_.body.hp <= 0) { return false; }
    const int toHero = std::abs(feetX(hero_) - feetX(entry.actor));
    const int toHero2 = std::abs(feetX(hero2_) - feetX(entry.actor));
    return toHero2 <= toHero;
}

bool SourceScene::hitEnemyWithP2(SourceActor& target, bool* acquired) {
    const Rect hurt = hurtRect(target);
    if (target.body.hp > 0 && target.body.invulnerableTicks == 0 && sourceOverlap(hero2_.frozenHit, hurt)) {
        random_ ^= random_ << 13; random_ ^= random_ >> 17; random_ ^= random_ << 5;
        const double uniform = double(random_ >> 8) / 16777216.0;
        // 涓?hitEnemy 鐩稿悓鐨?allrole.beHit 鍏紡,P2 鐢ㄦ垬澹ā鏉跨殑鐗╃悊鏀诲嚮銆?
        const int defense = hero2_.hitMagic ? target.mDef : target.pDef;
        const int damage = std::max(1, int((hero2_.hitPower - defense) * (hero2_.damageNumerator / 2.0) * (uniform + 10.0) / 10.0));
        target.body.hp = std::max(0, target.body.hp - damage);
        target.body.invulnerableTicks = target.protectTicks;
        target.blockTicks = 3;
        setAction(target, SourceAction::Hurt, target.hurtActionTicks, true);
        if (hero2_.knockbackY < 0) { target.body.vy = hero2_.knockbackY; target.body.grounded = false; }
        target.body.vx = feetX(target) >= hero2_.hitCenter ? hero2_.knockbackX : -hero2_.knockbackX;
        target.stopKnockbackOnFloor = true;
        addHitLight(hero2_.frozenHit, hurt, hero2_.hitLight, target.body.facing, damage, SourceWordStyle::W1);
        if (acquired) { *acquired = true; }
        hero2_.blockTicks = 3;
        ++hits_;
        emit(SourceEventType::Hit, 0, hero2_.hitLight);
        return true;
    }
    return false;
}

void SourceScene::tickCampaign() {
    // stagedealer moves the camera at most 10 px when the actor crosses 300/660.
    if (waves_.checkCamera(-cameraX_)) {
        // fightMain.checkMASite: on a 30% roll one queued gameDate.specialEn id
        // joins that wave, appended last. The level list is consumed once.
        if (waves_.hasSpecial() && randomUnit() < 0.3) {
            waves_.appendSpecial(waves_.takeSpecial());
        }
    }
    // fightMain skips stagedealer.changeStage while shakeStage is running, so
    // the camera neither follows nor clamps during the jitter.
    if (!shaking()) {
        int screenX = feetX(hero_) - cameraX_;
        if (screenX < 300) { cameraX_ += std::max(-10, screenX - 300); }
        else if (screenX > 660) { cameraX_ += std::min(10, screenX - 660); }
        int minCamera = 0, maxCamera = std::max(0, level_.pixelWidth() - kStageWidth);
        if (waves_.locked()) {
            minCamera = std::min(maxCamera, waves_.left() * 40 + 20);
            maxCamera = std::min(maxCamera, std::max(minCamera, waves_.right() * 40 + 20 - kStageWidth));
        }
        cameraX_ = std::clamp(cameraX_, minCamera, maxCamera);
        const int playerScreenX = feetX(hero_) - cameraX_;
        if (playerScreenX <= 20) { hero_.body.box.x += 21 - playerScreenX; }
        else if (playerScreenX >= 940) { hero_.body.box.x -= playerScreenX - 941; }
    }
    int locked = 0;
    for (const auto& enemy : enemies_) { if (enemy.arenaLocked) { ++locked; } }
    // fightMain.creatMainActor: the companion ticks with the hero, before the
    // enemy loop, so its hits resolve on the same frame as the hero's.
    tickPet();
    const int type = waves_.spawn(int(ticks_), locked);
    if (type) {
        random_ ^= random_ << 13; random_ ^= random_ >> 17; random_ ^= random_ << 5;
        const int x = cameraX_ + ((random_ & 1) ? 1040 : -80);
        const int cameraY = std::clamp(feetY(hero_) - 420, 0, std::max(0, level_.pixelHeight() - kStageHeight));
        SourceEnemy enemy;
        enemy.id = ++enemySerial_;
        enemy.actor.body.facing = 1;
        if (isBigRoleType(type)) {
            // bigroleN.initThis. Attack boxes are in the enemy's own picture
            // space; the loader origin is the feet point used by every enemy.
            const int boss = bigRoleFromType(type);
            const BossProfile& profile = bossProfileFor(boss);
            enemy.kind = type;
            enemy.maxHp = profile.hp;
            enemy.itemNum = profile.itemNum;
            enemy.actor.pAtt = profile.pAtt;
            enemy.actor.pDef = profile.pDef;
            enemy.actor.mAtt = profile.mAtt;
            enemy.actor.mDef = profile.mDef;
            enemy.actor.hitBlockTime = 8;
            enemy.actor.hurtActionTicks = 8;
            enemy.actor.hitLeft = profile.hurtLeft; enemy.actor.hitRight = profile.hurtRight;
            enemy.actor.hitTop = profile.hurtTop; enemy.actor.hitBottom = profile.hurtBottom;
            const int width = profile.hurtRight - profile.hurtLeft;
            enemy.actor.body.box = {x - width / 2, cameraY + 200 - 70, width, 70};
        } else if (isSpecialType(type)) {
            // creatOneEnemy "s1"/"s2"/"s3": the wild specialrole pets spawn with
            // their own stats and release a pet when they die.
            const int family = specialFamilyFromType(type);
            const SpecialRoleProfile& profile = specialRoleProfile(family);
            enemy.kind = type;
            enemy.special = family;
            enemy.maxHp = profile.hp;
            enemy.itemNum = 0;
            enemy.actor.pAtt = profile.pAtt;
            enemy.actor.pDef = profile.pDef;
            enemy.actor.mAtt = profile.mAtt;
            enemy.actor.mDef = profile.mDef;
            enemy.actor.hitBlockTime = 8;
            enemy.actor.hurtActionTicks = 8;
            enemy.actor.hitLeft = -15; enemy.actor.hitRight = 15;
            enemy.actor.hitTop = -70; enemy.actor.hitBottom = -10;
            enemy.actor.body.box = {x - 15, cameraY + 130, 30, 70};
        } else {
            const auto& profile = littleRoleProfile(type);
            const int width = profile.halfWidth * 2;
            enemy.kind = type;
            enemy.maxHp = profile.hp;
            // littlerole1 keeps allrole's default thisItemNum=1; leftItem makes a
            // single 0.4/0.1 drop roll, not the bigrole ten-drop sequence.
            enemy.itemNum = 1;
            enemy.actor.pAtt = profile.pAtt;
            enemy.actor.pDef = profile.pDef;
            enemy.actor.mAtt = profile.mAtt;
            enemy.actor.mDef = profile.mDef;
            enemy.actor.hitLeft = -profile.halfWidth;
            enemy.actor.hitRight = profile.halfWidth;
            // littlerole1 overrides the default hurt top for l6 and l15.
            if (type == 6) { enemy.actor.hitTop = -100; }
            else if (type == 15) { enemy.actor.hitTop = -80; }
            enemy.actor.body.box = {x - width / 2, cameraY + 130, width, 70};
        }
        enemy.actor.body.hp = enemy.maxHp; enemy.arenaLocked = waves_.locked();
        enemies_.push_back(enemy);
    }
    for (auto& entry : enemies_) {
        if (isBigRoleType(entry.kind)) { tickBoss(entry); continue; }
        if (entry.special != 0) { tickSpecialEnemy(entry); continue; }
        auto& enemy = entry.actor;
        const auto& profile = littleRoleProfile(entry.kind);
        if (!advanceBlock(enemy)) { continue; }
        if (enemy.hitTicks > 0) {
            // 鍙屼汉:鑻?P2 鏄洿杩戠洰鏍囦笖瀛樻椿,鍛戒腑鍏堟墦 P2;鍚﹀垯鎵?P1(鍘熼€昏緫)銆?
            if (enemyTargetsSecondHero(entry)) {
                Rect hurt2 = hero2_.body.box; hurt2.h -= 10;
                if (hero2_.body.hp > 0 && hero2_.body.invulnerableTicks == 0 && sourceOverlap(enemy.frozenHit, hurt2)) {
                    random_ ^= random_ << 13; random_ ^= random_ >> 17; random_ ^= random_ << 5;
                    const double uniform = double(random_ >> 8) / 16777216.0;
                    const int power = profile.magic ? profile.mAtt : profile.pAtt;
                    const int defense2 = profile.magic ? hero2_.mDef : hero2_.pDef;
                    const int damage = std::max(1, int((power - defense2) * (uniform + 10.0) / 10.0));
                    hero2_.body.hp = std::max(0, hero2_.body.hp - damage);
                    hero2_.body.invulnerableTicks = 20; hero2_.blockTicks = 3; enemy.blockTicks = 3;
                    setAction(hero2_, SourceAction::Hurt, 5, true);
                    addHitLight(enemy.frozenHit, hurt2, 1, hero2_.body.facing, damage, SourceWordStyle::W2);
                    emit(SourceEventType::Hit);
                }
            } else {
                Rect hurt = hero_.body.box; hurt.h -= 10;
                if (hero_.body.hp > 0 && hero_.body.invulnerableTicks == 0 && sourceOverlap(enemy.frozenHit, hurt)) {
                    random_ ^= random_ << 13; random_ ^= random_ >> 17; random_ ^= random_ << 5;
                    const double uniform = double(random_ >> 8) / 16777216.0;
                    // littlerole1 dealPic attack: thisType "p" uses thisPAtt against
                    // pDef, "m" uses thisMAtt against mDef; hitMultiple is 1.
                    const int power = profile.magic ? profile.mAtt : profile.pAtt;
                    const int defense = profile.magic ? hero_.mDef : hero_.pDef;
                    const int damage = std::max(1, int((power - defense) * (uniform + 10.0) / 10.0));
                    hero_.body.hp = std::max(0, hero_.body.hp - damage);
                    hero_.body.invulnerableTicks = 20; hero_.blockTicks = 3; enemy.blockTicks = 3;
                    setAction(hero_, SourceAction::Hurt, 5, true);
                    addHitLight(enemy.frozenHit, hurt, 1, hero_.body.facing, damage, SourceWordStyle::W2);
                    emit(SourceEventType::Hit);
                }
            }
            // littlerole1 hits teamArr in order; the pet is a second target.
            damagePetFromEnemy(entry);
            --enemy.hitTicks;
        }
        if (enemy.body.invulnerableTicks > 0) { --enemy.body.invulnerableTicks; }
        if (enemy.body.hp <= 0) {
            if (enemy.action != SourceAction::Dead) {
                setAction(enemy, SourceAction::Dead, 25, true);
                dropItem(entry);
                // leftExp 把经验交给 curTar(最后一个命中者);双人时不共享。
                grantKillExperience(entry, profile.exp);
            }
        } else if (enemy.lockTicks <= 0) {
            // 鍙屼汉:鏀诲嚮/杩借釜鏈€杩戠殑涓昏(P2 瀛樻椿鏃跺彲鑳芥瘮 P1 鏇磋繎)銆?
            int tx = feetX(hero_), ty = feetY(hero_);
            if (enemyTargetsSecondHero(entry)) { tx = feetX(hero2_); ty = feetY(hero2_); }
            const int dx = tx - feetX(enemy), dy = ty - feetY(enemy);
            // searchCurTar keeps an existing curTar; otherwise only l3 has a
            // non-zero 100x40 search box. l1/l2 never acquire either hero.
            if (!entry.acquired && profile.searchX > 0 && profile.searchY > 0 &&
                std::abs(dx) < profile.searchX && std::abs(dy) < profile.searchY) {
                entry.acquired = true;
            }
            if (entry.acquired && (std::abs(dx) > 600 || std::abs(dy) > 400)) { entry.acquired = false; }
            if (entry.acquired) {
                enemy.body.facing = dx < 0 ? -1 : 1;
                // searchCurTar keeps the target; attack() is called when within
                // defAttAreaX + the target's beHitRight and defAttAreaY.
                const int range = profile.attackX + 15;
                if (std::abs(dx) > range || std::abs(dy) > profile.attackY) {
                    // l4/l5/l15 use allrole.moveToTar with jumpSpeed -30.
                    // Keep the established l1..3 behavior unchanged.
                    if (entry.kind == 4 || entry.kind == 5 || entry.kind == 15) {
                        enemyMoveToTarget(enemy, tx, ty, profile.speed, -30);
                    } else {
                        enemy.body.vx = (dx < 0 ? -1 : 1) * profile.speed;
                    }
                } else {
                    enemy.body.vx = 0;
                    setAction(enemy, SourceAction::Attack1, profile.hitPhase + 5);
                }
            } else if (feetX(enemy) - cameraX_ <= 0 || feetX(enemy) - cameraX_ >= 960) {
                // freeMove: walk back in when the loader leaves the stage.
                enemy.body.facing = feetX(enemy) - cameraX_ <= 0 ? 1 : -1;
                enemy.body.vx = enemy.body.facing * profile.speed;
            } else if (--entry.freeTimer <= 0) {
                random_ ^= random_ << 13; random_ ^= random_ >> 17; random_ ^= random_ << 5;
                if (random_ & 1) { enemy.body.vx = enemy.body.facing * profile.speed; }
                else { enemy.body.vx = 0; enemy.body.facing *= -1; }
                entry.freeTimer = 50;
            }
        }
        move(enemy); animate(enemy, false);
        advanceSpecialLight(enemy.specialLight);
        if (enemy.action == SourceAction::Attack1 && enemy.displayPhase == profile.hitPhase) {
            // setHitObj uses defHitArea; beHitTop is -70 and the source typo
            // "beHitBotton" leaves the bottom undefined (0), so the box is 70
            // pixels tall, not 60.
            const int reach = profile.hitArea;
            enemy.frozenHit = {feetX(enemy) + (enemy.body.facing < 0 ? -reach : 0),
                               feetY(enemy) + enemy.hitTop, reach, -enemy.hitTop};
            enemy.hitTicks = 2;
        }
    }
    enemies_.erase(std::remove_if(enemies_.begin(), enemies_.end(), [](const SourceEnemy& e) {
        // bigroleN.dealPic "dead" calls delThis on its own picture: b1/b2 at
        // tick 15, b8/b9 at tick 12.
        if (isBigRoleType(e.kind)) {
            const BossProfile& profile = bossProfileFor(bigRoleFromType(e.kind));
            return e.actor.body.hp <= 0 && e.actor.action == SourceAction::Dead &&
                   e.actor.displayPhase >= profile.deadRemovePhase;
        }
        // littlerole1 dealPic "dead" calls delThis at phase 15. specialrole1/2
        // remove themselves at 14/14/12 (their own death picture lists).
        if (e.special != 0) {
            const int removePhase = e.special == 3 ? 12 : 14;
            return e.actor.body.hp <= 0 && e.actor.action == SourceAction::Dead &&
                   e.actor.displayPhase >= removePhase;
        }
        return e.actor.body.hp <= 0 && e.actor.action == SourceAction::Dead && e.actor.displayPhase >= 15;
    }), enemies_.end());
    for (auto& item : items_) {
        if (item.collected) { item.vy = -10; item.site = TerrainSite::Fly; ++item.fadeTicks; }
        else if (item.site == TerrainSite::OnFloor) { item.vx = 0; item.vy = 0; }
        else { item.vy = std::min(item.vy + 3, 30); }
        const auto point = level_.move({item.x, item.y, item.site}, item.x + item.vx, item.y + item.vy);
        item.x = point.x; item.y = point.y; item.site = point.site;
    }
    // mainrole checks every nearby item each tick; pressing down is not needed.
    collectNearby();
    items_.erase(std::remove_if(items_.begin(), items_.end(), [](const SourceItem& item) { return item.collected && item.fadeTicks >= 8; }), items_.end());
    locked = 0; for (const auto& enemy : enemies_) { if (enemy.arenaLocked) { ++locked; } }
    waves_.updateLock(locked);
    if (level_.id() != 0 && waves_.allTriggered() && waves_.pending() == 0 && locked == 0 && !cleared_) {
        cleared_ = true;
        emit(SourceEventType::Clear);
    }
    if (cleared_ && winFrames_ < 80) { ++winFrames_; }
}

namespace {
int petIndexOfForm(int id) {
    const auto& forms = petForms();
    for (std::size_t i = 0; i < forms.size(); ++i) {
        if (forms[i].id == id) { return int(i); }
    }
    return 0;
}
}

void SourceScene::applyPetStats(bool heal) {
    if (!pet_.active) { return; }
    // petrole*_x.initMyPro.
    const PetSheetStats stats = petBattleStats(pet_.record.id, pet_.record.level);
    pet_.maxHp = stats.hp;
    pet_.maxMp = stats.mp;
    pet_.pAtt = stats.pAtt;
    pet_.pDef = stats.pDef;
    pet_.mAtt = stats.mAtt;
    pet_.mDef = stats.mDef;
    pet_.formIndex = petIndexOfForm(pet_.record.id);
    if (heal) {
        pet_.hp = pet_.maxHp;
        pet_.mp = pet_.maxMp;
    } else {
        pet_.hp = std::clamp(pet_.hp, 0, pet_.maxHp);
        pet_.mp = std::clamp(pet_.mp, 0, pet_.maxMp);
    }
}

void SourceScene::syncPetRecord() {
    if (activePet_ >= 0 && activePet_ < int(pets_.size())) {
        pets_[std::size_t(activePet_)] = pet_.record;
    }
}

void SourceScene::spawnBattlePet() {
    pet_ = {};
    if (!campaign_ || activePet_ < 0 || activePet_ >= int(pets_.size())) { return; }
    // fightMain.creatMainActor: a fresh pet spawns at the hero's loader point
    // (the feet origin) with full HP/MP for this scene.
    pet_.active = true;
    pet_.record = pets_[std::size_t(activePet_)];
    pet_.x = feetX(hero_);
    pet_.y = feetY(hero_);
    pet_.facing = hero_.body.facing;
    pet_.grounded = true;
    applyPetStats(true);
}

const SourceActor* SourceScene::petTargetActor() const {
    if (pet_.targetEnemy == 0) { return nullptr; }
    for (const auto& enemy : enemies_) {
        if (enemy.id == pet_.targetEnemy && enemy.actor.body.hp > 0) { return &enemy.actor; }
    }
    return nullptr;
}

bool SourceScene::petAttack1() {
    if (pet_.lockTicks > 0) { return false; }
    const PetBattleForm& form = petBattleForm(pet_.record.id);
    // petrole*_x.attack: stop on the floor, then setCtrl("attack1","stop",N).
    if (pet_.grounded) { pet_.vx = 0; }
    pet_.action = PetAction::Attack1;
    pet_.phase = 0;
    pet_.lockTicks = form.attack1Lock;
    return true;
}

bool SourceScene::petAttack2() {
    const PetBattleForm& form = petBattleForm(pet_.record.id);
    // petrole2_x/3_x.attack2: lockTimer and thisCurMp gate.
    if (pet_.lockTicks > 0 || pet_.mp < form.attack2Cost) { return false; }
    // petrole2_3 only starts its ground slam from curSite "onfloor".
    if (pet_.record.id == 10203 && !pet_.grounded) { return false; }
    if (petFamily(pet_.record.id) == 3) {
        // petrole3_x.findHelpTar: teamArr is hero, then pet. Only start the
        // heal when somebody is missing at least thisMAtt.
        pet_.healTarget = 0;
        if (std::abs(feetX(hero_) - pet_.x) < 300 && std::abs(feetY(hero_) - pet_.y) < 300 &&
            growth_.maxHp() - hero_.body.hp >= pet_.mAtt && hero_.body.hp > 0) {
            pet_.healTarget = -1;
        } else if (pet_.maxHp - pet_.hp >= pet_.mAtt) {
            pet_.healTarget = -2;
        }
        if (!pet_.healTarget) { return false; }
    }
    if (form.costAtStart) {
        // petrole1_x/2_x changState(-N,"mp") in attack2().
        pet_.mp -= form.attack2Cost;
    }
    pet_.action = PetAction::Attack2;
    pet_.phase = 0;
    pet_.lockTicks = form.attack2Lock;
    pet_.vx = 0;
    // The third forms guard the long attack: beHitObject.noHitTimer = 30 in
    // petrole1_3/petrole2_3.attack2.
    if (pet_.record.id == 10103 || pet_.record.id == 10203) {
        pet_.invulnerableTicks = std::max(pet_.invulnerableTicks, 30);
    }
    return true;
}

void SourceScene::petAi() {
    const int family = petFamily(pet_.record.id);
    const int heroX = feetX(hero_), heroY = feetY(hero_);
    // petrole.dealCommond: a pet farther than 600/300 snaps back to its master
    // and falls onto the master's floor.
    if (std::abs(pet_.x - heroX) > 600 || std::abs(pet_.y - heroY) > 300) {
        pet_.x = heroX;
        pet_.y = heroY;
        pet_.vx = 0;
        pet_.vy = 0;
        pet_.grounded = false;
        pet_.targetEnemy = 0;
        pet_.action = PetAction::Jump;
        pet_.phase = 0;
        return;
    }
    if (pet_.lockTicks > 0) { return; }
    const SourceActor* target = petTargetActor();
    if (!target) { pet_.targetEnemy = 0; }

    const auto moveToward = [&](int targetX, int targetY) {
        const int dx = targetX - pet_.x;
        pet_.facing = dx < 0 ? -1 : 1;
        pet_.vx = dx < 0 ? -5 : 5;
        // allrole.moveToTar jumps when the target's feet are above the pet.
        if (pet_.grounded && std::abs(dx) <= 5 && targetY < pet_.y - 40) {
            pet_.vy = -35;
            pet_.grounded = false;
        }
    };

    if (!target) {
        // petrole3_x heals before following the master.
        if (family == 3 && petAttack2()) { return; }
        const int dx = heroX - pet_.x;
        const int dy = heroY - pet_.y;
        pet_.facing = dx < 0 ? -1 : 1;
        if (std::abs(dx) > 80 || std::abs(dy) >= 120) { moveToward(heroX, heroY); }
        else { pet_.vx = 0; }
        return;
    }

    const int dx = feetX(*target) - pet_.x;
    const int dy = feetY(*target) - pet_.y;
    pet_.facing = dx >= 0 ? 1 : -1;
    if (family == 1) {
        // petrole1_1: 250/30 follow range, 100 px standing shot, 20% AoE.
        if (std::abs(dx) > 250 || std::abs(dy) > 30) {
            moveToward(feetX(*target), feetY(*target));
        } else if (std::abs(dx) > 100) {
            petAttack1();
        } else if (randomUnit() < 0.2 && pet_.y - feetY(*target) > -40) {
            if (!petAttack2()) { petAttack1(); }
        } else {
            petAttack1();
        }
    } else if (family == 2) {
        // petrole2_1: 120/30 follow range, 20% leap attack.
        if (std::abs(dx) > 120 || std::abs(dy) > 30) {
            moveToward(feetX(*target), feetY(*target));
        } else if (randomUnit() < 0.2 && pet_.y - feetY(*target) > -40) {
            if (!petAttack2()) { petAttack1(); }
        } else {
            petAttack1();
        }
    } else {
        // petrole3_1: heal while far, shoot the water bolt when close.
        if (std::abs(dx) > 250 || std::abs(dy) > 30) {
            petAttack2();
            if (pet_.lockTicks <= 0) { moveToward(feetX(*target), feetY(*target)); }
        } else {
            petAttack1();
        }
    }
}

void SourceScene::spawnPetProjectile(int skill, int dx, int dy) {
    // lineskill.initThisByName + allskill.dealFrame.
    SourceProjectile projectile = lineProjectileShape(skill);
    projectile.owner = 1;
    projectile.x = pet_.x + dx;
    projectile.y = pet_.y + dy;
    projectile.facing = pet_.facing;
    projectile.vx *= pet_.facing;
    projectile.power = pet_.mAtt;
    projectiles_.push_back(projectile);
}

void SourceScene::petDealHit() {
    if (!pet_.active || pet_.hitTicks <= 0) { return; }
    bool any = false;
    for (auto& enemy : enemies_) {
        const Rect hurt = hurtRect(enemy.actor);
        if (enemy.actor.body.hp <= 0 || enemy.actor.body.invulnerableTicks != 0 ||
            !sourceOverlap(pet_.frozenHit, hurt)) { continue; }
        random_ ^= random_ << 13; random_ ^= random_ >> 17; random_ ^= random_ << 5;
        const double uniform = double(random_ >> 8) / 16777216.0;
        // allrole.beHit: (hitPower - defense) * hitMultiple * (random + 10)/10.
        const int defense = pet_.hitMagic ? enemy.actor.mDef : enemy.actor.pDef;
        const int damage = std::max(1, int((pet_.hitPower - defense) * (pet_.damageNumerator / 10.0) *
                                           (uniform + 10.0) / 10.0));
        enemy.actor.body.hp = std::max(0, enemy.actor.body.hp - damage);
        enemy.actor.body.invulnerableTicks = enemy.actor.protectTicks;
        enemy.actor.blockTicks = 3;
        setAction(enemy.actor, SourceAction::Hurt, enemy.actor.hurtActionTicks, true);
        if (pet_.knockbackY < 0) { enemy.actor.body.vy = pet_.knockbackY; enemy.actor.body.grounded = false; }
        enemy.actor.body.vx = feetX(enemy.actor) >= pet_.hitCenter ? pet_.knockbackX : -pet_.knockbackX;
        enemy.actor.stopKnockbackOnFloor = true;
        // petrole.setHitObj omits the light argument (lh1).
        addHitLight(pet_.frozenHit, hurt, 1, enemy.actor.body.facing, damage, SourceWordStyle::W1);
        // 宠物是 P1 一方的攻击:命中即把击杀归属记到 P1(allrole.changTar 走
        // mainrole 的宠物转发,击杀经验最终由 P1 获得)。
        enemy.killer = 1;
        any = true;
    }
    if (any) {
        pet_.mp = std::min(pet_.maxMp, pet_.mp + 1);
        ++hits_;
        emit(SourceEventType::Hit);
    }
    --pet_.hitTicks;
}

void SourceScene::petAnimate() {
    const PetBattleForm& form = petBattleForm(pet_.record.id);
    if (pet_.hp <= 0) {
        // allrole.dead starts the death movie only on the floor; an airborne
        // pet keeps falling and begins "dead" after it lands.
        if (pet_.action != PetAction::Dead && pet_.grounded) {
            pet_.action = PetAction::Dead;
            pet_.phase = 0;
            pet_.vx = 0;
            pet_.hitTicks = 0;
        }
        if (pet_.action == PetAction::Dead) {
            pet_.spriteFrame = petFrameAt(form.dead, pet_.phase);
            if (pet_.phase >= form.deadRemovePhase) {
                // petrole.delThis -> myMaster.myPet = null; no respawn this fight.
                pet_.active = false;
                pet_.over = true;
                pet_.targetEnemy = 0;
                return;
            }
            ++pet_.phase;
        }
        return;
    }
    if (pet_.lockTicks <= 0) {
        const PetAction next = !pet_.grounded ? PetAction::Jump : pet_.vx ? PetAction::Walk : PetAction::Wait;
        if (pet_.action != next) {
            pet_.action = next;
            pet_.phase = 0;
        }
    }
    const int phase = pet_.phase;
    pet_.spriteFrame = petFrameAt(pet_.action == PetAction::Attack1 ? form.attack1 :
                                  pet_.action == PetAction::Attack2 ? form.attack2 :
                                  pet_.action == PetAction::Hurt ? form.hurt :
                                  pet_.action == PetAction::Dead ? form.dead :
                                  pet_.action == PetAction::Jump ? form.jump :
                                  pet_.action == PetAction::Walk ? form.walk : form.wait, phase);
    if (pet_.action == PetAction::Attack1 || pet_.action == PetAction::Attack2) {
        for (int i = 0; i < form.hitCount; ++i) {
            const PetHitSpec& hit = form.hits[i];
            if (hit.phase != phase) { continue; }
            int left = hit.left, right = hit.right;
            if (pet_.facing < 0) {
                const int mirroredLeft = -right, mirroredRight = -left;
                left = mirroredLeft;
                right = mirroredRight;
            }
            pet_.hitTicks = hit.timer;
            pet_.frozenHit = {pet_.x + left, pet_.y + hit.top, right - left, hit.bottom - hit.top};
            pet_.hitPower = hit.magic ? pet_.mAtt : pet_.pAtt;
            pet_.hitMagic = hit.magic;
            pet_.damageNumerator = hit.multipleTenths;
            pet_.knockbackX = hit.knockX;
            pet_.knockbackY = hit.knockY;
            pet_.hitCenter = pet_.x;
        }
        for (int i = 0; i < form.projectileCount; ++i) {
            const PetProjectileSpec& spec = form.projectiles[i];
            if (spec.phase == phase) { spawnPetProjectile(spec.skill, spec.dx, spec.dy); }
        }
        // petrole2_2 attack2: nowSpeedX = 15 * scaleX and a per-frame hit box
        // while playTimer is 6..20.
        if (form.dashSpeed > 0 && phase >= form.dashFrom && phase <= form.dashTo) {
            pet_.vx = form.dashSpeed * pet_.facing;
            pet_.hitTicks = 1;
            const int left = pet_.facing > 0 ? 0 : -150;
            pet_.frozenHit = {pet_.x + left, pet_.y - 80, 150, 70};
            pet_.hitPower = pet_.pAtt;
            pet_.hitMagic = false;
            pet_.damageNumerator = 10;
            pet_.knockbackX = 10;
            pet_.knockbackY = -10;
            pet_.hitCenter = pet_.x;
        } else if (form.dashSpeed > 0) {
            // petrole2_2 dealPic attack2: nowSpeedX = 0 outside 6..20.
            pet_.vx = 0;
        }
        if (form.healPhase > 0 && phase == form.healPhase) {
            // petrole3_x DealPic attack2 phase 30: changState(-N,"mp"), then
            // this.helpTar.changState(thisMAtt,"hp") and addSpecialLight("addHp").
            pet_.mp = std::max(0, pet_.mp - form.attack2Cost);
            if (pet_.healTarget == -1) {
                hero_.body.hp = std::min(growth_.maxHp(), hero_.body.hp + pet_.mAtt);
                setSpecialLight(hero_.specialLight, SourceLightKind::AddHp);
            } else if (pet_.healTarget == -2) {
                pet_.hp = std::min(pet_.maxHp, pet_.hp + pet_.mAtt);
                setSpecialLight(pet_.specialLight, SourceLightKind::AddHp);
            }
            pet_.healTarget = 0;
            emit(SourceEventType::LevelUp); // petrole3_x adds the "lvup" sound
        }
        if (pet_.action == PetAction::Attack2 && petAttack2SpecialSound(pet_.record.id, phase)) {
            emit(SourceEventType::PetSkill);
        }
    }
    if (pet_.action == PetAction::Wait || pet_.action == PetAction::Walk) { ++pet_.phase; }
    else if (pet_.lockTicks > 0) { ++pet_.phase; }
    if (pet_.lockTicks > 0) { --pet_.lockTicks; }
    advanceSpecialLight(pet_.specialLight);
}

void SourceScene::tickPet() {
    if (!pet_.active) { return; }
    // allrole.runMe: dealHit, dealCommond, dealMove, dealAction.
    petDealHit();
    if (pet_.invulnerableTicks > 0) { --pet_.invulnerableTicks; }
    if (pet_.hp > 0 && pet_.lockTicks <= 0) { petAi(); }
    if (pet_.grounded) { pet_.vy = 0; } else { pet_.vy = std::min(pet_.vy + 3, 30); }
    if (pet_.hp <= 0) { pet_.vx = 0; }
    const auto point = level_.move({pet_.x, pet_.y, pet_.grounded ? TerrainSite::OnFloor : TerrainSite::Fly},
                                   pet_.x + pet_.vx, pet_.y + pet_.vy);
    pet_.x = point.x;
    pet_.y = point.y;
    pet_.grounded = point.site != TerrainSite::Fly;
    petAnimate();
}

void SourceScene::damagePetFromEnemy(const SourceEnemy& enemy) {
    if (!pet_.active || pet_.hp <= 0 || pet_.invulnerableTicks != 0) { return; }
    Rect hurt{pet_.x - 15, pet_.y - 70, 30, 70};
    hurt.h -= 10;
    if (!sourceOverlap(enemy.actor.frozenHit, hurt)) { return; }
    const auto& profile = littleRoleProfile(enemy.kind);
    random_ ^= random_ << 13; random_ ^= random_ >> 17; random_ ^= random_ << 5;
    const double uniform = double(random_ >> 8) / 16777216.0;
    const int power = profile.magic ? profile.mAtt : profile.pAtt;
    const int defense = profile.magic ? pet_.mDef : pet_.pDef;
    const int damage = std::max(1, int((power - defense) * (uniform + 10.0) / 10.0));
    pet_.hp = std::max(0, pet_.hp - damage);
    // petrole sets protectTime=20 and hitBlockTime=5.
    pet_.invulnerableTicks = 20;
    pet_.action = PetAction::Hurt;
    pet_.phase = 0;
    pet_.lockTicks = 5;
    pet_.targetEnemy = enemy.id;
    pet_.vx = 0;
    addHitLight(enemy.actor.frozenHit, hurt, 1, pet_.facing, damage, SourceWordStyle::W2);
    emit(SourceEventType::Hit);
}

bool SourceScene::spawnSpecialPet(int family) {
    if (!campaign_ || family < 1 || family > 3) { return false; }
    const SpecialRoleProfile& profile = specialRoleProfile(family);
    SourceEnemy enemy;
    enemy.special = family;
    enemy.kind = 1; // littlerole stats are unused while special is set
    enemy.maxHp = profile.hp;
    enemy.itemNum = 0;
    enemy.id = ++enemySerial_;
    enemy.actor.pAtt = profile.pAtt;
    enemy.actor.pDef = profile.pDef;
    enemy.actor.mAtt = profile.mAtt;
    enemy.actor.mDef = profile.mDef;
    enemy.actor.hitBlockTime = 8;
    enemy.actor.hurtActionTicks = 8;
    const int x = feetX(hero_) + 160;
    // Land from slightly above rather than starting flush on a floor edge.
    enemy.actor.body.box = {x - 20, feetY(hero_) - 110, 40, 70};
    enemy.actor.body.hp = enemy.maxHp;
    enemy.actor.body.facing = -1;
    enemy.arenaLocked = waves_.locked();
    enemies_.push_back(enemy);
    return true;
}

bool SourceScene::damageEnemy(int id, int amount) {
    for (auto& enemy : enemies_) {
        if (enemy.id != id || enemy.actor.body.hp <= 0) { continue; }
        enemy.actor.body.hp = std::max(0, enemy.actor.body.hp - amount);
        enemy.actor.body.invulnerableTicks = 0;
        return true;
    }
    return false;
}

bool SourceScene::spawnBoss() {
    if (!campaign_) { return false; }
    // The level's bossName (b1/b2/b8/b9) decides the preview boss; attack boxes
    // live in the enemy's own picture space around its feet origin.
    const int boss = levelBossIndex(level_.id());
    if (boss == 0) { return false; }
    const BossProfile& profile = bossProfileFor(boss);
    SourceEnemy enemy;
    enemy.kind = bigRoleType(boss);
    enemy.maxHp = profile.hp;
    enemy.itemNum = profile.itemNum;
    enemy.id = ++enemySerial_;
    enemy.actor.pAtt = profile.pAtt;
    enemy.actor.pDef = profile.pDef;
    enemy.actor.mAtt = profile.mAtt;
    enemy.actor.mDef = profile.mDef;
    enemy.actor.hitBlockTime = 8;
    enemy.actor.hurtActionTicks = 8;
    enemy.actor.hitLeft = profile.hurtLeft; enemy.actor.hitRight = profile.hurtRight;
    enemy.actor.hitTop = profile.hurtTop; enemy.actor.hitBottom = profile.hurtBottom;
    // The preview keeps the boss at a readable distance; item drops must not
    // spawn inside the idle hero's 30 px pickup radius during captures. Spawn
    // 40 px above the hero's floor so the actor lands like a wave spawn instead
    // of starting flush on the floor edge in the "fly" site.
    const int x = feetX(hero_) + 400;
    const int width = profile.hurtRight - profile.hurtLeft;
    enemy.actor.body.box = {x - width / 2, feetY(hero_) - 110, width, 70};
    enemy.actor.body.hp = enemy.maxHp;
    enemy.actor.body.facing = -1;
    enemy.arenaLocked = waves_.locked();
    enemies_.push_back(enemy);
    return true;
}

bool SourceScene::bossTargetPosition(const SourceEnemy& entry, int& x, int& y) const {
    if (entry.tarKind == 0) {
        if (hero_.body.hp <= 0) { return false; }
        x = feetX(hero_); y = feetY(hero_); return true;
    }
    if (entry.tarKind == 1) {
        if (!pet_.active || pet_.hp <= 0) { return false; }
        x = pet_.x; y = pet_.y; return true;
    }
    return false;
}

void SourceScene::bossFreeMove(SourceEnemy& entry) {
    SourceActor& enemy = entry.actor;
    if (enemy.lockTicks > 0) { return; }
    // allrole.freeMove uses the role's position in the 960 px stage and thisSpeed.
    const BossProfile& profile = bossProfileFor(bigRoleFromType(entry.kind));
    const int screenX = feetX(enemy) - cameraX_;
    if (screenX <= 0) {
        enemy.body.facing = 1; enemy.body.vx = profile.speed; return;
    }
    if (screenX >= 960) {
        enemy.body.facing = -1; enemy.body.vx = -profile.speed; return;
    }
    if (--entry.freeTimer == 0) {
        if (randomUnit() < 0.5) {
            enemy.body.vx = profile.speed * enemy.body.facing;
        } else {
            enemy.body.vx = 0;
            enemy.body.facing *= -1;
        }
        entry.freeTimer = 50;
    }
}

int jumpTopFor(int jumpSpeed) {
    // allrole.getJumpTop includes only strictly negative steps: -20 sums
    // -17..-2 (-57), never the final +1 that would underestimate the jump.
    int speed = jumpSpeed, top = 0;
    while (speed + 3 < 0) { speed += 3; top += speed; }
    return top;
}

void SourceScene::bossAttack(SourceEnemy& entry) {
    // bigroleN.attack: attack1 with the boss-specific lock (b1 30, b2/b8 20,
    // b9 10), stopping horizontal speed on the floor.
    if (entry.actor.lockTicks > 0) { return; }
    const BossProfile& profile = bossProfileFor(bigRoleFromType(entry.kind));
    if (entry.actor.body.grounded) { entry.actor.body.vx = 0; }
    setAction(entry.actor, SourceAction::Attack1, profile.attack1Lock);
}

void SourceScene::bossAttack2(SourceEnemy& entry) {
    const int boss = bigRoleFromType(entry.kind);
    const BossProfile& profile = bossProfileFor(boss);
    if (entry.actor.lockTicks > 0) { return; }
    if (boss == 8) {
        // bigrole8.attack2 only starts when findHelpTar returns an ally; it has
        // no onfloor requirement and only zeroes the speed when the lock starts.
        entry.helpEnemy = bossHelpTarget(entry);
        if (entry.helpEnemy == 0) { return; }
        if (setAction(entry.actor, SourceAction::Attack2, profile.attack2Lock)) { entry.actor.body.vx = 0; }
        return;
    }
    // Only bigrole1/2 require onfloor; bigrole9.attack2 can start in the air.
    if (boss != 9 && !entry.actor.body.grounded) { return; }
    entry.actor.body.vx = 0;
    setAction(entry.actor, SourceAction::Attack2, profile.attack2Lock);
}

void SourceScene::bossMoveToTarget(SourceEnemy& entry, int targetX, int targetY) {
    const BossProfile& profile = bossProfileFor(bigRoleFromType(entry.kind));
    enemyMoveToTarget(entry.actor, targetX, targetY, profile.speed, profile.jumpSpeed);
}

void SourceScene::enemyMoveToTarget(SourceActor& enemy, int targetX, int targetY, int speed, int jumpSpeed) {
    if (enemy.lockTicks > 0) { return; }
    const int jumpTop = jumpTopFor(jumpSpeed);
    const auto jump = [&] {
        // allrole.jump/downJump permit one jump until landing. Avoid repeatedly
        // resetting vertical speed while hitStick stays set in flight.
        if (enemy.body.grounded || enemy.climbing) {
            enemy.body.vy = jumpSpeed;
            enemy.body.grounded = false;
            enemy.climbing = false;
        }
    };
    if (enemy.hitStick && jumpSpeed != 0) {
        if (randomUnit() > 0.5 && jumpTop < 40) { jump(); }
        else { enemy.body.grounded = false; enemy.climbing = false; }
    }
    const int dx = targetX - feetX(enemy), dy = targetY - feetY(enemy);
    if (std::abs(dx) <= speed) {
        // allrole.moveToTar uses curTar's beHitBottom (-10), not the enemy's.
        if (dy > jumpTop && dy - 10 < -40 && jumpTop < 40) { jump(); }
        else if (dy > 10 && jumpSpeed != 0) { enemy.body.grounded = false; enemy.climbing = false; }
        enemy.body.vx = 0;
    } else {
        enemy.body.facing = dx > 0 ? 1 : -1;
        enemy.body.vx = speed * enemy.body.facing;
    }
}

int SourceScene::bossHelpTarget(const SourceEnemy& entry) const {
    // bigrole8.findHelpTar scans enemyArr in insertion order and returns the
    // first role inside 300x300 missing at least thisMAtt * 2 hp. The source has
    // no "not myself" and no "not dead" test, so a boss can heal itself and a
    // still-listed corpse qualifies; keep that behaviour.
    const int reach = entry.actor.mAtt * 2;
    for (const auto& other : enemies_) {
        if (std::abs(feetX(other.actor) - feetX(entry.actor)) >= 300 ||
            std::abs(feetY(other.actor) - feetY(entry.actor)) >= 300) { continue; }
        if (other.maxHp - other.actor.body.hp >= reach) { return other.id; }
    }
    return 0;
}

bool SourceScene::healEnemy(int id, int amount) {
    for (auto& enemy : enemies_) {
        if (enemy.id != id) { continue; }
        enemy.actor.body.hp = std::min(enemy.maxHp, enemy.actor.body.hp + amount);
        // allrole.addSpecialLight("addHp") on the healed role.
        setSpecialLight(enemy.actor.specialLight, SourceLightKind::AddHp);
        return true;
    }
    return false;
}

void SourceScene::bossCommand(SourceEnemy& entry) {
    SourceActor& enemy = entry.actor;
    const int boss = bigRoleFromType(entry.kind);
    const BossProfile& profile = bossProfileFor(boss);
    const int ex = feetX(enemy), ey = feetY(enemy);
    // allrole.searchCurTar: an existing curTar is kept; otherwise teamArr is
    // scanned in order (hero, then the working pet) inside the search box.
    if (entry.tarKind < 0) {
        if (std::abs(feetX(hero_) - ex) < profile.searchX && std::abs(feetY(hero_) - ey) < profile.searchY &&
            hero_.body.hp > 0) {
            entry.tarKind = 0;
        } else if (pet_.active && pet_.hp > 0 &&
                   std::abs(pet_.x - ex) < profile.searchX && std::abs(pet_.y - ey) < profile.searchY) {
            entry.tarKind = 1;
        }
    }
    int tx = 0, ty = 0;
    if (!bossTargetPosition(entry, tx, ty)) {
        // dealCommond nulls a dead curTar and returns for that frame. b8 heals
        // before it free-moves even when no player target exists.
        if (entry.tarKind >= 0) { entry.tarKind = -1; return; }
        if (boss == 8) { bossAttack2(entry); }
        bossFreeMove(entry);
        return;
    }
    const int dx = tx - ex, dy = ty - ey;
    // dealScale happens before the distance tests, even when the target then
    // escapes the search box.
    enemy.body.facing = dx <= 0 ? -1 : 1;
    const int adx = std::abs(dx), ady = std::abs(dy);
    if (adx > profile.escapeX || ady > profile.escapeY) { entry.tarKind = -1; return; }
    if (boss == 8) {
        // bigrole8.dealCommond: heal+move when out of melee reach, else attack1.
        if (adx > 150 || ady > 30) { bossAttack2(entry); bossMoveToTarget(entry, tx, ty); }
        else { bossAttack(entry); }
        return;
    }
    if (boss == 9) {
        // bigrole9.dealCommond: dash at 100..250 px, 20% dash in melee reach.
        if (adx > 250 || ady > 30) { bossMoveToTarget(entry, tx, ty); return; }
        if (adx > 100) { bossAttack2(entry); return; }
        if (randomUnit() < 0.2 && ey - ty > -40) { bossAttack2(entry); }
        else { bossAttack(entry); }
        return;
    }
    if (boss == 2) {
        // bigrole2.dealCommond: 400 -> 40 -> 300 -> 120 thresholds, a 10%
        // attack2 roll at the three close-range decision points.
        if (adx >= 400) { bossMoveToTarget(entry, tx, ty); return; }
        if (ady > 40) { if (randomUnit() < 0.1) { bossAttack2(entry); } else { bossMoveToTarget(entry, tx, ty); } return; }
        if (adx <= 300) {
            if (adx > 120) {
                if (randomUnit() < 0.1) { bossAttack2(entry); } else { bossMoveToTarget(entry, tx, ty); }
            } else if (randomUnit() < 0.1) {
                bossAttack2(entry);
            } else {
                bossAttack(entry);
            }
            return;
        }
        bossMoveToTarget(entry, tx, ty);
        return;
    }
    // bigrole1.dealCommond.
    if (adx >= 400) { bossMoveToTarget(entry, tx, ty); return; }
    if (!(adx >= 200 && dy >= 0 && dy <= 100)) {
        if (adx < 200 && dy > 100) {
            bossAttack(entry);
        } else if (adx < 200 && dy >= 0 && dy < 100) {
            if (randomUnit() < 0.1) { bossAttack2(entry); } else { bossAttack(entry); }
        } else {
            bossMoveToTarget(entry, tx, ty);
        }
    } else if (randomUnit() < 0.1) {
        bossAttack2(entry);
    } else {
        bossMoveToTarget(entry, tx, ty);
    }
}

void SourceScene::bossDrop(SourceEnemy& entry) {
    // bigroleN.leftItem runs on every "dead" picture. With thisItemNum 10 it
    // makes nine rolls from thisItemArr and then one SItem drop with three
    // random properties. Unlike littlerole1 it can drop materials.
    if (entry.itemNum <= 0) { return; }
    const BossProfile& profile = bossProfileFor(bigRoleFromType(entry.kind));
    SourceItem item;
    if (entry.itemNum > 1) {
        if (profile.dropCount <= 0) { --entry.itemNum; return; }
        const int index = int(randomUnit() * profile.dropCount);
        item.kind = SourceItemKind(profile.dropKinds[index]);
        item.id = profile.dropIds[index];
    } else {
        if (profile.specialDropCount <= 0) { --entry.itemNum; return; }
        item.kind = SourceItemKind::Equipment;
        item.id = profile.specialDropIds[int(randomUnit() * profile.specialDropCount)];
        item.equip.id = item.id;
        rollEquipmentProperties(item.equip, 3, [this] { return nextRandom(); });
    }
    --entry.itemNum;
    item.x = feetX(entry.actor); item.y = feetY(entry.actor);
    const int speed = int(randomUnit() * 10);
    item.vy = -int(randomUnit() * 10 + 25);
    item.vx = randomUnit() < 0.5 ? speed : -speed;
    items_.push_back(item);
}

void SourceScene::bossFrames(SourceEnemy& entry) {
    SourceActor& enemy = entry.actor;
    const int boss = bigRoleFromType(entry.kind);
    const BossProfile& profile = bossProfileFor(boss);
    const int phase = enemy.displayPhase;
    switch (boss) {
        case 2:
            // bigrole2.dealPic: wait uses pictures 5-8, walk 1-4 (the blocks are
            // swapped compared with b1), attack1 18-22 at 0/2/5/7/9, attack2
            // 23-28 with %8 sub-frames until 25, behit 9/10, dead 11-17.
            switch (enemy.action) {
                case SourceAction::Wait:
                    enemy.spriteFrame = 4 + std::min(3, (phase % 16) / 4); break;
                case SourceAction::Walk:
                case SourceAction::Run:
                    enemy.spriteFrame = std::min(3, (phase % 16) / 4); break;
                case SourceAction::Jump:
                    enemy.spriteFrame = 2; break;
                case SourceAction::Attack1:
                    enemy.spriteFrame = phase < 2 ? 17 : phase < 5 ? 18 : phase < 7 ? 19 : phase < 9 ? 20 : 21;
                    if (phase == 5) {
                        armEnemyHit(entry, profile.attack1HitTimer, profile.attack1Left, profile.attack1Right,
                                    profile.attack1Top, profile.attack1Bottom,
                                    profile.attack1Magic ? enemy.mAtt : enemy.pAtt,
                                    profile.attack1Multiple, profile.attack1Magic != 0);
                    }
                    break;
                case SourceAction::Attack2: {
                    // attack2 spawns "s2mc" on every sub-frame where tick%8==6
                    // below 25, so one cast fires three aimed projectiles.
                    const int sub = phase % 8;
                    if (phase == 0) { enemy.spriteFrame = 22; }
                    else if (phase >= 25) { enemy.spriteFrame = 27; }
                    else if (sub == 2) { enemy.spriteFrame = 23; }
                    else if (sub == 4) { enemy.spriteFrame = 24; }
                    else if (sub == 6) { enemy.spriteFrame = 25; }
                    else if (sub == 0) { enemy.spriteFrame = 26; }
                    // AS leaves the previous picture displayed on odd ticks.
                    if (phase < 25 && sub == 6) { spawnBossTarline(entry); }
                    break;
                }
                case SourceAction::Hurt:
                    enemy.spriteFrame = phase < 4 ? 8 : 9; break;
                case SourceAction::Dead:
                    enemy.spriteFrame = 10 + std::min(6, phase / 2);
                    bossDrop(entry);
                    if (phase == 0) {
                        // leftExp:经验只给击杀者(见 grantKillExperience)。

                        grantKillExperience(entry, profile.expGranted);
                    }
                    break;
                default: enemy.spriteFrame = 0; break;
            }
            break;
        case 8:
            // bigrole8.dealPic: wait 1-4, walk 5-8 (%8), jump 7, attack1/2
            // 17-23 at 0..12, behit plays 10 then 9 (reversed), dead 11-15.
            switch (enemy.action) {
                case SourceAction::Wait:
                    enemy.spriteFrame = std::min(3, (phase % 16) / 4); break;
                case SourceAction::Walk:
                case SourceAction::Run:
                    enemy.spriteFrame = 4 + std::min(3, (phase % 8) / 2); break;
                case SourceAction::Jump:
                    enemy.spriteFrame = 6; break;
                case SourceAction::Attack1:
                    enemy.spriteFrame = 16 + std::min(6, phase / 2);
                    if (phase == profile.attack1HitPhase) {
                        armEnemyHit(entry, profile.attack1HitTimer, profile.attack1Left, profile.attack1Right,
                                    profile.attack1Top, profile.attack1Bottom,
                                    profile.attack1Magic ? enemy.mAtt : enemy.pAtt,
                                    profile.attack1Multiple, profile.attack1Magic != 0);
                    }
                    break;
                case SourceAction::Attack2:
                    enemy.spriteFrame = 16 + std::min(6, phase / 2);
                    if (phase == 10) {
                        // bigrole8.attack2 tick 10: addSound("lvup"), then
                        // helpTar.addSpecialLight("addHp") + changState(mAtt*2).
                        healEnemy(entry.helpEnemy, enemy.mAtt * 2);
                        emit(SourceEventType::LevelUp);
                    }
                    break;
                case SourceAction::Hurt:
                    enemy.spriteFrame = phase < 4 ? 9 : 8; break;
                case SourceAction::Dead:
                    enemy.spriteFrame = 10 + std::min(4, phase / 2);
                    bossDrop(entry);
                    break;
                default: enemy.spriteFrame = 0; break;
            }
            // b8's loaded SWF has only 18 pictures. Flash gotoAndStop clamps
            // requests 19..23 to its last frame; gameplay hit/heal timing above
            // still runs at phase 10 even though that artwork holds frame 18.
            enemy.spriteFrame = std::min(enemy.spriteFrame, 17);
            break;
        case 9:
            // bigrole9.dealPic: wait 1-4 (%16), walk 5-8 (%16), jump 5,
            // attack1 16/17 at 0/8, attack2 17-30 every two ticks, dead 11-15.
            switch (enemy.action) {
                case SourceAction::Wait:
                    enemy.spriteFrame = std::min(3, (phase % 16) / 4); break;
                case SourceAction::Walk:
                case SourceAction::Run:
                    enemy.spriteFrame = 4 + std::min(3, (phase % 16) / 4); break;
                case SourceAction::Jump:
                    enemy.spriteFrame = 4; break;
                case SourceAction::Attack1:
                    enemy.spriteFrame = phase < 8 ? 15 : 16;
                    if (phase == profile.attack1HitPhase) {
                        armEnemyHit(entry, profile.attack1HitTimer, profile.attack1Left, profile.attack1Right,
                                    profile.attack1Top, profile.attack1Bottom,
                                    profile.attack1Magic ? enemy.mAtt : enemy.pAtt,
                                    profile.attack1Multiple, profile.attack1Magic != 0);
                    }
                    break;
                case SourceAction::Attack2:
                    enemy.spriteFrame = 16 + std::min(13, phase / 2);
                    if (phase >= 10 && phase <= 30) {
                        // Dash window: 15 px per tick while the +-50 hit box is
                        // re-armed every tick with a 250% multiple.
                        enemy.body.vx = 15 * enemy.body.facing;
                        armEnemyHit(entry, 1, -50, 50, -100, -10, enemy.pAtt, 25, false);
                    } else {
                        enemy.body.vx = 0;
                    }
                    if (phase == 10) { enemy.body.invulnerableTicks = 20; }
                    break;
                case SourceAction::Hurt:
                    enemy.spriteFrame = phase < 4 ? 9 : 8; break;
                case SourceAction::Dead:
                    enemy.spriteFrame = 10 + std::min(4, phase / 2);
                    bossDrop(entry);
                    break;
                default: enemy.spriteFrame = 0; break;
            }
            break;
        default:
            // bigrole1.dealPic: wait pictures 1-3 (%12), walk 4-8 (%20), jump
            // 8, attack1 9-13 at 0/4/8/12/16, attack2 14-21 at 0/3/../21,
            // behit 22/23, dead 24-31 at even ticks.
            switch (enemy.action) {
                case SourceAction::Wait:
                    enemy.spriteFrame = (phase % 12) < 4 ? 0 : (phase % 12) < 8 ? 1 : 2; break;
                case SourceAction::Walk:
                case SourceAction::Run:
                    enemy.spriteFrame = 3 + std::min(4, (phase % 20) / 4); break;
                case SourceAction::Jump:
                    enemy.spriteFrame = 7; break;
                case SourceAction::Attack1:
                    enemy.spriteFrame = phase < 4 ? 8 : phase < 8 ? 9 : phase < 12 ? 10 : phase < 16 ? 11 : 12;
                    if (phase == profile.attack1HitPhase) {
                        armEnemyHit(entry, profile.attack1HitTimer, profile.attack1Left, profile.attack1Right,
                                    profile.attack1Top, profile.attack1Bottom,
                                    profile.attack1Magic ? enemy.mAtt : enemy.pAtt,
                                    profile.attack1Multiple, profile.attack1Magic != 0);
                    }
                    break;
                case SourceAction::Attack2:
                    enemy.spriteFrame = phase < 3 ? 13 : phase < 6 ? 14 : phase < 9 ? 15 :
                                        phase < 12 ? 16 : phase < 15 ? 17 : phase < 18 ? 18 :
                                        phase < 21 ? 19 : 20;
                    if (phase == 12) {
                        // setHitObj(5,0,200,-160,0,thisPAtt,2,30,-20,...) plus the
                        // skillDealer "s1mc" line projectile at loader.y - 50.
                        armEnemyHit(entry, 5, 0, 200, -160, 0, enemy.pAtt, 20, false);
                        spawnEnemyProjectile(5, feetX(enemy), feetY(enemy) - 50,
                                             enemy.body.facing, entry.id, enemy.mAtt);
                        emit(SourceEventType::PetSkill); // bigrole1 picture 18
                    }
                    break;
                case SourceAction::Hurt:
                    enemy.spriteFrame = phase < 4 ? 21 : 22; break;
                case SourceAction::Dead:
                    enemy.spriteFrame = 23 + std::min(7, phase / 2);
                    bossDrop(entry);
                    if (phase == 0) {
                        // leftExp:经验只给击杀者(见 grantKillExperience)。

                        grantKillExperience(entry, profile.expGranted);
                    }
                    break;
                default: enemy.spriteFrame = 0; break;
            }
            break;
    }
}

void SourceScene::spawnBossTarline(SourceEnemy& entry) {
    // bigrole2.attack2 addSkill("s2mc","tarline",x,y-50,this): tarlineskill
    // aims once at (tar.x, tar.y-40) and then travels straight at 20 px/tick.
    int tx = 0, ty = 0;
    if (!bossTargetPosition(entry, tx, ty)) { return; }
    const BossProfile& profile = bossProfileFor(bigRoleFromType(entry.kind));
    SourceProjectile projectile = lineProjectileShape(6);
    projectile.kind = 2;
    projectile.owner = 2;
    projectile.sourceEnemy = entry.id;
    projectile.x = feetX(entry.actor);
    projectile.y = feetY(entry.actor) - 50;
    projectile.power = profile.pAtt;
    projectile.facing = entry.actor.body.facing;
    const int dx = tx - projectile.x, dy = (ty - 40) - projectile.y;
    // tarlineskill.dealRotation floors degrees using its literal 3.14, then
    // converts that integer back to radians for integer curSpdX/curSpdY.
    const double angle = dx == 0 ? (dy < 0 ? -90.0 : 90.0) :
        (dx >= 0 ? 0.0 : 180.0) + std::atan(double(dy) / dx) * 180.0 / 3.14;
    projectile.rotation = int(std::floor(angle));
    if (projectile.rotation < 0) { projectile.rotation += 360; }
    projectile.vx = int(std::cos(projectile.rotation * 3.14 / 180.0) * 20.0);
    projectile.vy = int(std::sin(projectile.rotation * 3.14 / 180.0) * 20.0);
    projectiles_.push_back(projectile);
}

void SourceScene::tickBoss(SourceEnemy& entry) {
    SourceActor& enemy = entry.actor;
    if (!advanceBlock(enemy)) { return; }
    if (enemy.hitTicks > 0) {
        // allrole.dealHit tests the frozen hit box against both team members.
        damageHeroFromSpecial(entry);
        damagePetFromSpecial(entry);
        --enemy.hitTicks;
    }
    if (enemy.body.invulnerableTicks > 0) { --enemy.body.invulnerableTicks; }
    if (enemy.body.hp <= 0) {
        // allrole.dead waits for onfloor/climb and respects the current lock.
        // Airborne bosses keep falling before their death pictures/drop rolls.
        enemy.body.invulnerableTicks = 1000;
        if (enemy.body.grounded || enemy.climbing) {
            setAction(enemy, SourceAction::Dead, 25);
        }
    } else if (enemy.lockTicks <= 0) {
        bossCommand(entry);
    }
    move(enemy);
    animate(enemy, false);
    bossFrames(entry);
    advanceSpecialLight(enemy.specialLight);
}

void SourceScene::grantSpecialPet(int family) {
    // specialroleN.leftPet: {id, lev:1, exp:0, pk:N}. mainrole.checkNewPet
    // ignores a family that is already owned and only shows the "npt" tip when
    // the pet is actually added; it also creates the pet when none is working.
    if (family < 1 || family > 3) { return; }
    const int formId = 10101 + (family - 1) * 100;
    if (addPet(Pet{formId, 1, 0})) { emit(SourceEventType::NewPet); }
}

void SourceScene::armEnemyHit(SourceEnemy& entry, int timer, int left, int right, int top, int bottom,
                              int power, int multipleTenths, bool magic) {
    SourceActor& enemy = entry.actor;
    if (enemy.body.facing < 0) {
        // setHitObj is called twice in the source with the left/right branches.
        const int mirroredLeft = -right, mirroredRight = -left;
        left = mirroredLeft;
        right = mirroredRight;
    }
    enemy.frozenHit = {feetX(enemy) + left, feetY(enemy) + top, right - left, bottom - top};
    enemy.hitTicks = timer;
    entry.storedPower = power;
    entry.storedMultipleTenths = multipleTenths;
    entry.storedMagic = magic;
}

void SourceScene::spawnEnemyProjectile(int skill, int x, int y, int facing, int sourceEnemy, int power) {
    SourceProjectile projectile = lineProjectileShape(skill);
    projectile.owner = 2;
    projectile.sourceEnemy = sourceEnemy;
    projectile.x = x;
    projectile.y = y;
    projectile.facing = facing;
    projectile.vx *= facing;
    projectile.power = power;
    projectiles_.push_back(projectile);
}

int SourceScene::specialHelpTarget(const SourceEnemy& entry) const {
    // specialrole3.findHelpTar: a living enemy within 300 px that is missing at
    // least thisMAtt * 2 hp.
    const int reach = entry.actor.mAtt * 2;
    for (const auto& other : enemies_) {
        if (other.id == entry.id || other.actor.body.hp <= 0) { continue; }
        if (std::abs(feetX(other.actor) - feetX(entry.actor)) >= 300 ||
            std::abs(feetY(other.actor) - feetY(entry.actor)) >= 300) { continue; }
        if (other.maxHp - other.actor.body.hp >= reach) { return other.id; }
    }
    return 0;
}

void SourceScene::specialRoleAttack1(SourceEnemy& entry) {
    SourceActor& enemy = entry.actor;
    if (enemy.lockTicks > 0) { return; }
    const SpecialRoleProfile& profile = specialRoleProfile(entry.special);
    if (enemy.body.grounded) { enemy.body.vx = 0; }
    setAction(enemy, SourceAction::Attack1, profile.attack1Lock);
}

void SourceScene::specialRoleAttack2(SourceEnemy& entry) {
    SourceActor& enemy = entry.actor;
    if (enemy.lockTicks > 0) { return; }
    const SpecialRoleProfile& profile = specialRoleProfile(entry.special);
    if (entry.special == 3) {
        // specialrole3.attack2 only starts when findHelpTar returns an ally.
        entry.helpEnemy = specialHelpTarget(entry);
        if (entry.helpEnemy == 0) { return; }
    }
    if (setAction(enemy, SourceAction::Attack2, profile.attack2Lock)) { enemy.body.vx = 0; }
    if (entry.special == 1 && enemy.body.grounded) { enemy.body.vx = 0; }
}

void SourceScene::specialRoleCommand(SourceEnemy& entry, int dx, int dy) {
    SourceActor& enemy = entry.actor;
    const SpecialRoleProfile& profile = specialRoleProfile(entry.special);
    const int adx = std::abs(dx), ady = std::abs(dy);
    if (adx > 250 || ady > 30) {
        // specialrole3 calls attack2() before it follows a distant target.
        if (entry.special == 3) { specialRoleAttack2(entry); }
        if (enemy.lockTicks <= 0) {
            enemy.body.vx = (dx < 0 ? -1 : 1) * profile.speed;
        }
        return;
    }
    if (entry.special == 3) {
        specialRoleAttack1(entry);
        return;
    }
    if (adx > 100) {
        if (entry.special == 2) { specialRoleAttack2(entry); } else { specialRoleAttack1(entry); }
        return;
    }
    // thisLoader.y - curTar.y > -40, i.e. the enemy is not well above the hero.
    if (randomUnit() < 0.2 && dy < 40) {
        specialRoleAttack2(entry);
    } else {
        specialRoleAttack1(entry);
    }
}

void SourceScene::specialRoleFrames(SourceEnemy& entry) {
    SourceActor& enemy = entry.actor;
    if (enemy.action != SourceAction::Attack1 && enemy.action != SourceAction::Attack2) { return; }
    const int phase = enemy.displayPhase;
    const int facing = enemy.body.facing;
    if (enemy.action == SourceAction::Attack1) {
        if (entry.special == 1) {
            // attack1 lock 15, p1mc at picture 5.
            if (phase == 5) { spawnEnemyProjectile(1, feetX(enemy), feetY(enemy) - 20, facing, entry.id, enemy.mAtt); }
        } else if (entry.special == 2) {
            // attack1 lock 10, melee hit at picture 4.
            if (phase == 4) { armEnemyHit(entry, 10, 0, 150, -80, -10, enemy.pAtt, 10, false); }
        } else {
            // attack1 lock 20, p4mc at pictures 6 and 10.
            if (phase == 6 || phase == 10) { spawnEnemyProjectile(4, feetX(enemy), feetY(enemy) - 20, facing, entry.id, enemy.mAtt); }
        }
        return;
    }
    if (entry.special == 1) {
        // attack2 lock 30: magic burst at picture 10.
        if (phase == 10) {
            armEnemyHit(entry, 10, 0, 250, -100, -20, enemy.mAtt, 25, true);
            emit(SourceEventType::PetSkill);
        }
    } else if (entry.special == 2) {
        // attack2 lock 30: dash 15 px/tick through pictures 6..20, close hit at
        // 4 and the follow-through hit at 21.
        if (phase >= 6 && phase <= 20) {
            enemy.body.vx = 15 * facing;
            armEnemyHit(entry, 1, 0, 150, -80, -10, enemy.pAtt, 25, false);
        } else {
            enemy.body.vx = 0;
            if (phase == 4) { armEnemyHit(entry, 2, -30, 30, -70, 10, enemy.pAtt, 25, false); }
            if (phase == 21) { armEnemyHit(entry, 5, 120, 160, -80, -10, enemy.pAtt, 25, false); }
        }
    } else {
        // attack2 lock 40: heal the recorded help target at picture 10.
        if (phase == 10) {
            for (auto& other : enemies_) {
                if (other.id != entry.helpEnemy) { continue; }
                other.actor.body.hp = std::min(other.maxHp, other.actor.body.hp + enemy.mAtt);
                // specialrole3: this.helpTar.addSpecialLight("addHp").
                setSpecialLight(other.actor.specialLight, SourceLightKind::AddHp);
                break;
            }
            entry.helpEnemy = 0;
            emit(SourceEventType::LevelUp); // specialrole3 adds the "lvup" sound
        }
    }
}

void SourceScene::damageHeroFromSpecial(const SourceEnemy& enemy) {
    if (hero_.body.hp <= 0 || hero_.body.invulnerableTicks != 0) { return; }
    const Rect hurt = hurtRect(hero_);
    if (!sourceOverlap(enemy.actor.frozenHit, hurt)) { return; }
    random_ ^= random_ << 13; random_ ^= random_ >> 17; random_ ^= random_ << 5;
    const double uniform = double(random_ >> 8) / 16777216.0;
    const int defense = enemy.storedMagic ? hero_.mDef : hero_.pDef;
    const int damage = std::max(1, int((enemy.storedPower - defense) * (enemy.storedMultipleTenths / 10.0) *
                                       (uniform + 10.0) / 10.0));
    hero_.body.hp = std::max(0, hero_.body.hp - damage);
    hero_.body.invulnerableTicks = 20;
    hero_.blockTicks = 3;
    setAction(hero_, SourceAction::Hurt, 5, true);
    addHitLight(enemy.actor.frozenHit, hurt, 1, hero_.body.facing, damage, SourceWordStyle::W2);
    ++hits_;
    emit(SourceEventType::Hit);
}

void SourceScene::damagePetFromSpecial(const SourceEnemy& enemy) {
    if (!pet_.active || pet_.hp <= 0 || pet_.invulnerableTicks != 0) { return; }
    Rect hurt{pet_.x - 15, pet_.y - 70, 30, 70};
    hurt.h -= 10;
    if (!sourceOverlap(enemy.actor.frozenHit, hurt)) { return; }
    random_ ^= random_ << 13; random_ ^= random_ >> 17; random_ ^= random_ << 5;
    const double uniform = double(random_ >> 8) / 16777216.0;
    const int defense = enemy.storedMagic ? pet_.mDef : pet_.pDef;
    const int damage = std::max(1, int((enemy.storedPower - defense) * (enemy.storedMultipleTenths / 10.0) *
                                       (uniform + 10.0) / 10.0));
    pet_.hp = std::max(0, pet_.hp - damage);
    pet_.invulnerableTicks = 20;
    pet_.action = PetAction::Hurt;
    pet_.phase = 0;
    pet_.lockTicks = 5;
    pet_.targetEnemy = enemy.id;
    pet_.vx = 0;
    addHitLight(enemy.actor.frozenHit, hurt, 1, pet_.facing, damage, SourceWordStyle::W2);
    emit(SourceEventType::Hit);
}

bool SourceScene::hitHeroWithProjectile(const SourceProjectile& projectile) {
    const Rect hurt = hurtRect(hero_);
    const Rect hit{projectile.x - projectile.hitWidth / 2, projectile.y + projectile.hitTop,
                   projectile.hitWidth, projectile.hitHeight};
    if (hero_.body.hp <= 0 || hero_.body.invulnerableTicks != 0 || !sourceOverlap(hit, hurt)) { return false; }
    random_ ^= random_ << 13; random_ ^= random_ >> 17; random_ ^= random_ << 5;
    const double uniform = double(random_ >> 8) / 16777216.0;
    const int defense = projectile.magic ? hero_.mDef : hero_.pDef;
    const int damage = std::max(1, int((projectile.power - defense) *
                                       (projectile.multipleTenths / 10.0) * (uniform + 10.0) / 10.0));
    hero_.body.hp = std::max(0, hero_.body.hp - damage);
    hero_.body.invulnerableTicks = 20;
    hero_.blockTicks = 3;
    setAction(hero_, SourceAction::Hurt, 5, true);
    addHitLight(hit, hurt, 1, hero_.body.facing, damage, SourceWordStyle::W2);
    ++hits_;
    emit(SourceEventType::Hit);
    return true;
}

bool SourceScene::hitPetWithProjectile(const SourceProjectile& projectile) {
    if (!pet_.active || pet_.hp <= 0 || pet_.invulnerableTicks != 0) { return false; }
    Rect hurt{pet_.x - 15, pet_.y - 70, 30, 70};
    hurt.h -= 10;
    const Rect hit{projectile.x - projectile.hitWidth / 2, projectile.y + projectile.hitTop,
                   projectile.hitWidth, projectile.hitHeight};
    if (!sourceOverlap(hit, hurt)) { return false; }
    random_ ^= random_ << 13; random_ ^= random_ >> 17; random_ ^= random_ << 5;
    const double uniform = double(random_ >> 8) / 16777216.0;
    const int defense = projectile.magic ? pet_.mDef : pet_.pDef;
    const int damage = std::max(1, int((projectile.power - defense) *
                                       (projectile.multipleTenths / 10.0) * (uniform + 10.0) / 10.0));
    pet_.hp = std::max(0, pet_.hp - damage);
    pet_.invulnerableTicks = 20;
    pet_.action = PetAction::Hurt;
    pet_.phase = 0;
    pet_.lockTicks = 5;
    pet_.targetEnemy = projectile.sourceEnemy;
    pet_.vx = 0;
    addHitLight(hit, hurt, 1, pet_.facing, damage, SourceWordStyle::W2);
    emit(SourceEventType::Hit);
    return true;
}

void SourceScene::tickSpecialEnemy(SourceEnemy& entry) {
    SourceActor& enemy = entry.actor;
    const SpecialRoleProfile& profile = specialRoleProfile(entry.special);
    if (!advanceBlock(enemy)) { return; }
    if (enemy.hitTicks > 0) {
        // allrole.dealHit: the frozen setHitObj box is tested every tick.
        damageHeroFromSpecial(entry);
        damagePetFromSpecial(entry);
        --enemy.hitTicks;
    }
    if (enemy.body.invulnerableTicks > 0) { --enemy.body.invulnerableTicks; }
    if (enemy.body.hp <= 0) {
        if (enemy.action != SourceAction::Dead) {
            setAction(enemy, SourceAction::Dead, 25, true);
            // specialroleN.dealPic "dead" picture 0 calls leftPet() before the
            // death animation; thisExp is 0 and leftItem is never overridden.
            grantSpecialPet(entry.special);
        }
    } else if (enemy.lockTicks <= 0) {
        const int dx = feetX(hero_) - feetX(enemy), dy = feetY(hero_) - feetY(enemy);
        if (!entry.acquired && std::abs(dx) < profile.searchX && std::abs(dy) < profile.searchY) {
            entry.acquired = true;
        }
        if (entry.acquired && (std::abs(dx) > profile.escapeX || std::abs(dy) > profile.escapeY)) {
            entry.acquired = false;
        }
        if (entry.acquired) {
            enemy.body.facing = dx <= 0 ? -1 : 1;
            specialRoleCommand(entry, dx, dy);
        } else {
            if (entry.special == 3) { specialRoleAttack2(entry); }
            // freeMove: walk back in when the loader leaves the stage, else
            // turn or walk at random every 50 ticks.
            const int screenX = feetX(enemy) - cameraX_;
            if (screenX <= 0) {
                enemy.body.facing = 1; enemy.body.vx = enemy.body.facing * profile.speed;
            } else if (screenX >= 960) {
                enemy.body.facing = -1; enemy.body.vx = enemy.body.facing * profile.speed;
            } else if (--entry.freeTimer <= 0) {
                random_ ^= random_ << 13; random_ ^= random_ >> 17; random_ ^= random_ << 5;
                if (random_ & 1) { enemy.body.vx = enemy.body.facing * profile.speed; }
                else { enemy.body.vx = 0; enemy.body.facing *= -1; }
                entry.freeTimer = 50;
            }
        }
    }
    move(enemy);
    animate(enemy, false);
    specialRoleFrames(entry);
    advanceSpecialLight(enemy.specialLight);
}

void SourceScene::givePetExperience(int amount) {
    if (!pet_.active || pet_.over) { return; }
    const int previousLevel = pet_.record.level;
    const bool evolved = petGainExperience(pet_.record, amount);
    const bool leveled = pet_.record.level != previousLevel;
    // petrole.levelUp resets HP/MP and petEvolve spawns the next form at the
    // same position with the same curTar; both play the "lvup" sound.
    applyPetStats(leveled || evolved);
    if (leveled || evolved) {
        // petrole.levelUp / fightMain.petEvolve: addSpecialLight("llvup").
        setSpecialLight(pet_.specialLight, SourceLightKind::Lvup);
        emit(SourceEventType::LevelUp);
    }
    if (evolved) {
        pet_.action = PetAction::Wait;
        pet_.phase = 0;
        pet_.lockTicks = 0;
        pet_.hitTicks = 0;
    }
    syncPetRecord();
}

void SourceScene::markKiller(SourceEnemy& entry, int who, SourceActor* actor) {
    // 反编译 allrole.changTar:命中方成为敌人的 curTar。who 省略时按 actor
    // 指针反查;双人里 P2 是独立主角,单人时不可能成为击杀者。
    if (who == 1 || who == 2) { entry.killer = who; return; }
    if (!actor) { return; }
    if (&entry.actor == actor) { return; }
    if (actor == &hero_) { entry.killer = 1; }
    else if (actor == &hero2_) { entry.killer = twoPlayer_ ? 2 : 1; }
}

void SourceScene::grantKillExperience(SourceEnemy& entry, int exp) {
    // 反编译 fightMain.giveExp(exp, curTar):经验只给 curTar,以及 curTar 的
    // myPet / myMaster。双人时两位主角经验不共享——谁击杀谁得。
    // killer 未标记(被动敌人被脚本杀死)时按老逻辑给 P1,与单人一致。
    // 注:原版 giveExp 还会加 floor(combShow.hitNum/5) 连击加成,本移植版
    // 一直未实现,这里保持一致以免改变已有单人回放金标准。
    if (exp <= 0) { return; }
    const int amount = exp;
    if (entry.killer == 2 && twoPlayer_) {
        addHero2Experience(amount);
    } else {
        giveExperience(amount);
        // P1 的宠物属于 P1 一方,击杀经验与 P1 同步发放。
        givePetExperience(amount);
    }
    entry.killer = 0;
}

bool SourceScene::addPet(const Pet& pet) {
    const PetForm* form = findPetForm(pet.id);
    if (!form || pet.level < 1 || pet.level > kPetMaxLevel || pet.exp < 0) { return false; }
    if (pets_.size() >= std::size_t(kPetBagCapacity)) { return false; }
    // mainrole.checkNewPet compares the object's pk, i.e. the pet family, so a
    // second pet of the same line is never added.
    for (const Pet& existing : pets_) {
        if (petFamily(existing.id) == petFamily(pet.id)) { return false; }
    }
    pets_.push_back(pet);
    if (activePet_ < 0) { activePet_ = int(pets_.size()) - 1; }
    // A pet that starts working joins the running fight immediately.
    if (campaign_ && pets_[std::size_t(activePet_)].id == pet.id) { spawnBattlePet(); }
    return true;
}

bool SourceScene::setActivePet(int index) {
    if (index < -1 || index >= int(pets_.size())) { return false; }
    activePet_ = index;
    // PatKnapsack PAT_WORK/PAT_REST: the village panel changes which companion
    // fights. Campaign scenes spawn or remove the pet without restarting.
    if (campaign_) { spawnBattlePet(); }
    return true;
}

SaveGame SourceScene::saveGame() const {
    SaveGame save;
    save.mage = mage_;
    save.level = growth_.level();
    save.experience = growth_.experience();
    save.hp = hero_.body.hp;
    save.mp = hero_.mp;
    const auto convert = [](const std::vector<Equipment>& source, std::vector<SavedEquipment>& target) {
        target.clear();
        for (const auto& item : source) {
            SavedEquipment saved;
            saved.id = item.id;
            saved.enhance = item.enhance;
            for (EquipStat stat : item.randomProps) { saved.props.push_back(int(stat)); }
            target.push_back(saved);
        }
    };
    convert(equipment_, save.equipped);
    convert(inventory_, save.bag);
    save.materials = materials_;
    save.pets = pets_;
    save.activePet = activePet_;
    return save;
}

bool SourceScene::applySaveGame(const SaveGame& save) {
    if (save.mage != mage_) { return false; }
    const auto convert = [](const std::vector<SavedEquipment>& source, std::vector<Equipment>& target) {
        std::vector<Equipment> items;
        for (const auto& saved : source) {
            if (!equipmentDefinition(saved.id) || saved.enhance < 0 || saved.enhance > 5) { return false; }
            Equipment item;
            item.id = saved.id;
            item.enhance = saved.enhance;
            for (int prop : saved.props) {
                if (prop < 0 || prop > 5) { return false; }
                item.randomProps.push_back(EquipStat(prop));
            }
            items.push_back(item);
        }
        target = std::move(items);
        return true;
    };
    std::vector<Equipment> equipped, bag;
    if (!convert(save.equipped, equipped) || !convert(save.bag, bag) || equipped.empty()) { return false; }
    if (bag.size() > 60 || save.materials.size() > 50) { return false; }
    for (int id : save.materials) { if (id < 2000 || id > 2999) { return false; } }
    if (save.pets.size() > std::size_t(kPetBagCapacity) ||
        save.activePet < -1 || save.activePet >= int(save.pets.size())) { return false; }
    for (const Pet& pet : save.pets) {
        if (!findPetForm(pet.id) || pet.level < 1 || pet.level > kPetMaxLevel || pet.exp < 0) { return false; }
    }
    equipment_ = std::move(equipped);
    inventory_ = std::move(bag);
    materials_ = save.materials;
    pets_ = save.pets;
    activePet_ = save.activePet;
    growth_ = HeroGrowth(mage_);
    growth_.setProgress(save.level, save.experience);
    applyEquipment();
    hero_.body.hp = save.hp > 0 ? std::min(save.hp, growth_.maxHp()) : growth_.maxHp();
    hero_.mp = std::min(save.mp, growth_.maxMp());
    // fightMain.creatMainActor runs after the save has been applied.
    if (campaign_) { spawnBattlePet(); }
    return true;
}

bool SourceScene::atExit() const {
    // fightMain.showDoor/dealOutDoor: the door sits at doorPoint * 40 and the
    // exit needs the player's 40x40 box inside that cell after the win board.
    const LevelDoorCell door = levelDoorCell(level_.id());
    const int x = feetX(hero_), y = feetY(hero_);
    const int exitX = door.x * 40, exitY = door.y * 40;
    return exitReady() && x >= exitX && x <= exitX + 40 && y >= exitY && y <= exitY + 40;
}

// ---------------------------------------------------------------------------
// 纭畾鎬у揩鐓?搂4.2)銆俿nap() 閲嶈浇鎶婃瘡涓彲搴忓垪鍖栫粨鏋勯€愬瓧娈靛啓鍏?璇诲嚭,璋冪敤椤哄簭
// 蹇呴』涓ユ牸瀵圭О;鏂板瀛楁鍔″繀鍚屾椂鏀瑰啓鍏ヤ笌璇诲彇涓や晶,鍚﹀垯鍥炴粴浼氳鍒伴敊浣嶆暟鎹€?
// 瑙嗚涓撶敤鐨?hitWords_ 涓?hitLightPoints_ 涓嶅弬涓庡揩鐓?瀹冧滑鐢ㄧ嫭绔嬮殢鏈烘暟銆佹瘡甯?
// 娓呯┖,涓斾笉褰卞搷鍚庣画 tick 鐨勭‘瀹氭€?銆?
//
// 妯℃澘 Trick:snapStruct<Sink>(sink, value) 瀵?const 鍊?鍐欏叆)涓庨潪 const 鍊?
// (璇诲彇)閮借兘瀹炰緥鍖栤€斺€斿啓鍏ヤ晶 const T& 缁戝畾鍒版寜鍊煎弬鏁?璇诲彇渚?T& 缁戝畾鍒板紩鐢ㄣ€?
namespace {

template <typename Sink, typename T>
void snapStruct(Sink& sink, T&& value) {
    snap(sink, value.body.box.x); snap(sink, value.body.box.y);
    snap(sink, value.body.box.w); snap(sink, value.body.box.h);
    snap(sink, value.body.vx); snap(sink, value.body.vy);
    snap(sink, value.body.hp); snap(sink, value.body.facing);
    snap(sink, value.body.invulnerableTicks);
    snap(sink, value.body.grounded);
    snap(sink, value.body.state);
    snap(sink, value.body.hitThisAttack);
}

template <typename Sink, typename T>
void snapLight(Sink& sink, T&& light) {
    snap(sink, light.kind); snap(sink, light.frame);
    snap(sink, light.x); snap(sink, light.y); snap(sink, light.facing); snap(sink, light.world);
}

template <typename Sink, typename T>
void snapActor(Sink& sink, T&& actor) {
    snapStruct(sink, actor);
    snap(sink, actor.action);
    snap(sink, actor.phase); snap(sink, actor.displayPhase);
    snap(sink, actor.lockTicks); snap(sink, actor.blockTicks);
    snap(sink, actor.hitTicks); snap(sink, actor.comboTicks);
    snap(sink, actor.comboCount); snap(sink, actor.command);
    snap(sink, actor.moveTimer); snap(sink, actor.moveNum); snap(sink, actor.moveDirect);
    snap(sink, actor.mp);
    snap(sink, actor.pAtt); snap(sink, actor.pDef); snap(sink, actor.mAtt); snap(sink, actor.mDef);
    snap(sink, actor.hitPower); snap(sink, actor.hitMagic);
    snap(sink, actor.spriteFrame);
    snap(sink, actor.stopKnockbackOnFloor);
    snap(sink, actor.climbing);
    snap(sink, actor.skill2Falling);
    snap(sink, actor.frozenHit.x); snap(sink, actor.frozenHit.y);
    snap(sink, actor.frozenHit.w); snap(sink, actor.frozenHit.h);
    snap(sink, actor.damageNumerator); snap(sink, actor.knockbackX);
    snap(sink, actor.knockbackY); snap(sink, actor.hitCenter);
    snap(sink, actor.hitLight);
    snap(sink, actor.hitBlockTime); snap(sink, actor.protectTicks); snap(sink, actor.hurtActionTicks);
    snap(sink, actor.hitLeft); snap(sink, actor.hitRight); snap(sink, actor.hitTop); snap(sink, actor.hitBottom);
    snap(sink, actor.hitStick);
    snapLight(sink, actor.specialLight);
}

template <typename Sink, typename T>
void snapEnemy(Sink& sink, T&& entry) {
    snapActor(sink, entry.actor);
    snap(sink, entry.kind); snap(sink, entry.maxHp); snap(sink, entry.freeTimer);
    snap(sink, entry.itemNum); snap(sink, entry.id);
    snap(sink, entry.acquired); snap(sink, entry.arenaLocked);
    snap(sink, entry.special);
    snap(sink, entry.storedPower); snap(sink, entry.storedMultipleTenths); snap(sink, entry.storedMagic);
    snap(sink, entry.helpEnemy);
    snap(sink, entry.tarKind);
    // 击杀归属(反编译 curTar/leftExp):双人时决定经验给谁,必须进快照与哈希,
    // 否则回滚后击杀者可能错位。单人此字段恒为 0/1,不影响单人回放。
    snap(sink, entry.killer);
}

template <typename Sink, typename T>
void snapItem(Sink& sink, T&& item) {
    snap(sink, item.kind); snap(sink, item.id);
    snap(sink, item.x); snap(sink, item.y);
    snap(sink, item.vx); snap(sink, item.vy);
    snap(sink, item.fadeTicks);
    snap(sink, item.equip.id); snap(sink, item.equip.enhance);
    std::uint32_t propCount = std::uint32_t(item.equip.randomProps.size());
    snap(sink, propCount);
    if constexpr (std::is_same_v<Sink, SnapshotReader>) {
        if (propCount > 32u) { return; }
        item.equip.randomProps.resize(propCount);
    }
    for (std::uint32_t i = 0; i < propCount && i < item.equip.randomProps.size(); ++i) {
        snap(sink, item.equip.randomProps[std::size_t(i)]);
    }
    snap(sink, item.site); snap(sink, item.collected);
}

template <typename Sink, typename T>
void snapProjectile(Sink& sink, T&& p) {
    snap(sink, p.x); snap(sink, p.y); snap(sink, p.vx); snap(sink, p.vy);
    snap(sink, p.facing); snap(sink, p.frame); snap(sink, p.ticks);
    snap(sink, p.kind); snap(sink, p.rotation); snap(sink, p.tarTarget);
    snap(sink, p.skill); snap(sink, p.owner); snap(sink, p.sourceEnemy);
    snap(sink, p.power); snap(sink, p.multipleTenths);
    snap(sink, p.hitWidth); snap(sink, p.hitHeight); snap(sink, p.hitTop);
    snap(sink, p.knockX); snap(sink, p.knockY);
    snap(sink, p.magic); snap(sink, p.onceHit);
}

template <typename Sink, typename T>
void snapEquipment(Sink& sink, T&& item) {
    snap(sink, item.id); snap(sink, item.enhance);
    std::uint32_t count = std::uint32_t(item.randomProps.size());
    snap(sink, count);
    if constexpr (std::is_same_v<Sink, SnapshotReader>) {
        if (count > 32u) { return; }
        item.randomProps.resize(count);
    }
    for (std::uint32_t i = 0; i < count && i < item.randomProps.size(); ++i) {
        snap(sink, item.randomProps[std::size_t(i)]);
    }
}

template <typename Sink, typename T>
void snapPetRecord(Sink& sink, T&& pet) {
    snap(sink, pet.id); snap(sink, pet.level); snap(sink, pet.exp);
}

template <typename Sink, typename T>
void snapBattlePet(Sink& sink, T&& pet) {
    snap(sink, pet.active); snap(sink, pet.over);
    snapPetRecord(sink, pet.record);
    snap(sink, pet.formIndex);
    snap(sink, pet.maxHp); snap(sink, pet.maxMp); snap(sink, pet.hp); snap(sink, pet.mp);
    snap(sink, pet.pAtt); snap(sink, pet.pDef); snap(sink, pet.mAtt); snap(sink, pet.mDef);
    snap(sink, pet.x); snap(sink, pet.y); snap(sink, pet.vx); snap(sink, pet.vy);
    snap(sink, pet.facing); snap(sink, pet.grounded);
    snap(sink, pet.action);
    snap(sink, pet.phase); snap(sink, pet.lockTicks); snap(sink, pet.spriteFrame);
    snap(sink, pet.targetEnemy);
    snap(sink, pet.invulnerableTicks); snap(sink, pet.hitTicks);
    snap(sink, pet.frozenHit.x); snap(sink, pet.frozenHit.y);
    snap(sink, pet.frozenHit.w); snap(sink, pet.frozenHit.h);
    snap(sink, pet.hitPower); snap(sink, pet.damageNumerator);
    snap(sink, pet.knockbackX); snap(sink, pet.knockbackY); snap(sink, pet.hitCenter);
    snap(sink, pet.hitMagic);
    snap(sink, pet.healTarget);
    snapLight(sink, pet.specialLight);
}

// 搴忓垪杈呭姪:鍐欏叆渚ф帴鍙?const 瀹瑰櫒,璇诲彇渚ф寜鏁伴噺閲嶅缓銆傚鍣ㄥ昂瀵镐笂闄愰槻姝㈡崯鍧?
// 鏁版嵁瑙﹀彂瓒呭ぇ鍒嗛厤銆?
template <typename Sink, typename T, typename Fn>
void snapSequence(Sink& sink, std::vector<T>& container, Fn element) {
    std::uint32_t count = std::uint32_t(container.size());
    snap(sink, count);
    if constexpr (std::is_same_v<Sink, SnapshotWriter>) {
        for (const T& item : container) { element(sink, item); }
    } else {
        if (count > 100000u) { return; }
        container.resize(count);
        for (T& item : container) { element(sink, item); }
    }
}

} // namespace

// 蹇収榄旀暟/鐗堟湰:鏍煎紡鍙樻洿鏃堕€掑鐗堟湰鍙?鏃у揩鐓т細琚?applySnapshot 鎷掔粷銆?
namespace {
constexpr std::uint32_t kSnapshotMagic = 0x4B534852u; // 'HRSK'
// 版本 2:新增 P2 的装备栏/背包(equipment2_/inventory2_)序列化。
constexpr std::uint32_t kSnapshotVersion = 2;

// 鍐欏叆/璇诲彇鍏辩敤鐨勪竴娈电姸鎬佸簭鍒椼€傛ā鏉夸繚璇佷袱渚у瓧娈甸『搴忓畬鍏ㄤ竴鑷淬€?
template <typename Sink>
void snapSceneCore(Sink& sink,
                   SourceActor& hero, SourceActor& target, SourceActor& hero2,
                   bool& twoPlayer, HeroGrowth& growth, HeroGrowth& growth2, int& reviveTicks,
                   std::uint32_t& ticks, std::uint32_t& random, int& hits,
                   bool& cleared, bool& heroOver, bool& defeated, int& cameraX, int& winFrames,
                   SourceLight& heroLight, std::vector<SourceLight>& lights,
                   int& shakeTimer, int& shakeY, int& shakeHold, int& shakeBaseCameraX,
                   std::uint32_t& shakeStartTick, LevelWaves& waves,
                   std::vector<SourceEnemy>& enemies, int& enemySerial,
                   std::vector<SourceItem>& items, std::vector<SourceProjectile>& projectiles,
                   std::vector<Equipment>& equipment, std::vector<Equipment>& inventory,
                   std::vector<Equipment>& equipment2, std::vector<Equipment>& inventory2,
                   std::vector<int>& materials, std::vector<Pet>& pets, int& activePet,
                   SourcePet& pet, std::vector<int>& foot) {
    snapActor(sink, hero);
    snapActor(sink, target);
    snap(sink, twoPlayer);
    snapActor(sink, hero2);
    // 鎴愰暱:绛夌骇/缁忛獙/瑁呭鍔犳垚閫愰」淇濆瓨,璇诲彇渚х敤 setProgress/setEquipmentBonus 鍥炲～銆?
    int growthLevel = growth.level(), growthExp = growth.experience();
    int growthHp = growth.equipmentHp(), growthMp = growth.equipmentMp();
    snap(sink, growthLevel); snap(sink, growthExp); snap(sink, growthHp); snap(sink, growthMp);
    growth.setProgress(growthLevel, growthExp); growth.setEquipmentBonus(growthHp, growthMp);
    int growth2Level = growth2.level(), growth2Exp = growth2.experience();
    int growth2Hp = growth2.equipmentHp(), growth2Mp = growth2.equipmentMp();
    snap(sink, growth2Level); snap(sink, growth2Exp); snap(sink, growth2Hp); snap(sink, growth2Mp);
    growth2.setProgress(growth2Level, growth2Exp); growth2.setEquipmentBonus(growth2Hp, growth2Mp);
    snap(sink, reviveTicks);

    snap(sink, ticks); snap(sink, random); snap(sink, hits);
    snap(sink, cleared); snap(sink, heroOver); snap(sink, defeated);
    snap(sink, cameraX); snap(sink, winFrames);
    snapLight(sink, heroLight);
    snapSequence(sink, lights, [](auto& s, auto& light) { snapLight(s, light); });
    snap(sink, shakeTimer); snap(sink, shakeY); snap(sink, shakeHold);
    snap(sink, shakeBaseCameraX); snap(sink, shakeStartTick);

    // 娉㈡娓告爣:鍑烘€繘搴︿笌鐗规畩鏁屼汉闃熷垪銆?
    LevelWaves::WaveState waveState = waves.waveState();
    snap(sink, waveState.specialNext); snap(sink, waveState.next); snap(sink, waveState.active);
    snap(sink, waveState.pending); snap(sink, waveState.left); snap(sink, waveState.right);
    snap(sink, waveState.activeCount); snap(sink, waveState.locked);
    for (auto& type : waveState.activeTypes) { snap(sink, type); }
    waves.restoreWaveState(waveState);

    snapSequence(sink, enemies, [](auto& s, auto& entry) { snapEnemy(s, entry); });
    snap(sink, enemySerial);
    snapSequence(sink, items, [](auto& s, auto& item) { snapItem(s, item); });
    snapSequence(sink, projectiles, [](auto& s, auto& p) { snapProjectile(s, p); });
    snapSequence(sink, equipment, [](auto& s, auto& item) { snapEquipment(s, item); });
    snapSequence(sink, inventory, [](auto& s, auto& item) { snapEquipment(s, item); });
    // 双人:P2 的装备栏/背包也进快照,否则回滚/纠偏后 P2 的装备会退回初始值。
    snapSequence(sink, equipment2, [](auto& s, auto& item) { snapEquipment(s, item); });
    snapSequence(sink, inventory2, [](auto& s, auto& item) { snapEquipment(s, item); });

    std::uint32_t materialCount = std::uint32_t(materials.size());
    snap(sink, materialCount);
    if constexpr (std::is_same_v<Sink, SnapshotReader>) {
        if (materialCount > 4096u) { return; }
        materials.resize(materialCount);
    }
    for (std::uint32_t i = 0; i < materialCount && i < materials.size(); ++i) {
        snap(sink, materials[std::size_t(i)]);
    }

    snapSequence(sink, pets, [](auto& s, auto& p) { snapPetRecord(s, p); });
    snap(sink, activePet);
    snapBattlePet(sink, pet);

    // 鍧￠潰 footY:涓庡湴褰㈡牸鏁伴噺鐩稿悓,绉诲姩鏃朵細琚啓鍏ュ苟璺ㄥ抚淇濈暀銆?
    std::uint32_t footCount = std::uint32_t(foot.size());
    snap(sink, footCount);
    if constexpr (std::is_same_v<Sink, SnapshotReader>) {
        if (footCount > 100000u) { return; }
        foot.resize(footCount);
    }
    for (std::uint32_t i = 0; i < footCount && i < foot.size(); ++i) {
        snap(sink, foot[std::size_t(i)]);
    }
}

} // namespace

void SourceScene::captureSnapshot(std::vector<std::uint8_t>& out) const {
    SnapshotWriter writer;
    writer.putU32(kSnapshotMagic);
    writer.putU32(kSnapshotVersion);
    writer.putU64(level_.identity());
    // 鍏ㄩ儴瀛楁鍦?const 瑙嗗浘涓婂啓鍏ャ€俢onst_cast 浠呯敤浜庢妸鍚屼竴涓?snapSceneCore
    // 妯℃澘鍚屾椂鐢ㄤ簬"璇诲彇鎭㈠"(闇€瑕侀潪 const 寮曠敤)杩欎竴渚?鍐欎晶鍙涓嶆敼銆?
    auto& self = const_cast<SourceScene&>(*this);
    std::vector<int> foot = level_.footState();
    snapSceneCore(writer, self.hero_, self.target_, self.hero2_, self.twoPlayer_,
                  self.growth_, self.growth2_, self.reviveTicks_, self.ticks_, self.random_, self.hits_,
                  self.cleared_, self.heroOver_, self.defeated_, self.cameraX_, self.winFrames_,
                  self.heroLight_, self.lights_, self.shakeTimer_, self.shakeY_, self.shakeHold_,
                  self.shakeBaseCameraX_, self.shakeStartTick_, self.waves_, self.enemies_,
                  self.enemySerial_, self.items_, self.projectiles_, self.equipment_, self.inventory_,
                  self.equipment2_, self.inventory2_,
                  self.materials_, self.pets_, self.activePet_, self.pet_, foot);
    out = writer.take();
}

bool SourceScene::applySnapshot(const std::vector<std::uint8_t>& bytes) {
    SnapshotReader reader(bytes);
    if (reader.getU32() != kSnapshotMagic) { return false; }
    if (reader.getU32() != kSnapshotVersion) { return false; }
    if (reader.getU64() != level_.identity()) { return false; }
    std::vector<int> foot = level_.footState();
    bool twoPlayer = twoPlayer_;
    snapSceneCore(reader, hero_, target_, hero2_, twoPlayer, growth_, growth2_,
                  reviveTicks_, ticks_, random_, hits_, cleared_, heroOver_, defeated_, cameraX_,
                  winFrames_, heroLight_, lights_, shakeTimer_, shakeY_, shakeHold_,
                  shakeBaseCameraX_, shakeStartTick_, waves_, enemies_, enemySerial_, items_,
                  projectiles_, equipment_, inventory_, equipment2_, inventory2_,
                  materials_, pets_, activePet_, pet_, foot);
    if (!reader.ok() || !reader.atEnd()) { return false; }
    twoPlayer_ = twoPlayer;
    // 快照里恢复的是装备栏本身;hero2_ 的攻击力/最大 HP 是装备加成的派生值,
    // 必须重算一次,否则回滚后 P2 的数值会停留在旧装备上。
    if (twoPlayer_) { applyEquipment(1); }
    if (!level_.restoreFootState(foot)) { return false; }
    return true;
}

std::uint64_t SourceScene::coopStateHash() const {
    // 先取单人的 stateHash(含关卡身份、P1、敌人、波次、掉落、摄像机等),再折叠
    // P2 与 P2 的成长。字段选取与 stateHash 中的 actor 部分保持一致,便于对照。
    std::uint64_t hash = stateHash();
    const auto add = [&hash](std::uint32_t value) {
        for (int i = 0; i < 4; ++i) { hash = (hash ^ (value & 255)) * 1099511628211ull; value >>= 8; }
    };
    add(static_cast<std::uint32_t>(int(twoPlayer_)));
    const Actor& body = hero2_.body;
    for (int value : {body.box.x, body.box.y, body.box.w, body.box.h, body.vx, body.vy, body.hp,
                      body.facing, body.invulnerableTicks, int(body.grounded), int(body.state),
                      int(hero2_.action), hero2_.phase, hero2_.displayPhase, hero2_.lockTicks,
                      hero2_.blockTicks, hero2_.hitTicks, hero2_.comboTicks, hero2_.comboCount,
                      hero2_.command, hero2_.spriteFrame, hero2_.mp, int(hero2_.stopKnockbackOnFloor),
                      int(hero2_.skill2Falling), hero2_.pAtt, hero2_.pDef, hero2_.mAtt, hero2_.mDef,
                      hero2_.hitPower, int(hero2_.hitMagic), hero2_.moveTimer, hero2_.moveNum,
                      hero2_.moveDirect, hero2_.frozenHit.x, hero2_.frozenHit.y, hero2_.frozenHit.w,
                      hero2_.frozenHit.h, hero2_.damageNumerator, hero2_.knockbackX, hero2_.knockbackY,
                      hero2_.hitCenter, hero2_.protectTicks, hero2_.hitLeft, hero2_.hitRight,
                      hero2_.hitTop, hero2_.hitBottom, int(hero2_.hitStick),
                      int(hero2_.specialLight.kind), hero2_.specialLight.frame,
                      growth2_.level(), growth2_.experience(), reviveTicks_}) {
        add(static_cast<std::uint32_t>(value));
    }
    // P2 的装备/背包也必须计入:它们改变 hero2_ 的攻击力与最大 HP,是后续 tick
    // 的输入;只折叠 actor 快照字段的话,两端背包分歧要等下次伤害结算才暴露。
    const auto addItem = [&add](const Equipment& item) {
        add(static_cast<std::uint32_t>(item.id));
        add(static_cast<std::uint32_t>(item.enhance));
        for (EquipStat stat : item.randomProps) { add(static_cast<std::uint32_t>(int(stat))); }
    };
    add(static_cast<std::uint32_t>(equipment2_.size()));
    for (const auto& item : equipment2_) { addItem(item); }
    add(static_cast<std::uint32_t>(inventory2_.size()));
    for (const auto& item : inventory2_) { addItem(item); }
    // 击杀归属只影响双人经验发放,不进单人 stateHash(否则 7200-tick 金标准
    // 哈希会变),在这里单独折叠,保证联机两端 curTar 分歧也能被哈希发现。
    for (const auto& enemy : enemies_) { add(static_cast<std::uint32_t>(enemy.killer)); }
    return hash;
}

std::uint64_t SourceScene::stateHash() const {
    std::uint64_t hash = level_.identity();
    const auto add = [&hash](std::uint32_t value) {
        for (int i = 0; i < 4; ++i) { hash = (hash ^ (value & 255)) * 1099511628211ull; value >>= 8; }
    };
    add(ticks_); add(random_); add(static_cast<std::uint32_t>(hits_)); add(static_cast<std::uint32_t>(mage_));
    if (level_.id() == 0) { add(static_cast<std::uint32_t>(hero_.climbing)); }
    for (const auto* actor : {&hero_, &target_}) {
        const Actor& body = actor->body;
        for (int value : {body.box.x, body.box.y, body.box.w, body.box.h, body.vx, body.vy, body.hp,
                          body.facing, body.invulnerableTicks, int(body.grounded), int(body.state), int(actor->action),
                          actor->phase, actor->displayPhase, actor->lockTicks, actor->blockTicks, actor->hitTicks,
                          actor->comboTicks, actor->comboCount, actor->command, actor->spriteFrame, actor->mp, int(actor->stopKnockbackOnFloor),
                          int(actor->skill2Falling), actor->pAtt, actor->pDef, actor->mAtt, actor->mDef, actor->hitPower, int(actor->hitMagic),
                          actor->moveTimer, actor->moveNum, actor->moveDirect,
                          actor->frozenHit.x, actor->frozenHit.y, actor->frozenHit.w, actor->frozenHit.h,
                          actor->damageNumerator, actor->knockbackX, actor->knockbackY, actor->hitCenter,
                          actor->protectTicks, actor->hitLeft, actor->hitRight, actor->hitTop,
                          actor->hitBottom, int(actor->hitStick),
                          int(actor->specialLight.kind), actor->specialLight.frame}) {
            add(static_cast<std::uint32_t>(value));
        }
    }
    add(static_cast<std::uint32_t>(int(heroLight_.kind)));
    add(static_cast<std::uint32_t>(heroLight_.frame));
    add(static_cast<std::uint32_t>(lights_.size()));
    for (const auto& light : lights_) {
        for (int value : {int(light.kind), light.frame, light.x, light.y, light.facing, int(light.world)}) {
            add(static_cast<std::uint32_t>(value));
        }
    }
    for (int value : {cameraX_, shakeTimer_, shakeY_, shakeHold_, int(shakeStartTick_), shakeBaseCameraX_}) {
        add(static_cast<std::uint32_t>(value));
    }
    const auto addEquipment = [&add](const Equipment& item) {
        add(static_cast<std::uint32_t>(item.id));
        add(static_cast<std::uint32_t>(item.enhance));
        add(static_cast<std::uint32_t>(item.randomProps.size()));
        for (EquipStat stat : item.randomProps) { add(static_cast<std::uint32_t>(int(stat))); }
    };
    add(static_cast<std::uint32_t>(equipment_.size()));
    for (const auto& item : equipment_) { addEquipment(item); }
    if (campaign_) {
        for (int value : {cameraX_, int(cleared_), winFrames_, waves_.nextIndex(), waves_.activeIndex(), waves_.spawnedInActive(),
                          int(waves_.locked()), waves_.left(), waves_.right(), int(enemies_.size()), growth_.level(), growth_.experience(), int(items_.size()), int(inventory_.size())}) { add(static_cast<std::uint32_t>(value)); }
        for (const auto& item : items_) {
            for (int value : {int(item.kind), item.id, item.equip.id, item.equip.enhance, int(item.equip.randomProps.size()),
                              item.x, item.y, item.vx, item.vy, item.fadeTicks, int(item.site), int(item.collected)}) { add(static_cast<std::uint32_t>(value)); }
            for (EquipStat stat : item.equip.randomProps) { add(static_cast<std::uint32_t>(int(stat))); }
        }
        add(static_cast<std::uint32_t>(inventory_.size()));
        for (const auto& item : inventory_) { addEquipment(item); }
        add(static_cast<std::uint32_t>(materials_.size()));
        for (int id : materials_) { add(static_cast<std::uint32_t>(id)); }
        add(static_cast<std::uint32_t>(projectiles_.size()));
        for (const auto& projectile : projectiles_) {
            for (int value : {projectile.x, projectile.y, projectile.vx, projectile.vy, projectile.facing,
                              projectile.frame, projectile.ticks, projectile.kind, projectile.rotation,
                              projectile.tarTarget, projectile.skill, projectile.owner, projectile.power,
                              projectile.multipleTenths, projectile.hitWidth, projectile.hitHeight,
                              projectile.hitTop, projectile.knockX, projectile.knockY,
                              int(projectile.magic), int(projectile.onceHit), projectile.sourceEnemy}) { add(static_cast<std::uint32_t>(value)); }
        }
        add(static_cast<std::uint32_t>(enemySerial_));
        for (const auto& entry : enemies_) {
            const auto& a = entry.actor;
            for (int value : {entry.kind, entry.maxHp, entry.freeTimer, entry.itemNum, entry.id, int(entry.acquired), int(entry.arenaLocked),
                              entry.special, entry.storedPower, entry.storedMultipleTenths, int(entry.storedMagic), entry.helpEnemy,
                              entry.tarKind,
                              a.body.box.x, a.body.box.y, a.body.box.w, a.body.box.h, a.body.vx, a.body.vy, a.body.hp,
                              a.body.facing, a.body.invulnerableTicks, int(a.body.grounded), int(a.body.state), int(a.action),
                              a.phase, a.displayPhase, a.lockTicks, a.blockTicks, a.hitTicks,
                              a.frozenHit.x, a.frozenHit.y, a.frozenHit.w, a.frozenHit.h, int(a.stopKnockbackOnFloor),
                              a.pAtt, a.pDef, a.mAtt, a.mDef, a.hitPower, int(a.hitMagic), a.hitBlockTime, a.hurtActionTicks,
                              a.protectTicks, a.hitLeft, a.hitRight, a.hitTop, a.hitBottom, int(a.hitStick),
                              int(a.specialLight.kind), a.specialLight.frame}) {
                add(static_cast<std::uint32_t>(value));
            }
        }
        add(static_cast<std::uint32_t>(pets_.size()));
        add(static_cast<std::uint32_t>(activePet_ + 1));
        for (const auto& pet : pets_) {
            for (int value : {pet.id, pet.level, pet.exp}) { add(static_cast<std::uint32_t>(value)); }
        }
        add(static_cast<std::uint32_t>(int(pet_.active)));
        add(static_cast<std::uint32_t>(int(pet_.over)));
        for (int value : {pet_.record.id, pet_.record.level, pet_.record.exp, pet_.formIndex,
                          pet_.maxHp, pet_.maxMp, pet_.hp, pet_.mp, pet_.pAtt, pet_.pDef, pet_.mAtt, pet_.mDef,
                          pet_.x, pet_.y, pet_.vx, pet_.vy, pet_.facing, int(pet_.grounded), int(pet_.action),
                          pet_.phase, pet_.lockTicks, pet_.spriteFrame, pet_.targetEnemy,
                          pet_.invulnerableTicks, pet_.hitTicks, int(pet_.hitMagic), pet_.healTarget,
                          pet_.hitPower, pet_.damageNumerator, pet_.knockbackX, pet_.knockbackY, pet_.hitCenter,
                          pet_.frozenHit.x, pet_.frozenHit.y, pet_.frozenHit.w, pet_.frozenHit.h,
                          int(pet_.specialLight.kind), pet_.specialLight.frame}) {
            add(static_cast<std::uint32_t>(value));
        }
    }
    return hash;
}

} // namespace heroroad
