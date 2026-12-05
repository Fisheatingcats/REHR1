#include "game/source_scene.hpp"
#include "game/entry_menu.hpp"
#include "game/level_data.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <set>
#include <sstream>

using namespace heroroad;

void require(bool condition, const char* message) {
    if (!condition) { std::fprintf(stderr, "FAIL: %s\n", message); std::exit(1); }
}

std::string fixture(int special = 0) {
    std::ostringstream output;
    output << "YONGZHE_LEVEL_V1 1 20 12 40\n140 100\n" << std::string(64, 'a') << '\n' << std::string(64, 'b') << '\n';
    for (int row = 0; row < 12; ++row) {
        for (int col = 0; col < 20; ++col) {
            const int value = row == 0 || col == 0 || col == 19 || row == 11 ? 2 : row == 8 ? 1 :
                              row == 3 && col == 6 && special != 6 ? special :
                              (row == 1 || row == 2) && col == 3 && special == 6 ? 3 : 0;
            output << value << ' ';
        }
    }
    return output.str();
}

SourceLevel readFixture(int special = 0) {
    SourceLevel level;
    std::string error;
    std::istringstream input(fixture(special));
    require(level.read(input, error), error.c_str());
    return level;
}

int feet(const Actor& actor) { return actor.box.y + actor.box.h; }
int actorFeetX(const SourceActor& actor) { return actor.body.box.x + actor.body.box.w / 2; }
int actorFeetY(const SourceActor& actor) { return actor.body.box.y + actor.body.box.h; }

// Wave/special tables come from levelDate.as enemyArr/specialEn. Check the
// exact queued order so a future edit cannot silently shorten a wave.
void requireWave(int levelId, const EnemyWave& wave, int trigger, int lockLeft, int lockRight,
                 std::initializer_list<int> types) {
    require(wave.trigger == trigger && wave.lockLeft == lockLeft && wave.lockRight == lockRight &&
            wave.count == int(types.size()), "wave trigger/lock/count matches levelDate.as");
    int index = 0;
    for (int type : types) {
        require(wave.types[std::size_t(index)] == type, "wave enemy order matches levelDate.as");
        ++index;
    }
}
void targetWaveTableTests() {
    const LevelWaveSet set3 = levelWaveSet(3);
    require(set3.count == 7, "level three queues seven source waves");
    requireWave(3, set3.waves[0], 3, 3, 27, {4, 4, 5, 5});
    requireWave(3, set3.waves[1], 10, 0, 0, {4, 4, 5});
    requireWave(3, set3.waves[2], 20, 20, 44, {4, 4, 5, 4, 4, 5});
    requireWave(3, set3.waves[3], 30, 0, 0, {4, 5});
    requireWave(3, set3.waves[4], 40, 0, 0, {4, 5});
    requireWave(3, set3.waves[5], 45, 0, 0, {4, 5, 4, 5});
    requireWave(3, set3.waves[6], 51, 51, 75, {4, 4, 5, 5, bigRoleType(2)});
    const LevelWaveSet set11 = levelWaveSet(11);
    require(set11.count == 3, "level eleven queues three source waves");
    requireWave(11, set11.waves[0], 3, 3, 27, {3, 3, 3, 3, 15, 15});
    requireWave(11, set11.waves[1], 10, 0, 0, {3, 3, 3, 3});
    requireWave(11, set11.waves[2], 17, 17, 41,
                {15, 15, 15, 15, 15, 15, bigRoleType(8), 15, 15, 15, 15, 15, 15});
    const LevelWaveSet set12 = levelWaveSet(12);
    require(set12.count == 3, "level twelve queues three source waves");
    requireWave(12, set12.waves[0], 3, 3, 27, {3, 3, 3, 6, 6, 6});
    requireWave(12, set12.waves[1], 10, 0, 0, {6, 6, 6, 6});
    requireWave(12, set12.waves[2], 17, 17, 41,
                {6, 6, 6, 6, 6, 6, bigRoleType(9)});
    require(levelSpecialSet(3).count == 1 && levelSpecialSet(3).ids[0] == specialType(1) &&
            levelSpecialSet(11).count == 1 && levelSpecialSet(11).ids[0] == specialType(3) &&
            levelSpecialSet(12).count == 1 && levelSpecialSet(12).ids[0] == specialType(2),
            "levelDate specialEn lists s1/s3/s2 for levels 3/11/12");
    require(levelWaveSet(4).count == 0 && levelSpecialSet(4).count == 0,
            "unported levels queue no waves or specials");
}

// Loads the exported maps in level order and drives the real scene. Damage
// hooks end fights instantly so this verifies wave triggering, arena locks,
// clear state and the door, not combat balance. The hero settles before
// walking: level 11/12 slopes are only traversed while on the floor (see the
// level.cpp footY note in the report); level 3 needs jumps over its ledges.
bool clearGeneratedMap(SourceScene& scene, int budget) {
    const bool jumping = scene.level().id() == 3;
    for (int tick = 0; tick < 300; ++tick) { scene.tick({}); }
    int stuck = 0, lastCamera = scene.cameraX();
    for (int tick = 0; tick < budget && !scene.exitReady(); ++tick) {
        if (scene.hero().body.hp <= 0) { return false; }
        for (const auto& enemy : scene.enemies()) {
            if (enemy.actor.body.hp > 0) { scene.damageEnemy(enemy.id, enemy.maxHp + 1000); }
        }
        InputFrame input;
        input.right = true;
        input.jumpPressed = jumping && tick % 10 == 0;
        scene.tick(input);
        if (scene.cameraX() == lastCamera) { ++stuck; } else { stuck = 0; }
        lastCamera = scene.cameraX();
        if (stuck > 3000) { return false; }
    }
    if (!scene.exitReady()) { return false; }
    const int exitX = levelDoorCell(scene.level().id()).x * 40;
    for (int tick = 0; tick < 4000 && !scene.atExit(); ++tick) {
        InputFrame input;
        input.right = scene.hero().body.box.x < exitX;
        input.left = scene.hero().body.box.x > exitX + 20;
        input.jumpPressed = jumping && tick % 9 == 0;
        scene.tick(input);
    }
    return scene.atExit();
}

void generatedMapTests(int argc, char** argv) {
    const int levels[] = {3, 11, 12};
    for (int slot = 0; slot < 3; ++slot) {
        const int levelId = levels[slot];
        std::ifstream input(argv[3 + slot]);
        require(input.good(), "generated level file opens");
        SourceLevel level;
        std::string error;
        require(level.read(input, error) && level.id() == levelId, error.c_str());
        require(level.width() == (levelId == 3 ? 81 : 49) && level.height() == 20,
                "generated map keeps the levelDate bgSize");
        const LevelDoorCell door = levelDoorCell(levelId);
        require(level.cell(door.x, door.y) == 1, "generated map has the levelDate door cell on ground");
        const int doorX = door.x * 40 + 20, doorY = door.y * 40;
        const auto settle = level.move({doorX, doorY, TerrainSite::Fly}, doorX, doorY + 40);
        require(settle.y == doorY + 40 && settle.site == TerrainSite::OnFloor,
                "door cell catches the player's feet");
        SourceScene scene(level, true);
        for (int i = 0; i < 300; ++i) { scene.tick({}); }
        require(scene.campaign() && scene.hero().body.grounded, "generated level hero settles on its floor");
        require(scene.spawnBoss() &&
                scene.bossEnemy()->kind == bigRoleType(levelBossIndex(levelId)),
                "generated level loads and spawns its bossName boss");
        // Remove the preview boss before the traversal settle so it cannot
        // attack the idle hero while the bot waits for the floor.
        scene.damageEnemy(scene.bossEnemy()->id, scene.bossEnemy()->maxHp + 1000);
        bool cleared = clearGeneratedMap(scene, 60000);
        std::printf("generated level %d: cleared=%d exit=%d ticks=%u camera=%d door=%d,%d\n",
                    levelId, int(scene.cleared()), int(scene.atExit()), scene.ticks(),
                    scene.cameraX(), door.x, door.y);
        require(cleared, "generated map can be cleared and its door reached");
    }
}

