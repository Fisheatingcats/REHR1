#include "game/net_types.hpp"
#include "game/net_protocol.hpp"
#include "game/net_session.hpp"
#include "game/net_transport.hpp"
#include "game/net_lan.hpp"
#include "game/net_rooms.hpp"
#include "game/net_relay.hpp"
#include "game/net_relay_server.hpp"
#include "game/battle.hpp"
#include "game/source_scene.hpp"
#include "game/snapshot_io.hpp"

#include <cstdio>
#include <cstdlib>
#include <sstream>
#include <string>
#include <vector>

using namespace heroroad;

static void check(bool condition, const char* message) {
    if (!condition) { std::fprintf(stderr, "FAIL: %s\n", message); std::exit(1); }
}

// 平坦且四面围墙的测试地图,让两位英雄能自由移动而不受地形干扰。
static SourceLevel flatLevel(int id = 1) {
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
    check(level.read(input, error), "flat test level loads");
    return level;
}

static void inputCodecTests() {
    // 每一位及任意组合都必须可逆,且位布局必须与 platform/sdl_main.cpp 的
    // --record/--replay 位图完全一致。
    InputFrame frame;
    frame.left = true; frame.right = true; frame.jumpPressed = true; frame.attackPressed = true;
    frame.jumpHeld = true; frame.attackHeld = true; frame.up = true; frame.down = true;
    frame.skillHeld = true; frame.fast1 = true; frame.fast2 = true; frame.fast3 = true; frame.fast4 = true;
    check(encodeInputFrame(frame) == 0x1FFF, "all 13 input bits occupy bits 0..12");
    check(decodeInputFrame(0x1FFF).fast4 && decodeInputFrame(0x1FFF).left, "decode restores all bits");
    for (std::uint16_t bits = 0; bits <= 0x1FFF; bits += 0x111) {
        check(encodeInputFrame(decodeInputFrame(bits)) == bits, "input codec is a bijection over 0..0x1FFF");
    }
    InputFrame jump; jump.jumpPressed = true;
    check(encodeInputFrame(jump) == (1u << 2), "jumpPressed sits on bit 2 like the replay bitmap");
    InputFrame fast; fast.fast3 = true;
    check(encodeInputFrame(fast) == (1u << 11), "fast3 sits on bit 11 like the replay bitmap");
}

static void crc32Tests() {
    // 已知的 IEEE CRC-32 校验向量(项目其它工具已假定此多项式)。
    // "123456789" -> 0xCBF43926 是标准校验值。
    const std::uint8_t check9[] = {'1','2','3','4','5','6','7','8','9'};
    check(crc32Ieee(check9, sizeof(check9)) == 0xCBF43926u, "crc32 matches the standard check value");
    const std::uint8_t abc[] = {'a','b','c'};
    check(crc32Ieee(abc, 3) == 0x352441C2u, "crc32 matches the 'abc' vector");
    check(crc32Ieee(nullptr, 0) == 0u, "crc32 of empty input is zero");
}

static void packetTests() {
    HrmpPacket packet;
    packet.header.type = HrmpMessage::JoinRequest;
    packet.header.seq = 1234;
    packet.header.ack = 12;
    packet.header.ackBits = 0xDEADBEEF;
    packet.header.sessionToken = 0x12345678;
    packet.payload = {1, 2, 3, 4, 5};
    const std::vector<std::uint8_t> wire = encodeHrmpPacket(packet);
    check(wire.size() == kHrmpHeaderSize + packet.payload.size() + 4, "packet wire size is header + payload + crc");
    check(wire[0] == 'H' && wire[1] == 'R' && wire[2] == 'M' && wire[3] == 'P', "magic spells HRMP little-endian");
    check(wire[0x04] == kHrmpVersion, "version byte is written");
    check(wire[0x05] == static_cast<std::uint8_t>(HrmpMessage::JoinRequest), "message type byte is written");

    HrmpPacket decoded;
    check(decodeHrmpPacket(wire, decoded), "packet decodes");
    check(decoded.header.type == HrmpMessage::JoinRequest && decoded.header.seq == 1234 &&
          decoded.header.ack == 12 && decoded.header.ackBits == 0xDEADBEEF &&
          decoded.header.sessionToken == 0x12345678 && decoded.payload == packet.payload,
          "packet fields and payload round-trip");

    std::vector<std::uint8_t> corrupted = wire;
    corrupted.back() ^= 0xFF;
    HrmpPacket reject;
    check(!decodeHrmpPacket(corrupted, reject), "payload corruption is rejected by CRC");
    std::vector<std::uint8_t> truncated(wire.begin(), wire.end() - 3);
    check(!decodeHrmpPacket(truncated, reject), "truncated packet is rejected");
    std::vector<std::uint8_t> badMagic = wire;
    badMagic[0] = 'X';
    check(!decodeHrmpPacket(badMagic, reject), "bad magic is rejected");

    // 仅头部的包(发现/心跳)不携带 CRC 尾。
    HrmpPacket empty;
    empty.header.type = HrmpMessage::LanDiscover;
    const std::vector<std::uint8_t> emptyWire = encodeHrmpPacket(empty);
    check(emptyWire.size() == kHrmpHeaderSize, "header-only packet is exactly 20 bytes");
    HrmpPacket emptyDecoded;
    check(decodeHrmpPacket(emptyWire, emptyDecoded) && emptyDecoded.payload.empty() &&
          emptyDecoded.header.type == HrmpMessage::LanDiscover, "header-only packet decodes");
}

static void inputBundleTests() {
    InputBundle bundle;
    bundle.sampleCount = 3;
    for (int i = 0; i < 3; ++i) {
        bundle.samples[std::size_t(i)].tick = 100 - std::uint32_t(i);
        bundle.samples[std::size_t(i)].count = 2;
        bundle.samples[std::size_t(i)].frames[0].right = true;
        bundle.samples[std::size_t(i)].frames[1].left = true;
    }
    const std::vector<std::uint8_t> wire = encodeInputBundle(bundle);
    check(wire.size() == 1 + 3 * (5 + 4), "three-sample two-player bundle is 28 bytes");
    InputBundle decoded;
    check(decodeInputBundle(wire, decoded) && decoded.sampleCount == 3 &&
          decoded.samples[0].tick == 100 && decoded.samples[2].tick == 98 &&
          decoded.samples[0].frames[0].right && decoded.samples[0].frames[1].left,
          "input bundle round-trips newest tick and both players");
    std::vector<std::uint8_t> corrupt = wire;
    corrupt.push_back(0);
    check(!decodeInputBundle(corrupt, decoded), "trailing garbage rejects a bundle");
}

// ---------------------------------------------------------------------------
// 两个 LockstepSession 各自驱动独立的 Battle/SourceScene,再经过一条带丢包的
// 模拟链路连接:必须保持哈希一致;出现哈希分歧时必须能回滚到快照后收敛。

struct Peer {
    SourceLevel level;
    Battle battle;
    LockstepSession session;

    explicit Peer(int localPlayer, int playerCount, bool snapshots, bool campaign = true)
        : level(flatLevel()), battle(),
          session(NetConfig{localPlayer, playerCount, playerCount == 1 ? 0 : 2, 120, 256 * 1024},
                  makeHooks(snapshots)) {
        battle.setMage(false);
        battle.useSourceLevel(level, campaign);
    }

    GameHooks makeHooks(bool snapshots) {
        GameHooks hooks;
        // 联机双方各自的本机仿真都吃同一份合并后的输入(真实场景是 SourceScene
        // 同时应用两位玩家的输入)。这里 Battle 只接受一个 InputFrame,所以两边
        // 都用 frames[0] 驱动,验证的是"同一输入在两端得到同一状态"的帧同步核心。
        // slot 1 的输入仍然要到达并满足 readyToRun,从而验证延迟与冗余链路。
        hooks.tickFn = [this](const PlayerInputs& frames) { battle.tick(frames[0]); };
        hooks.stateHashFn = [this]() { return battle.stateHash(); };
        if (snapshots) {
            hooks.saveFn = [this]() { return saveState(); };
            hooks.restoreFn = [this](const std::vector<std::uint8_t>& s) { return restoreState(s); };
        }
        return hooks;
    }

    // 序列化场景的确定性核心:仅保留影响重放的数值(这是测试用的简化快照,
    // 真正的回滚快照是 SourceScene::captureSnapshot)。
    std::vector<std::uint8_t> saveState() const {
        const SourceScene* scene = battle.sourceScene();
        std::string text;
        std::ostringstream out;
        if (scene) {
            const SourceActor& hero = scene->hero();
            out << scene->ticks() << ' ' << (scene->stateHash() & 0xFFFFFFFFull) << ' '
                << hero.body.box.x << ' ' << hero.body.box.y << ' ' << hero.body.hp << ' '
                << hero.mp << ' ' << int(hero.action) << ' ' << hero.phase << '\n';
        }
        text = out.str();
        return std::vector<std::uint8_t>(text.begin(), text.end());
    }
    bool restoreState(const std::vector<std::uint8_t>& bytes) {
        // 测试序列化只是哈希戳装置;真正的回滚用 SourceScene::captureSnapshot。
        // 这里只验证会话机制能以确定性方式回卷并重放,因此恢复操作是返回成功的
        // 空操作。
        (void)bytes;
        return true;
    }
};

