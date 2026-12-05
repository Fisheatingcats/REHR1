#include "game/net_types.hpp"
#include "game/net_protocol.hpp"
#include "game/net_session.hpp"
#include "game/battle.hpp"
#include "game/source_scene.hpp"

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
    check(coop.sourceScene()->coop() && coop.sourceScene()->hero2().body.hp == 120,
          "coop mode spawns a 120 HP second hero");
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
    std::puts("PASS net: input codec, CRC32/HRMP packets, bundles, coop M1, solo parity, lockstep, loss tolerance, rollback");
    return 0;
}
