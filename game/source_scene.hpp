#pragma once

#include "game/battle.hpp"
#include "game/net_types.hpp"
#include "game/equipment.hpp"
#include "game/level.hpp"
#include "game/level1_waves.hpp"
#include "game/growth.hpp"
#include "game/pet_battle.hpp"
#include "game/pets.hpp"
#include "game/save_game.hpp"
#include "game/light_frames.hpp"
#include "game/word_frames.hpp"
#include <array>
#include <utility>
#include <vector>

namespace heroroad {

// actdealer.dealCtrl has no separate run artwork: "run" reuses the walk
// pictures at twice the cadence (mainrole1/2 dealPic "% 8" instead of "% 16").
// Run is appended so the existing values keep their order.
enum class SourceAction { Wait, Walk, Jump, Attack1, Attack2, Attack3, Attack4, RollAttack, JumpAttack, Skill1, Skill2, Hurt, Dead, Run };

// lightdealer.as addLight: a MovieClip that advances one frame per tick and is
// removed at totalFrames. World lights stay where they spawned; the hero's
// attack light is attached to the role clip and follows it.
struct SourceLight {
    SourceLightKind kind = SourceLightKind::None;
    int frame = 0;
    int x = 0, y = 0;  // world lights only, feet-point anchor
    int facing = 1;    // scaleX captured by addLight
    bool world = false;
};

// worddealer.addWord/wordcell: a floating damage number. The platform draws
// each digit at the word point plus wordcell's fixed offsets, drifting by
// dx/dy every fight frame until runTime reaches zero.
struct SourceHitWord {
    int value = 0;
    int x = 0, y = 0;   // hitShowLoader point (overlap centre)
    int dx = 0, dy = 0; // spdX/spdY
    int ticks = 20;     // runTime, decremented by worddealer.runThis
    SourceWordStyle style = SourceWordStyle::W1;
    int digits = 0;
    // Later digits sit at x = index * 20 + 10 with y = random * 4 - 2.
    std::array<int, 10> jitter{};
};

struct SourceActor {
    Actor body;
    SourceAction action = SourceAction::Wait;
    int phase = 0, displayPhase = 0, lockTicks = 0, blockTicks = 0;
    int hitTicks = 0, comboTicks = 0, comboCount = 0, command = 0;
    // mainrole.combMoveObj: direction taps within 10 ticks double run speed
    // (level 2) and turn the next ground attack into the attack3 launcher (level 3).
    int moveTimer = 0, moveNum = 0, moveDirect = 0;
    int mp = 0; // hero only; mainrole.changState("mp")
    // mrEquipDealer.dealPro + mainrole1/mainrole2 initMyPro.
    int pAtt = 0, pDef = 0, mAtt = 0, mDef = 0;
    int hitPower = 20; // thisPAtt/thisMAtt captured by setHitObj
    bool hitMagic = false;
    int spriteFrame = 0;
    bool stopKnockbackOnFloor = false;
    bool climbing = false;
    bool skill2Falling = false; // mainrole1 skill2_2: dive after skill2_1
    Rect frozenHit;
    int damageNumerator = 2, knockbackX = 0, knockbackY = 0, hitCenter = 0;
    // allrole.setHitObj param12 ("lh1".."lh3"); allrole.beHit plays "behit1"
    // only for "lh1" and "behit2" otherwise. Callers that omit it get "lh1".
    int hitLight = 1;
    // allrole.hitBlockTime: how long beHit's "behit" control locks the role.
    // The invulnerability window is protectTime instead; allrole defaults it
    // to 4 and mainrole/petrole override it to 20.
    int hitBlockTime = 4;
    // allrole.protectTime -> beHitObject.noHitTimer after a hit.
    int protectTicks = 4;
    // Length of the preview's Hurt action; specialrole/bigrole use hitBlockTime.
    int hurtActionTicks = 15;
    // allrole.beHitObject: hurt bounds relative to the loader's feet point.
    // littlerole1 mostly keeps the -15..15 / -70..-10 default; bigrole1
    // widens it to +-70 with a -150 top.
    int hitLeft = -15, hitRight = 15, hitTop = -70, hitBottom = -10;
    // allrole.hitStick: dealMove sets it when the map stops a requested move.
    bool hitStick = false;
    // allrole.addSpecialLight: "llvup" on level-up/evolution and "addHp" on a
    // heal. Unlike the attack light it attaches to the loader and replaces any
    // previous special light.
    SourceLight specialLight;
};
struct SourceEnemy {
    SourceActor actor;
    int kind = 1, maxHp = 100, freeTimer = 50;
    // allrole.thisItemNum defaults to 1. littlerole1 l1/l2/l3 do not override
    // it, so each death makes one 0.4 ordinary / 0.1 equipment roll.
    int itemNum = 1;
    int id = 0; // stable tarArray identity; vector erasure must not retarget orbs
    bool acquired = false, arenaLocked = false;
    // fightMain "s1"/"s2"/"s3": specialrole1..3 join a level's specialEn list.
    // They are wild pets that release id 10101/10201/10301 when they die.
    int special = 0;
    // allrole.setHitObj snapshot used by specialrole attacks; littlerole hits
    // are described by their profile instead.
    int storedPower = 0, storedMultipleTenths = 10;
    bool storedMagic = false;
    // specialrole3.helpTar: enemy id healed at attack2 phase 10, 0 when none.
    int helpEnemy = 0;
    // bigrole1.dealCommond keeps curTar across teamArr [hero, pet]: -1 none,
    // 0 the hero, 1 the battle pet. searchCurTar scans the array in that order.
    int tarKind = -1;
    // 击杀归属(反编译 allrole.curTar 语义):敌人死亡时 leftExp 把经验交给
    // 最后一个命中它的角色。0 = 尚无命中者,1 = P1(含 P1 的宠物/弹道),
    // 2 = P2。双人时经验只给击杀者,不共享。单人恒为 0/1,不影响单人哈希。
    int killer = 0;
};
// Gameplay events produced inside tick(); the platform layer only consumes
// them for audio instead of reverse-engineering action phases.
enum class SourceEventType { Hit, Attack1, Attack2, Attack3, Pickup, Clear, Defeat, NewPet,
                              Skill2, Skill3, Skill4, LevelUp, PetSkill, Tip };
struct SourceEvent {
    SourceEventType type = SourceEventType::Hit;
    // Tip only: the 1-based "stN" number from mainrole.checkNewSkill.
    int id = 0;
    // Hit only: the attacker's hitLight (1 = "lh1", 2 = "lh2", 3 = "lh3").
    // allrole.beHit plays "behit1" for 1 and "behit2" otherwise.
    int light = 1;
};

// Values are folded into the state hash, so new kinds are appended instead of
// reordering the existing ones. HealthBig and the MP kinds are used by l4+.
enum class SourceItemKind { HealthSmall, HealthMedium, ExpSmall, ExpMedium, ExpBig, Material, Equipment,
                            HealthBig, MpSmall, MpMedium, MpBig };
struct SourceItem {
    SourceItemKind kind = SourceItemKind::HealthSmall;
    int id = 0, x = 0, y = 0, vx = 0, vy = 0, fadeTicks = 0;
    // itemEquip: dropped equipment already carries its random properties and
    // enhancement level; id mirrors equip.id for material drops.
    Equipment equip;
    TerrainSite site = TerrainSite::Fly;
    bool collected = false;
};
// skills/lineskill.as "line" ms1mc: speed 10 * facing, 20 ticks, +-20 px
// hit box, removed after its first hit. skills/tarskill.as "tar" ms1mc homes
// toward a target at 20 px per tick for 40 ticks with a random initial angle.
struct SourceProjectile {
    int x = 0, y = 0, vx = 0, vy = 0, facing = 1, frame = 0, ticks = 0;
    int kind = 0;     // 0 line, 1 tar
    int rotation = 0; // tar only, Flash degrees clockwise
    // tarskill.dealTar: 0 none, -1 the preview training target, otherwise a
    // SourceEnemy.id picked at random from the master's tarArray.
    int tarTarget = 0;
    // allskill.initThisByName: 0 hero ms1mc, 1..4 pet p1mc..p4mc.
    int skill = 0;
    // allskill.thisMaster: 0 hero, 1 the battle pet, 2 a specialrole enemy.
    int owner = 0;
    // specialrole projectile owner id, used to retarget the pet like changTar.
    int sourceEnemy = 0;
    int power = 0, multipleTenths = 10, hitWidth = 40, hitHeight = 40;
    int hitTop = -20; // p3mc uses -120..0 around its spawn point
    int knockX = 5, knockY = -10;
    bool magic = true, onceHit = true;
};

// petrole*. Battle companion state: petrole runs in the same 24 Hz tick as the
// hero, follows its master, forwards the hero's target and attacks with the
// family AI. The record mirrors pets_[activePet_] so that level/exp/evolution
// survive the next save.
enum class PetAction { Wait, Walk, Jump, Attack1, Attack2, Hurt, Dead };
struct SourcePet {
    bool active = false, over = false;
    Pet record;
    int formIndex = 0;
    int maxHp = 0, maxMp = 0, hp = 0, mp = 0;
    int pAtt = 0, pDef = 0, mAtt = 0, mDef = 0;
    int x = 0, y = 0, vx = 0, vy = 0, facing = 1;
    bool grounded = false;
    PetAction action = PetAction::Wait;
    int phase = 0, lockTicks = 0, spriteFrame = 0;
    // SourceEnemy.id of petrole.curTar, 0 when the pet has no target.
    int targetEnemy = 0;
    int invulnerableTicks = 0, hitTicks = 0;
    Rect frozenHit;
    int hitPower = 0, damageNumerator = 2, knockbackX = 0, knockbackY = 0, hitCenter = 0;
    bool hitMagic = false;
    // petrole3_x.helpTar: -1 the hero, -2 the pet itself, 0 none.
    int healTarget = 0;
    // petrole.addSpecialLight: "llvup" on level-up/evolution and "addHp" when
    // petrole3_x heals its helpTar.
    SourceLight specialLight;
};
// Static-source port of the level-1 warrior and cell0/1/2 movement. The second
// actor is an explicit training target with l1 stats, not the original l1 AI.
class SourceScene {
public:
    explicit SourceScene(const SourceLevel& level, bool campaign = false, bool mage = false);
    void reset();
    void tick(const InputFrame& input);
    // 本地双人:两位玩家的输入同时喂给同一个场景;P1 走单人的完整路径,P2 走
    // 轻量战士路径。用独立函数名避免与 tick(InputFrame) 的 {}-初始化二义。
    void tickCoop(const PlayerInputs& inputs);
    const SourceActor& hero() const { return hero_; }
    const SourceActor& target() const { return target_; }
    // 双人模式的第二主角(仅双人模式有效;单人时 hp 为 0)。P2 为战士模板,
    // 使用独立成长与血量,与 P1 共享敌人/掉落/摄像机。
    const SourceActor& hero2() const { return hero2_; }
    bool coop() const { return twoPlayer_; }
    // 在场景已加载后启用双人模式(创建 hero2_ 并置位)。只能单向开启。
    void setCoop(bool enabled);
    bool campaign() const { return campaign_; }
    const std::vector<SourceEnemy>& enemies() const { return enemies_; }
    // The boss named by gameDate.bossName ("b1"); fightMain.dealBossBar reads
    // this role's hp every fight frame and removes the bar at zero.
    const SourceEnemy* bossEnemy() const {
        for (const auto& enemy : enemies_) {
            if (enemy.kind >= kBigRoleBase && enemy.kind < kSpecialRoleBase) { return &enemy; }
        }
        return nullptr;
    }
    const std::vector<SourceItem>& items() const { return items_; }
    const std::vector<SourceProjectile>& projectiles() const { return projectiles_; }
    const SourceLight& heroLight() const { return heroLight_; }
    const std::vector<SourceLight>& lights() const { return lights_; }
    // worddealer.addWord damage number. Visual only (not in the state hash).
    const std::vector<SourceHitWord>& hitWords() const { return hitWords_; }
    // fightMain.setShake: the camera jitters for the given number of ticks.
    bool shaking() const { return (shakeTimer_ > 0 && ticks_ > shakeStartTick_) || shakeHold_ > 0; }
    int shakeY() const { return shakeY_; }
    bool mage() const { return mage_; }
    int maxMp() const { return growth_.maxMp(); }
    // mainrole.getExp; also used by items and future save/debug entry points.
    void giveExperience(int amount);
    // 双人:P2 的成长经验。P2 升级时回满 P2 血量并挂升级灯效。
    void addHero2Experience(int amount);
    // changState(amount, "mp"); items and debug entry points.
    void giveMp(int amount);
    // Preview/test hook: place an item at an explicit world position without a
    // death roll. Used by --smoke-item captures and pickup unit tests.
    void spawnPreviewItem(SourceItemKind kind, int id, int x, int y);
    // Preview/test hook: spawn one specialrole (1..3) beside the hero. The
    // original only queues "s1"/"s2"/"s3" through gameDate.specialEn with a
    // 30% chance per wave on levels 3, 11 and 12.
    bool spawnSpecialPet(int family);
    // Preview/test hook: spawn the level-two bigrole1 boss beside the hero so
    // its pictures, hit boxes and boss bar can be captured deterministically.
    bool spawnBoss();
    // Preview/test hook: apply damage to one enemy through the normal hurt
    // reaction, so specialrole death and pet acquisition can be tested without
    // relying on the random damage roll.
    bool damageEnemy(int id, int amount);
    // Preview/test hook: applies damage through the normal hurt reaction so the
    // death movie and defeat board can be captured deterministically.
    void damageHero(int amount);
    // 双人:P2 的受击条目(与 damageHero 对称),供敌人攻击与测试调用。
    void damageHero2(int amount);
    // fightMain.checkOver: true once gameOver(false) stopped the fight.
    bool defeated() const { return defeated_; }
    const HeroGrowth& growth() const { return growth_; }
    // 双人:P2 的独立成长(等级/经验),供顶部第二面板与存档使用。
    const HeroGrowth& growth2() const { return growth2_; }
    // mrEquipDealer.dealPro output for the equipped weapon and dress.
    // 双人:P2 有独立的装备栏(owner=1)。owner 只区分两位主角;单人(或双人未
    // 开启)时任何 owner 都会落到 P1,调用方可以无条件传当前背包所有者。
    const std::vector<Equipment>& equipment(int owner = 0) const {
        return owner == 1 && twoPlayer_ ? equipment2_ : equipment_;
    }
    EquipStats equipmentStats(int owner = 0) const { return heroroad::equipmentStats(equipment(owner)); }
    // Collected equipment keeps the drop's random property rolls; the bag/equip
    // UI is not ported yet, so collected items are not auto-equipped.
    const std::vector<Equipment>& inventory(int owner = 0) const {
        return owner == 1 && twoPlayer_ ? inventory2_ : inventory_;
    }
    const std::vector<int>& materials() const { return materials_; }
    int materialCount(int id) const;
    void addMaterial(int id, int count = 1);
    // Knapsack: bag capacity is 60 equipment entries. The unported bag UI calls
    // this for chest/quest rewards; drops go through collectNearby.
    bool addToInventory(const Equipment& item, int owner = 0);
    // Equips a bag entry into its weapon or armor category, returning the
    // previously equipped item to the bag. Helmet/shield slots are not ported.
    bool equipInventory(std::size_t index, int owner = 0);
    // GoodsConsolidate.consolidateHandle applied to one bag item. Gems are
    // selected by count and special flags instead of the unported bag UI.
    // Gems/materials are a shared pool between the two heroes, so增强总是从 P1
    // 的材料列表里消耗。
    struct EnhanceRequest {
        int matchingGems = 0;
        bool wrongGem = false, luckGem = false, wishGem = false, protectGem = false;
    };
    EnhanceResult enhanceInventory(std::size_t index, const EnhanceRequest& request, int owner = 0);
    int cameraX() const { return cameraX_; }
    bool cleared() const { return cleared_; }
    int winFrames() const { return winFrames_; }
    bool exitReady() const { return cleared_ && winFrames_ >= 80; }
    bool atExit() const;
    const SourceLevel& level() const { return level_; }
    std::uint32_t ticks() const { return ticks_; }
    int hits() const { return hits_; }
    const std::vector<SourceEvent>& events() const { return events_; }
    std::uint64_t stateHash() const;
    // 双人联机校验用的完整哈希:stateHash() 刻意不含 P2(保证单人回放哈希不变),
    // 联机时若只比 stateHash,就看不出 P2 的分歧;此函数把 P2 状态与成长也折叠
    // 进去,供 HRMP HASH_CHECK / 快照校验使用。
    std::uint64_t coopStateHash() const;
    // 确定性快照(联机架构文档 §4.2)。captureSnapshot 序列化所有会改变后续
    // tick 结果的状态(含随机数、波次、敌人、掉落、坡面 footY 等);applySnapshot
    // 校验版本、关卡与 CRC 后原地恢复。二者都不改动单人 stateHash 的语义。
    void captureSnapshot(std::vector<std::uint8_t>& out) const;
    bool applySnapshot(const std::vector<std::uint8_t>& bytes);
    // gameActorDate.role1Date.rolePet / roleCurPet. Pets are part of the local
    // save and of the village pet panel; the active pet also fights beside the
    // hero in campaign scenes.
    const std::vector<Pet>& pets() const { return pets_; }
    int activePet() const { return activePet_; }
    // mainrole.checkNewPet: only one pet per family (pk) and at most 16.
    // A newly acquired pet becomes active when no pet is currently working.
    bool addPet(const Pet& pet);
    // PatKnapsack PAT_WORK/PAT_REST; -1 puts every pet at rest.
    bool setActivePet(int index);
    // fightMain.creatMainActor/creatNewPet: the active pet is spawned at the
    // hero's feet when a campaign scene starts. The village has no companion.
    const SourcePet& battlePet() const { return pet_; }
    bool hasBattlePet() const { return pet_.active; }
    // Local save/load of growth, equipment, bag and materials. Career is fixed
    // when the scene is constructed; applySaveGame rejects a different career.
    SaveGame saveGame() const;
    bool applySaveGame(const SaveGame& save);

private:
    bool advanceBlock(SourceActor& actor);
    bool setAction(SourceActor& actor, SourceAction action, int duration, bool force = false);
    void move(SourceActor& actor);
    void animate(SourceActor& actor, bool hero);
    void tickSecondHero(const InputFrame& input);
    void createHit(SourceActor& actor, int duration, int reach, int top, int bottom, int numerator, int knockX, int knockY, int light = 1, bool magic = false);
    void createAreaHit(SourceActor& actor, int duration, int halfWidth, int top, int bottom, int numerator, int knockX, int knockY, int light = 1, bool magic = false);
    void setHeroLight(SourceLightKind kind);
    void advanceHeroLight();
    // allrole.addHitLight: hit flash at the overlap centre, deduped within
    // 20 px per fight frame by lightdealer.addHitLight, plus the worddealer
    // damage number at the same point.
    void addHitLight(const Rect& attackerHit, const Rect& victimHurt, int light, int facing,
                     int damage, SourceWordStyle style);
    void addHitWord(int value, int x, int y, SourceWordStyle style);
    void tickWords();
    void setSpecialLight(SourceLight& light, SourceLightKind kind);
    void advanceSpecialLight(SourceLight& light);
    void addWorldLight(SourceLightKind kind);
    void tickLights();
    void setShake(int ticks);
    void applyEquipment(int owner = 0);
    void emit(SourceEventType type, int id = 0, int light = 1) { events_.push_back(SourceEvent{type, id, light}); }
    void dealHit();
    // 双人 P2 的普攻命中判定,与 hitEnemy 相同的伤害公式,但以 hero2_ 为攻击方
    // 且不回复 MP。独立实现以免改动单人行进的 RNG 序列与哈希。
    bool hitEnemyWithP2(SourceActor& target, bool* acquired);
    // 双人:敌人判定当前主动目标是不是 P2(最近距离内优先 P2)。
    bool enemyTargetsSecondHero(const SourceEnemy& entry) const;
    void tickCampaign();
    void spawnProjectile();
    void spawnTarProjectile();
    int chooseTarTarget();
    const SourceActor* tarTargetActor(int id) const;
    void tickProjectiles();
    void useSkillCommand(const InputFrame& input);
    bool useFastSkill(int slot);
    void skillMovement();
    bool hitWithProjectile(SourceActor& enemy, bool* acquired, const SourceProjectile& projectile);
    bool hitEnemy(SourceActor& enemy, bool* acquired);
    // 击杀归属:敌人被某个攻击命中时把 curTar(反编译语义)记到它身上,死亡时
    // 据此把经验交给击杀者。id == 0 时按 actor 地址反查。
    void markKiller(SourceEnemy& entry, int who, SourceActor* actor = nullptr);
    void grantKillExperience(SourceEnemy& entry, int exp);
    void spawnBattlePet();
    void applyPetStats(bool heal);
    void syncPetRecord();
    void tickPet();
    void petAi();
    bool petAttack1();
    bool petAttack2();
    void petDealHit();
    void petAnimate();
    void spawnPetProjectile(int skill, int dx, int dy);
    void givePetExperience(int amount);
    void damagePetFromEnemy(const SourceEnemy& enemy);
    void tickSpecialEnemy(SourceEnemy& entry);
    void tickBoss(SourceEnemy& entry);
    void bossCommand(SourceEnemy& entry);
    void bossFrames(SourceEnemy& entry);
    void bossMoveToTarget(SourceEnemy& entry, int targetX, int targetY);
    void enemyMoveToTarget(SourceActor& enemy, int targetX, int targetY, int speed, int jumpSpeed);
    void bossFreeMove(SourceEnemy& entry);
    void bossAttack(SourceEnemy& entry);
    void bossAttack2(SourceEnemy& entry);
    bool bossTargetPosition(const SourceEnemy& entry, int& x, int& y) const;
    void bossDrop(SourceEnemy& entry);
    // bigrole8.findHelpTar and its attack2 heal; bigrole2's aimed s2mc shot.
    int bossHelpTarget(const SourceEnemy& entry) const;
    bool healEnemy(int id, int amount);
    void spawnBossTarline(SourceEnemy& entry);
    Rect hurtRect(const SourceActor& actor) const;
    void specialRoleCommand(SourceEnemy& entry, int dx, int dy);
    void specialRoleFrames(SourceEnemy& entry);
    void specialRoleAttack1(SourceEnemy& entry);
    void specialRoleAttack2(SourceEnemy& entry);
    int specialHelpTarget(const SourceEnemy& entry) const;
    void armEnemyHit(SourceEnemy& entry, int timer, int left, int right, int top, int bottom,
                     int power, int multipleTenths, bool magic);
    void spawnEnemyProjectile(int skill, int x, int y, int facing, int sourceEnemy, int power);
    void damageHeroFromSpecial(const SourceEnemy& enemy);
    void damagePetFromSpecial(const SourceEnemy& enemy);
    bool hitHeroWithProjectile(const SourceProjectile& projectile);
    bool hitPetWithProjectile(const SourceProjectile& projectile);
    void grantSpecialPet(int family);
    const SourceActor* petTargetActor() const;
    void dropItem(SourceEnemy& enemy);
    void collectNearby();
    unsigned nextRandom();
    double randomUnit();
    SourceLevel level_;
    SourceActor hero_, target_;
    // 双人第二主角(战士模板)。单人模式下不参与 tick,body.hp 恒为 0,不进入
    // stateHash,因此双人引用完全不影响单人回放哈希。
    SourceActor hero2_;
    bool twoPlayer_ = false;
    // P2 独立成长:与 P1 共用等级表但独立经验。P2 死亡时进入"倒下等待",可被
    // P1 靠近复活(双人规则)或等待波次结束。
    HeroGrowth growth2_;
    int reviveTicks_ = 0;
    std::uint32_t ticks_ = 0, random_ = 0x594f4e47;
    int hits_ = 0;
    bool campaign_ = false, mage_ = false, cleared_ = false;
    // allrole.thisOver for the hero (delThis at dead frame 20) and the
    // fightMain.checkOver/gameOver state that freezes dealGame.
    bool heroOver_ = false, defeated_ = false;
    int cameraX_ = 0, winFrames_ = 0;
    SourceLight heroLight_;
    std::vector<SourceLight> lights_;
    // lightdealer.curFrameHitArr: hit flashes already added this fight frame.
    std::vector<std::pair<int, int>> hitLightPoints_;
    // worddealer.wordArr. wordcell consumes Math.random for its drift and
    // digit jitter; the port keeps that visual noise off the gameplay RNG so
    // damage rolls and drops stay reproducible.
    std::vector<SourceHitWord> hitWords_;
    std::uint64_t wordRandom_ = 0x2545f4914f6cdd1dull;
    std::vector<SourceEvent> events_;
    int shakeTimer_ = 0, shakeY_ = 0, shakeHold_ = 0;
    int shakeBaseCameraX_ = 0;
    std::uint32_t shakeStartTick_ = 0;
    Level1Waves waves_;
    std::vector<SourceEnemy> enemies_;
    int enemySerial_ = 0;
    std::vector<SourceItem> items_;
    std::vector<SourceProjectile> projectiles_;
    std::vector<Equipment> equipment_;
    std::vector<Equipment> inventory_;
    // 双人:P2 的独立装备栏与背包。P1/P2 的掉落各进各的背包(谁捡到归谁),
    // 材料/宝石仍共享 materials_。单人时这两个容器始终为空。
    std::vector<Equipment> equipment2_;
    std::vector<Equipment> inventory2_;
    std::vector<int> materials_;
    std::vector<Pet> pets_;
    int activePet_ = -1;
    SourcePet pet_;
    HeroGrowth growth_;
};

} // namespace heroroad