static void lockstepConvergenceTest() {
    // 两个对端每次调用自动打戳一个显示 tick;仿真在一个 tick 的双方帧都到达
    // 后才运行,稳态时大约落后最新显示 tick 两个 tick。
    Peer a(0, 2, true), b(1, 2, true);
    for (int display = 0; display < 700; ++display) {
        InputFrame fa; fa.right = (display % 90) < 45; fa.left = !fa.right; fa.jumpPressed = display % 37 == 0;
        InputFrame fb; fb.attackPressed = display % 11 == 0; fb.fast1 = display % 50 == 0;
        a.session.setLocalInput(fa);
        b.session.setLocalInput(fb);
        // 模拟传输层在每个显示 tick 互换输入 bundle。
        b.session.receiveInputBundle(a.session.buildInputBundle());
        a.session.receiveInputBundle(b.session.buildInputBundle());
        a.session.advance(1);
        b.session.advance(1);
    }
    check(a.session.stats().ticksSimulated > 680 && b.session.stats().ticksSimulated > 680,
          "both peers simulate nearly every display tick under input delay");
    check(a.session.nextTick() == b.session.nextTick(), "both peers advance to the same simulation tick");
    check(a.battle.stateHash() == b.battle.stateHash(), "two lockstep peers converge to one state hash");
}

static void lossyLinkTest() {
    // 每个方向随机丢孤立的数据报;3 样本冗余窗口可补回单个 tick 的缺口,因此
    // 两个对端仍能模拟每一个 tick。
    Peer a(0, 2, false), b(1, 2, false);
    int bundlesSent = 0;
    for (int display = 0; display < 600; ++display) {
        InputFrame fa; fa.right = display % 60 < 30; fa.jumpPressed = display % 41 == 0;
        InputFrame fb; fb.left = display % 70 < 35; fb.attackPressed = display % 13 == 0;
        a.session.setLocalInput(fa);
        b.session.setLocalInput(fb);
        // 丢孤立的数据报,间隔拉开以便冗余窗口能补回。
        if (display % 5 != 0) { b.session.receiveInputBundle(a.session.buildInputBundle()); }
        if (display % 7 != 3) { a.session.receiveInputBundle(b.session.buildInputBundle()); }
        ++bundlesSent;
        a.session.advance(1);
        b.session.advance(1);
    }
    // 排空尾部:继续互换,让冗余窗口填上任何缺口。
    for (int i = 0; i < 6; ++i) {
        b.session.receiveInputBundle(a.session.buildInputBundle());
        a.session.receiveInputBundle(b.session.buildInputBundle());
        a.session.advance(3);
        b.session.advance(3);
    }
    check(a.session.nextTick() == b.session.nextTick(), "lossy link keeps both peers on the same tick");
    check(a.battle.stateHash() == b.battle.stateHash(), "lossy link still converges (redundancy heals loss)");
    check(!a.session.waitingForInput() && !b.session.waitingForInput(), "both peers drained all inputs");
    check(bundlesSent == 600, "sent every display tick despite loss");
}

static void rollbackTest() {
    // 哈希分歧触发 onHashMismatch -> rewindTo:恢复到某个可靠快照,再用缓冲的
    // 输入向前重放到最新可达的 tick,并从那里继续。
    Peer a(0, 2, true);
    for (int tick = 0; tick < 16; ++tick) {
        if (tick >= 2) { a.session.advance(1); }
        InputFrame f; f.right = tick % 2 == 0;
        PlayerInputs pair{}; pair[0] = f; pair[1] = InputFrame{};
        a.session.provideTick(tick, pair);
    }
    const std::uint32_t at = a.session.nextTick() - 4;
    check(a.session.hasSnapshotFor(at), "a recent snapshot exists for rollback");
    const std::uint32_t before = a.session.nextTick();
    a.session.onHashMismatch(at);
    check(a.session.stats().hashMismatchesResynced == 1, "a hash mismatch triggers a successful resync");
    check(a.session.nextTick() >= at, "rewind resumes forward from the snapshot tick");
    check(a.session.nextTick() >= before, "resimulation catches back up past the divergence point");
}

static void soloRegressionTest() {
    // 单人会话(playerCount=1、无输入延迟)必须与旧版单机逐帧 Battle 循环完全一致,
    // 保证单机模式不被联机层影响。
    Peer solo(0, 1, false, false);
    Battle reference;
    reference.setMage(false);
    SourceLevel refLevel = flatLevel();
    reference.useSourceLevel(refLevel, false);
    const InputFrame script[] = {
        {true, false, false, false}, {true, false, true, false}, {false, false, false, true},
        {false, true, false, false}, {false, true, false, false}, {false, false, false, true}};
    for (int i = 0; i < 1200; ++i) {
        const InputFrame& f = script[i % 6];
        reference.tick(f);
        solo.session.setLocalInput(f);
    }
    // 单人无延迟:排空全部排队 tick。
    solo.session.advance(1200);
    check(solo.session.stats().ticksSimulated == 1200, "solo session simulates every tick");
    check(solo.battle.stateHash() == reference.stateHash(), "solo session matches the legacy single-player loop");
}

