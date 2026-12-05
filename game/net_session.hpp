#pragma once

// HRMP/1 帧同步会话:带输入延迟的确定性帧同步 + 有界的回滚快照缓冲。每个
// 对端只在集齐所有玩家某个 tick 的输入后才模拟该 tick,因此两端运行完全一致
// 的状态,stateHash() 必须一致;出现分歧时回滚到最近的一致快照并用已修正的
// 输入重新模拟。
//
// 纯 C++(无 socket),因此 PC 核心测试可以直接驱动它;游戏侧通过 GameHooks
// 提供 SourceScene 的 tick/哈希/序列化回调,使会话层不依赖任何渲染器或 socket。
//
// 快照约定:把"tick T 之前"的游戏状态命名为 T。因此应用快照 T 并运行 tick T
// 即可重现全新运行在 tick T 开始时的状态。

#include "game/net_types.hpp"
#include "game/net_protocol.hpp"

#include <array>
#include <cstdint>
#include <functional>
#include <map>
#include <vector>

namespace heroroad {

// 会话驱动游戏所用的回调。tick N 消费 tick N 的玩家输入。save/restore 是
// 可选的回滚支持;两者皆空时退化为仅用输入纠偏(如局域网哈希极少分歧的情况)。
struct GameHooks {
    std::function<void(const PlayerInputs&)> tickFn;
    std::function<std::uint64_t()> stateHashFn;
    // 可选:完整状态保存/恢复。
    std::function<std::vector<std::uint8_t>()> saveFn;
    std::function<bool(const std::vector<std::uint8_t>&)> restoreFn;
};

struct NetConfig {
    int localPlayer = 0;           // 本端在 teamArr 顺序中的槽位
    int playerCount = 2;           // 运行一个 tick 必须就位的槽位数(1 = 单人)
    int inputDelayTicks = 2;       // 运行前要求的缓冲 tick 数
    int rollbackWindowTicks = 120; // 快照历史深度(24 Hz 下约 5 秒)
    int maxSnapshotBytes = 256 * 1024;
};

struct SessionStats {
    std::uint32_t ticksSimulated = 0;
    std::uint32_t hashesCompared = 0;
    std::uint32_t hashMismatchesResynced = 0;
    std::uint32_t resyncsFailed = 0;
    int smoothedRttMs = 0;
};

class LockstepSession {
public:
    LockstepSession(NetConfig config, GameHooks hooks);

    // 记录本端在显式 `tick`(即将渲染的显示 tick)上的输入。tick 允许超前于
    // 仿真;会话只在某个 tick 的所有玩家输入都到达后才模拟它,因此输入延迟
    // 就等于调用方显示 tick 领先仿真的程度。
    void setLocalInput(std::uint32_t tick, const InputFrame& frame);

    // 记录本端在当前显示 tick 上的输入:每次调用自动分配一个连续 tick,对应
    // 一帧渲染 = 一个逻辑 tick。仿真推进到缓冲输入允许的范围。
    //
    // 多人会话里显示游标不能无限制地超前仿真:若本端因载入/长时间卡顿暂停
    // 仿真,游标会一路狂奔,之后对端需要的旧 tick 早已滚出冗余窗口,双方永久
    // 卡死。钳制一个宽松的上限(只是防止失控,不做流量整形——钳得太紧会让
    // setLocalInput 反复写同一个 tick,把显示 tick 静默丢掉,反而拖低吞吐)。
    // 单人会话(playerCount==1)没有对端,不钳制。
    void setLocalInput(const InputFrame& frame) {
        if (config_.playerCount > 1) {
            constexpr std::uint32_t kMaxLeadTicks = 16;
            const std::uint32_t limit = nextTick_ + kMaxLeadTicks;
            if (localCursor_ > limit) { localCursor_ = limit; }
        }
        setLocalInput(localCursor_, frame);
    }

    // 记录从收到的 INPUT_BUNDLE 中获得的两玩家输入。count 说明该发送方拥有
    // 多少个槽位;每个新 tick 的输入都会并入回滚窗口,因此丢失一个数据报可由
    // 下一个数据报补回。
    void receiveInputBundle(const InputBundle& bundle);

    // 一次性为一个 tick 提供两位玩家的输入(本地双人/测试用,无需延迟领先)。
    void provideTick(std::uint32_t tick, const PlayerInputs& frames);

    // 尽量运行尽可能多的缓冲 tick(上限 maxTicks)。每个 tick 只有在其所有
    // 玩家输入及本机输入都就绪后才运行。返回本次实际模拟的 tick 数。
    int advance(int maxTicks = 1);

