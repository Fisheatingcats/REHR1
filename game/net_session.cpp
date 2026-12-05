#include "game/net_session.hpp"

#include <algorithm>
#include <utility>

namespace heroroad {

LockstepSession::LockstepSession(NetConfig config, GameHooks hooks)
    : config_(config), hooks_(std::move(hooks)) {
    if (config_.inputDelayTicks < 0) { config_.inputDelayTicks = 0; }
    if (config_.playerCount < 1) { config_.playerCount = 1; }
    if (config_.playerCount > kMaxPlayers) { config_.playerCount = kMaxPlayers; }
    if (config_.localPlayer < 0 || config_.localPlayer >= config_.playerCount) { config_.localPlayer = 0; }
    if (config_.rollbackWindowTicks < 1) { config_.rollbackWindowTicks = 1; }
    // 初始状态也保留一份快照,这样最早期的分歧也能一路回滚到场景初始状态。
    // 空快照(例如场景尚未载入)会被跳过,避免把无效状态当作回滚点。
    if (hooks_.saveFn) {
        std::vector<std::uint8_t> state = hooks_.saveFn();
        if (!state.empty() && int(state.size()) <= config_.maxSnapshotBytes) {
            pushSnapshot(0, std::move(state));
        }
    }
}

void LockstepSession::setLocalInput(std::uint32_t tick, const InputFrame& frame) {
    // 面向未来 tick 的本机输入照常入缓冲;已经模拟过的 tick 直接忽略。
    if (tick < nextTick_) { return; }
    inputs_[tick].frames[std::size_t(config_.localPlayer)] = frame;
    inputs_[tick].have[std::size_t(config_.localPlayer)] = true;
    if (localCursor_ <= tick) { localCursor_ = tick + 1; }
}

void LockstepSession::provideTick(std::uint32_t tick, const PlayerInputs& frames) {
    // 供本地双人及测试使用:两个槽位同时就位,无输入延迟提前量。
    inputs_[tick].frames = frames;
    inputs_[tick].have = {true, true};
    if (localCursor_ <= tick) { localCursor_ = tick + 1; }
}

void LockstepSession::receiveInputBundle(const InputBundle& bundle) {
    // 每个样本携带发送方自己在对应 tick 窗口内的输入。只收录非本机槽位,
    // 本机自己的输入绝不从网络上拿(否则会把自己的输入回灌造成闭环)。
    for (int s = 0; s < int(bundle.sampleCount) && s < kInputBundleRedundancy; ++s) {
        const InputSample& sample = bundle.samples[std::size_t(s)];
        if (sample.tick < nextTick_) { continue; } // 已经模拟完的 tick
        for (std::uint8_t p = 0; p < sample.count && p < kMaxPlayers; ++p) {
            if (int(p) == config_.localPlayer) { continue; }
            inputs_[sample.tick].frames[std::size_t(p)] = sample.frames[std::size_t(p)];
            inputs_[sample.tick].have[std::size_t(p)] = true;
        }
    }
}

bool LockstepSession::readyToRun(std::uint32_t tick) const {
    const auto it = inputs_.find(tick);
    if (it == inputs_.end()) { return false; }
    for (int player = 0; player < config_.playerCount; ++player) {
        if (!it->second.have[std::size_t(player)]) { return false; }
    }
    return true;
}

bool LockstepSession::hasInputGapAtOrAfter(std::uint32_t tick) const {
    // 只看比 `tick` 更新的记录;正好缺在 `tick` 上的那一个正是让卡住的根因,
    // 由冗余窗口去补,不算作缺口。
    for (const auto& entry : inputs_) {
        if (entry.first <= tick) { continue; }
        for (int player = 0; player < config_.playerCount; ++player) {
            if (!entry.second.have[std::size_t(player)]) { return true; }
        }
    }
    return false;
}

int LockstepSession::advance(int maxTicks) {
    int ran = 0;
    while (ran < maxTicks) {
        if (!readyToRun(nextTick_)) { break; }
        runTick(nextTick_);
        ++nextTick_;
        ++ran;
        pruneInputs();
    }
    return ran;
}

void LockstepSession::runTick(std::uint32_t tick) {
    const auto it = inputs_.find(tick);
    PlayerInputs frames{};
    if (it != inputs_.end()) { frames = it->second.frames; }
    // 在运行之前保存快照,这样回滚到该 tick 就能恢复进入状态。序列化结果
    // 超过预算时跳过。
    if (hooks_.saveFn) {
        std::vector<std::uint8_t> state = hooks_.saveFn();
        if (!state.empty() && state.size() <= std::size_t(config_.maxSnapshotBytes)) {
            pushSnapshot(tick, std::move(state));
        }
    }
    // 记录"进入 tick T 之前"的哈希,与 HASH_CHECK 的约定一致。
    recordHash(tick, currentHash());
    hooks_.tickFn(frames);
    ++stats_.ticksSimulated;
}

void LockstepSession::recordHash(std::uint32_t tick, std::uint64_t hash) {
    if (hashHistory_.size() < kHashHistoryTicks) {
        hashHistory_.push_back({tick, hash});
    } else {
        hashHistory_[hashHistoryHead_] = {tick, hash};
        hashHistoryHead_ = (hashHistoryHead_ + 1) % kHashHistoryTicks;
    }
}

void LockstepSession::pushSnapshot(std::uint32_t tick, std::vector<std::uint8_t>&& state) {
    for (auto& existing : snapshots_) {
        if (existing.tick == tick) { existing.state = std::move(state); return; }
    }
    snapshots_.push_back(Snapshot{tick, std::move(state)});
    std::sort(snapshots_.begin(), snapshots_.end(),
              [](const Snapshot& a, const Snapshot& b) { return a.tick < b.tick; });
    pruneSnapshots(nextTick_ > std::uint32_t(config_.rollbackWindowTicks)
                       ? nextTick_ - std::uint32_t(config_.rollbackWindowTicks) : 0);
}

void LockstepSession::pruneSnapshots(std::uint32_t keepFromTick) {
    // 保留时间线上不大于 keepFromTick 的最新一条快照(这样回滚总有一个可落点),
    // 以及所有更新的快照;超出回滚窗口长度的再按旧到新丢弃。
    snapshots_.erase(std::remove_if(snapshots_.begin(), snapshots_.end(),
        [keepFromTick](const Snapshot& s) { return s.tick < keepFromTick; }), snapshots_.end());
    if (snapshots_.size() > std::size_t(config_.rollbackWindowTicks) + 1) {
        snapshots_.erase(snapshots_.begin(),
                         snapshots_.begin() + long(snapshots_.size()) - (config_.rollbackWindowTicks + 1));
    }
}

const LockstepSession::Snapshot* LockstepSession::snapshotOf(std::uint32_t tick) const {
    const Snapshot* found = nullptr;
    for (const auto& s : snapshots_) {
        if (s.tick <= tick) { found = &s; } else { break; }
    }
    return found;
}

void LockstepSession::pruneInputs() {
    // 只保留可能还要重放的部分(近一段过去 + 未来)。
    const std::uint32_t horizon = nextTick_ > std::uint32_t(config_.rollbackWindowTicks)
        ? nextTick_ - std::uint32_t(config_.rollbackWindowTicks) : 0;
    inputs_.erase(inputs_.begin(), inputs_.lower_bound(horizon));
}

bool LockstepSession::rewindTo(std::uint32_t tick) {
    if (!hooks_.restoreFn) { return false; }
    const Snapshot* snap = snapshotOf(tick);
    if (!snap) { return false; }
    // 重放目标:从快照所在 tick 起,一直重放到输入全部就绪的最后一个 tick。
    std::uint32_t lastReady = snap->tick;
    while (readyToRun(lastReady)) { ++lastReady; }
    if (lastReady == snap->tick) { return false; } // 没有需要重放的内容
    if (!hooks_.restoreFn(snap->state)) { return false; }
    ++stats_.hashMismatchesResynced;
    nextTick_ = snap->tick;
    // 丢弃比已恢复快照更新的快照,避免后续推送与陈旧分支冲突。
    snapshots_.erase(std::remove_if(snapshots_.begin(), snapshots_.end(),
        [snap](const Snapshot& s) { return s.tick > snap->tick; }), snapshots_.end());
    // 向前重放。
    while (nextTick_ < lastReady && readyToRun(nextTick_)) {
        runTick(nextTick_);
        ++nextTick_;
    }
    return true;
}

bool LockstepSession::adoptRemoteSnapshot(std::uint32_t tick, const std::vector<std::uint8_t>& state) {
    if (!hooks_.restoreFn) { return false; }
    if (!hooks_.restoreFn(state)) { return false; }
    nextTick_ = tick;
    // 显示游标不能留在被采纳 tick 的后面,否则后续本机输入会全部被当作
    // "已模拟过的 tick"丢弃,会话从此不再推进。
    if (localCursor_ < tick) { localCursor_ = tick; }
    snapshots_.clear();
    pushSnapshot(tick, std::vector<std::uint8_t>(state));
    // 忘记被采纳 tick 之前缓冲的输入。
    inputs_.erase(inputs_.begin(), inputs_.lower_bound(tick));
    return true;
}

void LockstepSession::onHashMismatch(std::uint32_t tick) {
    ++stats_.hashesCompared;
    if (!rewindTo(tick)) { ++stats_.resyncsFailed; }
}

InputBundle LockstepSession::buildInputBundle() const {
    InputBundle bundle;
    // 覆盖本机已经打戳的最新的 kInputBundleRedundancy 个显示 tick,新在前。
    // 每个 peer 只序列化自己拥有的槽位(playerCount>1 时主机是 0 号槽、客机是
    // 1 号槽);单人会话无对端,只带一个采样即可。
    const std::uint32_t newest = localCursor_ ? localCursor_ - 1 : 0;
    const std::uint8_t count = std::uint8_t(config_.playerCount);
    int stored = 0;
    for (int back = 0; back < kInputBundleRedundancy; ++back) {
        if (newest < std::uint32_t(back)) { break; }
        const std::uint32_t tick = newest - std::uint32_t(back);
        const auto it = inputs_.find(tick);
        if (it == inputs_.end() || !it->second.have[std::size_t(config_.localPlayer)]) { continue; }
        InputSample& sample = bundle.samples[std::size_t(stored)];
        sample.tick = tick;
        sample.count = count;
        sample.frames = it->second.frames;
        ++stored;
    }
    bundle.sampleCount = std::uint8_t(stored);
    return bundle;
}

std::vector<InputBundle> LockstepSession::buildLocalInputHistory(std::uint32_t firstTick,
                                                                 std::uint32_t lastTick) const {
    std::vector<InputBundle> out;
    if (lastTick < firstTick) { return out; }
    // 按冗余窗口分组,每组一包;组内仍按"新在前"排列,与常规 bundle 语义一致。
    for (std::uint32_t base = firstTick; base <= lastTick;
         base += std::uint32_t(kInputBundleRedundancy)) {
        if (base < firstTick) { break; } // 溢出保护:base 回绕后结束
        const std::uint32_t top =
            std::min(lastTick, base + std::uint32_t(kInputBundleRedundancy - 1));
        InputBundle bundle;
        std::uint8_t stored = 0;
        for (std::uint32_t t = top;; --t) {
            const auto it = inputs_.find(t);
            if (it != inputs_.end() && it->second.have[std::size_t(config_.localPlayer)]) {
                InputSample& sample = bundle.samples[std::size_t(stored)];
                sample.tick = t;
                sample.count = std::uint8_t(config_.playerCount);
                sample.frames = it->second.frames;
                ++stored;
            }
            if (t == base) { break; }
        }
        bundle.sampleCount = stored;
        if (stored > 0) { out.push_back(bundle); }
    }
    return out;
}

} // namespace heroroad