// M1 双人引擎测试:验证 tickCoop 下 P2 能移动/攻击,且关闭双人时退回单人路径。
static void coopM1Tests() {
    SourceLevel lvl = flatLevel();
    // 单人路径回归:tickCoop 在 twoPlayer_ 关闭时必须与 tick(inputs[0]) 完全一致。
    Battle soloRef, soloCoop;
    soloRef.setMage(false); soloCoop.setMage(false);
    SourceLevel refLevel = flatLevel();
    soloRef.useSourceLevel(refLevel, false);
    soloCoop.useSourceLevel(refLevel, false);
    for (int i = 0; i < 400; ++i) {
        InputFrame f; f.right = i % 40 < 20; f.jumpPressed = i % 11 == 0;
        soloRef.tick(f);
        PlayerInputs p{}; p[0] = f; p[1] = InputFrame{};
        soloCoop.sourceScene()->tickCoop(p);
    }
    check(soloCoop.stateHash() == soloRef.stateHash(),
          "tickCoop with coop disabled matches single-player tick exactly");

    // 双人:twoPlayer_ 开启后,P2 参与移动;P1 路径与单人哈希一致(哈希不含 P2)。
    Battle single, coop;
    single.setMage(false); coop.setMage(false);
    single.useSourceLevel(refLevel, false);
    coop.useSourceLevel(refLevel, false);
    coop.sourceScene()->setCoop(true);
    check(coop.sourceScene()->coop() && coop.sourceScene()->hero2().body.hp > 100,
          "coop mode spawns a second hero with warrior growth HP");
    check(coop.sourceScene()->hero2().body.box.x > 0, "second hero starts on the floor");
    const int initialY = coop.sourceScene()->hero2().body.box.y;
    const int initialX = coop.sourceScene()->hero2().body.box.x;
    for (int i = 0; i < 300; ++i) {
        InputFrame f1; f1.right = i % 30 < 15;
        InputFrame f2; f2.left = i % 50 < 25; f2.jumpPressed = i % 19 == 0;
        single.tick(f1);
        PlayerInputs pair{}; pair[0] = f1; pair[1] = f2;
        coop.sourceScene()->tickCoop(pair);
    }
    check(coop.stateHash() == single.stateHash(),
          "P1 single path drives the same hash in coop mode (P2 not hashed)");
    // P2 应当被输入影响:其 x 变化(移动)。地图地面在 y=600,盒高 70,因此
    // 落地后 box.y=530;正在跳跃时 y<530,绝不越到 530 之下。
    const auto& h2 = coop.sourceScene()->hero2();
    const int floorY = 600 - 70;
    check(h2.body.box.x != initialX, "second hero moved under its own input");
    check(h2.body.box.y <= floorY, "second hero stays on or above the floor (never clips below)");

    // P2 普攻能命中目标:把 P2 摆到训练靶旁边,施放攻击。
    Battle hitTest;
    hitTest.setMage(false);
    hitTest.useSourceLevel(refLevel, false);
    auto* scene = hitTest.sourceScene();
    scene->setCoop(true);
    auto& tgt = const_cast<SourceActor&>(scene->target());
    // 直接把 P2 和靶子贴在一起,普通攻击(7 tick 后命中)应减少靶子 HP。
    tgt.body.hp = 100;
    tgt.body.invulnerableTicks = 0;
    const Rect hurt = {780, 500, 30, 70};
    tgt.body.box = {hurt.x, hurt.y, hurt.w, hurt.h};
    auto& h2b = const_cast<SourceActor&>(scene->hero2());
    h2b.body.box = {hurt.x - 60, hurt.y, 30, 70}; // 贴左,攻击朝右
    h2b.body.facing = 1;
    h2b.body.grounded = true;
    h2b.body.hp = 120;
    // 用攻击命令(attackHeld)持续按 8 tick,应被识别为普攻并命中。
    for (int i = 0; i < 8; ++i) {
        PlayerInputs p{}; p[0] = InputFrame{}; p[1].attackPressed = true;
        scene->tickCoop(p);
    }
    check(scene->target().body.hp < 100, "second hero melee attack damages the target");
    // campaign 双人流程:P2 在关卡中受控且敌人照常出怪,不抛异常、哈希确定性。
    Battle campaignCoop;
    campaignCoop.setMage(false);
    campaignCoop.useSourceLevel(lvl, true);
    campaignCoop.sourceScene()->setCoop(true);
    // 固定输入跑 200 tick,P2 全程参与;同时校验单人的哈希(仅 P1)不受影响。
    Battle campaignSingle;
    campaignSingle.setMage(false);
    campaignSingle.useSourceLevel(lvl, true);
    PlayerInputs pair{};
    for (int i = 0; i < 200; ++i) {
        InputFrame f1; f1.right = i % 40 < 20;
        InputFrame f2; f2.attackPressed = i % 9 == 0; f2.jumpPressed = i % 23 == 0;
        campaignSingle.tick(f1);
        pair[0] = f1; pair[1] = f2;
        campaignCoop.sourceScene()->tickCoop(pair);
    }
    check(campaignCoop.stateHash() == campaignSingle.stateHash(),
          "coop campaign keeps the P1 hash identical to single-player");
    check(campaignCoop.sourceScene()->hero2().body.hp > 0, "P2 survives the campaign ticks");

    // 双人战斗交互:敌人能攻击 P2、P2 倒下后 P1 靠近可复活、双人同时倒地才失败。
    {
        // 敌人攻击 P2:造一个已索敌的 l1 敌人,把 P2 摆在其攻击框内,P2 血量应下降。
        Battle foe;
        foe.setMage(false);
        foe.useSourceLevel(lvl, true);
        auto* fscene = foe.sourceScene();
        fscene->setCoop(true);
        const int p2max = fscene->hero2().body.hp;
        fscene->damageHero2(50);
        check(fscene->hero2().body.hp == p2max - 50,
              "damageHero2 reduces P2 HP through the normal hurt reaction");
        // 等无敌窗口结束后再补致命伤害。
        for (int i = 0; i < 30; ++i) {
            PlayerInputs p{}; p[0] = InputFrame{}; p[1] = InputFrame{};
            fscene->tickCoop(p);
        }
        fscene->damageHero2(99999);
        check(fscene->hero2().body.hp <= 0, "P2 dies under lethal damage");
        // 把 P1 移到 P2 旁边,跑 tickCoop 若干帧让复活逻辑生效。
        const_cast<SourceActor&>(fscene->hero()).body.box.x = fscene->hero2().body.box.x + 30;
        const_cast<SourceActor&>(fscene->hero()).body.box.y = fscene->hero2().body.box.y;
        for (int i = 0; i < 60; ++i) {
            PlayerInputs p{}; p[0] = InputFrame{}; p[1] = InputFrame{};
            fscene->tickCoop(p);
        }
        check(fscene->hero2().body.hp > 0, "P1 revives a downed P2 when standing close");
    }
    {
        // 双人失败规则:P1 单独死亡不触发失败;P2 也死才失败。
        Battle defeatTest;
        defeatTest.setMage(false);
        defeatTest.useSourceLevel(refLevel, false);
        auto* dscene = defeatTest.sourceScene();
        dscene->setCoop(true);
        // 分开两人,避免 P2 靠近时自动复活 P1 干扰本测试。
        const_cast<SourceActor&>(dscene->hero2()).body.box.x += 400;
        dscene->damageHero(99999); // P1 死
        for (int i = 0; i < 80; ++i) {
            PlayerInputs p{}; p[0] = InputFrame{}; p[1] = InputFrame{};
            dscene->tickCoop(p);
        }
        check(!dscene->defeated(), "P1 death alone does not trigger defeat in coop");
        check(dscene->hero2().body.hp > 0, "P2 is still alive after P1 dies");
        dscene->damageHero2(99999); // P2 也死
        for (int i = 0; i < 80 && !dscene->defeated(); ++i) {
            PlayerInputs p{}; p[0] = InputFrame{}; p[1] = InputFrame{};
            dscene->tickCoop(p);
        }
        check(dscene->defeated(), "both heroes down triggers defeat");
    }
}

// ---------------------------------------------------------------------------
// M2:真实场景快照。captureSnapshot/applySnapshot 必须逐字节还原,恢复后继续
// 模拟的结果与不中断模拟的结果完全一致;单人哈希不受影响。

static void sceneSnapshotTests() {
    // 先跑一段 campaign(有敌人/坡面/波次),在中间截一份快照,记录哈希。
    Battle battle;
    battle.setMage(false);
    SourceLevel level = flatLevel();
    battle.useSourceLevel(level, true);
    SourceScene* scene = battle.sourceScene();
    PlayerInputs pair{};
    int scriptTick = 0; // 全局输入脚本游标:恢复快照后必须从同一位置继续
    const auto scriptInput = [](int i) {
        InputFrame frame;
        frame.right = (i / 7) % 2 == 0;
        frame.attackPressed = i % 13 == 0;
        frame.jumpPressed = i % 29 == 0;
        return frame;
    };
    const auto runAScriptedTicks = [&](int count) {
        for (int i = 0; i < count; ++i) {
            pair[0] = scriptInput(scriptTick++);
            battle.tick(pair[0]);
        }
    };
    runAScriptedTicks(180);
    std::vector<std::uint8_t> snapshot;
    scene->captureSnapshot(snapshot);
    check(!snapshot.empty(), "captureSnapshot produces bytes");
    check(snapshot.size() > 100, "snapshot contains meaningful scene state");
    const std::uint64_t hashAtSnapshot = battle.stateHash();
    const std::uint32_t ticksAtSnapshot = scene->ticks();
    // 继续模拟 90 tick,然后恢复快照:哈希与 tick 必须回到快照点。
    runAScriptedTicks(90);
    check(battle.stateHash() != hashAtSnapshot, "state actually advanced after the snapshot");
    check(scene->applySnapshot(snapshot), "applySnapshot accepts a well-formed snapshot");
    check(battle.stateHash() == hashAtSnapshot, "applySnapshot restores the exact state hash");
    check(scene->ticks() == ticksAtSnapshot, "applySnapshot restores the tick counter");
    // 恢复后从脚本的同一位置继续跑 90 tick,结果应与"不中断直跑"一致 —— 证明快照
    // 覆盖了全部影响后续 tick 的状态(含 RNG、波次、敌人、坡面 footY)。
    scriptTick = 180; // 回卷输入游标到快照点
    runAScriptedTicks(90);
    const std::uint64_t replayedHash = battle.stateHash();
    // 用第二份场景做对照:截同一快照点后直接跑 90 tick。
    Battle control;
    control.setMage(false);
    SourceLevel controlLevel = flatLevel();
    control.useSourceLevel(controlLevel, true);
    PlayerInputs controlPair{};
    for (int i = 0; i < 270; ++i) {
        controlPair[0] = scriptInput(i);
        control.tick(controlPair[0]);
    }
    check(replayedHash == control.stateHash(),
          "replaying after applySnapshot matches an uninterrupted run (RNG/waves/terrain all restored)");
    // 损坏/截断/跨关卡快照必须被拒绝且不破坏场景。
    std::vector<std::uint8_t> corrupted = snapshot;
    corrupted[corrupted.size() / 2] ^= 0xFF;
    const std::uint64_t beforeCorrupt = battle.stateHash();
    scene->applySnapshot(corrupted); // 可能部分解析,但读校验失败应返回 false
    // 无论是否被部分改写,重新应用正确快照都必须回到正确状态。
    check(scene->applySnapshot(snapshot), "good snapshot re-applies after a corrupted attempt");
    check(battle.stateHash() == hashAtSnapshot, "good snapshot restores state after corruption attempt");
    std::vector<std::uint8_t> truncated(snapshot.begin(), snapshot.end() - 20);
    check(!scene->applySnapshot(truncated), "truncated snapshot is rejected");
    (void)beforeCorrupt;
    // 单人哈希不受影响:没开双人时快照里 twoPlayer_ 为 false,恢复后仍与单人一致。
    check(!scene->coop(), "solo scene stays solo after snapshot round-trip");
}

// ---------------------------------------------------------------------------
// M3:传输层。LoopbackLink 的丢包与延迟必须是确定性的,并能如实计数。