    // 本端已为某个仿真未到达的显示 tick 打戳,即画面领先、正等待对端相应输入。
    bool waitingForInput() const {
        if (localCursor_ <= nextTick_) { return false; }
        return !readyToRun(nextTick_);
    }
    std::uint32_t nextTick() const { return nextTick_; }
    bool hasSnapshotFor(std::uint32_t tick) const { return snapshotOf(tick) != nullptr; }
    // nextTick() 之后是否存在缺某位玩家输入的记录 tick(用于触发补发请求)。
    bool hasInputGapAtOrAfter(std::uint32_t tick) const;

    // 回滚到不晚于 `tick` 的最近快照,恢复它,然后用缓冲输入重放到最新可达
    // tick。用于 HASH_CHECK 分歧(主机哈希权威)或 STATE_SNAPSHOT 替换。
    // 没有可用快照时返回 false 且不改变任何状态。
    bool rewindTo(std::uint32_t tick);

    // 采纳外部提供的权威状态:未来 tick 从 `tick` 开始编号,保留 `tick` 及其后
    // 的缓冲输入。无 restore 回调时返回 false。
    bool adoptRemoteSnapshot(std::uint32_t tick, const std::vector<std::uint8_t>& state);

    // 构造覆盖回滚窗口(新在前)的 INPUT_BUNDLE,接收方可借此补回最多
    // kInputBundleRedundancy 个丢失数据报。
    InputBundle buildInputBundle() const;

    // 本机显示游标:下一个要打戳输入的 tick。已打戳的最大 tick 是它减一。
    std::uint32_t localCursor() const { return localCursor_; }

    // 构造覆盖 [firstTick, lastTick] 区间内本机槽位输入的 bundle 序列(每包最多
    // kInputBundleRedundancy 个采样)。常规 INPUT_BUNDLE 只带最近几个 tick,
    // 对端若晚起步(或刚采纳权威快照),更早的输入会永远等不到而互相卡死,
    // 因此发快照时要一并补发这段历史。
    std::vector<InputBundle> buildLocalInputHistory(std::uint32_t firstTick,
                                                    std::uint32_t lastTick) const;

    SessionStats stats() const { return stats_; }
    void notePingRtt(int rttMs) {
        stats_.smoothedRttMs = stats_.smoothedRttMs == 0 ? rttMs
            : (stats_.smoothedRttMs * 7 + rttMs) / 8;
    }

    // 当游戏某个 tick 模拟后的哈希与主机上报的不符时调用;回滚到该 tick 重放。
    void onHashMismatch(std::uint32_t tick);

    // 当前状态哈希(调用方提供的回调);未提供时返回 0。
    std::uint64_t currentHash() const { return hooks_.stateHashFn ? hooks_.stateHashFn() : 0; }
    // 查询某个 tick 的"进入前"状态哈希(与 HASH_CHECK 的约定一致:hashOf(T)
    // 是运行 tick T 之前的状态哈希)。只保留最近 kHashHistoryTicks 个 tick。
    bool hashAt(std::uint32_t tick, std::uint64_t& out) const {
        for (const auto& entry : hashHistory_) {
            if (entry.tick == tick) { out = entry.hash; return true; }
        }
        return false;
    }
    static constexpr std::size_t kHashHistoryTicks = 512;
    // 捕获当前完整状态(供 STATE_SNAPSHOT 使用);无保存回调时返回 false。
    bool captureState(std::vector<std::uint8_t>& out) const {
        if (!hooks_.saveFn) { return false; }
        out = hooks_.saveFn();
        return true;
    }

private:
    struct TickInputs {
        std::array<InputFrame, kMaxPlayers> frames{};
        std::array<bool, kMaxPlayers> have{};
    };
    struct Snapshot {
        std::uint32_t tick = 0;
        std::vector<std::uint8_t> state;
    };

    bool readyToRun(std::uint32_t tick) const;
    void runTick(std::uint32_t tick);
    void recordHash(std::uint32_t tick, std::uint64_t hash);
    void pushSnapshot(std::uint32_t tick, std::vector<std::uint8_t>&& state);
    const Snapshot* snapshotOf(std::uint32_t tick) const;
    void pruneSnapshots(std::uint32_t keepFromTick);
    void pruneInputs();

    NetConfig config_;
    GameHooks hooks_;
    std::uint32_t nextTick_ = 0;
    // 显示游标:调用方下一个要打戳输入的 tick。单人模式下与 nextTick_ 保持
    // 一致(输入即仿真);联网模式下会领先 nextTick_ 一个缓冲延迟。
    std::uint32_t localCursor_ = 0;
    std::map<std::uint32_t, TickInputs> inputs_; // tick -> 累积输入
    std::vector<Snapshot> snapshots_;           // tick 进入前的状态,升序排列
    SessionStats stats_;
    struct TickHash { std::uint32_t tick; std::uint64_t hash; };
    // 最近若干 tick 的"进入前"哈希,供 HASH_CHECK 校验与回滚判断使用。
    std::vector<TickHash> hashHistory_;
    std::size_t hashHistoryHead_ = 0;           // 环形缓冲写入位置
};

} // namespace heroroad