// Flat maps isolate boss rules from camera progression and terrain. Test-only
// placement through const_cast is legal here: the scenes themselves are mutable;
// production callers still see read-only state and use the normal tick loop.
SourceLevel battleFixture(int id) {
    std::ostringstream data;
    data << "YONGZHE_LEVEL_V1 " << id << " 81 20 40\n140 100\n"
         << std::string(64, 'a') << '\n' << std::string(64, 'b') << '\n';
    for (int row = 0; row < 20; ++row) {
        for (int col = 0; col < 81; ++col) {
            data << (row == 0 || col == 0 || col == 80 || row == 19 ? 2 : row == 15 ? 1 : 0) << ' ';
        }
    }
    SourceLevel level;
    std::string error;
    std::istringstream input(data.str());
    require(level.read(input, error), "boss test map loads");
    return level;
}
SourceEnemy& mutableBoss(SourceScene& scene) {
    require(scene.bossEnemy() != nullptr, "boss exists in integration fixture");
    return *const_cast<SourceEnemy*>(scene.bossEnemy());
}
void place(SourceActor& actor, int x, int y, bool grounded = true) {
    actor.body.box.x = x - actor.body.box.w / 2;
    actor.body.box.y = y - actor.body.box.h;
    actor.body.grounded = grounded;
    actor.body.vx = 0; actor.body.vy = 0;
}
void bossIntegrationTests() {
    for (int id : {3, 11, 12}) {
        SourceScene scene(battleFixture(id), true);
        for (int i = 0; i < 40; ++i) { scene.tick({}); }
        require(scene.spawnBoss(), "each new campaign spawns its named boss");
        auto& boss = mutableBoss(scene);
        const int index = id == 3 ? 2 : id == 11 ? 8 : 9;
        require(boss.kind == bigRoleType(index) && boss.maxHp == (index == 9 ? 2500 : 2000) &&
                boss.actor.pAtt == 60 && boss.actor.mAtt == 60 &&
                boss.actor.pDef == (index == 9 ? 20 : 10) && boss.actor.mDef == boss.actor.pDef &&
                boss.actor.hitBlockTime == 8 && boss.actor.hurtActionTicks == 8 && boss.itemNum == 10,
                "b2/b8/b9 spawn stats and ten-drop profiles match initThis");
        require(boss.actor.hitLeft == (index == 2 ? -25 : index == 8 ? -20 : -50) &&
                boss.actor.hitTop == (index == 9 ? -100 : -70) && boss.actor.hitBottom == -10,
                "new bosses use their own source hurt bounds");
        // Lethal damage in flight must not start drops or grant experience.
        place(boss.actor, 540, 300, false);
        boss.actor.lockTicks = 0;
        const auto before = scene.saveGame();
        require(scene.damageEnemy(boss.id, 9999), "new boss takes lethal damage");
        scene.tick({});
        require(mutableBoss(scene).actor.action != SourceAction::Dead && scene.items().empty() &&
                scene.growth().level() == before.level && scene.growth().experience() == before.experience,
                "airborne boss waits for landing before death, drops and granted experience");
        place(mutableBoss(scene).actor, 540, 640);
        scene.tick({});
        require(mutableBoss(scene).actor.action == SourceAction::Dead && scene.items().size() == 1,
                "first boss dead picture starts one drop roll");
        HeroGrowth expected;
        if (index == 2) { expected.addExperience(500); }
        require(scene.growth().level() == expected.level() && scene.growth().experience() == expected.experience(),
                "b2 grants 500 kill experience; b8/b9 omit leftExp like the source");
        const int removePhase = index == 2 ? 15 : 12;
        for (int i = 1; i < removePhase; ++i) { scene.tick({}); }
        require(scene.bossEnemy() && scene.items().size() == 10,
                "boss remains until its removal picture and emits exactly ten drops");
        int equipment = 0;
        for (const auto& item : scene.items()) {
            if (item.kind == SourceItemKind::Equipment) {
                ++equipment;
                require(index == 2 ? item.id == 402 || item.id == 802 :
                        index == 8 ? item.id == 302 || item.id == 702 : item.id == 902,
                        "each new boss ends with its source equipment table");
                require(item.equip.randomProps.size() <= 3, "boss equipment uses three property attempts");
            } else {
                require(item.kind == SourceItemKind::ExpMedium || item.kind == SourceItemKind::ExpBig ||
                        (item.kind == SourceItemKind::Material &&
                         (item.id == 2001 || item.id == 2003 || item.id == 2004 || item.id == 2005)),
                        "new boss ordinary drops use only the source exp/material table");
            }
        }
        require(equipment == 1, "exactly one equipment drop per new boss death");
        scene.tick({});
        require(!scene.bossEnemy(), "new boss is removed at its source death picture");
    }
    {
        SourceScene scene(battleFixture(3), true);
        for (int i = 0; i < 40; ++i) { scene.tick({}); }
        scene.spawnBoss();
        auto& boss = mutableBoss(scene);
        place(boss.actor, 540, 640);
        boss.tarKind = 0;
        boss.actor.action = SourceAction::Attack2; boss.actor.phase = 0; boss.actor.lockTicks = 40;
        int shots = 0;
        for (int phase = 0; phase < 26; ++phase) {
            const auto count = scene.projectiles().size();
            scene.tick({});
            const int sub = phase % 8;
            const int expected = phase == 0 ? 22 : phase >= 25 ? 27 :
                sub < 2 ? (phase < 8 ? 22 : 26) : sub < 4 ? 23 : sub < 6 ? 24 : 25;
            require(mutableBoss(scene).actor.spriteFrame == expected,
                    "b2 attack2 retains the prior picture between keyed phases");
            if (phase == 6 || phase == 14 || phase == 22) {
                require(scene.projectiles().size() == count + 1, "b2 fires s2 at phases 6/14/22");
                const auto& shot = scene.projectiles().back();
                require(shot.kind == 2 && shot.skill == 6 && shot.owner == 2 && !shot.magic &&
                        shot.onceHit && shot.power == 60 && shot.vx < 0 && shot.ticks == 40,
                        "s2 is an enemy physical aimed straight projectile with source lifetime");
                ++shots;
            }
        }
        require(shots == 3, "one b2 attack2 cast fires exactly three aimed shots");
        // Move the hero vertically; an already fired tarline never steers again.
        const auto shot = scene.projectiles().back();
        auto& hero = const_cast<SourceActor&>(scene.hero());
        place(hero, 140, 500, false);
        scene.tick({});
        const auto& after = scene.projectiles().back();
        require(after.vx == shot.vx && after.vy == shot.vy && after.rotation == shot.rotation &&
                after.x == shot.x + shot.vx && after.y == shot.y + shot.vy,
                "s2 keeps its initial aim and advances straight after the target moves");
    }
    {
        SourceScene scene(battleFixture(11), true);
        for (int i = 0; i < 40; ++i) { scene.tick({}); }
        scene.spawnBoss();
        auto& boss = mutableBoss(scene);
        place(boss.actor, 540, 640);
        boss.actor.body.hp -= 119;
        scene.tick({});
        require(mutableBoss(scene).actor.action != SourceAction::Attack2,
                "b8 requires at least twice mAtt missing hp before healing");
        mutableBoss(scene).actor.body.hp -= 1;
        scene.tick({});
        require(mutableBoss(scene).actor.action == SourceAction::Attack2 &&
                mutableBoss(scene).helpEnemy == mutableBoss(scene).id,
                "b8 may select itself from enemyArr as its heal target");
        for (int i = 0; i < 9; ++i) { scene.tick({}); }
        require(mutableBoss(scene).actor.body.hp == 1880, "b8 does not heal before phase ten");
        scene.tick({});
        require(mutableBoss(scene).actor.body.hp == 2000 &&
                mutableBoss(scene).actor.specialLight.kind == SourceLightKind::AddHp,
                "b8 restores mAtt times two and attaches addHp at phase ten");
        require(mutableBoss(scene).actor.spriteFrame == 17,
                "b8 out-of-range gotoAndStop holds the SWF's eighteenth picture");
    }
    {
        SourceScene scene(battleFixture(12), true);
        for (int i = 0; i < 40; ++i) { scene.tick({}); }
        scene.spawnBoss();
        auto& boss = mutableBoss(scene);
        place(boss.actor, 340, 640);
        scene.tick({});
        require(mutableBoss(scene).actor.action == SourceAction::Attack2,
                "b9 starts its dash at a 200-pixel target distance");
        for (int i = 0; i < 9; ++i) { scene.tick({}); }
        require(mutableBoss(scene).actor.body.vx == 0, "b9 dash windup holds still through phase nine");
        scene.tick({});
        const auto dash = mutableBoss(scene);
        require(dash.actor.displayPhase == 10 && dash.actor.body.vx == -15 && dash.actor.hitTicks == 1 &&
                dash.storedMultipleTenths == 25 && dash.actor.body.invulnerableTicks == 20 &&
                dash.actor.frozenHit.w == 100 && dash.actor.frozenHit.h == 90,
                "b9 phase ten arms its protected 250 percent dash with the source hit bounds");
        scene.tick({});
        require(mutableBoss(scene).actor.body.box.x == dash.actor.body.box.x - 15,
                "b9 dash moves fifteen pixels on the next movement tick");
        // Isolate the end frame from contact hitstop.
        place(mutableBoss(scene).actor, 800, 640);
        mutableBoss(scene).actor.phase = 28;
        scene.tick({});
        require(mutableBoss(scene).actor.spriteFrame == 29, "b9 retains picture thirty after phase twenty-six");
        auto& air = mutableBoss(scene).actor;
        place(air, 340, 600, false);
        air.action = SourceAction::Wait; air.lockTicks = 0; air.hitTicks = 0;
        auto& hero = const_cast<SourceActor&>(scene.hero());
        place(hero, 140, 600, false);
        scene.tick({});
        require(mutableBoss(scene).actor.action == SourceAction::Attack2,
                "b9 can start attack2 while airborne like its source attack2 method");
    }
}

void littleRoleIntegrationTests() {
    // Walk into the first arena so the real wave queue spawns l6/l15 and l4/l5.
    {
        SourceScene scene(battleFixture(12), true);
        for (int i = 0; i < 500 && scene.enemies().size() < 6; ++i) { scene.tick(InputFrame{false, true}); }
        require(!scene.enemies().empty(), "level twelve first wave spawns at its camera trigger");
        bool saw3 = false, saw6 = false;
        for (const auto& enemy : scene.enemies()) {
            saw3 = saw3 || enemy.kind == 3;
            saw6 = saw6 || enemy.kind == 6;
            if (enemy.kind == 6) {
                require(enemy.actor.hitTop == -100 && enemy.actor.hitBottom == -10,
                        "l6 overrides its hurt top to the source -100");
            }
        }
        require(saw3 && saw6, "level twelve first wave queues l3 and l6");
    }
    {
        SourceScene scene(battleFixture(11), true);
        for (int i = 0; i < 500 && scene.enemies().size() < 6; ++i) { scene.tick(InputFrame{false, true}); }
        bool saw15 = false;
        for (const auto& enemy : scene.enemies()) {
            if (enemy.kind != 15) { continue; }
            saw15 = true;
            require(enemy.actor.hitTop == -80 && enemy.actor.hitBottom == -10,
                    "l15 overrides its hurt top to the source -80");
        }
        require(saw15, "level eleven first wave queues l15");
    }
    // allrole.moveToTar hitStick branch: with jumpTop < 40 and a >50% roll the
    // l4 must launch itself at jumpSpeed. Other enemies are removed so their
    // attacks cannot interrupt the retry loop.
    {
        SourceScene scene(battleFixture(3), true);
        for (int i = 0; i < 500 && scene.enemies().size() < 4; ++i) { scene.tick(InputFrame{false, true}); }
        SourceEnemy* jumper = nullptr;
        for (auto& enemy : const_cast<std::vector<SourceEnemy>&>(scene.enemies())) {
            if (enemy.kind == 4) { jumper = &enemy; break; }
        }
        require(jumper != nullptr, "level three first wave includes an l4");
        bool jumped = false;
        for (int attempt = 0; attempt < 200 && !jumped; ++attempt) {
            for (auto& enemy : const_cast<std::vector<SourceEnemy>&>(scene.enemies())) {
                if (&enemy != jumper && enemy.actor.body.hp > 0) {
                    scene.damageEnemy(enemy.id, enemy.maxHp + 1000);
                }
            }
            place(const_cast<SourceActor&>(scene.hero()), actorFeetX(jumper->actor) + 100,
                  actorFeetY(jumper->actor), false);
            jumper->actor.hitStick = true;
            scene.tick({});
            jumped = jumper->actor.body.vy < 0;
        }
        require(jumped, "l4 hitStick moveToTar jumps at -30 instead of sliding into a trap");
    }
}