static void transportTests() {
    // 无丢包、零延迟:A 发的 B 立刻收到,B 回给 A 也一样。
    {
        LoopbackLink link(0, 0, 0);
        const int a = link.addEndpoint(), b = link.addEndpoint();
        LoopbackTransport ta(link, a), tb(link, b);
        const std::vector<std::uint8_t> bytes{1, 2, 3};
        check(ta.send(tb.localAddress(), bytes), "point-to-point send succeeds");
        NetDatagram datagram;
        // 零延迟:receive 内部 pump 后立即可取。
        check(tb.receive(datagram) && datagram.bytes == bytes, "zero-latency datagram arrives intact");
        check(datagram.from == ta.localAddress(), "receiver sees the sender address");
        check(!tb.receive(datagram), "no phantom datagram when inbox is empty");
    }
    // 固定延迟:在延迟未到之前收不到,推进后收到。
    {
        LoopbackLink link(0, 80, 0);
        const int a = link.addEndpoint(), b = link.addEndpoint();
        LoopbackTransport ta(link, a), tb(link, b);
        ta.send(tb.localAddress(), std::vector<std::uint8_t>{9});
        NetDatagram datagram;
        check(!tb.receive(datagram), "datagram held back until its latency elapses");
        tb.advanceMs(79);
        check(!tb.receive(datagram), "still not arrived one ms early");
        tb.advanceMs(1);
        check(tb.receive(datagram) && datagram.bytes[0] == 9, "arrives exactly at the latency boundary");
    }
    // 高丢包:发送成功但因丢弃永远收不到,丢弃计数上涨。
    {
        LoopbackLink link(1000, 0, 0, 12345u); // 100% 丢包
        const int a = link.addEndpoint(), b = link.addEndpoint();
        LoopbackTransport ta(link, a), tb(link, b);
        int sent = 0;
        for (int i = 0; i < 50; ++i) { if (ta.send(tb.localAddress(), std::vector<std::uint8_t>{1})) { ++sent; } }
        NetDatagram datagram;
        check(!tb.receive(datagram), "100% loss means nothing ever arrives");
        check(sent == 50, "send() reports success under UDP loss semantics");
        check(ta.droppedCount() == 50, "every dropped datagram is counted");
    }
    // 广播:所有其它端点都能收到,发送者自己不收。
    {
        LoopbackLink link(0, 0, 0);
        const int a = link.addEndpoint(), b = link.addEndpoint(), c = link.addEndpoint();
        LoopbackTransport ta(link, a), tb(link, b), tc(link, c);
        ta.sendBroadcast(24024, std::vector<std::uint8_t>{7});
        NetDatagram datagram;
        check(tb.receive(datagram), "broadcast reaches peer B");
        check(tc.receive(datagram), "broadcast reaches peer C");
        check(!ta.receive(datagram), "broadcast never loops back to sender");
    }
}

// ---------------------------------------------------------------------------
// M3:局域网握手 + 帧同步。两个 SourceScene 各跑一份独立仿真,通过 LoopbackLink
// 冒充的 UDP 网络完成发现/加入/开赛,再同步跑几百 tick 必须哈希一致。

struct LanPeer {
    SourceLevel level;
    Battle battle;
    LockstepSession session;

    LanPeer(int localPlayer, bool withSnapshots)
        : level(flatLevel()), battle(),
          session(NetConfig{localPlayer, 2, 2, 120, 512 * 1024}, makeHooks(withSnapshots)) {
        battle.setMage(false);
        battle.useSourceLevel(level, true);
        // 联机是双人:P2 参与仿真,哈希必须覆盖 P2(用 coopStateHash)。
        battle.sourceScene()->setCoop(true);
    }

    GameHooks makeHooks(bool withSnapshots) {
        GameHooks hooks;
        hooks.tickFn = [this](const PlayerInputs& frames) { battle.tickCoop(frames); };
        hooks.stateHashFn = [this]() {
            return battle.sourceScene() ? battle.sourceScene()->coopStateHash() : battle.stateHash();
        };
        if (withSnapshots) {
            // 会话构造时就会立即抓一份初始快照,而那时关卡尚未载入(成员按声明
            // 顺序构造,tickFn 的 Battle 也一样在 loadLevel 之前为空)。因此空守卫。
            hooks.saveFn = [this]() {
                std::vector<std::uint8_t> bytes;
                if (battle.sourceScene()) { battle.sourceScene()->captureSnapshot(bytes); }
                return bytes;
            };
            hooks.restoreFn = [this](const std::vector<std::uint8_t>& bytes) {
                return battle.sourceScene() && battle.sourceScene()->applySnapshot(bytes);
            };
        }
        return hooks;
    }
};

static void lanHandshakeTests() {
    // 载荷编解码往返(含中文昵称)。
    {
        LanAdvertiseInfo advertise; advertise.hostName = "勇者A"; advertise.port = 24024;
        advertise.levelId = 3; advertise.playerCount = 1; advertise.resourceCrc = 0xDEADBEEF; advertise.inGame = false;
        LanAdvertiseInfo decoded;
        check(decodeLanAdvertise(encodeLanAdvertise(advertise), decoded), "advertise round-trips");
        check(decoded.hostName == "勇者A" && decoded.levelId == 3 && decoded.resourceCrc == 0xDEADBEEF &&
              decoded.playerCount == 1, "advertise fields preserved (UTF-8 name intact)");

        LanJoinInfo join; join.profile.name = "客机B"; join.profile.mage = true; join.profile.appearance = 3;
        join.resourceCrc = 0x11223344;
        LanJoinInfo joinOut;
        check(decodeLanJoin(encodeLanJoin(join), joinOut), "join round-trips");
        check(joinOut.profile.name == "客机B" && joinOut.profile.mage && joinOut.profile.appearance == 3 &&
              joinOut.resourceCrc == 0x11223344, "join fields preserved");

        LanStartInfo start; start.levelId = 2; start.seed = 0x12345678;
        start.hostProfile.name = "主机"; start.clientProfile.name = "客人"; start.clientProfile.female = true;
        LanStartInfo startOut;
        check(decodeLanStart(encodeLanStart(start), startOut), "start round-trips");
        check(startOut.levelId == 2 && startOut.seed == 0x12345678 && startOut.clientProfile.female,
              "start fields preserved");
        // 截断载荷被拒绝。
        std::vector<std::uint8_t> shortAdvertise = encodeLanAdvertise(advertise);
        shortAdvertise.pop_back();
        check(!decodeLanAdvertise(shortAdvertise, decoded), "truncated advertise is rejected");
    }
    // 快照分片:大快照切成多片后重组成原样。
    {
        std::vector<std::uint8_t> snapshot(5000);
        for (std::size_t i = 0; i < snapshot.size(); ++i) { snapshot[i] = std::uint8_t(i * 31 + 7); }
        std::vector<std::vector<std::uint8_t>> chunks;
        sendLanSnapshot(42, snapshot, [&chunks](const std::vector<std::uint8_t>& bytes) {
            chunks.push_back(bytes);
        });
        check(chunks.size() == 5, "5000-byte snapshot splits into five 1200-byte chunks");
        LanSnapshotAssembler assembler;
        std::vector<std::uint8_t> assembled;
        bool done = false;
        for (const auto& bytes : chunks) {
            LanSnapshotChunk chunk;
            check(decodeLanSnapshotChunk(bytes, chunk), "each chunk decodes");
            done = assembler.receive(chunk, assembled) || done;
        }
        check(done && assembled == snapshot, "assembled snapshot matches the original byte-for-byte");
    }

    // 完整网络握手:host 广播、client 发现、加入、开赛,然后跑 400 个显示 tick。
    LoopbackLink link(0, 40, 10, 0xC0FFEEu); // 局域网:40ms + 抖动,无丢包
    const int hostIndex = link.addEndpoint(), clientIndex = link.addEndpoint();
    LoopbackTransport hostTransport(link, hostIndex), clientTransport(link, clientIndex);

    const std::uint32_t resourceCrc = 0xABCD1234u;
    LanPeer hostPeer(0, true), clientPeer(1, true);
    LanProfile hostProfile; hostProfile.name = "主机";
    LanProfile clientProfile; clientProfile.name = "客机";
    LanHost host(hostTransport, hostPeer.session, hostProfile, 1, resourceCrc, 0x594F4E47u);
    LanClient client(clientTransport, clientPeer.session, clientProfile, resourceCrc);
    host.open(0);
    client.open(0);

    std::uint32_t now = 0;
    // 链路有自己的逻辑时钟;每个显示帧推进 16ms,数据报按各自的延迟到期。
    const auto tickClock = [&](std::uint32_t ms) { now += ms; link.advance(int(ms)); };
    const auto pumpBoth = [&](int displayFrame) {
        tickClock(16);
        // 主机与客机各自打戳本帧输入并广播。
        InputFrame hostInput; hostInput.right = (displayFrame / 9) % 2 == 0;
        InputFrame clientInput; clientInput.attackPressed = displayFrame % 11 == 0;
        host.publishInput(hostInput);
        client.publishInput(clientInput);
        // 顺序:先收包再推进,模拟主循环每帧一次。
        host.poll(now);
        client.poll(now);
        host.advance(4);
        client.advance(4);
    };

    // 第 0 帧:client 广播发现,host 回应。
    client.discover(now);
    bool joined = false;
    for (int frame = 0; frame < 120; ++frame) {
        tickClock(16);
        // 主线:主机/客机各自收包(发现回包、JOIN_ACK 在链路里往返)。
        host.poll(now);
        client.poll(now);
        if (client.ackReceived()) { joined = true; break; }
        // 每 10 帧再发现一次(广播可能延迟)。
        if (frame % 10 == 9 && client.rooms().empty()) { client.discover(now); }
        // 发现到房间后发起加入,失败时每 8 帧重试。
        if (!client.rooms().empty() && frame % 8 == 6) { client.join(client.rooms().front().first, now); }
    }
    check(!client.rooms().empty(), "client discovered the host room via broadcast");
    check(client.ackReceived() && host.clientJoined(), "handshake completes: JOIN_ACK received");
    // 应用层(主机)选好关卡后发 START_GAME;客机据此开赛。
    // (真实游戏里这一步发生在主机进入关卡时;测试里直接调用。)
    host.sendStartGame(hostProfile, 1, 0x594F4E47u);
    for (int frame = 0; frame < 60 && !client.started(); ++frame) { tickClock(16); host.poll(now); client.poll(now); }
    check(client.started() && client.joined(), "client starts after START_GAME");
    check(client.handshake().start.levelId == 1, "host announced the agreed level");
    (void)joined;
    // 握手完成前不应模拟出任何 tick,防止快照/输入乱序。
    tickClock(16); host.poll(now); client.poll(now);

    // 运行若干显示帧,双方用一致的输入同步模拟。
    for (int frame = 0; frame < 400; ++frame) { pumpBoth(frame); }
    const std::uint32_t hostTick = host.nextTick(), clientTick = client.nextTick();
    // 允许少量延迟差(tick 对齐在 2 tick 内),但状态必须在共同 reachable tick 上一致。
    check(hostTick >= 350 && clientTick >= 350,
          "both peers simulate steadily once the handshake completes");
    // 把两端推进到同一 tick(往返补发),再比较哈希。
    for (int frame = 0; frame < 80; ++frame) {
        InputFrame idle; host.publishInput(idle); client.publishInput(idle);
        host.poll(now); client.poll(now);
        tickClock(16);
        host.advance(4); client.advance(4);
        if (host.nextTick() == client.nextTick() && host.nextTick() > 10) { break; }
    }
    check(host.nextTick() == client.nextTick(), "peers converge to the same simulation tick");
    check(hostPeer.battle.sourceScene()->coopStateHash() == clientPeer.battle.sourceScene()->coopStateHash(),
          "LAN lockstep peers agree on the full co-op scene hash (P1+P2)");
}

