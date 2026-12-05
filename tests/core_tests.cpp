#include "engine/fixed_clock.hpp"
#include "engine/pause_state.hpp"
#include "game/village.hpp"
#include "game/progress.hpp"
#include "game/role_selection.hpp"
#include "game/entry_menu.hpp"
#include "game/level1_waves.hpp"
#include "game/battle.hpp"
#include "game/save_game.hpp"
#include "game/map_progress.hpp"
#include "game/input_mapping.hpp"
#include "game/settings.hpp"
#include "game/save_compress.hpp"
#include "game/save_repository.hpp"
#include "platform/audio_limit.hpp"

#include <cstdio>
#include <cstdlib>
#include <algorithm>
#include <fstream>

using namespace heroroad;

void check(bool condition, const char* message) {
    if (!condition) { std::fprintf(stderr, "FAIL: %s\n", message); std::exit(1); }
}

int main(int argc, char** argv) {
    RoleSelection role;
    check(!role.female() && role.appearance() == 1 && !role.mage(), "character creation source defaults");
    role.setFemale(true); role.setAppearance(4); role.setMage(true); role.setAppearance(5);
    check(role.female() && role.appearance() == 4 && role.mage(), "character creation rejects unsupported appearance index");
    // The mixer sums overlapping clips in 32-bit and soft-limits the result;
    // hard clipping was audible as a crackle when an attack sound and the
    // jump-attack sound overlapped.
    check(audioSoftLimit(0) == 0 && audioSoftLimit(12345) == 12345 &&
          audioSoftLimit(-kAudioLimitKnee) == -kAudioLimitKnee, "audio limiter passes quiet samples unchanged");
    check(audioSoftLimit(32767) > kAudioLimitKnee && audioSoftLimit(32767) < 32767, "audio limiter compresses peaks inside full scale");
    check(audioSoftLimit(120000) > audioSoftLimit(40000) && audioSoftLimit(120000) < 32767, "audio limiter stays monotonic and below full scale");
    check(audioSoftLimit(-120000) == -audioSoftLimit(120000), "audio limiter is symmetric");
    check(audioSoftLimit(40000) < 40000, "audio limiter reduces overloads");
    // fightMain.checkNewMap / bigmapdealer.initBigMap: mapArray starts with
    // ["1"] and each cleared level appends its levelDate.nextMap ids.
    check(!hasMapId({1}, 2) && hasMapId({1, 2}, 2), "map ids are matched exactly");
    check(hasMapId(defaultMaps(false), 1) && !hasMapId(defaultMaps(false), 2),
          "a new character unlocks only the first map");
    check(hasMapId(defaultMaps(true), 2), "an older save that cleared level one still unlocks map two");
    check(nextMapsForLevel(2) == std::vector<int>({3, 11, 12}) && nextMapsForLevel(10) == std::vector<int>({13}),
          "level nextMap follows levelDate.as");
    std::vector<int> maps{1};
    check(revealMaps(maps, nextMapsForLevel(1)) && maps == std::vector<int>({1, 2}),
          "clearing level one reveals the second map and shows the new-map tip");
    check(!revealMaps(maps, nextMapsForLevel(1)) && maps.size() == 2,
          "clearing an already revealed level does not repeat the new-map tip");
    std::vector<int> later{1, 2};
    check(revealMaps(later, nextMapsForLevel(2)) && later.size() == 5 && hasMapId(later, 11) && hasMapId(later, 12),
          "level two reveals its three source maps");
    std::vector<int> quiet{1};
    check(!revealMaps(quiet, nextMapsForLevel(11)), "levels whose nextMap is empty show no banner");
    std::vector<int> lastKnown{1, 2};
    check(!revealMaps(lastKnown, {4, 2}) && hasMapId(lastKnown, 4),
          "only the last nextMap entry decides the source new-map tip");
    std::vector<int> lastNew{1, 2};
    check(revealMaps(lastNew, {4, 5}) && hasMapId(lastNew, 4) && hasMapId(lastNew, 5),
          "a new last entry shows the tip after appending every new id");
    if (argc > 1) {
        const std::string base = argv[1];
        Progress progress;
        check(loadProgress(base, progress) && progress.generation == 0, "missing slots initialize empty progress");
        progress.level1Cleared = true;
        check(saveProgress(base, progress) && saveProgress(base, progress) && progress.generation == 2, "two alternating progress writes succeed");
        FILE* damaged = std::fopen((base + ".b").c_str(), "wb");
        check(damaged != nullptr, "create damaged test slot");
        check(std::fputs("damaged", damaged) >= 0 && std::fclose(damaged) == 0, "write damaged test slot");
        Progress restored;
        check(loadProgress(base, restored) && restored.level1Cleared && restored.generation == 1, "valid older slot survives damaged newer slot");
        Progress both;
        both.level1Cleared = true;
        both.level2Cleared = true;
        check(saveProgress(base, both) && loadProgress(base, both) &&
              both.level1Cleared && both.level2Cleared, "level-two progress bit roundtrips with the original slots");
        check(!saveProgress(base, restored), "refuse to overwrite damaged slot");
        Progress invalid;
        check(readProgressSlot(base + ".b", invalid) == ProgressRead::Invalid, "damaged slot remains preserved");
        std::puts("PASS progress recovery and damaged-file preservation");

        // Continue rebuilds the role sheet from the saved career/appearance.
        SaveGame save;
        save.mage = true; save.female = true; save.appearance = 3;
        save.level = 5; save.experience = 12; save.hp = 100; save.mp = 50;
        SavedEquipment weapon;
        weapon.id = 401; weapon.enhance = 2; weapon.props = {0, 3};
        save.equipped = {weapon};
        save.maps = {1, 2};
        check(saveSaveGame(base + "-player", save), "player save with character choices writes");
        SaveGame loaded;
        check(loadSaveGame(base + "-player", loaded) && loaded.mage && loaded.female && loaded.appearance == 3 &&
              loaded.level == 5 && loaded.experience == 12 && loaded.hp == 100 && loaded.mp == 50 &&
              loaded.maps == std::vector<int>({1, 2}),
              "player save restores the career, appearance, growth and unlocked maps for Continue");
        const std::string legacyBody = "mage 0\ncleared 0\ngrowth 1 0 100 0\nequipped 1\n401 0 0\nbag 0\nmaterials 0\npets 0\npet_active -1\n";
        std::ofstream legacyFile((base + "-legacy.player.a").c_str(), std::ios::binary);
        legacyFile << "YONGZHE_PLAYER_V1 1 " << std::hex << saveChecksum(legacyBody) << std::dec << "\n" << legacyBody;
        legacyFile.close();
        SaveGame legacy;
        check(loadSaveGame(base + "-legacy", legacy) && !legacy.female && legacy.appearance == 1 && legacy.maps.empty(),
              "older player slots without a role section still load");
        const std::string roleBody = "mage 0\ncleared 1\ngrowth 1 0 100 0\nequipped 1\n401 0 0\nbag 0\n"
                                     "materials 0\npets 0\npet_active -1\nrole 0 1\n";
        std::ofstream roleFile((base + "-legacy-role.player.a").c_str(), std::ios::binary);
        roleFile << "YONGZHE_PLAYER_V1 1 " << std::hex << saveChecksum(roleBody) << std::dec << "\n" << roleBody;
        roleFile.close();
        SaveGame legacyRole;
        check(loadSaveGame(base + "-legacy-role", legacyRole) && legacyRole.level1Cleared && legacyRole.maps.empty(),
              "slots written before map unlocking load with an empty mapArray");
        std::puts("PASS player save character choices and legacy slots");
    }
    Level1Waves waves;
    waves.checkCamera(-129);
    check(!waves.locked() && waves.pending() == 0, "first wave waits for source camera threshold");
    waves.checkCamera(-130);
    check(waves.locked() && waves.left() == 3 && waves.right() == 27 && waves.pending() == 3, "first wave locks source camera range");
    check(waves.spawn(9, 0) == 0 && waves.spawn(10, 12) == 0, "spawn waits for ten-tick cadence and capacity");
    check(waves.spawn(10, 0) == 1 && waves.spawn(20, 1) == 1 && waves.spawn(30, 2) == 1, "first source wave has three l1 enemies");
    waves.updateLock(1); check(waves.locked(), "arena remains locked while a locked enemy is alive");
    waves.updateLock(0); check(!waves.locked(), "arena unlocks after pending and locked enemies clear");
    LevelWaves level2(levelWaveSet(2));
    check(level2.count() == 7, "level two has seven source waves");
    level2.checkCamera(-129);
    check(level2.activeIndex() == -1, "level-two arena waits for its camera threshold");
    level2.checkCamera(-130);
    check(level2.activeIndex() == 0 && level2.pending() == 5, "first level-two wave has five l1/l2 enemies");
    for (int i = 0; i < 7; ++i) { level2.checkCamera(-(level2Waves[i].trigger * 40 + 10)); }
    check(level2.activeIndex() == 6 && level2.locked() && level2.left() == 68 && level2.right() == 92,
          "last level-two wave locks the boss arena at cells 68..92");
    const auto bosses = std::count(level2Waves[6].types.begin(), level2Waves[6].types.end(), bigRoleType(1));
    check(bosses == 1, "level-two last wave queues exactly one b1 boss");
    // A failed specialEn probability roll must leave the sole wild pet for
    // a later wave; consume it only when the caller's roll succeeds.
    LevelWaves specialWaves(levelWaveSet(3), levelSpecialSet(3));
    check(specialWaves.checkCamera(-130) && specialWaves.hasSpecial(),
          "level three retains its special queue at the first wave");
    check(specialWaves.checkCamera(-410) && specialWaves.hasSpecial(),
          "a wave without a successful roll does not consume specialEn");
    specialWaves.appendSpecial(specialWaves.takeSpecial());
    check(!specialWaves.hasSpecial() && specialWaves.pending() == 4,
          "successful roll appends exactly one special after the three enemies");
    check(specialWaves.spawn(10, 0) == 4 && specialWaves.spawn(20, 0) == 4 &&
          specialWaves.spawn(30, 0) == 5 && specialWaves.spawn(40, 0) == specialType(1),
          "specialEn follows the source FIFO spawn order");
    specialWaves.reset(levelWaveSet(11), levelSpecialSet(11));
    check(specialWaves.pending() == 0 && specialWaves.hasSpecial(),
          "reset clears pending enemies and restores the next level special list");
    // Target tables for levels 3/11/12: locks, triggers and the boss/horde
    // counts from levelDate.as. A later edit must not silently shorten them.
    const LevelWaveSet set3 = levelWaveSet(3);
    check(set3.count == 7 && set3.waves[6].trigger == 51 && set3.waves[6].lockLeft == 51 &&
          set3.waves[6].lockRight == 75 && set3.waves[6].count == 5 &&
          set3.waves[6].types[4] == bigRoleType(2), "level three ends with the b2 arena wave");
    const LevelWaveSet set11 = levelWaveSet(11);
    check(set11.count == 3 && set11.waves[2].count == 13 &&
          set11.waves[2].types[6] == bigRoleType(8) && set11.waves[2].types[12] == 15,
          "level eleven queues six l15, b8, then six more l15");
    const LevelWaveSet set12 = levelWaveSet(12);
    check(set12.count == 3 && set12.waves[2].count == 7 &&
          set12.waves[2].types[6] == bigRoleType(9), "level twelve ends with the b9 arena wave");
    check(levelSpecialSet(3).ids[0] == specialType(1) && levelSpecialSet(11).ids[0] == specialType(3) &&
          levelSpecialSet(12).ids[0] == specialType(2), "specialEn lists match s1/s3/s2");
    // FIFO and capacity: appending a special to a full wave is dropped, and two
    // queued ids are taken in levelDate order only as rolls succeed.
    EnemyWave full{};
    full.trigger = 10; full.count = kMaxWaveTypes;
    for (int i = 0; i < kMaxWaveTypes; ++i) { full.types[std::size_t(i)] = 4; }
    const int twoSpecials[] = {specialType(1), specialType(2)};
    LevelWaves capped({&full, 1}, {twoSpecials, 2});
    check(capped.checkCamera(-410) && capped.pending() == kMaxWaveTypes,
          "synthetic wave fills every spawn slot");
    capped.appendSpecial(specialType(3));
    check(capped.pending() == kMaxWaveTypes, "appendSpecial is ignored at the wave cap");
    check(capped.takeSpecial() == specialType(1) && capped.takeSpecial() == specialType(2) &&
          !capped.hasSpecial(), "specialEn is consumed FIFO and empties at the end");
    capped.reset(levelWaveSet(11), levelSpecialSet(11));
    check(capped.nextIndex() == 0 && capped.activeIndex() == -1 && capped.pending() == 0 &&
          capped.hasSpecial() && capped.takeSpecial() == specialType(3),
          "reset clears active spawn state and rewinds the special FIFO");
    Village village;
    village.interact(359, 640, true);
    check(village.view() == VillageView::World, "outside NPC range does not interact");
    village.releaseUp(); village.interact(360, 640, true);
    check(village.view() == VillageView::Pet, "first NPC inclusive boundary opens pets");
    village.close(); village.interact(400, 640, true);
    check(village.view() == VillageView::World, "holding up does not reopen after close");
    village.releaseUp(); village.interact(750, 560, true);
    check(village.view() == VillageView::Equipment, "second NPC opens equipment");
    village.selectEquipmentTab(2); village.showEquipmentHelp(true);
    check(village.equipmentTab() == 2 && village.equipmentHelp(), "equipment tab and help selection persist while panel is open");
    village.close(); village.releaseUp(); village.interact(1200, 600, true);
    check(village.view() == VillageView::Map, "door opens map at inclusive boundary");
    PauseState pause;
    check(!pause.paused(), "game starts active");
    pause.focused = false;
    check(pause.paused(), "focus loss temporarily pauses");
    pause.focused = true;
    check(!pause.paused(), "regaining focus automatically resumes");
    pause.toggleManual(); pause.focused = false; pause.focused = true;
    check(pause.paused(), "focus changes preserve a manual pause");
    pause.resume(); pause.foreground = false;
    check(pause.paused(), "background state pauses independently");
    pause.foreground = true;
    check(!pause.paused(), "foreground return resumes a temporary background pause");
    const Platform platform{{100, 200, 150, 16}, true};
    Actor actor;
    actor.box = {120, 260, 32, 40};
    actor.vy = -100;
    moveActor(actor, &platform, 1);
    check(actor.box.y == 160 && !actor.grounded, "one-way platform allows upward pass");
    actor.box.y = 0;
    actor.vy = 400;
    moveActor(actor, &platform, 1);
    check(actor.box.y == 160 && actor.grounded, "swept downward collision prevents tunneling");
    const Platform wall{{200, 0, 20, 600}, false};
    actor.box = {0, 100, 32, 40}; actor.vx = 400; actor.vy = 0;
    moveActor(actor, &wall, 1);
    check(actor.box.x == 168, "swept horizontal collision prevents tunneling");

    Battle first, second;
    for (int i = 0; i < 120; ++i) { first.tick({}); }
    check(first.player().box.y == 496 && first.player().grounded, "idle floor remains stable");
    first.tick({false, false, true, false});
    check(first.player().box.y < 496, "jump takes off from floor");
    for (int i = 0; i < 120; ++i) { first.tick({}); }
    check(first.player().grounded, "jump eventually lands");

    first.reset();
    for (int i = 0; i < 7200; ++i) {
        InputFrame input{i % 160 > 100, i % 160 < 80, i % 60 == 0, i % 12 == 0};
        first.tick(input); second.tick(input);
        check(first.stateHash() == second.stateHash(), "same recorded input reproduces every tick");
        check(first.player().box.x >= 0 && first.player().box.x + first.player().box.w <= kWorldWidth,
              "world horizontal bounds");
        check(first.player().box.y + first.player().box.h <= 540, "no fall through floor");
    }

    Battle combat;
    for (int i = 0; i < 70; ++i) { combat.tick({false, true, false, false}); }
    for (int i = 0; i < 80; ++i) { combat.tick({false, false, false, i % 10 == 0}); }
    check(combat.hitEvents() == 3 && combat.enemy().hp == 0, "three swings kill enemy without multi-hit per swing");

    FixedClock clock(24);
    int ticks = 0;
    for (int frame = 0; frame < 600; ++frame) {
        clock.addElapsed(1.0 / 60.0);
        while (clock.consumeTick()) { ++ticks; }
    }
    check(ticks == 240, "60Hz render schedule produces 24Hz logic");
    clock.addElapsed(100);
    ticks = 0;
    while (clock.consumeTick()) { ++ticks; }
    check(ticks == 6, "long suspend is clamped");
    clock.reset();
    check(!clock.consumeTick(), "resume drops stale time");

    EntryMenu menu;
    check(menu.page() == EntryPage::Main && menu.itemCount() == EntryMenu::kMainItems && menu.selection() == 0,
          "entry menu starts on the original main menu");
    menu.move(1);
    check(menu.selection() == 1, "entry menu moves down");
    menu.move(-1);
    check(menu.selection() == 0, "entry menu moves up");
    menu.setSelection(4); menu.move(1);
    check(menu.selection() == 0, "entry menu wraps");
    check(menu.activate() == EntryCommand::OpenSingle && menu.page() == EntryPage::Single && menu.selection() == 0,
          "single player opens the new-game submenu");
    check(menu.activate() == EntryCommand::NewGame, "single player new game is reported");
    check(menu.back() && menu.page() == EntryPage::Main, "back returns to the main menu");
    menu.setSelection(1);
    check(menu.activate() == EntryCommand::OpenTwo && menu.page() == EntryPage::Two && menu.itemCount() == EntryMenu::kTwoItems,
          "two player opens its own submenu");
    // 双人子菜单:0 本地双人,1 局域网联机,2 返回。
    check(menu.activate() == EntryCommand::NewGame, "two player new game is reported separately");
    menu.move(1);
    check(menu.activate() == EntryCommand::OpenLan && menu.page() == EntryPage::LanMenu,
          "two player LAN entry opens the network submenu");
    // 局域网子菜单:0 创建房间,1 加入房间,2 返回。
    check(menu.activate() == EntryCommand::LanHostRoom && menu.page() == EntryPage::LanMenu,
          "LAN create room is reported");
    menu.setSelection(1);
    check(menu.activate() == EntryCommand::LanClientFind && menu.page() == EntryPage::LanClient,
          "LAN join opens the room list");
    check(menu.activate() == EntryCommand::Back && menu.page() == EntryPage::LanMenu,
          "back from the room list returns to the network submenu");
    menu.setSelection(1); // 加入行
    menu.activate();      // 再次进入房间列表(空),selection 归 0
    check(menu.page() == EntryPage::LanClient, "join re-opens the empty room list");
    check(menu.activate() == EntryCommand::Back && menu.page() == EntryPage::LanMenu,
          "empty room list back returns to the network submenu");
    menu.setSelection(2);
    check(menu.activate() == EntryCommand::Back && menu.page() == EntryPage::Two,
          "LAN back returns to the two-player submenu");
    // 双人子菜单第 2 行:互联网联机(M4);第 3 行返回。
    menu.setSelection(2);
    check(menu.activate() == EntryCommand::OpenNet && menu.page() == EntryPage::NetMenu,
          "two player internet entry opens the online submenu");
    check(menu.activate() == EntryCommand::NetHostRoom && menu.page() == EntryPage::NetMenu,
          "internet create room is reported");
    menu.setSelection(1);
    check(menu.activate() == EntryCommand::NetJoinRoom && menu.page() == EntryPage::NetClient,
          "internet join opens the room-code page");
    check(menu.activate() == EntryCommand::NetConnect && menu.page() == EntryPage::NetClient,
          "entering a room code is reported as connect");
    check(menu.back() && menu.page() == EntryPage::NetMenu, "back from the room-code page returns to the online submenu");
    menu.setSelection(2);
    check(menu.activate() == EntryCommand::Back && menu.page() == EntryPage::Two,
          "internet back returns to the two-player submenu");
    menu.setSelection(3);
    check(menu.activate() == EntryCommand::Back && menu.page() == EntryPage::Main, "two player back returns to the main menu");
    // 房间等待页(LanRoom):只有一行"取消",activate 即取消并回到模式选择页。
    menu.open(EntryPage::LanRoom);
    check(menu.itemCount() == EntryMenu::kLanRoomItems && menu.selection() == 0,
          "room-wait page shows a single cancel row");
    menu.setRoomInternet(false);
    check(menu.activate() == EntryCommand::Back && menu.page() == EntryPage::LanMenu,
          "cancelling a LAN room returns to the LAN submenu");
    menu.open(EntryPage::LanRoom);
    menu.setRoomInternet(true);
    check(menu.activate() == EntryCommand::Back && menu.page() == EntryPage::NetMenu,
          "cancelling an internet room returns to the online submenu");
    menu.open(EntryPage::LanRoom);
    menu.setRoomInternet(true);
    check(menu.back() && menu.page() == EntryPage::NetMenu, "back from the room-wait page matches its internet parent");
    menu.open(EntryPage::Main);
    menu.setSelection(2);
    check(menu.activate() == EntryCommand::Settings, "key settings is reported as a separate action");
    menu.setSelection(3);
    check(menu.activate() == EntryCommand::Help, "help is reported as a separate action");
    menu.setSelection(4);
    check(menu.activate() == EntryCommand::Maker && menu.page() == EntryPage::Main, "maker stays on the main menu");
    check(!menu.back(), "the main menu has no parent");
    // Main.checkDate: menu3 with Continue replaces menu2 when a save exists.
    EntryMenu saved;
    saved.setHasSave(true);
    saved.open(EntryPage::Single);
    check(saved.itemCount() == EntryMenu::kSingleItemsWithSave,
          "single player shows the Continue entry when a save exists");
    check(saved.activate() == EntryCommand::NewGame, "saved single player still starts a new game first");
    saved.move(1);
    check(saved.activate() == EntryCommand::Continue, "saved single player reports Continue");
    saved.open(EntryPage::Single);
    saved.setSelection(2);
    check(saved.activate() == EntryCommand::Back && saved.page() == EntryPage::Main,
          "saved single player back returns to the main menu");
    saved.setHasSave(false);
    check(saved.itemCount() == EntryMenu::kMainItems, "dropping the save keeps the main menu intact");
    saved.open(EntryPage::Single);
    check(saved.itemCount() == EntryMenu::kSingleItems && saved.activate() == EntryCommand::NewGame,
          "without a save the single-player menu is the two-item new-game page");
    saved.move(1);
    check(saved.activate() == EntryCommand::Back, "without a save the second single-player entry is Back");

    InputMapping keymap;
    check(keymap.matchesKey(BindAction::Jump, 14) && keymap.matchesKey(BindAction::Jump, 44),
          "default jump accepts both K and Space");
    check(keymap.binding(BindAction::Fast2).pad == padcode::kTriggerLeft,
          "default fast skill 2 binds ZL trigger");
    // Rebinding Jump to J (13) swaps with Attack (which defaulted to 13->14).
    check(keymap.bindKey(BindAction::Jump, 13), "rebind jump to J");
    check(keymap.binding(BindAction::Jump).key == 13 && keymap.binding(BindAction::Jump).altKey == 0,
          "rebound primary key clears stale altKey");
    check(keymap.binding(BindAction::Attack).key == 14, "conflicting keyboard binding swaps old key");
    check(keymap.bindPad(BindAction::Skill, padcode::kButtonA), "rebind skill to gamepad A");
    check(keymap.binding(BindAction::Skill).pad == padcode::kButtonA &&
          keymap.binding(BindAction::Jump).pad == padcode::kButtonY,
          "conflicting gamepad binding swaps old button");
    check(keymap.bindPad(BindAction::Attack, padcode::kTriggerRight), "bind trigger ZR to attack");
    check(!keymap.bindPad(BindAction::Attack, padcode::kButtonGuide), "guide button is rejected");
    keymap.clearKey(BindAction::Mute);
    keymap.clearPad(BindAction::Mute);
    check(keymap.binding(BindAction::Mute).key == 0 && keymap.binding(BindAction::Mute).pad == padcode::kUnbound,
          "clearKey and clearPad unbind action");

    const std::string encodedKeymap = keymap.serialize();
    InputMapping decodedKeymap;
    check(decodedKeymap.parse(encodedKeymap), "serialized keymap parses cleanly");
    check(decodedKeymap.binding(BindAction::Jump).key == 13 &&
          decodedKeymap.binding(BindAction::Attack).pad == padcode::kTriggerRight &&
          decodedKeymap.binding(BindAction::Mute).pad == padcode::kUnbound,
          "keymap roundtrip preserves key and pad bindings");
    std::string tamperedKeymap = encodedKeymap;
    tamperedKeymap.back() = tamperedKeymap.back() == '0' ? '1' : '0';
    check(!decodedKeymap.parse(tamperedKeymap), "tampered keymap fails checksum without overwriting state");
    const char* testKeymapBase = argc > 1 ? argv[1] : "core-keymap-test";
    std::string keymapPath = keymapPathForSaveBase(testKeymapBase);
    std::remove(keymapPath.c_str());
    check(saveKeymap(testKeymapBase, keymap), "saveKeymap writes config file");
    InputMapping loadedKeymap;
    check(loadKeymap(testKeymapBase, loadedKeymap) && loadedKeymap.binding(BindAction::Jump).key == 13,
          "loadKeymap restores saved bindings");
    std::remove(keymapPath.c_str());
    keymap.resetDefaults();
    check(keymap.matchesKey(BindAction::Jump, 44) && keymap.binding(BindAction::Skill).pad == padcode::kButtonY,
          "resetDefaults restores original bindings");

    // 持久化设置：默认简体中文、英中切换与防篡改校验。
    SettingsConfig cfg;
    check(cfg.language == AppLanguage::ZhCn, "settings default to simplified chinese");
    cfg.language = AppLanguage::EnUs;
    const std::string encodedCfg = cfg.serialize();
    SettingsConfig decodedCfg;
    check(decodedCfg.parse(encodedCfg) && decodedCfg.language == AppLanguage::EnUs,
          "settings roundtrip preserves language selection");
    std::string tamperedCfg = encodedCfg;
    tamperedCfg.back() = tamperedCfg.back() == '0' ? '1' : '0';
    check(!decodedCfg.parse(tamperedCfg) && decodedCfg.language == AppLanguage::EnUs,
          "tampered settings fail checksum without corrupting loaded config");
    std::string cfgPath = settingsPathForSaveBase(testKeymapBase);
    std::remove(cfgPath.c_str());
    check(saveSettings(testKeymapBase, cfg), "saveSettings writes settings file");
    SettingsConfig diskCfg;
    check(loadSettings(testKeymapBase, diskCfg) && diskCfg.language == AppLanguage::EnUs,
          "loadSettings restores saved language");
    std::remove(cfgPath.c_str());
    cfg.resetDefaults();
    check(cfg.language == AppLanguage::ZhCn, "settings resetDefaults restores ZhCn");

    // HRLZ 存档压缩：典型存档压缩体积明显缩小且防损坏校验有效。
    SaveGame sampleSave;
    sampleSave.mage = true;
    sampleSave.level = 14;
    sampleSave.experience = 4200;
    sampleSave.hp = 520;
    sampleSave.mp = 180;
    sampleSave.level1Cleared = true;
    sampleSave.female = true;
    sampleSave.appearance = 3;
    sampleSave.maps = {1, 2, 3, 4};
    for (int i = 0; i < 6; ++i) {
        sampleSave.bag.push_back(SavedEquipment{301 + i, i % 3, {1, 2, 3}});
    }
    const std::string rawSaveText = savePayload(sampleSave);
    std::string packedSave;
    CompressStats cstats;
    packSaveBytes(rawSaveText, packedSave, &cstats);
    check(cstats.codec == SaveCodec::Lzss && packedSave.size() < rawSaveText.size(),
          "HRLZ LZSS compresses structured save payload");
    std::string unpackedSave;
    CompressStats ustats;
    check(unpackSaveBytes(packedSave, unpackedSave, &ustats) && unpackedSave == rawSaveText,
          "HRLZ unpack restores exact payload");
    std::string corruptPacked = packedSave;
    corruptPacked.back() ^= 0xFF;
    check(!unpackSaveBytes(corruptPacked, unpackedSave), "corrupted HRLZ fails checksum");

    // 多账号映射表与压缩 SD 目录存档仓储验证。
    const std::string repoRoot = "./core-repo-test-saves";
    std::error_code repoEc;
    std::filesystem::remove_all(repoRoot, repoEc);
    {
        SaveRepository repo(repoRoot);
        check(repo.initialize(nullptr), "SaveRepository initializes default mapping table");
        check(repo.table().accounts.size() == 1 && repo.table().activeAccountId == "acc_0001",
              "initial mapping table has default acc_0001");
        CompressStats s1;
        SaveGame acc1Save = sampleSave;
        check(repo.saveActive(acc1Save, "一号主线", &s1), "saveActive writes compressed slot_01");
        check(s1.codec == SaveCodec::Lzss && std::filesystem::exists(repo.resolveSlotFullPath("acc_0001", "slot_01")),
              "slot_01.hrz exists on disk via mapping table");
        const std::string acc2 = repo.createAccount("法师小号", true);
        check(acc2 == "acc_0002" && repo.table().activeAccountId == "acc_0002",
              "createAccount allocates acc_0002 directory and updates mapping table");
        SaveGame acc2Save;
        acc2Save.mage = true;
        acc2Save.level = 3;
        acc2Save.hp = 140;
        check(repo.saveActive(acc2Save, "二号开荒"), "saveActive writes acc_0002 compressed save");
        const std::string slot2 = repo.createSlot("acc_0001", "备份槽位", true);
        check(slot2 == "slot_02", "createSlot allocates slot_02 under acc_0001");

        // 重新从磁盘 accounts.map 恢复验证持久化映射与解压读取。
        SaveRepository reloaded(repoRoot);
        check(reloaded.initialize(nullptr), "reloaded SaveRepository parses accounts.map");
        check(reloaded.table().accounts.size() == 2, "reloaded mapping table preserves 2 accounts");
        SaveGame readBack1, readBack2;
        check(reloaded.loadSlot("acc_0001", "slot_01", readBack1) == SaveRead::Valid &&
              readBack1.level == 14 && readBack1.bag.size() == 6,
              "loadSlot decompresses acc_0001 slot_01 intact");
        check(reloaded.loadSlot("acc_0002", "slot_01", readBack2) == SaveRead::Valid &&
              readBack2.level == 3 && readBack2.hp == 140,
              "loadSlot decompresses acc_0002 slot_01 intact");
        check(reloaded.loadSlot("acc_0001", "slot_02", readBack1) == SaveRead::Missing,
              "unused slot_02 reports Missing cleanly");
    }
    std::filesystem::remove_all(repoRoot, repoEc);

    std::printf("PASS: 7200-tick replay hash=%016llx; collision, combat, clock, entry menu, keymap, settings, multi-save\n",
                static_cast<unsigned long long>(first.stateHash()));
}