int main(int argc, char** argv) {
    targetWaveTableTests();
    bossIntegrationTests();
    littleRoleIntegrationTests();
    if (argc > 3) { generatedMapTests(argc, argv); }
    // export_lights.py generates this table; every Flash frame must map to a
    // unique texture in range.
    for (int kind = 1; kind < int(SourceLightKind::Count); ++kind) {
        const auto& data = sourceLightFrameData(SourceLightKind(kind));
        require(data.name && data.frames > 0 && data.uniqueFrames > 0 && data.map,
                "generated light table is complete");
        for (int frame = 0; frame < data.frames; ++frame) {
            require(data.map[frame] >= 1 && data.map[frame] <= data.uniqueFrames,
                    "generated light frame map stays within the unique frame set");
        }
    }
    // lvDate0.enemyArr is empty; the village must not report the level clear
    // (fightMain only shows the win/door after winMc for a real level).
    {
        std::string text = fixture();
        text.replace(text.find("V1 1 "), 5, "V1 0 ");
        SourceLevel villageLevel;
        std::string error;
        std::istringstream input(text);
        require(villageLevel.read(input, error) && villageLevel.id() == 0, error.c_str());
        SourceScene village(villageLevel, true, false);
        village.tick(InputFrame{});
        bool cleared = false;
        for (const auto& event : village.events()) { cleared = cleared || event.type == SourceEventType::Clear; }
        require(!cleared, "the village never emits the level-clear event");
    }
    SourceLevel level = readFixture(2);
    auto point = level.move({140, 340, TerrainSite::Fly}, 140, 370);
    require(point.y == 360 && point.site == TerrainSite::OnFloor, "cell1 stops feet at bottom edge, not tile top");
    point = level.move({140, 380, TerrainSite::Fly}, 140, 350);
    require(point.y == 350 && point.site == TerrainSite::Fly, "cell1 allows upward passage");
    point = level.move({140, 360, TerrainSite::OnFloor}, 145, 360);
    require(point.y == 360 && point.site == TerrainSite::OnFloor, "horizontal motion keeps floor site");
    point = level.move({230, 140, TerrainSite::Fly}, 250, 140);
    require(point.x == 239, "solid wall stops foot point one pixel before wall");
    point = level.move({281, 140, TerrainSite::Fly}, 270, 140);
    require(point.x == 281, "solid wall blocks reverse entry");
    point = level.move({140, 100, TerrainSite::Fly}, 160, 100);
    require(point.x == 159, "original exact-cell-boundary nudge");
    std::string error;
    const auto identity = level.identity();
    std::istringstream unsupported(fixture(17));
    require(!level.read(unsupported, error) && level.identity() == identity, "unknown cells fail without mutating a valid level");
    // bg/cell14.as: a right-facing ramp snaps an on-floor actor to the slope.
    {
        std::ostringstream ramp;
        ramp << "YONGZHE_LEVEL_V1 2 20 12 40\n140 100\n" << std::string(64, 'a') << '\n' << std::string(64, 'b') << '\n';
        for (int row = 0; row < 12; ++row) {
            for (int col = 0; col < 20; ++col) {
                ramp << (row == 0 || col == 0 || col == 19 || row == 11 ? 2 :
                         row == 8 && col >= 3 && col <= 8 ? 14 : 0) << ' ';
            }
        }
        SourceLevel slope;
        std::istringstream input(ramp.str());
        require(slope.read(input, error), error.c_str());
        const auto landing = slope.move({220, 340, TerrainSite::Fly}, 220, 380);
        require(landing.y == 350 && landing.site == TerrainSite::OnFloor,
                "cell14 stops a falling actor on the ramp surface");
        const auto walk = slope.move({239, 340, TerrainSite::OnFloor}, 219, 340);
        require(walk.x == 219 && walk.y == 350 && walk.site == TerrainSite::OnFloor,
                "cell14 carries an on-floor actor along the slope");
    }
    std::istringstream truncated(fixture().substr(0, 180));
    require(!level.read(truncated, error), "truncated map is rejected");
    SourceLevel ladder = readFixture(3);
    require(ladder.canClimb(250, 140) && ladder.canClimb(270, 140) && !ladder.canClimb(249, 140), "ladder width uses inclusive 10 to 30");
    point = ladder.move({260, 140, TerrainSite::Climb}, 260, 137);
    require(point.y == 137 && point.site == TerrainSite::Climb, "ladder preserves climb while within its center");
    point = ladder.move({250, 140, TerrainSite::Climb}, 245, 140);
    require(point.site == TerrainSite::Fly, "leaving ladder center ends climb");
    SourceLevel ladderTop = readFixture(4);
    point = ladderTop.move({260, 150, TerrainSite::Fly}, 260, 170);
    require(point.y == 160 && point.site == TerrainSite::OnFloor, "ladder top catches falling feet");
    std::string ladderData = fixture(3);
    ladderData.replace(ladderData.find("140 100"), 7, "260 140");
    std::istringstream ladderInput(ladderData);
    require(ladder.read(ladderInput, error), "ladder scene fixture loads");
    SourceScene climbing(ladder);
    InputFrame climbUp; climbUp.up = true;
    climbing.tick(climbUp);
    require(feet(climbing.hero().body) == 137 && climbing.hero().climbing, "up enters ladder and climbs three pixels");
    climbing.tick({});
    require(feet(climbing.hero().body) == 137 && climbing.hero().climbing, "releasing up holds position on ladder");
    InputFrame climbDown; climbDown.down = true;
    climbing.tick(climbDown);
    require(feet(climbing.hero().body) == 140 && climbing.hero().climbing, "down climbs three pixels");
    climbing.tick({false, false, true});
    require(!climbing.hero().climbing && climbing.hero().body.vy == -27, "jump leaves ladder with gravity applied");

    std::ostringstream campaignData;
    campaignData << "YONGZHE_LEVEL_V1 1 81 20 40\n140 100\n" << std::string(64, 'a') << '\n' << std::string(64, 'b') << '\n';
    for (int row = 0; row < 20; ++row) {
        for (int col = 0; col < 81; ++col) { campaignData << (row == 0 || col == 0 || col == 80 || row == 19 ? 2 : row == 15 ? 1 : 0) << ' '; }
    }
    std::istringstream campaignInput(campaignData.str());
    SourceLevel campaignLevel;
    require(campaignLevel.read(campaignInput, error), "campaign fixture loads");
    SourceScene campaign(campaignLevel, true);
    for (int i = 0; i < 210; ++i) { campaign.tick({false, true}); }
    require(campaign.campaign() && campaign.enemies().size() == 3, "first arena spawns all three l1 enemies");
    require(campaign.cameraX() == 140 && campaign.enemies()[0].kind == 1 && campaign.enemies()[0].maxHp == 100,
            "first arena uses original lock and l1 stats");
    require(campaign.enemies()[0].actor.pAtt == 20 && campaign.enemies()[0].actor.pDef == 0 &&
            campaign.enemies()[0].actor.mAtt == 20 && campaign.enemies()[0].actor.mDef == 0 &&
            campaign.enemies()[0].itemNum == 1,
            "l1 uses littlerole1 attack/defense stats and its single drop roll");
    require(!campaign.enemies()[0].acquired && !campaign.enemies()[1].acquired,
            "l1 has searchX/searchY zero and does not acquire the hero at range");
    bool passiveRetaliates = false;
    for (int i = 0; i < 2000 && !campaign.enemies().empty(); ++i) {
        const auto& enemy = campaign.enemies().front().actor.body;
        const int dx = (enemy.box.x + enemy.box.w / 2) - (campaign.hero().body.box.x + campaign.hero().body.box.w / 2);
        InputFrame input;
        if (dx > 55) { input.right = true; }
        else if (dx < -55) { input.left = true; }
        else { input.attackPressed = i % 12 == 0; }
        campaign.tick(input);
        for (const auto& entry : campaign.enemies()) {
            if (entry.acquired) { passiveRetaliates = true; }
        }
    }
    require(passiveRetaliates, "a passive l1 acquires the attacker through allrole.changTar when hit");
    require(campaign.hits() > 0 && campaign.enemies().size() < 3, "campaign attacks hit and remove spawned enemies");
    SourceLevel fullLevel = campaignLevel;
    if (argc > 1) {
        std::ifstream input(argv[1]);
        require(fullLevel.read(input, error) && fullLevel.id() == 1, "actual level one loads for campaign test");
    }
    if (argc > 2) {
        // lvDate2: 97x20, bgCell kinds 13..16 included, doorPoint [88,15].
        SourceLevel actual2;
        std::ifstream input2(argv[2]);
        require(actual2.read(input2, error) && actual2.id() == 2, "actual level two loads for campaign test");
        require(actual2.width() == 97 && actual2.height() == 20, "level two keeps the source 97x20 grid");
        require(actual2.cell(88, 15) == 1, "level two door cell is source ground");
        const int doorX = 88 * 40 + 20, doorY = 15 * 40;
        const auto door = actual2.move({doorX, doorY, TerrainSite::Fly}, doorX, doorY + 40);
        require(door.y == doorY + 40 && door.site == TerrainSite::OnFloor,
                "level two door feet settle on the cell-15 floor");
        SourceScene level2Scene(actual2, true);
        require(level2Scene.campaign(), "level two campaign scene accepts the source map");
    }
    SourceScene fullCampaign(fullLevel, true);
    for (int tick = 0; tick < 20000 && !fullCampaign.exitReady() && fullCampaign.hero().body.hp > 0; ++tick) {
        InputFrame input;
        const SourceEnemy* target = nullptr;
        int closest = 100000;
        const auto& player = fullCampaign.hero().body;
        const int px = player.box.x + player.box.w / 2;
        for (const auto& enemy : fullCampaign.enemies()) {
            if (enemy.actor.body.hp <= 0) { continue; }
            const int distance = std::abs(enemy.actor.body.box.x + enemy.actor.body.box.w / 2 - px);
            if (distance < closest) { closest = distance; target = &enemy; }
        }
        if (!target) { input.right = true; }
        else {
            const int dx = target->actor.body.box.x + target->actor.body.box.w / 2 - px;
            if (std::abs(dx) > 48 || (dx < 0 && player.facing > 0) || (dx > 0 && player.facing < 0)) {
                input.left = dx < 0; input.right = dx > 0;
            } else { input.attackPressed = tick % 12 == 0; }
        }
        fullCampaign.tick(input);
    }
    std::printf("campaign probe: tick=%u hp=%d camera=%d enemies=%zu items=%zu hits=%d exit=%d\n", fullCampaign.ticks(),
                fullCampaign.hero().body.hp, fullCampaign.cameraX(), fullCampaign.enemies().size(),
                fullCampaign.items().size(), fullCampaign.hits(), int(fullCampaign.exitReady()));
    require(fullCampaign.exitReady() && fullCampaign.hero().body.hp > 0, "scripted player clears all six waves and waits for exit");
    for (int i = 0; i < 800 && !fullCampaign.atExit(); ++i) { fullCampaign.tick({false, true}); }
    require(fullCampaign.atExit(), "player can reach the first-level exit after clearing the waves");

    // fightMain.creatMainActor/creatNewPet + petrole AI: the active pet spawns
    // beside the hero, inherits the hero's target through allrole.changTar,
    // attacks with its family actions and shares the enemy's kill experience.
    SourceScene petScene(fullLevel, true);
    for (int i = 0; i < 210; ++i) { petScene.tick({false, true}); }
    require(petScene.addPet(Pet{10101, 5, 0}), "the active pet joins a campaign scene");
    require(petScene.hasBattlePet() && petScene.battlePet().maxHp == 350 && petScene.battlePet().hp == 350 &&
            petScene.battlePet().maxMp == 175,
            "petrole1_1 initMyPro gives the level-5 pet its battle hp/mp and a full heal");
    bool petAcquired = false, petProjectile = false;
    for (int tick = 0; tick < 4000 && !petScene.enemies().empty(); ++tick) {
        InputFrame input;
        const SourceEnemy* target = nullptr;
        int closest = 100000;
        const auto& player = petScene.hero().body;
        const int px = player.box.x + player.box.w / 2;
        for (const auto& enemy : petScene.enemies()) {
            if (enemy.actor.body.hp <= 0) { continue; }
            const int distance = std::abs(enemy.actor.body.box.x + enemy.actor.body.box.w / 2 - px);
            if (distance < closest) { closest = distance; target = &enemy; }
        }
        if (!target) { input.right = true; }
        else {
            const int dx = target->actor.body.box.x + target->actor.body.box.w / 2 - px;
            if (std::abs(dx) > 48 || (dx < 0 && player.facing > 0) || (dx > 0 && player.facing < 0)) {
                input.left = dx < 0; input.right = dx > 0;
            } else { input.attackPressed = tick % 12 == 0; }
        }
        petScene.tick(input);
        petAcquired = petAcquired || petScene.battlePet().targetEnemy != 0;
        for (const auto& projectile : petScene.projectiles()) {
            petProjectile = petProjectile || projectile.owner == 1;
        }
    }
    require(petAcquired, "the pet forwards the hero's target and attacks it");
    require(petProjectile, "petrole1_1 fires its p1mc line skill");
    require(!petScene.pets().empty() && petScene.pets()[0].exp > 0,
            "fightMain.giveExp shares the enemy kill experience with the pet");
    const SaveGame petSave = petScene.saveGame();
    SourceScene petRestore(fullLevel, true);
    require(petRestore.applySaveGame(petSave) && petRestore.hasBattlePet() &&
            petRestore.pets()[0].id == petScene.pets()[0].id &&
            petRestore.pets()[0].level == petScene.pets()[0].level &&
            petRestore.pets()[0].exp == petScene.pets()[0].exp,
            "the evolved/levelled pet record survives the local save roundtrip and respawns");

    // fightMain gameDate.specialEn + specialrole1.leftPet/checkNewPet: the wild
    // pet releases id 10101 level 1 on its first dead picture; the "npt" tip
    // fires only when the family is new, and the pet starts working when no
    // other pet is active.
    SourceScene specialScene(fullLevel, true);
    for (int i = 0; i < 210; ++i) { specialScene.tick({false, true}); }
    require(specialScene.spawnSpecialPet(1), "a specialrole1 enemy joins the fight");
    int specialId = 0, specialHp = 0;
    for (const auto& enemy : specialScene.enemies()) {
        if (enemy.special == 1) { specialId = enemy.id; specialHp = enemy.maxHp; }
    }
    require(specialId != 0 && specialHp == 400, "specialrole1.initThis sets 400 hp");
    require(specialScene.damageEnemy(specialId, 500), "the specialrole takes lethal damage");
    int tipEvents = 0;
    for (int i = 0; i < 60; ++i) {
        specialScene.tick({false, false});
        for (const auto& event : specialScene.events()) {
            if (event.type == SourceEventType::NewPet) { ++tipEvents; }
        }
    }
    require(tipEvents == 1 && specialScene.pets().size() == 1 && specialScene.pets()[0].id == 10101 &&
            specialScene.pets()[0].level == 1 && specialScene.pets()[0].exp == 0,
            "specialrole1 releases the first-family pet at level 1 and shows the tip once");
    require(specialScene.hasBattlePet() && specialScene.battlePet().record.id == 10101,
            "checkNewPet creates the pet immediately when none is working");
    require(specialScene.spawnSpecialPet(1), "a second specialrole1 spawns");
    specialId = 0;
    for (const auto& enemy : specialScene.enemies()) { if (enemy.special == 1) { specialId = enemy.id; } }
    require(specialId != 0 && specialScene.damageEnemy(specialId, 500), "the second specialrole takes lethal damage");
    tipEvents = 0;
    for (int i = 0; i < 60; ++i) {
        specialScene.tick({false, false});
        for (const auto& event : specialScene.events()) {
            if (event.type == SourceEventType::NewPet) { ++tipEvents; }
        }
    }
    require(tipEvents == 0 && specialScene.pets().size() == 1,
            "a second pet of the same family is rejected without another tip");

    // lvDate2 + bigrole1: the boss uses the 1500 hp source profile, the
    // +-70/-150..-10 hurt box, a 31-picture death movie and its 10-roll drop.
    std::ostringstream bossData;
    bossData << "YONGZHE_LEVEL_V1 2 81 20 40\n140 100\n" << std::string(64, 'c') << '\n' << std::string(64, 'd') << '\n';
    for (int row = 0; row < 20; ++row) {
        for (int col = 0; col < 81; ++col) {
            bossData << (row == 0 || col == 0 || col == 80 || row == 19 ? 2 : row == 15 ? 1 : 0) << ' ';
        }
    }
    std::istringstream bossInput(bossData.str());
    SourceLevel bossLevel;
    require(bossLevel.read(bossInput, error), "level-two boss fixture loads");
    SourceScene bossScene(bossLevel, true);
    require(bossScene.campaign(), "level two runs the source campaign loop");
    for (int i = 0; i < 40; ++i) { bossScene.tick({}); }
    require(bossScene.hero().body.grounded, "level-two boss fixture hero settles on the floor");
    require(bossScene.spawnBoss(), "bigrole1 joins the fight");
    const SourceEnemy* boss = bossScene.bossEnemy();
    require(boss && boss->kind == bigRoleType(1) && boss->maxHp == 1500 && boss->actor.body.hp == 1500,
            "bigrole1.initThis sets the 1500 hp boss profile");
    require(boss->actor.hitLeft == -70 && boss->actor.hitRight == 70 &&
            boss->actor.hitTop == -150 && boss->actor.hitBottom == -10,
            "bigrole1 uses its widened beHit box");
    const int bossId = boss->id;
    require(bossScene.damageEnemy(bossId, 1500), "the boss takes lethal damage");
    for (int i = 0; i < 40; ++i) { bossScene.tick({}); }
    require(bossScene.bossEnemy() == nullptr, "bigrole1 delThis runs at dead picture 15");
    require(bossScene.items().size() == 10, "bigrole1 drops nine normal items and one equipment");
    int bossEquipment = 0;
    for (const auto& item : bossScene.items()) {
        if (item.kind == SourceItemKind::Equipment) {
            ++bossEquipment;
            require(item.id == 102 || item.id == 202 || item.id == 502 || item.id == 602,
                    "bigrole1 SItem drops use its four equipment ids");
            require(item.equip.randomProps.size() <= 3, "bigrole1 SItem drops roll three property attempts");
        }
    }
    require(bossEquipment == 1, "the boss always ends its drop sequence with one equipment item");

    // fightMain.checkOver/gameOver(false): the hero dies, delThis runs on dead
    // frame 20, the Defeat event freezes dealGame and overBoard takes over.
    SourceScene defeat(campaignLevel, true);
    for (int i = 0; i < 210; ++i) { defeat.tick({false, true}); }
    require(defeat.hero().body.grounded, "defeat fixture hero settles on the floor");
    defeat.damageHero(9999);
    require(defeat.hero().body.hp == 0, "lethal damage empties the hero hp bar");
    int deathTick = -1, defeatTick = -1;
    for (int i = 0; i < 40 && defeatTick < 0; ++i) {
        defeat.tick({});
        if (deathTick < 0 && defeat.hero().action == SourceAction::Dead) { deathTick = i; }
        for (const auto& event : defeat.events()) {
            if (event.type == SourceEventType::Defeat) { defeatTick = i; }
        }
    }
    require(deathTick >= 0, "a grounded lethal hit starts the original dead movie");
    require(defeatTick >= 0 && defeat.defeated(), "delThis starts gameOver after the dead movie");
    require(defeatTick - deathTick == 20, "mainrole delThis runs on dead frame 20");
    const std::uint32_t frozenTick = defeat.ticks();
    for (int i = 0; i < 20; ++i) { defeat.tick({false, true}); }
    require(defeat.ticks() == frozenTick, "gameOver stops the fight frame loop");
    require(defeat.events().empty(), "the frozen fight does not repeat the defeat event");

    SourceScene scene(level);
    require(scene.hero().body.hp == 285 && feet(scene.hero().body) == 100, "starter warrior source attributes and spawn");
    for (int i = 0; i < 40; ++i) { scene.tick({}); }
    require(feet(scene.hero().body) == 360 && scene.hero().body.grounded, "source gravity settles on source floor line");
    scene.tick({false, false, true, false});
    require(feet(scene.hero().body) == 333 && scene.hero().body.vy == -27, "jump applies gravity in the same tick");
    for (int i = 0; i < 40; ++i) { scene.tick({}); }
    require(feet(scene.hero().body) == 360, "original jump returns to floor");

    scene.reset();
    for (int i = 0; i < 40; ++i) { scene.tick({}); }
    for (int i = 0; i < 50; ++i) { scene.tick({false, true}); }
    scene.tick({false, false, false, true});
    require(scene.hero().displayPhase == 0 && scene.hero().hitTicks == 0, "attack acceptance displays phase zero with no hit");
    scene.tick({false, false, false, false, false, true});
    require(scene.hero().displayPhase == 1 && scene.hits() == 0, "attack phase one has no damage");
    scene.tick({false, false, false, false, false, true});
    require(scene.hero().displayPhase == 2 && scene.hero().hitTicks == 3 && scene.hits() == 0, "phase two emits hitbox after hit check");
    scene.tick({false, false, false, false, false, true});
    require(scene.hits() == 1 && (scene.target().body.hp == 79 || scene.target().body.hp == 80), "first damage occurs on attack tick three");
    require(scene.hero().mp == 25 && scene.maxMp() == 25, "hit MP gain clamps at max MP");
    scene.tick({false, false, false, false, false, true});
    const int frozenPhase = scene.hero().phase;
    const int frozenTimer = scene.hero().hitTicks;
    scene.tick({false, false, false, false, false, true});
    scene.tick({false, false, false, false, false, true});
    require(scene.hero().phase == frozenPhase && scene.hero().hitTicks == frozenTimer, "two hitstop ticks freeze action and hit timers");
    for (int i = 0; i < 40; ++i) { scene.tick({false, false, false, false, false, true}); }
    require(scene.hits() == 1, "holding attack does not auto-repeat");

    // allrole.beHit plays "behit1" only for hitLight "lh1" and "behit2"
    // otherwise. mainrole1/mainrole2 attack1 passes lh3, attack2/attack4 lh2,
    // while rollattack and skill2_3 omit param12 and keep the lh1 default.
    auto collectHitLight = [](SourceScene& target, const InputFrame& frame, int ticks) {
        int light = 0;
        for (int i = 0; i < ticks && light == 0; ++i) {
            target.tick(frame);
            for (const auto& event : target.events()) {
                if (event.type == SourceEventType::Hit) { light = event.light; }
            }
        }
        return light;
    };
    SourceScene lightScene(level);
    for (int i = 0; i < 40; ++i) { lightScene.tick({}); }
    for (int i = 0; i < 50; ++i) { lightScene.tick({false, true}); }
    lightScene.tick({false, false, false, true});
    InputFrame attackHeld; attackHeld.attackHeld = true;
    require(collectHitLight(lightScene, attackHeld, 12) == 3,
            "attack1 reports lh3 so the victim plays behit2");

    SourceScene rollLight(level);
    rollLight.giveExperience(1950); // level 7
    for (int i = 0; i < 40; ++i) { rollLight.tick({}); }
    for (int i = 0; i < 50; ++i) { rollLight.tick({false, true}); }
    InputFrame rollKey; rollKey.fast2 = true;
    rollLight.tick(rollKey);
    require(rollLight.hero().action == SourceAction::RollAttack, "fastSkill 2 starts the roll hit window");
    require(collectHitLight(rollLight, {}, 40) == 1,
            "rollattack keeps the default lh1 and plays behit1");

    // allrole.addHitLight spawns the lhN flash at the centre of the attacker's
    // hit box and the victim's beHit box; lightdealer advances it one frame
    // per fight frame and removes it at totalFrames.
    SourceScene flashScene(level);
    for (int i = 0; i < 40; ++i) { flashScene.tick({}); }
    for (int i = 0; i < 50; ++i) { flashScene.tick({false, true}); }
    flashScene.tick({false, false, false, true});
    SourceLight hitFlash;
    SourceHitWord hitWord;
    bool sawFlash = false;
    for (int i = 0; i < 12 && !sawFlash; ++i) {
        flashScene.tick(attackHeld);
        for (const auto& light : flashScene.lights()) {
            if (light.kind == SourceLightKind::Lh3) { hitFlash = light; sawFlash = true; }
        }
        if (sawFlash && !flashScene.hitWords().empty()) { hitWord = flashScene.hitWords().front(); }
    }
    require(sawFlash && hitFlash.world && hitFlash.x > 0 && hitFlash.y > 0 && hitFlash.frame == 0,
            "attack1's lh3 hit light spawns at the overlap centre");
    // worddealer.addWord: the enemy victim shows the w1 damage number at the
    // flash point minus (80,100) for its 20 fight frames.
    require(hitWord.value > 0 && hitWord.style == SourceWordStyle::W1 && hitWord.digits >= 1 &&
            hitWord.x == hitFlash.x - 80 && hitWord.y == hitFlash.y - 100 && hitWord.ticks == 20,
            "the hit also spawns the w1 damage number under hitShowLoader");
    const int wordX = hitWord.x, wordY = hitWord.y;
    flashScene.tick({});
    require(!flashScene.hitWords().empty() &&
            flashScene.hitWords().front().x == wordX + hitWord.dx &&
            flashScene.hitWords().front().y == wordY + hitWord.dy &&
            flashScene.hitWords().front().ticks == 19,
            "wordcell drifts one pixel per axis and counts down each fight frame");
    const int flashTicks = sourceLightFrameData(SourceLightKind::Lh3).frames;
    for (int i = 0; i < flashTicks; ++i) { flashScene.tick({}); }
    bool flashGone = true;
    for (const auto& light : flashScene.lights()) { flashGone = flashGone && light.kind != SourceLightKind::Lh3; }
    require(flashGone, "the hit light is removed at totalFrames");

    SourceScene combo(level);
    for (int i = 0; i < 40; ++i) { combo.tick({}); }
    for (auto expected : {SourceAction::Attack1, SourceAction::Attack1, SourceAction::Attack1, SourceAction::Attack2, SourceAction::Attack3}) {
        combo.tick({false, false, false, true});
        require(combo.hero().action == expected, "combo selection uses pre-increment count");
        for (int i = 0; i < 11; ++i) { combo.tick({}); }
    }

    // mainrole.combMoveObj: a second direction tap within ten ticks doubles
    // run speed at level 2 and makes the next ground attack the attack3 launcher.
    SourceScene comboMove(level);
    comboMove.giveExperience(150); // level 3
    for (int i = 0; i < 40; ++i) { comboMove.tick({}); }
    InputFrame right; right.right = true;
    comboMove.tick(right);
    comboMove.tick({});
    comboMove.tick(right);
    require(comboMove.hero().moveNum == 1 && comboMove.hero().body.vx == 10,
            "a repeated direction tap doubles run speed at level two or above");
    // actdealer.dealCtrl picks "run" at |nowSpeedX| >= 10; mainrole1/2 dealPic
    // then reuses the walk pictures with a two-phase step instead of four.
    require(comboMove.hero().action == SourceAction::Run, "speed 10 on the floor selects the source run action");
    int runPrevious = comboMove.hero().spriteFrame;
    int runChanges = 0;
    for (int i = 0; i < 8; ++i) {
        comboMove.tick(right);
        if (comboMove.hero().spriteFrame != runPrevious) { ++runChanges; runPrevious = comboMove.hero().spriteFrame; }
    }
    require(comboMove.hero().action == SourceAction::Run && runChanges == 4,
            "run cycles the four walk pictures every two phases");
    SourceScene walkRate(level);
    for (int i = 0; i < 40; ++i) { walkRate.tick({}); }
    walkRate.tick(right);
    int walkPrevious = walkRate.hero().spriteFrame;
    int walkChanges = 0;
    for (int i = 0; i < 8; ++i) {
        walkRate.tick(right);
        if (walkRate.hero().spriteFrame != walkPrevious) { ++walkChanges; walkPrevious = walkRate.hero().spriteFrame; }
    }
    require(walkRate.hero().action == SourceAction::Walk && walkChanges == 2,
            "a level-one walk keeps the four-phase picture step");
    InputFrame launch; launch.right = true; launch.attackPressed = true;
    comboMove.tick(launch);
    require(comboMove.hero().action == SourceAction::Attack3 && !comboMove.hero().body.grounded &&
            comboMove.hero().body.vy < 0,
            "a moving combo launches with attack3 and upward speed");

    SourceScene comboLow(level);
    comboLow.giveExperience(50); // level 2, below the attack3 combo threshold
    for (int i = 0; i < 40; ++i) { comboLow.tick({}); }
    comboLow.tick(right); comboLow.tick({}); comboLow.tick(right);
    comboLow.tick(launch);
    require(comboLow.hero().action == SourceAction::Attack1 && comboLow.hero().body.grounded,
            "moving attacks below level three stay on the normal combo");

    // mainrole2.as / lineskill.as ms1mc: mage stats, delayed staff swing and
    // the orb's 10 px per tick travel, expiry and single-hit removal.
    SourceScene mage(level, false, true);
    require(mage.hero().body.hp == 230 && mage.maxMp() == 37, "starter mage HP/MP use mainrole2 + e801/e501 formulas");
    require(mage.hero().mAtt == 20 && mage.hero().mDef == 2 && mage.hero().pAtt == 0,
            "starter mage equipment gives mAtt 20/mDef 2 and no physical attack");
    for (int i = 0; i < 40; ++i) { mage.tick({}); }
    for (int i = 0; i < 30; ++i) { mage.tick({false, true}); }
    mage.tick({false, false, false, true});
    for (int i = 0; i < 6; ++i) { mage.tick({false, false, false, false, false, true}); }
    require(mage.projectiles().size() == 1 && mage.projectiles()[0].frame == 1,
            "mage attack1 phase six spawns the ms1mc orb and advances one frame");
    const int orbX = mage.projectiles()[0].x;
    for (int i = 0; i < 2; ++i) { mage.tick({false, false, false, false, false, true}); }
    require(mage.projectiles().size() == 1 && mage.projectiles()[0].x == orbX + 20,
            "ms1mc travels ten pixels per tick in the facing direction");
    for (int i = 0; i < 24; ++i) { mage.tick({}); }
    require(mage.hits() == 1 && mage.projectiles().empty() && mage.target().body.hp < 100,
            "ms1mc hits the training target once and is removed");

    SourceScene mageLow(level, false, true);
    for (int i = 0; i < 40; ++i) { mageLow.tick({}); }
    mageLow.tick({false, false, false, true, false, false, true, false});
    require(mageLow.hero().action == SourceAction::Attack1 && mageLow.hero().mp == mageLow.maxMp(),
            "attack4 is gated by level five and does not spend MP below it");
    SourceScene mageRoll(level, false, true);
    for (int i = 0; i < 40; ++i) { mageRoll.tick({}); }
    mageRoll.tick({false, false, false, true, true, false, false, false});
    require(mageRoll.hero().action != SourceAction::RollAttack && mageRoll.hero().mp == mageRoll.maxMp(),
            "rollattack is gated by level seven and does not spend MP below it");

    SourceScene attack4(level, false, true);
    attack4.giveExperience(700); // levels 1->5: 50+100+200+350
    require(attack4.growth().level() == 5 && attack4.hero().body.hp == attack4.growth().maxHp() &&
            attack4.hero().mp == attack4.maxMp(),
            "experience levels the mage and refills HP/MP to the new maximum");
    // mainrole.levelUp adds the "lvup" sound; the platform forwards the event.
    bool levelUpEvent = false;
    for (const auto& event : attack4.events()) { levelUpEvent |= event.type == SourceEventType::LevelUp; }
    require(levelUpEvent, "level up emits the lvup sound event");
    require(attack4.hero().specialLight.kind == SourceLightKind::Lvup && attack4.hero().specialLight.frame == 0,
            "level up attaches the llvup special light on its first frame");
    for (int i = 0; i < 40; ++i) { attack4.tick({}); }
    require(attack4.hero().specialLight.kind == SourceLightKind::None,
            "the llvup special light is removed at its totalFrames");

    // mainrole.checkNewSkill -> fightMain.showTip("stN",1): levels 2/3/5/7/10/
    // 15/20 show a banner; the career split only applies at 5/7/15/20.
    auto tipIds = [](const SourceScene& scene) {
        std::vector<int> ids;
        for (const auto& event : scene.events()) {
            if (event.type == SourceEventType::Tip) { ids.push_back(event.id); }
        }
        return ids;
    };
    SourceScene tipTwo(level);
    tipTwo.giveExperience(50); // level 2
    require(tipIds(tipTwo) == std::vector<int>{1}, "level two shows the st1 banner");
    SourceScene tipWarrior(level);
    tipWarrior.giveExperience(108050); // levels 1->20
    require(tipIds(tipWarrior) == std::vector<int>({1, 2, 3, 4, 5, 6, 7}),
            "warrior banners follow st1/st2/st3/st4/st5/st6/st7 up to level twenty");
    SourceScene tipMage(level, false, true);
    tipMage.giveExperience(108050);
    require(tipIds(tipMage) == std::vector<int>({1, 2, 8, 9, 5, 10, 11}),
            "mage banners follow st1/st2/st8/st9/st5/st10/st11 up to level twenty");
    SourceScene tipNine(level);
    tipNine.giveExperience(24050); // level 14, never crosses fifteen
    require(tipIds(tipNine) == std::vector<int>({1, 2, 3, 4, 5}),
            "levels without checkNewSkill entries emit no banner");
    attack4.tick({false, false, false, true, false, false, true, false});
    require(attack4.hero().action == SourceAction::Attack4 && attack4.hero().mp == attack4.maxMp() - 10,
            "level five mage spends ten MP on up+attack and enters attack4");

    SourceScene warriorAttack4(level);
    warriorAttack4.giveExperience(700);
    for (int i = 0; i < 40; ++i) { warriorAttack4.tick({}); }
    warriorAttack4.tick({false, false, false, true, false, false, true, false});
    require(warriorAttack4.hero().action == SourceAction::Attack4 && warriorAttack4.hero().mp == warriorAttack4.maxMp() - 10,
            "level five warrior also spends ten MP on up+attack attack4");

    SourceScene roll(level, false, true);
    roll.giveExperience(1950); // levels 1->7
    for (int i = 0; i < 40; ++i) { roll.tick({}); }
    roll.tick({false, false, false, true, true, false, false, false});
    require(roll.hero().action == SourceAction::RollAttack && roll.hero().mp == roll.maxMp() - 20,
            "level seven mage spends twenty MP on jump+attack and enters rollattack");

    // fightMain.as keyArr[7..10] fastSkill("1".."4") and keyArr[6] runskill.
    SourceScene fastAttack(level);
    fastAttack.giveExperience(700); // level 5
    for (int i = 0; i < 40; ++i) { fastAttack.tick({}); }
    InputFrame fastOne; fastOne.fast1 = true;
    fastAttack.tick(fastOne);
    require(fastAttack.hero().action == SourceAction::Attack4 && fastAttack.hero().mp == fastAttack.maxMp() - 10,
            "fastSkill 1 enters attack4 without the up direction");
    SourceScene fastRoll(level);
    fastRoll.giveExperience(1950); // level 7
    for (int i = 0; i < 40; ++i) { fastRoll.tick({}); }
    InputFrame fastTwo; fastTwo.fast2 = true;
    fastRoll.tick(fastTwo);
    require(fastRoll.hero().action == SourceAction::RollAttack && fastRoll.hero().mp == fastRoll.maxMp() - 20,
            "fastSkill 2 enters rollattack and grants its no-hit window");
    require(fastRoll.hero().body.invulnerableTicks == 28, "warrior rollattack protects for 28 ticks");

    SourceScene skillWarrior(level);
    skillWarrior.giveExperience(33050); // level 15
    for (int i = 0; i < 40; ++i) { skillWarrior.tick({}); }
    InputFrame skillKey; skillKey.skillHeld = true;
    skillWarrior.tick(skillKey);
    require(skillWarrior.hero().action == SourceAction::Skill1 && skillWarrior.hero().mp == skillWarrior.maxMp() - 20,
            "level fifteen warrior spends twenty MP on runskill skill1");
    bool skill3Event = false;
    for (const auto& event : skillWarrior.events()) { skill3Event |= event.type == SourceEventType::Skill3; }
    require(skill3Event, "warrior skill1 phase zero emits the skill3 sound event");
    require(skillWarrior.hero().body.vx == 20 * skillWarrior.hero().body.facing,
            "warrior skill1 dashes at twenty pixels per tick");
    // Hit stop pauses the action for three ticks per hit, so allow extra ticks.
    for (int i = 0; i < 30; ++i) { skillWarrior.tick(skillKey); }
    require(skillWarrior.hero().action != SourceAction::Skill1,
            "warrior skill1 ends after fifteen ticks and does not repeat while held");

    // mainrole1.skill1 phase 0 spawns the world ls4 light; phase 2 attaches
    // ls3 to the role clip. allrole.dealLight advances the attached clip in the
    // same tick, so frame 1 is the first visible role-light frame.
    SourceScene skillLights(level);
    skillLights.giveExperience(33050); // level 15
    for (int i = 0; i < 40; ++i) { skillLights.tick({}); }
    skillLights.tick(skillKey);
    require(skillLights.lights().size() == 1 &&
            skillLights.lights().front().kind == SourceLightKind::Ls4 &&
            skillLights.lights().front().world && skillLights.lights().front().frame == 0,
            "warrior skill1 spawns the world ls4 light on its first tick");
    skillLights.tick(skillKey);
    skillLights.tick(skillKey);
    require(skillLights.heroLight().kind == SourceLightKind::Ls3 && skillLights.heroLight().frame >= 1,
            "warrior skill1 phase two attaches and advances the ls3 role light");
    for (int i = 0; i < 30; ++i) { skillLights.tick(skillKey); }
    require(skillLights.heroLight().kind == SourceLightKind::None,
            "the attached attack light is removed when it reaches totalFrames");

    SourceScene attackLight(level);
    for (int i = 0; i < 40; ++i) { attackLight.tick({}); }
    InputFrame attackKey; attackKey.attackPressed = true;
    attackLight.tick(attackKey);
    attackLight.tick({});
    attackLight.tick({});
    require(attackLight.heroLight().kind == SourceLightKind::L6 && attackLight.heroLight().frame == 1,
            "warrior attack1 phase two attaches the l6 light and advances it once");

    SourceScene skillLow(level);
    skillLow.giveExperience(24050); // level 14
    for (int i = 0; i < 40; ++i) { skillLow.tick({}); }
    skillLow.tick(skillKey);
    require(skillLow.hero().action != SourceAction::Skill1 && skillLow.hero().mp == skillLow.maxMp(),
            "skill1 is gated by level fifteen and does not spend MP below it");

    SourceScene mageDash(level, false, true);
    mageDash.giveExperience(33050); // level 15
    for (int i = 0; i < 40; ++i) { mageDash.tick({}); }
    InputFrame fastThree; fastThree.fast3 = true;
    mageDash.tick(fastThree);
    require(mageDash.hero().action == SourceAction::Skill1 && mageDash.hero().mp == mageDash.maxMp() - 10 &&
            mageDash.hero().body.vx == 30 * mageDash.hero().body.facing &&
            mageDash.hero().body.invulnerableTicks == 15,
            "mage skill1 spends ten MP, dashes at thirty pixels and protects for fifteen ticks");
    require(mageDash.lights().size() == 1 &&
            mageDash.lights().front().kind == SourceLightKind::LsMove &&
            mageDash.lights().front().world,
            "mage skill1 phase zero spawns the lsmove world light");

    SourceScene warriorSlam(level);
    warriorSlam.giveExperience(108050); // level 20
    warriorSlam.giveMp(1000);
    for (int i = 0; i < 40; ++i) { warriorSlam.tick({}); }
    InputFrame fastFour; fastFour.fast4 = true;
    warriorSlam.tick(fastFour);
    require(warriorSlam.hero().action == SourceAction::Skill2 && warriorSlam.hero().mp == warriorSlam.maxMp() - 60,
            "level twenty warrior spends sixty MP on skill2");
    bool slamEvent = false;
    for (int i = 0; i < 12; ++i) {
        warriorSlam.tick({});
        for (const auto& event : warriorSlam.events()) { slamEvent |= event.type == SourceEventType::Skill4; }
    }
    require(warriorSlam.hero().action == SourceAction::Skill2 && warriorSlam.hero().skill2Falling &&
            warriorSlam.hero().lockTicks <= 20,
            "grounded warrior skill2 goes through skill2_2 into the skill2_3 slam");
    require(slamEvent, "warrior skill2_3 emits the skill4 sound event");
    require(warriorSlam.heroLight().kind == SourceLightKind::Ls5_2,
            "warrior skill2_3 attaches the ls5_2 slam light");
    if (!warriorSlam.shaking()) { warriorSlam.tick({}); }
    require(warriorSlam.shaking(), "warrior skill2_3 shake(18) jitters the camera");
    for (int i = 0; i < 40; ++i) { warriorSlam.tick({}); }
    require(!warriorSlam.shaking() && warriorSlam.shakeY() == 0,
            "shake restores the saved camera after its timer expires");

    SourceScene mageRain(level, false, true);
    mageRain.giveExperience(108050); // level 20
    mageRain.giveMp(1000);
    for (int i = 0; i < 40; ++i) { mageRain.tick({}); }
    mageRain.tick(fastFour);
    require(mageRain.hero().action == SourceAction::Skill2 && mageRain.hero().mp == mageRain.maxMp() - 100,
            "level twenty mage spends one hundred MP on skill2");
    require(mageRain.heroLight().kind == SourceLightKind::Ls8,
            "mage skill2 phase zero attaches the ls8 light");
    for (int i = 0; i < 10; ++i) { mageRain.tick({}); }
    require(mageRain.projectiles().size() >= 2 &&
            std::all_of(mageRain.projectiles().begin(), mageRain.projectiles().end(),
                        [](const SourceProjectile& projectile) { return projectile.kind == 1 && projectile.ticks > 0; }),
            "mage skill2 fires homing tar ms1mc orbs from phase eight");
    for (int i = 0; i < 10; ++i) { mageRain.tick({}); }
    require(mageRain.projectiles().size() == 12, "mage skill2 spawns one tar orb on each of phases 8 to 19");
    for (int i = 0; i < 60; ++i) { mageRain.tick({}); }
    require(mageRain.hits() > 0, "tar orbs home to the training target and deal damage");

    // tarskill.dealTar picks a random entry from the master's tarArray rather
    // than the nearest enemy. The first campaign arena spawns three l1 roles.
    SourceScene mageCampaign(campaignLevel, true, true);
    mageCampaign.giveExperience(108050); // level 20
    mageCampaign.giveMp(1000);
    for (int i = 0; i < 210; ++i) { mageCampaign.tick({false, true}); }
    require(mageCampaign.enemies().size() == 3, "mage campaign fixture spawns three tar targets");
    InputFrame campaignCast; campaignCast.fast4 = true;
    mageCampaign.tick(campaignCast);
    for (int i = 0; i < 20; ++i) { mageCampaign.tick({}); }
    std::set<int> tarTargets;
    for (const auto& projectile : mageCampaign.projectiles()) {
        if (projectile.kind == 1) { tarTargets.insert(projectile.tarTarget); }
    }
    require(tarTargets.size() > 1,
            "tar projectiles choose random tarArray targets instead of homing to the nearest enemy");

    SourceScene mageLow2(level, false, true);
    mageLow2.giveExperience(90000); // level 19
    mageLow2.giveMp(1000);
    for (int i = 0; i < 40; ++i) { mageLow2.tick({}); }
    mageLow2.tick(fastFour);
    require(mageLow2.hero().action != SourceAction::Skill2 && mageLow2.hero().mp == mageLow2.maxMp(),
            "skill2 is gated by level twenty and does not spend MP below it");

    SourceScene flying(level);
    for (int i = 0; i < 40; ++i) { flying.tick({}); }
    flying.tick({false, true, true, false});
    flying.tick({false, true, false, true});
    flying.tick({false, true}); flying.tick({false, true});
    const auto frozen = flying.hero().frozenHit;
    const int beforeX = flying.hero().body.box.x;
    flying.tick({false, true});
    require(flying.hero().body.box.x > beforeX && flying.hero().frozenHit.x == frozen.x, "airborne hitbox stays fixed in world space");

    SourceScene knockback(level);
    for (int i = 0; i < 40; ++i) { knockback.tick({}); }
    for (int i = 0; i < 50; ++i) { knockback.tick({false, true}); }
    knockback.tick({false, false, true, false});
    for (int i = 0; i < 17; ++i) { knockback.tick({}); }
    bool sawKnockbackAir = false;
    knockback.tick({false, false, false, true});
    for (int step = 0; step < 60; ++step) {
        knockback.tick({});
        sawKnockbackAir |= !knockback.target().body.grounded && knockback.target().body.vx != 0;
    }
    require(sawKnockbackAir && knockback.target().body.grounded && knockback.target().body.vx == 0,
            "jump-attack knockback ends at the floor instead of sliding through hurt lock");

    // mrEquipDealer.ALL_EQUIP_PRO and itemEquip.randomPro.
    require(kEquipDefinitions.size() == 54, "equipment table holds every mrEquipDealer entry");
    const EquipDefinition* sword = equipmentDefinition(101);
    require(sword && sword->rootPro[0] == 20 && sword->addPro[0] == 3 &&
            sword->ranPro[0] == 2 && sword->ranPro[4] == 5 && sword->ranPro[5] == 2,
            "equipment definition reads root, per-enhance and random stats");
    require(equipmentDefinition(104) && equipmentDefinition(906), "late equipment ids resolve");
    std::vector<Equipment> gear{{101, 0, {}}, {401, 0, {}}};
    EquipStats gearStats = equipmentStats(gear);
    require(gearStats[EquipStat::PAtt] == 20 && gearStats[EquipStat::PDef] == 2 &&
            gearStats[EquipStat::Hp] == 100 && gearStats[EquipStat::Mp] == 0,
            "warrior starter 101/401 produces the original attack, defense and hp");
    gear[0].enhance = 3;
    gear[0].randomProps.push_back(EquipStat::PAtt);
    gearStats = equipmentStats(gear);
    require(gearStats[EquipStat::PAtt] == 20 + 3 * 3 + 2 && gearStats[EquipStat::PDef] == 2,
            "enhancement adds addPro per level and random properties add ranPro once");
    require(rollEquipmentProperty(0) == EquipStat::PAtt && rollEquipmentProperty(1) == EquipStat::MAtt &&
            rollEquipmentProperty(2) == EquipStat::PDef && rollEquipmentProperty(3) == EquipStat::MDef &&
            rollEquipmentProperty(4) == EquipStat::Hp && rollEquipmentProperty(5) == EquipStat::Mp,
            "itemEquip.checkNum maps rolls zero through five to the six stats");
    require(rollEquipmentProperty(6) == EquipStat::None && rollEquipmentProperty(9) == EquipStat::None,
            "itemEquip.checkNum discards rolls six through nine");
    Equipment rolled{102, 0, {}};
    int rolls[] = {0, 6, 5};
    int rollIndex = 0;
    rollEquipmentProperties(rolled, 3, [&rollIndex, &rolls] { return unsigned(rolls[rollIndex++]); });
    require(rolled.randomProps.size() == 2 && rolled.randomProps[0] == EquipStat::PAtt &&
            rolled.randomProps[1] == EquipStat::Mp, "random properties skip empty rolls");
    require(equipmentGemKind(101) == 2001 && equipmentGemKind(102) == 2001 &&
            equipmentGemKind(105) == 2002 && equipmentGemKind(906) == 2002,
            "item ids ending 1-4 use gem 2001 and ids ending 5-9 use gem 2002");
    Equipment enhanceTarget{101, 0, {}};
    EnhanceCheck check = equipmentEnhanceCheck(enhanceTarget, 3, false, false);
    require(check.allowed && check.rate == 60, "three matching gems give sixty percent at level zero");
    check = equipmentEnhanceCheck(enhanceTarget, 3, false, true);
    require(check.rate == 80, "the luck gem adds twenty percent");
    enhanceTarget.enhance = 4;
    check = equipmentEnhanceCheck(enhanceTarget, 2, false, false);
    require(check.rate == 8, "enhancement rate divides by the current item level plus one");
    check = equipmentEnhanceCheck(enhanceTarget, 2, true, false);
    require(!check.allowed && check.rate == 0, "a wrong gem blocks enhancement");
    require(!equipmentEnhanceable(Equipment{101, 5, {}}), "equipment at level five cannot be enhanced");
    Equipment success{101, 0, {}};
    EnhanceResult result = enhanceEquipment(success, 1, false, false, false, 0);
    require(result.attempted && result.success && success.enhance == 1 && !result.destroyed,
            "a roll below the rate raises the enhancement level");
    Equipment failure{101, 0, {}};
    result = enhanceEquipment(failure, 1, false, false, false, 99);
    require(result.attempted && !result.success && result.destroyed && failure.enhance == 0,
            "a failed enhancement destroys the item without the wish gem");
    Equipment wished{101, 0, {}};
    result = enhanceEquipment(wished, 1, false, false, true, 99);
    require(result.attempted && !result.success && !result.destroyed && wished.enhance == 0,
            "the wish gem preserves the item after a failed enhancement");

    // mainrole1/mainrole2 climb action uses picArray[22]/[23].
    SourceScene climber(readFixture(6));
    InputFrame climb;
    climb.up = true;
    for (int i = 0; i < 4; ++i) { climber.tick(climb); }
    require(climber.hero().climbing, "holding up on a ladder enters the climb site");
    std::set<int> climbFrames;
    for (int i = 0; i < 12; ++i) { climber.tick(climb); climbFrames.insert(climber.hero().spriteFrame); }
    require(climbFrames.count(22) && climbFrames.count(23),
            "climb cycles the two original ladder poses instead of standing frames");

    // Knapsack equip and GoodsConsolidate bag rules.
    SourceScene bag(level);
    require(bag.addToInventory(Equipment{102, 0, {EquipStat::PAtt}}) && bag.inventory().size() == 1,
            "equipment drops enter the bag with their random property");
    const auto* newSword = equipmentDefinition(102);
    require(bag.equipInventory(0) && bag.inventory().size() == 1 && bag.inventory()[0].id == 101,
            "equipping a weapon returns the previous weapon to the bag");
    require(bag.hero().pAtt == newSword->rootPro[0] + newSword->ranPro[0] && bag.equipment()[0].id == 102,
            "equipping recalculates dealPro with the new weapon and its random property");
    bag.addMaterial(2002);
    SourceScene::EnhanceRequest wrongGem;
    wrongGem.matchingGems = 0; wrongGem.wrongGem = true;
    EnhanceResult bagResult = bag.enhanceInventory(0, wrongGem);
    require(!bagResult.attempted && bag.materialCount(2002) == 1 && bag.inventory().size() == 1,
            "a wrong gem blocks the attempt and consumes nothing");
    bag.addMaterial(2001, 10);
    SourceScene::EnhanceRequest valid;
    valid.matchingGems = 1;
    const int enhanceBefore = bag.inventory()[0].enhance;
    bagResult = bag.enhanceInventory(0, valid);
    require(bagResult.attempted && bagResult.rate == 20,
            "one matching gem at level zero gives a twenty percent attempt");
    if (bagResult.success) {
        require(bag.inventory()[0].enhance == enhanceBefore + 1 && bag.materialCount(2001) == 9,
                "success raises the bag item level and consumes the matching gem");
    } else {
        require(bagResult.destroyed && bag.inventory().empty() && bag.materialCount(2001) == 9,
                "failure without the wish gem destroys the item and consumes the matching gem");
    }

    // Dropped-item pickup: item.beGet within 30 px applies getExp,
    // getNewEquip/material storage, and a collected item fades for eight ticks.
    SourceScene pickup(level, true);
    for (int i = 0; i < 40; ++i) { pickup.tick({}); }
    const int pickupX = pickup.hero().body.box.x + pickup.hero().body.box.w / 2;
    const int pickupY = pickup.hero().body.box.y + pickup.hero().body.box.h;
    const int expBefore = pickup.growth().experience();
    pickup.spawnPreviewItem(SourceItemKind::ExpSmall, 0, pickupX, pickupY);
    pickup.spawnPreviewItem(SourceItemKind::Material, 2003, pickupX, pickupY);
    pickup.spawnPreviewItem(SourceItemKind::Equipment, 101, pickupX, pickupY);
    pickup.tick({});
    require(pickup.growth().experience() == expBefore + 20, "exp items give their original 20 experience");
    require(pickup.materialCount(2003) == 1, "gem items enter the 50-slot material list");
    require(pickup.inventory().size() == 1 && pickup.inventory()[0].id == 101,
            "equipment items enter the bag with their id");
    for (int i = 0; i < 8; ++i) { pickup.tick({}); }
    require(pickup.items().empty(), "collected items are removed after the eight-tick fade");

    SourceScene mana(level, true, true);
    for (int i = 0; i < 40; ++i) { mana.tick({}); }
    mana.giveMp(-9999);
    require(mana.hero().mp == 0, "mp can be drained before an mp item test");
    const int manaX = mana.hero().body.box.x + mana.hero().body.box.w / 2;
    const int manaY = mana.hero().body.box.y + mana.hero().body.box.h;
    mana.spawnPreviewItem(SourceItemKind::MpBig, 0, manaX, manaY);
    mana.tick({});
    require(mana.hero().mp == mana.maxMp(), "mpb restores 100 mp clamped to the class maximum");

    // 双人:P1/P2 各自的背包与装备栏独立。P2 捡到的装备只进 inventory(1),
    // P2 换装只改 hero2_ 的攻击力,P1 的背包/属性不受影响。
    {
        SourceScene coop(level, true);
        coop.setCoop(true);
        const int p1Att = coop.hero().pAtt;
        const int p2Att = coop.hero2().pAtt;
        require(coop.equipment(0).size() == 2 && coop.equipment(1).size() == 2,
                "both heroes start with their own weapon and dress");
        require(coop.inventory(0).empty() && coop.inventory(1).empty(),
                "both bags start empty in co-op");
        // 单人调用签名(无 owner)依然落在 P1 的背包上。
        require(coop.addToInventory(Equipment{103, 0, {}}), "P1 bag accepts a drop");
        require(coop.addToInventory(Equipment{203, 0, {}}, 1), "P2 bag accepts a drop");
        require(coop.inventory(0).size() == 1 && coop.inventory(1).size() == 1,
                "drops land in the picking hero's bag only");
        require(coop.inventory(0)[0].id == 103 && coop.inventory(1)[0].id == 203,
                "each bag keeps its own item id");
        require(coop.equipInventory(0, 1), "P2 can equip from its own bag");
        require(coop.hero2().pAtt > p2Att, "P2 equipping a stronger weapon raises its attack");
        require(coop.hero().pAtt == p1Att, "P2 equipping never changes P1 attack");
        require(coop.equipment(0).size() == 2 && coop.equipment(1).size() == 2,
                "equip swaps within the same hero's slots");
        require(!coop.inventory(1).empty() && coop.inventory(1).back().id == 101,
                "the replaced weapon returns to P2's bag");
        require(coop.inventory(0).size() == 1 && coop.inventory(0)[0].id == 103,
                "P1's bag is untouched by P2's equip");
        // 快照往返保留 P2 的装备栏,并重算 P2 的攻击力。
        std::vector<std::uint8_t> snap;
        coop.captureSnapshot(snap);
        SourceScene mirror(level, true);
        mirror.setCoop(true);
        require(mirror.applySnapshot(snap), "co-op snapshot applies with P2 gear");
        require(mirror.hero2().pAtt == coop.hero2().pAtt, "snapshot restores P2 attack from gear");
        require(mirror.inventory(1).size() == coop.inventory(1).size() &&
                mirror.inventory(1).back().id == coop.inventory(1).back().id,
                "snapshot restores P2 bag contents");
        // 经验归属(反编译 leftExp/curTar):谁击杀谁得,不共享。经验道具也只给
        // 拾取的那位主角。
        {
            SourceScene exp(level, true);
            exp.setCoop(true);
            for (int i = 0; i < 40; ++i) { exp.tick({}); }
            const int p1Exp0 = exp.growth().experience(), p2Exp0 = exp.growth2().experience();
            require(exp.growth2().level() == 1, "P2 starts at level 1 so a 500 exp item is measurable");
            // 在 P2 脚边放一颗 expb:只有 P2 够得到(P1 在 30px 外)。
            const int hx2 = exp.hero2().body.box.x + exp.hero2().body.box.w / 2;
            const int hy2 = exp.hero2().body.box.y + exp.hero2().body.box.h;
            const int hx1 = exp.hero().body.box.x + exp.hero().body.box.w / 2;
            require(std::abs(hx1 - hx2) > 30, "P1 is out of pickup range beside P2 for the item test");
            exp.spawnPreviewItem(SourceItemKind::ExpBig, 0, hx2, hy2); // 与 P2 同水平高度(两者地面 y 一致)
            // 纯经验测试:排除升级奖励/道具影响,先记下 tick 前后差值即可。
            exp.tickCoop(PlayerInputs{});
            require(exp.growth2().level() == 4 && exp.growth().level() == 1,
                    "an exp item only levels up the hero who picks it up");
            require(exp.growth2().experience() == p2Exp0 + 500 - 50 - 100 - 200 &&
                    exp.growth().experience() == p1Exp0,
                    "an exp item grants experience only to the hero who picks it up");
        }
    }

    // Pet rows: SprtieXml display stats, petrole battle stats, family keys and
    // the specialLevel/petEvolve transition at level 10.
    require(petFamily(10101) == 1 && petFamily(10201) == 2 && petFamily(10303) == 3,
            "pet families come from the hundreds digit of the form id");
    require(petSheetStats(10201, 3).hp == 375 && petBattleStats(10201, 3).hp == 360,
            "petrole2_1 uses its own hp growth while the panel shows the XML row");
    Pet evolving{10101, 1, 0};
    int evolutionExp = 0;
    for (int petLevel = 1; petLevel < 10; ++petLevel) { evolutionExp += petExpToNextLevel(petLevel); }
    require(petGainExperience(evolving, evolutionExp) && evolving.id == 10102 && evolving.level == 10 &&
            evolving.exp == 0, "level 10 evolves the first family form through petEvolve");
    Pet capped{10103, kPetMaxLevel, 0};
    require(!petGainExperience(capped, 50000) && capped.level == kPetMaxLevel,
            "experience stops at the original level 30 cap");

    // Local save: growth, equipped gear, bag order and material stacks.
    SourceScene saved(level);
    saved.giveExperience(5000);
    saved.addToInventory(Equipment{102, 1, {EquipStat::MDef}});
    saved.addToInventory(Equipment{402, 0, {EquipStat::Hp}});
    saved.equipInventory(0);
    saved.addMaterial(2001, 3);
    saved.addMaterial(2005, 1);
    require(saved.addPet(Pet{10101, 12, 40}), "a pet is stored through mainrole.checkNewPet");
    require(!saved.addPet(Pet{10102, 1, 0}), "a second pet of the same family is rejected");
    require(saved.addPet(Pet{10201, 3, 210}), "another pet family fits in the 16-slot bag");
    require(saved.setActivePet(1), "PAT_WORK selects a pet");
    const SaveGame snapshot = saved.saveGame();
    SaveGame parsedSave;
    require(parseSavePayload(savePayload(snapshot), parsedSave),
            "save payload parses back into the same schema");
    require(parsedSave.level == saved.growth().level() && parsedSave.experience == saved.growth().experience() &&
            parsedSave.equipped.size() == 2 && parsedSave.bag.size() == 2 && parsedSave.materials.size() == 4 &&
            parsedSave.pets.size() == 2 && parsedSave.pets[0].id == 10101 && parsedSave.pets[0].level == 12 &&
            parsedSave.pets[0].exp == 40 && parsedSave.activePet == 1,
            "save payload keeps growth, equipment, materials and pets");
    SourceScene restored(level);
    require(restored.applySaveGame(parsedSave), "a matching-career scene applies the save");
    require(restored.growth().level() == saved.growth().level() &&
            restored.hero().body.hp == saved.hero().body.hp &&
            restored.hero().pAtt == saved.hero().pAtt && restored.hero().pDef == saved.hero().pDef,
            "loading restores growth and equipped attributes");
    require(restored.inventory().size() == saved.inventory().size() &&
            restored.inventory()[0].id == saved.inventory()[0].id &&
            restored.inventory()[0].enhance == saved.inventory()[0].enhance &&
            restored.materials() == saved.materials() && restored.pets().size() == 2 &&
            restored.pets()[1].id == 10201 && restored.activePet() == 1,
            "loading preserves bag order, enhancement, materials and pets");
    std::string oldSave = savePayload(snapshot);
    oldSave = oldSave.substr(0, oldSave.find("pets "));
    SaveGame oldParsed;
    require(parseSavePayload(oldSave, oldParsed) && oldParsed.pets.empty() && oldParsed.activePet == -1,
            "slots written before the pet section still parse");
    SourceScene wrongCareer(level, false, true);
    require(!wrongCareer.applySaveGame(parsedSave), "a save cannot be loaded into the other career");

    // Main.helpMc frames 1-3 and helpPrev/helpNext wraparound.
    HelpBrowser help;
    require(!help.open() && help.page() == 1, "help starts closed on page 1");
    help.show();
    require(help.open() && help.page() == 1, "help opens on page 1");
    help.prev();
    require(help.page() == 3, "help prev wraps to the last page");
    help.next();
    require(help.page() == 1, "help next wraps back to page 1");
    help.setPage(2);
    help.next();
    help.next();
    require(help.page() == 1, "help next wraps after the last page");
    help.close();
    require(!help.open(), "help back closes the panel");
    help.reset();
    require(!help.open() && help.page() == 1, "help reset returns to the initial state");

    SourceScene first(level), second(level);
    for (int i = 0; i < 7200; ++i) {
        InputFrame input{i % 160 > 100, i % 160 < 80, i % 60 == 0, i % 12 == 0};
        first.tick(input); second.tick(input);
        require(first.stateHash() == second.stateHash(), "source scene deterministic replay includes RNG and timers");
    }
    std::printf("PASS source scene: 7200-tick hash=%016llx; point collision, source timing, hitstop and combo\n",
                static_cast<unsigned long long>(first.stateHash()));
}