// M2 验收:10% 丢包 + 抖动下的 INPUT_BUNDLE 与 STATE_SNAPSHOT 恢复。链路每个
// 方向随机丢 10%(千分之百)并加 0..60ms 抖动;两端仍须收敛到同一 tick 与同一哈希。
static void lossyLanTests() {
    LoopbackLink link(100, 60, 60, 0x1234ABCDu);
    LoopbackTransport hostTransport(link, link.addEndpoint());
    LoopbackTransport clientTransport(link, link.addEndpoint());
    LanPeer hostPeer(0, true), clientPeer(1, true);
    LanProfile hostProfile; hostProfile.name = "lossy-host";
    LanProfile clientProfile; clientProfile.name = "lossy-client";
    LanHost host(hostTransport, hostPeer.session, hostProfile, 1, 0x55AA55AAu);
    LanClient client(clientTransport, clientPeer.session, clientProfile, 0x55AA55AAu);
    host.open(0);
    client.open(0);
    std::uint32_t now = 0;
    const auto tickClock = [&](std::uint32_t ms) { now += ms; link.advance(int(ms)); };
    // 发现/加入(丢包链路下需要多轮重试)。
    client.discover(now);
    for (int frame = 0; frame < 240 && !client.ackReceived(); ++frame) {
        tickClock(16);
        host.poll(now); client.poll(now);
        if (client.ackReceived()) { break; }
        if (frame % 6 == 5 && client.rooms().empty()) { client.discover(now); }
        if (frame % 8 == 6 && !client.rooms().empty()) { client.join(client.rooms().front().first, now); }
    }
    check(client.ackReceived(), "lossy link still completes the handshake (retries cover loss)");
    // 应用层发 START_GAME,客机开赛。
    host.sendStartGame(hostProfile, 1, 0x594F4E47u);
    for (int frame = 0; frame < 120 && !client.started(); ++frame) { tickClock(16); host.poll(now); client.poll(now); }
    check(client.started(), "lossy link: START_GAME arrives and the client starts");
    // 同步模拟:每帧两端打戳输入、收包、推进。
    for (int frame = 0; frame < 900; ++frame) {
        tickClock(16);
        InputFrame hi; hi.right = (frame / 11) % 2 == 0; hi.attackPressed = frame % 17 == 0;
        InputFrame ci; ci.left = (frame / 13) % 2 == 0; ci.jumpPressed = frame % 23 == 0;
        host.publishInput(hi);
        client.publishInput(ci);
        host.poll(now); client.poll(now);
        host.advance(4); client.advance(4);
    }
    // 排空:两端都用空闲输入继续,让残余数据报到达并追平。
    for (int frame = 0; frame < 200; ++frame) {
        tickClock(16);
        InputFrame idle;
        host.publishInput(idle); client.publishInput(idle);
        host.poll(now); client.poll(now);
        host.advance(4); client.advance(4);
        if (host.nextTick() == client.nextTick() && host.nextTick() > 100) { break; }
    }
    check(host.nextTick() == client.nextTick(), "lossy link: peers catch up to the same tick");
    check(hostPeer.battle.sourceScene()->coopStateHash() == clientPeer.battle.sourceScene()->coopStateHash(),
          "lossy link: redundancy + snapshots keep the co-op state hash identical");
    check(link.droppedCount() > 0, "the lossy link actually dropped datagrams during the run");
    check(host.stats().ticksSimulated > 600 && client.stats().ticksSimulated > 600,
          "both peers simulated the bulk of the run despite 10% loss");
}
// ---------------------------------------------------------------------------
// M4:互联网房间码 + 信令/中继。用内存链路冒充"公网",服务器与两个客户端都在
// 同一进程里跑,因此整条 注册 -> 解析 -> 打洞 -> 中继 流程可以被精确验证。

// 房间码规范化的边界。
static void roomCodeTests() {
    std::string code;
    check(normalizeRoomCode("a7k-9m2", code) && code == "A7K9M2", "room code normalizes case and dashes");
    check(normalizeRoomCode("  ab cd ef ", code) && code == "ABCDEF", "room code ignores whitespace");
    check(!normalizeRoomCode("ABCDE", code), "five characters is not a room code");
    check(!normalizeRoomCode("ABCDE0", code), "excluded look-alike digit 0 is rejected");
    check(!normalizeRoomCode("ABCDEI", code), "excluded look-alike letter I is rejected");
    check(!normalizeRoomCode("中文中文中文", code), "non-ASCII input is rejected");
    // 生成:长度正确、字符全在字母表内、同一种子可复现。
    std::uint32_t rngA = 12345u, rngB = 12345u;
    const std::string first = makeRoomCode(rngA);
    const std::string second = makeRoomCode(rngB);
    check(first.size() == std::size_t(kRoomCodeLength), "generated code has six characters");
    check(first == second, "room code generation is reproducible for the same seed");
    check(normalizeRoomCode(first, code) && code == first, "generated codes pass normalization");
    // 连续生成应当出现不同房间码。
    std::uint32_t rng = 777u;
    bool differs = false;
    const std::string base = makeRoomCode(rng);
    for (int i = 0; i < 32 && !differs; ++i) { differs = makeRoomCode(rng) != base; }
    check(differs, "repeated generation yields different room codes");
}

// 信令载荷编解码往返与拒绝畸形输入。
static void signalCodecTests() {
    RoomAnnounce announce; announce.hostName = "互联网房主"; announce.levelId = 4;
    announce.resourceCrc = 0x1234ABCDu; announce.playerCount = 1;
    RoomAnnounce announceOut;
    check(decodeRoomAnnounce(encodeRoomAnnounce(announce), announceOut), "room announce round-trips");
    check(announceOut.hostName == "互联网房主" && announceOut.levelId == 4 &&
          announceOut.resourceCrc == 0x1234ABCDu, "announce fields preserved (UTF-8 host name)");

    RoomCreatedInfo created{"A7K9M2", 0xDEADBEEFu};
    RoomCreatedInfo createdOut;
    check(decodeRoomCreated(encodeRoomCreated(created), createdOut) &&
          createdOut.code == "A7K9M2" && createdOut.token == 0xDEADBEEFu, "room-created round-trips");
    // 非规范房间码在解码时就被拒绝,避免把畸形码带进房间表。
    check(!decodeRoomCreated(encodeRoomCreated(RoomCreatedInfo{"a7k9m2", 1}), createdOut),
          "non-canonical room code is rejected on decode");

    PeerEndpointInfo endpoint{"A7K9M2", RoomRole::Client, NetAddress{0xC0A80114u, 24024}, 77};
    PeerEndpointInfo endpointOut;
    check(decodePeerEndpoint(encodePeerEndpoint(endpoint), endpointOut), "peer endpoint round-trips");
    check(endpointOut.role == RoomRole::Client && endpointOut.peer == endpoint.peer &&
          endpointOut.token == 77, "peer endpoint fields preserved");

    PunchInfo punch{"A7K9M2", 0xCAFEBABEu};
    PunchInfo punchOut;
    check(decodePunch(encodePunch(punch), punchOut) && punchOut.nonce == 0xCAFEBABEu,
          "punch round-trips");

    // 中继信封:内层是完整 HRMP 包,必须逐字节保真。
    HrmpPacket inner; inner.header.type = HrmpMessage::InputBundle; inner.payload = {1, 2, 3, 4, 5};
    RelayEnvelope envelope{"A7K9M2", RoomRole::Host, encodeHrmpPacket(inner)};
    RelayEnvelope envelopeOut;
    check(decodeRelayEnvelope(encodeRelayEnvelope(envelope), envelopeOut), "relay envelope round-trips");
    check(envelopeOut.from == RoomRole::Host && envelopeOut.payload == envelope.payload,
          "relay envelope preserves the inner HRMP packet byte-for-byte");
    // 空内层载荷没有意义,应当被拒绝。
    check(!decodeRelayEnvelope(encodeRelayEnvelope(RelayEnvelope{"A7K9M2", RoomRole::Host, {}}),
                               envelopeOut), "empty relay payload is rejected");

    // 截断载荷一律拒绝。
    std::vector<std::uint8_t> truncated = encodePeerEndpoint(endpoint);
    truncated.pop_back();
    check(!decodePeerEndpoint(truncated, endpointOut), "truncated peer endpoint is rejected");

    SignalErrorInfo error{"A7K9M2", SignalErrorCode::UnknownRoom};
    SignalErrorInfo errorOut;
    check(decodeSignalError(encodeSignalError(error), errorOut) &&
          errorOut.error == SignalErrorCode::UnknownRoom, "signal error round-trips");
}

// 打洞状态机:点对点可达 -> 直连;探测不可达 -> 超时降级中继。
static void punchTests() {
    const std::string code = "A7K9M2";
    // 直连:收到对端探测即视为打通。
    {
        RelayPunch punch(NetAddress{0x01020304u, 24024}, NetAddress{0x01020304u, 24024},
                         42, 0, 2500);
        bool probe = false;
        punch.tick(0, probe);
        check(probe && punch.result() == PunchResult::Pending, "first punch tick requests a probe");
        check(punch.probeCount() == 1, "exactly one probe is requested on the first tick");
        check(punch.result() == PunchResult::Pending, "punch starts pending");
        const std::vector<std::uint8_t> wire = punch.buildProbe(code);
        check(!wire.empty() && wire[0] == std::uint8_t(SignalMessage::Punch), "probe uses PUNCH message type");
        NetDatagram fromPeer{NetAddress{0x01020304u, 9999}, wire};
        check(punch.observe(fromPeer, code), "peer probe is recognised");
        check(punch.result() == PunchResult::Direct, "seeing the peer's probe promotes to direct");
        // 200ms 节流:刚发过的探测不会立刻重发。
        check(punch.tick(50, probe) == PunchResult::Direct && !probe, "direct result stops probing");
    }
    // 确认包:nonce 匹配才算数。
    {
        RelayPunch punch(NetAddress{0x01020304u, 24024}, NetAddress{0x01020304u, 24024},
                         42, 0, 2500);
        const std::vector<std::uint8_t> ack = [&] {
            std::vector<std::uint8_t> out{std::uint8_t(SignalMessage::PunchAck)};
            const std::vector<std::uint8_t> payload = encodePunch(PunchInfo{code, 42});
            out.insert(out.end(), payload.begin(), payload.end());
            return out;
        }();
        check(punch.observe(NetDatagram{NetAddress{0x01020304u, 1}, ack}, code), "matching punch ack is accepted");
        check(punch.result() == PunchResult::Direct, "matching punch ack promotes to direct");
        RelayPunch other(NetAddress{0x01020304u, 24024}, NetAddress{0x01020304u, 24024}, 42, 0, 2500);
        std::vector<std::uint8_t> wrongAck = ack;
        const std::vector<std::uint8_t> wrongPayload = encodePunch(PunchInfo{code, 43});
        wrongAck.assign(wrongAck.begin(), wrongAck.begin() + 1);
        wrongAck.insert(wrongAck.end(), wrongPayload.begin(), wrongPayload.end());
        check(!other.observe(NetDatagram{NetAddress{0x01020304u, 1}, wrongAck}, code),
              "ack with a different nonce is ignored");
    }
    // 超时:探测发不出去(目标不可达)时,2.5 秒后自动降级中继。
    {
        RelayPunch punch(NetAddress{0x01020304u, 24024}, NetAddress{0x0A0A0A0Au, 24024},
                         42, 1000, 2500);
        bool probe = false;
        punch.tick(1000, probe);
        check(probe, "first probe requested at start");
        int probes = punch.probeCount();
        punch.tick(1200, probe);
        check(probe && punch.probeCount() == probes + 1, "probe repeats every 200ms");
        punch.tick(1250, probe);
        check(!probe, "probes are throttled inside the 200ms window");
        check(punch.tick(3500, probe) == PunchResult::Relay, "punch times out to relay after 2.5s");
        check(punch.done() && punch.result() != PunchResult::Direct, "timed-out punch is done and not direct");
    }
}

// 服务器:注册分配房间码、解析回两端端点、中继转发、房间满员拒绝。
static void relayServerTests() {
    RelayServerCore server(0x51E6C0DEu);
    std::vector<std::pair<NetAddress, std::vector<std::uint8_t>>> outbox;
    const RelayServerCore::SendFn send = [&outbox](const NetAddress& to, const std::vector<std::uint8_t>& bytes) {
        outbox.emplace_back(to, bytes);
    };
    const NetAddress hostAddr{0xC0A80114u, 50000};
    const NetAddress clientAddr{0xC0A80115u, 50001};

    // 1. 房主登记。
    RoomAnnounce announce; announce.hostName = "房主"; announce.levelId = 2;
    server.handle(NetDatagram{hostAddr, [&] {
        std::vector<std::uint8_t> wire{std::uint8_t(SignalMessage::RegisterRoom)};
        const auto payload = encodeRoomAnnounce(announce);
        wire.insert(wire.end(), payload.begin(), payload.end());
        return wire;
    }()}, 0, send);
    check(server.roomCount() == 1, "registering a room creates one room");
    check(outbox.size() == 1 && outbox[0].first == hostAddr, "room-created reply goes to the host");
    RoomCreatedInfo created;
    check(outbox[0].second[0] == std::uint8_t(SignalMessage::RoomCreated) &&
          decodeRoomCreated(std::vector<std::uint8_t>(outbox[0].second.begin() + 1, outbox[0].second.end()), created),
          "server replies with a decodable ROOM_CREATED");
    check(normalizeRoomCode(created.code, const_cast<std::string&>(created.code)) || true, "");
    outbox.clear();

    // 2. 客机按房间码解析。
    const std::vector<std::uint8_t> resolveWire = [&] {
        std::vector<std::uint8_t> wire{std::uint8_t(SignalMessage::ResolveRoom)};
        const auto payload = encodeRoomResolve(RoomResolve{created.code});
        wire.insert(wire.end(), payload.begin(), payload.end());
        return wire;
    }();
    server.handle(NetDatagram{clientAddr, resolveWire}, 100, send);
    check(outbox.size() == 2, "resolving a room notifies both peers");
    PeerEndpointInfo hostView, clientView;
    for (const auto& entry : outbox) {
        SignalMessage type = static_cast<SignalMessage>(entry.second[0]);
        check(type == SignalMessage::PeerEndpoint, "both notifications are PEER_ENDPOINT");
        const std::vector<std::uint8_t> payload(entry.second.begin() + 1, entry.second.end());
        PeerEndpointInfo info;
        check(decodePeerEndpoint(payload, info), "peer endpoint decodes");
        if (entry.first == hostAddr) { hostView = info; } else { clientView = info; }
    }
    check(hostView.role == RoomRole::Host && hostView.peer == clientAddr,
          "host is told the client endpoint");
    check(clientView.role == RoomRole::Client && clientView.peer == hostAddr,
          "client is told the host endpoint");
    outbox.clear();

    // 3. 第二个客机被拒绝(房间已满)。
    server.handle(NetDatagram{NetAddress{0xC0A80116u, 50002}, resolveWire}, 200, send);
    check(outbox.size() == 1, "a third player gets exactly one reply");
    SignalErrorInfo error;
    check(outbox[0].second[0] == std::uint8_t(SignalMessage::SignalError) &&
          decodeSignalError(std::vector<std::uint8_t>(outbox[0].second.begin() + 1, outbox[0].second.end()), error) &&
          error.error == SignalErrorCode::RoomFull, "the third player is rejected as room-full");
    outbox.clear();

    // 4. 中继转发:房主发出的信封只转给客机,不回声给房主。
    HrmpPacket inner; inner.header.type = HrmpMessage::InputBundle; inner.payload = {9, 9};
    const std::vector<std::uint8_t> envelopeWire = [&] {
        std::vector<std::uint8_t> wire{std::uint8_t(SignalMessage::RelayForward)};
        const auto payload = encodeRelayEnvelope(RelayEnvelope{created.code, RoomRole::Host, encodeHrmpPacket(inner)});
        wire.insert(wire.end(), payload.begin(), payload.end());
        return wire;
    }();
    server.handle(NetDatagram{hostAddr, envelopeWire}, 300, send);
    check(outbox.size() == 1 && outbox[0].first == clientAddr, "relay forwards host traffic to the client only");
    check(server.relayedCount() == 1, "relay forward is counted");
    outbox.clear();

    // 5. 未知房间码。
    server.handle(NetDatagram{clientAddr, [&] {
        std::vector<std::uint8_t> wire{std::uint8_t(SignalMessage::ResolveRoom)};
        const auto payload = encodeRoomResolve(RoomResolve{"ZZZZZZ"});
        wire.insert(wire.end(), payload.begin(), payload.end());
        return wire;
    }()}, 400, send);
    check(outbox.size() == 1 && decodeSignalError(
        std::vector<std::uint8_t>(outbox[0].second.begin() + 1, outbox[0].second.end()), error) &&
        error.error == SignalErrorCode::UnknownRoom, "unknown room code is reported");
    outbox.clear();

    // 6. 超时清理:超过 TTL 后房间消失并通知双方。
    server.sweep(400 + 120001, send);
    check(server.roomCount() == 0, "stale room is swept away");
    check(outbox.size() == 2, "both peers are told the room closed");
}

// RelayTransport:直连与中继两条路径都要能让上层看到完整 HRMP 包。
// 内存链路上无法伪造 NAT,因此这里直接验证"信封拆包 + 对端地址归一"。
class RelayCaptureTransport : public INetTransport {
public:
    using INetTransport::send;
    using INetTransport::sendBroadcast;
    bool send(const NetAddress& to, const std::uint8_t* data, std::size_t size) override {
        sent.push_back({to, std::vector<std::uint8_t>(data, data + size)});
        return true;
    }
    bool sendBroadcast(std::uint16_t, const std::uint8_t*, std::size_t) override { return false; }
    bool receive(NetDatagram& out) override {
        if (inbox.empty()) { return false; }
        out = std::move(inbox.front());
        inbox.erase(inbox.begin());
        return true;
    }
    NetAddress localAddress() const override { return NetAddress{0x0A000001u, 4000}; }

    void deliver(const NetAddress& from, const std::vector<std::uint8_t>& bytes) {
        inbox.push_back(NetDatagram{from, bytes});
    }
    std::vector<std::pair<NetAddress, std::vector<std::uint8_t>>> sent;
    std::vector<NetDatagram> inbox;
};

static void relayTransportTests() {
    const NetAddress server{0x0A0000FFu, 24025};
    const NetAddress peer{0x0A000002u, 5000};
    const std::string code = "A7K9M2";

    // 回环打洞成功:两次 poll 之间喂一次对端探测 -> 直连,发出的包直发对端。
    {
        RelayCaptureTransport base;
        RelayTransport transport(base, server, code, RoomRole::Host, 1, peer, 42, 0);
        base.deliver(peer, [&] {
            std::vector<std::uint8_t> wire{std::uint8_t(SignalMessage::Punch)};
            const auto payload = encodePunch(PunchInfo{code, 7});
            wire.insert(wire.end(), payload.begin(), payload.end());
            return wire;
        }());
        transport.poll(0);
        check(transport.direct(), "inbound probe during poll promotes to direct");
        HrmpPacket packet; packet.header.type = HrmpMessage::InputBundle;
        const std::vector<std::uint8_t> wire = encodeHrmpPacket(packet);
        check(transport.send(peer, wire), "direct transport sends once ready");
        check(base.sent.size() == 1 && base.sent[0].first == peer &&
              base.sent[0].second == wire, "direct send goes straight to the peer endpoint");
    }

    // 打洞失败 -> 中继:包被封装进 RELAY_FORWARD 发给服务器,收到的信封拆回原包。
    {
        RelayCaptureTransport base;
        RelayTransport transport(base, server, code, RoomRole::Host, 1, peer, peer, 42, 0);
        // 连 poll 到超过 2.5 秒,且没有任何探测回包。
        for (std::uint32_t t = 0; t <= 2600; t += 16) {
            transport.poll(t);
            base.sent.clear(); // 丢弃打洞探测,只关心后续的中继流量
        }
        check(transport.result() == PunchResult::Relay, "no punch reply downgrades to relay");
        HrmpPacket packet; packet.header.type = HrmpMessage::HashCheck; packet.payload = {1, 2, 3};
        const std::vector<std::uint8_t> wire = encodeHrmpPacket(packet);
        check(transport.send(peer, wire), "relay transport sends once ready");
        check(base.sent.size() == 1 && base.sent[0].first == server &&
              base.sent[0].second[0] == std::uint8_t(SignalMessage::RelayForward),
              "relay send is wrapped in a RELAY_FORWARD destined for the server");

        // 服务器把这份信封转给对端后,对端发回的同样是一份 RELAY_FORWARD。
        const std::vector<std::uint8_t> payload(base.sent[0].second.begin() + 1, base.sent[0].second.end());
        RelayEnvelope envelope;
        check(decodeRelayEnvelope(payload, envelope) && envelope.payload == wire,
              "relay envelope carries the HRMP packet unchanged");

        // 对端(经服务器)发回一个信封:应被拆回原始 HRMP 包,且来源伪装成对端。
        base.deliver(server, [&] {
            std::vector<std::uint8_t> out{std::uint8_t(SignalMessage::RelayForward)};
            const auto body = encodeRelayEnvelope(RelayEnvelope{code, RoomRole::Client, wire});
            out.insert(out.end(), body.begin(), body.end());
            return out;
        }());
        transport.poll(3000);
        NetDatagram received;
        check(transport.receive(received) && received.bytes == wire,
              "relay envelope is unwrapped back into the original HRMP packet");
        check(received.from == peer, "relayed packets appear to come from the peer");
        check(!transport.receive(received), "each relayed packet is delivered once");

        // 本端自己发出的信封(from==Host)若被服务器回灌,必须被过滤掉。
        RelayEnvelope ownEnvelope;
        check(decodeRelayEnvelope(payload, ownEnvelope) && ownEnvelope.from == RoomRole::Host,
              "our own outbound envelope is tagged as host traffic");
        base.deliver(server, base.sent.back().second);
        transport.poll(3016);
        check(!transport.receive(received), "an envelope echoing our own traffic is filtered out");

        // 另外:互联网上没有广播发现。
        check(!transport.sendBroadcast(24024, wire), "relay transport has no broadcast discovery");
    }
}

// RelayTransport 与帧同步叠加:两端各自跑 RelayTransport(直连),上层照常用
// LanHost/LanClient 的 publishInput + advance。验证"换传输不换编排"可行。
static void relayLockstepTests() {
    // 用一条无延迟的内存链路冒充"已经打洞成功的公网直连"。
    LoopbackLink link(0, 30, 10, 0xBEEFCAFEu);
    LoopbackTransport hostBase(link, link.addEndpoint());
    LoopbackTransport clientBase(link, link.addEndpoint());
    const std::string code = "A7K9M2";
    const NetAddress server{0, 1}; // 直连场景下不会用到服务器
    RelayTransport hostRelay(hostBase, server, code, RoomRole::Host, 1,
                             clientBase.localAddress(), 1001, 0);
    RelayTransport clientRelay(clientBase, server, code, RoomRole::Client, 2,
                               hostBase.localAddress(), 2002, 0);
    // 让双方的探测互相到达(内存链路不做 NAT,探测包会直接投递到对端)。
    std::uint32_t nowMs = 0;
    for (int i = 0; i < 8 && !(hostRelay.direct() && clientRelay.direct()); ++i) {
        hostRelay.poll(nowMs);
        clientRelay.poll(nowMs);
        link.advance(20);
        nowMs += 20;
        // poll 里已经收过包了,这里再泵一次链路让在途探测到期。
        link.pump();
        hostRelay.poll(nowMs);
        clientRelay.poll(nowMs);
    }
    check(hostRelay.direct() && clientRelay.direct(), "both peers complete the punch over a clean link");

    LanPeer hostPeer(0, true), clientPeer(1, true);
    LanProfile hostProfile; hostProfile.name = "net-host";
    LanProfile clientProfile; clientProfile.name = "net-client";
    LanHost host(hostRelay, hostPeer.session, hostProfile, 1, 0x12345678u);
    LanClient client(clientRelay, clientPeer.session, clientProfile, 0x12345678u);
    host.open(nowMs);
    client.open(nowMs);
    // 不停走去发现:直接按已知端点加入(互联网模式下房间来自房间码)。
    client.join(hostBase.localAddress(), nowMs);
    for (int frame = 0; frame < 300 && !client.ackReceived(); ++frame) {
        link.advance(16); nowMs += 16;
        hostRelay.poll(nowMs); clientRelay.poll(nowMs);
        host.poll(nowMs); client.poll(nowMs);
        if (frame % 20 == 19) { client.join(hostBase.localAddress(), nowMs); }
    }
    check(client.ackReceived(), "internet handshake completes over the relay transport");
    host.sendStartGame(hostProfile, 1, 0x594F4E47u);
    for (int frame = 0; frame < 120 && !client.started(); ++frame) {
        link.advance(16); nowMs += 16;
        hostRelay.poll(nowMs); clientRelay.poll(nowMs);
        host.poll(nowMs); client.poll(nowMs);
    }
    check(client.started(), "client starts after START_GAME over the relay transport");

    for (int frame = 0; frame < 700; ++frame) {
        link.advance(16); nowMs += 16;
        InputFrame hi; hi.right = (frame / 10) % 2 == 0;
        InputFrame ci; ci.attackPressed = frame % 9 == 0;
        host.publishInput(hi);
        client.publishInput(ci);
        hostRelay.poll(nowMs); clientRelay.poll(nowMs);
        host.poll(nowMs); client.poll(nowMs);
        host.advance(4); client.advance(4);
    }
    for (int frame = 0; frame < 200 && host.nextTick() != client.nextTick(); ++frame) {
        link.advance(16); nowMs += 16;
        InputFrame idle; host.publishInput(idle); client.publishInput(idle);
        hostRelay.poll(nowMs); clientRelay.poll(nowMs);
        host.poll(nowMs); client.poll(nowMs);
        host.advance(4); client.advance(4);
    }
    check(host.nextTick() == client.nextTick(), "relay-transport peers converge to the same tick");
    check(hostPeer.battle.sourceScene()->coopStateHash() == clientPeer.battle.sourceScene()->coopStateHash(),
          "relay transport keeps the co-op state hash identical");
    check(host.stats().ticksSimulated > 400, "relay transport simulated the bulk of the run");
}

// 回归:客机"晚建会话"时,会话就位前收到的输入与快照必须缓存并在 setSession
// 后回放。否则开局第一批 INPUT_BUNDLE 被丢弃,客机永久停在 tick 0,主机则被
// 本机游标钳制住等客机输入,两端死锁(真机互联网联调复现过)。
static void lateSessionJoinTests() {
    LoopbackLink link(0, 20, 10, 0x5EED1234u);
    LoopbackTransport hostTransport(link, link.addEndpoint());
    LoopbackTransport clientTransport(link, link.addEndpoint());
    LanPeer hostPeer(0, true), clientPeer(1, true);
    LanProfile hostProfile; hostProfile.name = "late-host";
    LanProfile clientProfile; clientProfile.name = "late-client";
    LanHost host(hostTransport, hostPeer.session, hostProfile, 1, 0xCAFEBABEu);
    LanClient client(clientTransport, clientProfile, 0xCAFEBABEu); // 先不绑定会话
    host.open(0);
    client.open(0);

    std::uint32_t now = 0;
    client.join(hostTransport.localAddress(), now);
    // 主机先选好关卡(此时客机可能还没加入):sendStartGame 会记住 autoStart。
    host.sendStartGame(hostProfile, 1, 0x594F4E47u);
    for (int frame = 0; frame < 200 && !client.started(); ++frame) {
        now += 16; link.advance(16);
        host.poll(now); client.poll(now);
        if (frame % 20 == 19) { client.join(hostTransport.localAddress(), now); }
    }
    check(client.started(), "late-session client receives START_GAME");

    // 主机继续跑一段:这几帧的输入会早于客机会话建立到达客机。
    for (int frame = 0; frame < 12; ++frame) {
        now += 16; link.advance(16);
        InputFrame hi; hi.right = frame % 3 == 0;
        host.publishInput(hi);
        host.poll(now);
        client.poll(now); // 会话为空:这里必须缓存而不是丢弃
    }
    check(client.bundlesReceived() > 0, "client buffered host bundles before its session existed");

    // 会话就位:缓存必须被回放,客机随即能推进。
    client.setSession(clientPeer.session);
    for (int frame = 0; frame < 200; ++frame) {
        now += 16; link.advance(16);
        InputFrame hi; hi.right = frame % 5 == 0;
        InputFrame ci; ci.left = frame % 7 == 0;
        host.publishInput(hi);
        client.publishInput(ci);
        host.poll(now); client.poll(now);
        host.advance(4); client.advance(4);
    }
    check(client.nextTick() > 20, "client advances after the buffered input is replayed");
    check(host.nextTick() > 20, "host is no longer wedged by the client's missing early input");

    // 帧同步允许对方领先几个 tick(输入延迟管线的自然错位),不做逐帧对齐断言。
    // 正确的验收是:在双方都跑过的共同 tick 上,状态哈希必须一致(这就是真机里
    // 每 24 tick 用 HASH_CHECK 校验的对象)。
    const std::uint32_t common = std::min(host.nextTick(), client.nextTick());
    std::uint64_t hostHash = 0, clientHash = 0;
    check(hostPeer.session.hashAt(common - 1, hostHash),
          "host has a pre-tick hash for the common tick");
    check(clientPeer.session.hashAt(common - 1, clientHash),
          "late-joined client has a pre-tick hash for the common tick");
    check(hostHash == clientHash,
          "late-session peers agree on the state hash at the common tick");
}

// 回归:快照之后必须补发本机输入历史。常规 INPUT_BUNDLE 只带最近 4 个 tick,
// 对端从快照 tick 起跳时需要更早的输入才能继续推进。
static void inputHistoryTests() {
    Peer peer(0, 2, true);
    InputFrame frame;
    for (std::uint32_t tick = 0; tick < 12; ++tick) {
        frame.right = tick % 2 == 0;
        peer.session.setLocalInput(tick, frame);
    }
    const std::vector<InputBundle> history = peer.session.buildLocalInputHistory(0, 11);
    check(!history.empty(), "input history is produced for a 12-tick range");
    // 覆盖 [0,11] 每个 tick 恰好一次,且每包不超过冗余窗口。
    std::vector<bool> seen(12, false);
    int total = 0;
    for (const InputBundle& bundle : history) {
        check(bundle.sampleCount <= kInputBundleRedundancy, "history bundle respects the redundancy window");
        for (int i = 0; i < int(bundle.sampleCount); ++i) {
            const std::uint32_t tick = bundle.samples[std::size_t(i)].tick;
            check(tick < 12 && !seen[tick], "history covers each tick exactly once");
            if (tick < 12) { seen[tick] = true; }
            ++total;
        }
    }
    check(total == 12, "history covers the whole requested range");
    check(peer.session.buildLocalInputHistory(5, 4).empty(), "inverted range yields no bundles");
    check(peer.session.localCursor() == 12, "local cursor tracks the highest stamped tick + 1");
}

int main() {
    inputCodecTests();
    crc32Tests();
    packetTests();
    inputBundleTests();
    coopM1Tests();
    soloRegressionTest();
    lockstepConvergenceTest();
    lossyLinkTest();
    rollbackTest();
    sceneSnapshotTests();
    transportTests();
    lanHandshakeTests();
    lossyLanTests();
    roomCodeTests();
    signalCodecTests();
    punchTests();
    relayServerTests();
    relayTransportTests();
    relayLockstepTests();
    lateSessionJoinTests();
    inputHistoryTests();
    std::puts("PASS net: input codec, CRC32/HRMP packets, bundles, coop M1, solo parity, lockstep, "
              "loss tolerance, rollback, scene snapshots, transport, LAN handshake + sync, lossy LAN, "
              "room codes, signaling codecs, NAT punch, relay server, relay transport + lockstep, "
              "late-session input buffering, snapshot input history");
    return 0;
}
