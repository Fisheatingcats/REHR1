#include "game/net_lan.hpp"

#include <algorithm>
#include <utility>

namespace heroroad {
namespace {

// 小端/u8 前缀字符串等基础编码。和 net_protocol.cpp 的做法保持一致。
void putU8(std::vector<std::uint8_t>& out, std::uint8_t value) { out.push_back(value); }
void putU16(std::vector<std::uint8_t>& out, std::uint16_t value) {
    out.push_back(std::uint8_t(value)); out.push_back(std::uint8_t(value >> 8));
}
void putU32(std::vector<std::uint8_t>& out, std::uint32_t value) {
    out.push_back(std::uint8_t(value)); out.push_back(std::uint8_t(value >> 8));
    out.push_back(std::uint8_t(value >> 16)); out.push_back(std::uint8_t(value >> 24));
}
// 字符串最长 64 字节(UTF-8 下约 21 个汉字),足够显示昵称又不会溢出载荷。
void putString(std::vector<std::uint8_t>& out, const std::string& text) {
    const std::size_t length = std::min<std::size_t>(text.size(), 64u);
    putU8(out, std::uint8_t(length));
    out.insert(out.end(), text.begin(), text.begin() + long(length));
}

bool getU8(const std::vector<std::uint8_t>& in, std::size_t& pos, std::uint8_t& value) {
    if (pos + 1 > in.size()) { return false; }
    value = in[pos++];
    return true;
}
bool getU16(const std::vector<std::uint8_t>& in, std::size_t& pos, std::uint16_t& value) {
    if (pos + 2 > in.size()) { return false; }
    value = std::uint16_t(in[pos] | (std::uint16_t(in[pos + 1]) << 8)); pos += 2;
    return true;
}
bool getU32(const std::vector<std::uint8_t>& in, std::size_t& pos, std::uint32_t& value) {
    if (pos + 4 > in.size()) { return false; }
    value = std::uint32_t(in[pos]) | (std::uint32_t(in[pos + 1]) << 8) |
            (std::uint32_t(in[pos + 2]) << 16) | (std::uint32_t(in[pos + 3]) << 24);
    pos += 4;
    return true;
}
bool getString(const std::vector<std::uint8_t>& in, std::size_t& pos, std::string& value) {
    std::uint8_t length = 0;
    if (!getU8(in, pos, length)) { return false; }
    if (pos + length > in.size()) { return false; }
    value.assign(in.begin() + long(pos), in.begin() + long(pos + length));
    pos += length;
    return true;
}
bool atEnd(const std::vector<std::uint8_t>& in, std::size_t pos) { return pos == in.size(); }

void putProfile(std::vector<std::uint8_t>& out, const LanProfile& profile) {
    putString(out, profile.name);
    putU8(out, std::uint8_t((profile.mage ? 1 : 0) | (profile.female ? 2 : 0)));
    putU8(out, std::uint8_t(profile.appearance));
}
bool getProfile(const std::vector<std::uint8_t>& in, std::size_t& pos, LanProfile& profile) {
    std::uint8_t flags = 0, appearance = 1;
    if (!getString(in, pos, profile.name) || !getU8(in, pos, flags) || !getU8(in, pos, appearance)) {
        return false;
    }
    profile.mage = (flags & 1u) != 0;
    profile.female = (flags & 2u) != 0;
    profile.appearance = appearance < 1 ? 1 : appearance > 4 ? 4 : appearance;
    return true;
}

// 哈希拆成两个 u32 写入,避免依赖 64 位小端字节序。
void putHash(std::vector<std::uint8_t>& out, std::uint64_t hash) {
    putU32(out, std::uint32_t(hash & 0xFFFFFFFFu));
    putU32(out, std::uint32_t(hash >> 32));
}
bool getHash(const std::vector<std::uint8_t>& in, std::size_t& pos, std::uint64_t& hash) {
    std::uint32_t lo = 0, hi = 0;
    if (!getU32(in, pos, lo) || !getU32(in, pos, hi)) { return false; }
    hash = std::uint64_t(lo) | (std::uint64_t(hi) << 32);
    return true;
}
} // namespace

std::vector<std::uint8_t> encodeLanAdvertise(const LanAdvertiseInfo& info) {
    std::vector<std::uint8_t> out;
    putString(out, info.hostName);
    putU16(out, info.port);
    putU16(out, info.levelId);
    putU8(out, info.playerCount);
    putU32(out, info.resourceCrc);
    putU8(out, std::uint8_t(info.inGame ? 1 : 0));
    return out;
}

bool decodeLanAdvertise(const std::vector<std::uint8_t>& bytes, LanAdvertiseInfo& out) {
    std::size_t pos = 0;
    LanAdvertiseInfo info;
    std::uint8_t inGame = 0;
    if (!getString(bytes, pos, info.hostName) || !getU16(bytes, pos, info.port) ||
        !getU16(bytes, pos, info.levelId) || !getU8(bytes, pos, info.playerCount) ||
        !getU32(bytes, pos, info.resourceCrc) || !getU8(bytes, pos, inGame) || !atEnd(bytes, pos)) {
        return false;
    }
    info.inGame = inGame != 0;
    out = std::move(info);
    return true;
}

std::vector<std::uint8_t> encodeLanJoin(const LanJoinInfo& info) {
    std::vector<std::uint8_t> out;
    putProfile(out, info.profile);
    putU32(out, info.resourceCrc);
    return out;
}

bool decodeLanJoin(const std::vector<std::uint8_t>& bytes, LanJoinInfo& out) {
    std::size_t pos = 0;
    LanJoinInfo info;
    if (!getProfile(bytes, pos, info.profile) || !getU32(bytes, pos, info.resourceCrc) ||
        !atEnd(bytes, pos)) {
        return false;
    }
    out = std::move(info);
    return true;
}

std::vector<std::uint8_t> encodeLanJoinAck(const LanJoinAck& ack) {
    std::vector<std::uint8_t> out;
    putU8(out, ack.result);
    putU8(out, ack.slot);
    putU32(out, ack.sessionToken);
    putProfile(out, ack.hostProfile);
    return out;
}

bool decodeLanJoinAck(const std::vector<std::uint8_t>& bytes, LanJoinAck& out) {
    std::size_t pos = 0;
    LanJoinAck ack;
    if (!getU8(bytes, pos, ack.result) || !getU8(bytes, pos, ack.slot) ||
        !getU32(bytes, pos, ack.sessionToken) || !getProfile(bytes, pos, ack.hostProfile) ||
        !atEnd(bytes, pos)) {
        return false;
    }
    out = ack;
    return true;
}

std::vector<std::uint8_t> encodeLanStart(const LanStartInfo& info) {
    std::vector<std::uint8_t> out;
    putU16(out, info.levelId);
    putU32(out, info.seed);
    putProfile(out, info.hostProfile);
    putProfile(out, info.clientProfile);
    return out;
}

bool decodeLanStart(const std::vector<std::uint8_t>& bytes, LanStartInfo& out) {
    std::size_t pos = 0;
    LanStartInfo info;
    if (!getU16(bytes, pos, info.levelId) || !getU32(bytes, pos, info.seed) ||
        !getProfile(bytes, pos, info.hostProfile) || !getProfile(bytes, pos, info.clientProfile) ||
        !atEnd(bytes, pos)) {
        return false;
    }
    out = std::move(info);
    return true;
}

std::vector<std::uint8_t> encodeLanSnapshotChunk(std::uint32_t tick, std::uint16_t index,
                                                std::uint16_t count, std::uint32_t totalBytes,
                                                const std::uint8_t* data, std::size_t size) {
    std::vector<std::uint8_t> out;
    putU32(out, tick);
    putU16(out, index);
    putU16(out, count);
    putU32(out, totalBytes);
    putU16(out, std::uint16_t(size));
    out.insert(out.end(), data, data + size);
    return out;
}

bool decodeLanSnapshotChunk(const std::vector<std::uint8_t>& bytes, LanSnapshotChunk& out) {
    std::size_t pos = 0;
    std::uint16_t size = 0;
    LanSnapshotChunk chunk;
    if (!getU32(bytes, pos, chunk.tick) || !getU16(bytes, pos, chunk.index) ||
        !getU16(bytes, pos, chunk.count) || !getU32(bytes, pos, chunk.totalBytes) ||
        !getU16(bytes, pos, size)) {
        return false;
    }
    if (chunk.count == 0 || chunk.index >= chunk.count) { return false; }
    if (pos + size != bytes.size()) { return false; }
    chunk.data.assign(bytes.begin() + long(pos), bytes.end());
    out = std::move(chunk);
    return true;
}

void sendLanSnapshot(std::uint32_t tick, const std::vector<std::uint8_t>& snapshot,
                     const std::function<void(const std::vector<std::uint8_t>&)>& sender) {
    if (!sender) { return; }
    const std::size_t total = snapshot.size();
    const std::size_t chunkCount = (total + kLanSnapshotChunkSize - 1) / kLanSnapshotChunkSize;
    const std::uint16_t count = std::uint16_t(std::min<std::size_t>(chunkCount, 0xFFFFu));
    for (std::uint16_t index = 0; index < count; ++index) {
        const std::size_t offset = std::size_t(index) * kLanSnapshotChunkSize;
        const std::size_t size = std::min(kLanSnapshotChunkSize, total - offset);
        sender(encodeLanSnapshotChunk(tick, index, count, std::uint32_t(total),
                                      snapshot.data() + offset, size));
    }
}

bool LanSnapshotAssembler::receive(const LanSnapshotChunk& chunk, std::vector<std::uint8_t>& out) {
    Entry& entry = pending_[chunk.tick];
    if (entry.count != chunk.count || entry.totalBytes != chunk.totalBytes) {
        entry = Entry{};
        entry.count = chunk.count;
        entry.totalBytes = chunk.totalBytes;
        entry.parts.assign(chunk.count, {});
    }
    if (entry.parts[std::size_t(chunk.index)].empty() && !chunk.data.empty()) {
        entry.parts[std::size_t(chunk.index)] = chunk.data;
        ++entry.received;
    }
    if (entry.received < entry.count) { return false; }
    std::vector<std::uint8_t> assembled;
    assembled.reserve(entry.totalBytes);
    for (const auto& part : entry.parts) { assembled.insert(assembled.end(), part.begin(), part.end()); }
    pending_.erase(chunk.tick);
    if (assembled.size() != entry.totalBytes) { return false; }
    out = std::move(assembled);
    return true;
}

void LanSnapshotAssembler::reset() { pending_.clear(); }

// ---------------------------------------------------------------------------
// 主机

LanHost::LanHost(INetTransport& transport, LockstepSession& session, LanProfile profile,
                 int levelId, std::uint32_t resourceCrc, std::uint32_t seed)
    : transport_(&transport), session_(&session), profile_(std::move(profile)),
      levelId_(levelId), resourceCrc_(resourceCrc), seed_(seed) {}

LanHost::LanHost(INetTransport& transport, LanProfile profile, int levelId,
                 std::uint32_t resourceCrc, std::uint32_t seed)
    : transport_(&transport), profile_(std::move(profile)),
      levelId_(levelId), resourceCrc_(resourceCrc), seed_(seed) {}

void LanHost::setSession(LockstepSession& session) { session_ = &session; }

void LanHost::setTransport(INetTransport& transport) {
    // 互联网模式在打洞完成后把传输从 UdpTransport 换成 RelayTransport。
    transport_ = &transport;
}

void LanHost::resetHandshake() {
    // 关卡切换后:旧的 sessionToken 与客机槽位全部作废,客机需重新加入。
    handshake_ = {};
    peerJoined_ = false;
    started_ = false;
    lastHashCheckTick_ = 0;
    lastSnapshotTick_ = 0;
}

void LanHost::open(std::uint32_t nowMs) {
    opened_ = true;
    nowMs_ = nowMs;
}

std::uint32_t LanHost::nextTick() const { return session_ ? session_->nextTick() : 0; }

void LanHost::sendTo(const NetAddress& to, HrmpMessage type, const std::vector<std::uint8_t>& payload,
                     std::uint16_t flags) {
    HrmpPacket packet;
    packet.header.type = type;
    packet.header.flags = flags;
    packet.header.seq = seq_++;
    packet.header.sessionToken = handshake_.sessionToken;
    packet.payload = payload;
    transport_->send(to, encodeHrmpPacket(packet));
}

void LanHost::poll(std::uint32_t nowMs) {
    if (!opened_) { open(nowMs); }
    nowMs_ = nowMs;
    NetDatagram datagram;
    while (transport_->receive(datagram)) { handleDatagram(datagram, nowMs); }
    if (!started_) { return; }
    const std::uint32_t tick = session_ ? session_->nextTick() : 0;
    // 开赛握手包可能丢失:客机没有回应输入之前,每 500ms 重发一次 START_GAME
    // (UDP 上"可靠"只能靠调用方重发来近似)。
    if (handshake_.complete && !peerBundleArrived_ && nowMs_ - lastStartMs_ >= 500) {
        lastStartMs_ = nowMs_;
        sendTo(handshake_.peer, HrmpMessage::StartGame, encodeLanStart(handshake_.start));
    }
    // 开赛后每 24 tick(1 秒)下发一次权威哈希供客机校验。
    if (tick != lastHashCheckTick_ && tick % 24 == 0) {
        lastHashCheckTick_ = tick;
        std::vector<std::uint8_t> payload;
        putU32(payload, tick);
        putHash(payload, session_ ? session_->currentHash() : 0);
        sendTo(handshake_.peer, HrmpMessage::HashCheck, payload);
    }
    // 兜底:每 96 tick(4 秒)下发一份完整权威快照,客机在哈希分歧时凭它静默纠偏。
    // 分歧极其罕见,周期快照的带宽开销可以接受。
    if (tick != lastSnapshotTick_ && tick % 96 == 0) {
        lastSnapshotTick_ = tick;
        sendSnapshotNow();
    }
    // 死锁兜底:双方的仿真互相等待对方已滚出窗口的输入时,`tick` 会长期不动。
    // 此时按真实时间每 2 秒补发一份当前权威快照,客机据此从主机的进度起跳,
    // 单边恢复同步(主机不需要客机过去的输入)。
    if (handshake_.complete && nowMs_ - lastSnapshotMs_ >= 2000) {
        lastSnapshotMs_ = nowMs_;
        sendSnapshotNow();
    }
}

void LanHost::handleDatagram(const NetDatagram& datagram, std::uint32_t nowMs) {
    HrmpPacket packet;
    if (!decodeHrmpPacket(datagram.bytes, packet)) { return; }
    switch (packet.header.type) {
        case HrmpMessage::LanDiscover: {
            // 已满员就不再应答发现;没有客机时(即便主机已进关卡等待)仍要应答,
            // 否则客机永远发现不了这个房间。
            if (peerJoined_) { return; }
            LanAdvertiseInfo info;
            info.hostName = profile_.name;
            info.port = transport_->localAddress().port;
            info.levelId = std::uint16_t(levelId_);
            info.playerCount = peerJoined_ ? 2 : 1;
            info.resourceCrc = resourceCrc_;
            info.inGame = false;
            HrmpPacket reply;
            reply.header.type = HrmpMessage::LanAdvertise;
            reply.header.seq = seq_++;
            reply.payload = encodeLanAdvertise(info);
            transport_->send(datagram.from, encodeHrmpPacket(reply));
            break;
        }
        case HrmpMessage::JoinRequest:
            handleJoin(packet, datagram.from);
            break;
        case HrmpMessage::InputBundle: {
            if (!started_ || !peerJoined_ || datagram.from != handshake_.peer) { return; }
            InputBundle bundle;
            if (session_ && decodeInputBundle(packet.payload, bundle)) {
                session_->receiveInputBundle(bundle);
                // 一旦收到对端输入,就说明客机已收到 START_GAME,不必再重发。
                peerBundleArrived_ = true;
            }
            break;
        }
        case HrmpMessage::Leave:
            peerJoined_ = false;
            handshake_.complete = false;
            break;
        default:
            break;
    }
    (void)nowMs;
}

void LanHost::handleJoin(const HrmpPacket& packet, const NetAddress& from) {
    // 已满员时拒绝新的加入;没有客机时接受(主机可能已进入关卡等待)。
    if (peerJoined_) { return; }
    LanJoinInfo info;
    if (!decodeLanJoin(packet.payload, info)) { return; }
    LanJoinAck ack;
    ack.hostProfile = profile_;
    if (info.resourceCrc != resourceCrc_) { ack.result = 2; }
    else { ack.result = 0; ack.slot = 1; }
    if (ack.result == 0) {
        handshake_.peer = from;
        handshake_.sessionToken = nextToken_++;
        ack.sessionToken = handshake_.sessionToken;
        handshake_.start.levelId = std::uint16_t(levelId_);
        handshake_.start.seed = seed_;
        handshake_.start.hostProfile = profile_;
        handshake_.start.clientProfile = info.profile;
        peerJoined_ = true;
    }
    sendTo(from, HrmpMessage::JoinAck, encodeLanJoinAck(ack));
    if (ack.result == 0) {
        handshake_.complete = true;
        // 主机已选好关卡(游戏进行中),客机加入后立即补发 START_GAME,让客机
        // 载入同一关卡。
        if (autoStart_) {
            started_ = true;
            lastStartMs_ = nowMs_;
            sendTo(from, HrmpMessage::StartGame, encodeLanStart(handshake_.start));
            std::printf("lan_start_sent_on_join level=%d\n", levelId_);
            // 主机此时可能已经跑了很久。客机新建会话从 tick 0 起步时,主机 tick 0
            // 的输入早已滚出发送窗口,双方会互相等死。因此紧跟着下发一份当前 tick
            // 的权威快照,客机采纳后直接从主机的进度起跳。
            sendSnapshotNow();
        }
    }
}

void LanHost::beginGame() {}

void LanHost::sendStartGame(const LanProfile& hostProfile, int levelId, std::uint32_t seed) {
    levelId_ = levelId;
    seed_ = seed;
    handshake_.start.levelId = std::uint16_t(levelId);
    handshake_.start.seed = seed;
    handshake_.start.hostProfile = hostProfile;
    // 记录关卡/种子,客机加入后若尚未开始可据此补发。
    autoStart_ = true;
    if (!peerJoined_) { return; } // 尚无客机:等它加入时由 handleJoin 补发
    started_ = true;
    lastHashCheckTick_ = 0;
    lastSnapshotTick_ = 0;
    sendTo(handshake_.peer, HrmpMessage::StartGame, encodeLanStart(handshake_.start));
    lastStartMs_ = nowMs_;
    std::printf("lan_start_sent level=%d\n", levelId);
}

void LanHost::publishInput(const InputFrame& frame) {
    ++publishCount_;
    session_->setLocalInput(frame);
    if (started_ && handshake_.complete) { broadcastBundle(); }
}

void LanHost::broadcastBundle() {
    const InputBundle bundle = session_->buildInputBundle();
    sendTo(handshake_.peer, HrmpMessage::InputBundle, encodeInputBundle(bundle));
    ++bundlesSent_;
}

int LanHost::advance(int maxTicks) { return session_ ? session_->advance(maxTicks) : 0; }

void LanHost::sendSnapshotNow() {
    if (!started_ || !handshake_.complete) { return; }
    std::vector<std::uint8_t> snapshot;
    if (!session_ || !session_->captureState(snapshot)) { return; }
    const std::uint32_t tick = session_ ? session_->nextTick() : 0;
    sendLanSnapshot(tick, snapshot, [this](const std::vector<std::uint8_t>& bytes) {
        sendTo(handshake_.peer, HrmpMessage::StateSnapshot, bytes, kHrmpFlagReliable);
    });
    // 紧随快照补发"快照 tick 之后"本机尚未被对端确认收到的输入历史。
    // 常规 INPUT_BUNDLE 只带最近 4 个 tick;客机若刚采纳快照或晚加入,更早的
    // 输入永远等不到,双方会互相卡死在同一个 tick 上。本机显示游标被钳制在
    // nextTick+16 以内,因此这段历史最多十几 tick、至多几包。
    const std::uint32_t cursor = session_ ? session_->localCursor() : 0;
    if (cursor > tick) {
        for (const InputBundle& bundle : session_->buildLocalInputHistory(tick, cursor - 1)) {
            sendTo(handshake_.peer, HrmpMessage::InputBundle, encodeInputBundle(bundle));
        }
    }
}

// ---------------------------------------------------------------------------
// 客机

LanClient::LanClient(INetTransport& transport, LockstepSession& session, LanProfile profile,
                     std::uint32_t resourceCrc)
    : transport_(&transport), session_(&session), profile_(std::move(profile)),
      resourceCrc_(resourceCrc) {}

LanClient::LanClient(INetTransport& transport, LanProfile profile, std::uint32_t resourceCrc)
    : transport_(&transport), profile_(std::move(profile)), resourceCrc_(resourceCrc) {}

void LanClient::setTransport(INetTransport& transport) { transport_ = &transport; }

void LanClient::setSession(LockstepSession& session) {
    session_ = &session;
    snapshots_.reset();
    pendingChecks_.clear();
    needsResync_ = false;
    // 客机在会话就位前收到的输入/快照(开局第一批包)此刻补交给会话,否则
    // 主机早期的输入会永久缺失,双方从 tick 0 起互相等死。
    flushBeforeSession();
}

void LanClient::bufferBeforeSession(const InputBundle& bundle) {
    preSessionBundles_.push_back(bundle);
}

void LanClient::bufferBeforeSession(std::uint32_t tick, const std::vector<std::uint8_t>& snapshot) {
    preSessionSnapshots_.emplace_back(tick, snapshot);
}

void LanClient::flushBeforeSession() {
    if (!session_) {
        preSessionBundles_.clear();
        preSessionSnapshots_.clear();
        return;
    }
    // 先采纳最新的一份快照(开局快照通常就在其中),再补上对端输入历史。
    if (!preSessionSnapshots_.empty()) {
        const auto& latest = preSessionSnapshots_.back();
        if (session_->nextTick() == 0 || latest.first > session_->nextTick()) {
            session_->adoptRemoteSnapshot(latest.first, latest.second);
        }
    }
    for (const InputBundle& bundle : preSessionBundles_) { session_->receiveInputBundle(bundle); }
    preSessionBundles_.clear();
    preSessionSnapshots_.clear();
}

void LanClient::open(std::uint32_t nowMs) {
    opened_ = true;
    nowMs_ = nowMs;
}

std::uint32_t LanClient::nextTick() const { return session_ ? session_->nextTick() : 0; }

void LanClient::sendTo(HrmpMessage type, const std::vector<std::uint8_t>& payload, std::uint16_t flags) {
    HrmpPacket packet;
    packet.header.type = type;
    packet.header.flags = flags;
    packet.header.seq = seq_++;
    packet.header.sessionToken = handshake_.sessionToken;
    packet.payload = payload;
    transport_->send(handshake_.peer, encodeHrmpPacket(packet));
}

void LanClient::discover(std::uint32_t nowMs) {
    nowMs_ = nowMs;
    lastDiscoverMs_ = nowMs;
    HrmpPacket packet;
    packet.header.type = HrmpMessage::LanDiscover;
    packet.header.seq = seq_++;
    transport_->sendBroadcast(24024, encodeHrmpPacket(packet));
}

void LanClient::join(const NetAddress& host, std::uint32_t nowMs) {
    nowMs_ = nowMs;
    joinTarget_ = host;
    resendJoin(nowMs);
}

void LanClient::resendJoin(std::uint32_t nowMs) {
    lastJoinMs_ = nowMs;
    LanJoinInfo info;
    info.profile = profile_;
    info.resourceCrc = resourceCrc_;
    HrmpPacket packet;
    packet.header.type = HrmpMessage::JoinRequest;
    packet.header.flags = kHrmpFlagReliable;
    packet.header.seq = seq_++;
    packet.payload = encodeLanJoin(info);
    transport_->send(joinTarget_, encodeHrmpPacket(packet));
}

void LanClient::poll(std::uint32_t nowMs) {
    if (!opened_) { open(nowMs); }
    nowMs_ = nowMs;
    NetDatagram datagram;
    while (transport_->receive(datagram)) { handleDatagram(datagram, nowMs); }
    // 未收到回包时每 500ms 重发 JOIN_REQ(可靠语义的简单实现)。
    if (!handshake_.complete && joinTarget_.port != 0 && nowMs - lastJoinMs_ >= 500) { resendJoin(nowMs); }
}

void LanClient::handleDatagram(const NetDatagram& datagram, std::uint32_t nowMs) {
    HrmpPacket packet;
    if (!decodeHrmpPacket(datagram.bytes, packet)) { return; }
    switch (packet.header.type) {
        case HrmpMessage::LanAdvertise: {
            LanAdvertiseInfo info;
            if (!decodeLanAdvertise(packet.payload, info)) { return; }
            bool replaced = false;
            for (auto& room : rooms_) {
                if (room.first == datagram.from) { room.second = info; replaced = true; break; }
            }
            if (!replaced) { rooms_.emplace_back(datagram.from, info); }
            break;
        }
        case HrmpMessage::JoinAck: {
            LanJoinAck ack;
            if (!decodeLanJoinAck(packet.payload, ack)) { return; }
            if (ack.result != 0) { return; } // 满员/版本不符,保持等待
            handshake_.peer = datagram.from;
            handshake_.sessionToken = ack.sessionToken;
            break;
        }
        case HrmpMessage::StartGame: {
            LanStartInfo info;
            if (!decodeLanStart(packet.payload, info)) { return; }
            handshake_.start = info;
            handshake_.complete = true;
            started_ = true;
            joinTarget_ = NetAddress{};
            break;
        }
        case HrmpMessage::InputBundle: {
            if (!started_) { return; }
            InputBundle bundle;
            if (!decodeInputBundle(packet.payload, bundle)) { return; }
            ++bundlesReceived_;
            if (session_) { session_->receiveInputBundle(bundle); }
            else { bufferBeforeSession(bundle); }
            break;
        }
        case HrmpMessage::HashCheck: {
            if (!started_) { return; }
            std::size_t pos = 0;
            std::uint32_t tick = 0;
            std::uint64_t hash = 0;
            if (!getU32(packet.payload, pos, tick) || !getHash(packet.payload, pos, hash) ||
                !atEnd(packet.payload, pos)) {
                return;
            }
            checkAuthoritative(tick, hash);
            break;
        }
        case HrmpMessage::StateSnapshot: {
            if (!started_) { return; }
            LanSnapshotChunk chunk;
            if (!decodeLanSnapshotChunk(packet.payload, chunk)) { return; }
            std::vector<std::uint8_t> snapshot;
            if (!snapshots_.receive(chunk, snapshot)) { return; }
            if (!session_) { bufferBeforeSession(chunk.tick, snapshot); return; }
            // 只有"确实落后"或"需要纠偏"时才采纳权威快照:
            //   1) needsResync_:本地哈希校验失败;
            //   2) 快照 tick 领先本机仿真:客机晚加入时从主机进度直接起跳;
            //   3) 本机仿真完全没动过(nextTick==0):开局对端 tick 0 的输入已滚出
            //      发送窗口,只能靠快照起步。
            const std::uint32_t next = session_->nextTick();
            const bool behind = chunk.tick > next;
            const bool unstarted = next == 0;
            if (!needsResync_ && !behind && !unstarted) { return; }
            if (session_->adoptRemoteSnapshot(chunk.tick, snapshot)) {
                needsResync_ = false;
                ++snapshotsAdopted_;
            }
            break;
        }
        case HrmpMessage::Leave:
            started_ = false;
            handshake_.complete = false;
            break;
        default:
            break;
    }
    (void)nowMs;
}

void LanClient::checkAuthoritative(std::uint32_t tick, std::uint64_t hash) {
    if (!session_) { return; }
    // 会话内部按"运行 tick 之前"的约定记录哈希:hashAt(tick) 就是双方在
    // tick 起点应一致的状态哈希。
    std::uint64_t local = 0;
    if (session_->hashAt(tick, local)) {
        if (local != hash && !session_->rewindTo(tick)) { needsResync_ = true; }
        return;
    }
    if (tick == session_->nextTick()) {
        // 正好停在主机校验的那个 tick:直接比较当前状态。
        if (session_->currentHash() != hash && !session_->rewindTo(tick)) { needsResync_ = true; }
        return;
    }
    if (tick > session_->nextTick()) {
        // 主机跑在前面:记录下来,等本机模拟到该 tick 时再比对。
        pendingChecks_.push_back({tick, hash});
    }
    // tick 更旧且已滚出历史:无法校验,交给周期快照兜底。
}

void LanClient::resolvePendingChecks() {
    // 本机模拟追上后,对比主机先到的哈希;不一致就回滚。
    if (!session_) { return; }
    std::vector<TickHash> keep;
    for (const auto& check : pendingChecks_) {
        std::uint64_t local = 0;
        if (session_->hashAt(check.tick, local)) {
            if (local != check.hash && !session_->rewindTo(check.tick)) { needsResync_ = true; }
        } else if (check.tick >= session_->nextTick()) {
            keep.push_back(check); // 还没跑到
        }
        // 其余情况:已滚出历史,丢弃。
    }
    pendingChecks_ = std::move(keep);
}

void LanClient::publishInput(const InputFrame& frame) {
    session_->setLocalInput(frame);
    if (started_ && handshake_.complete) { broadcastBundle(); }
}

void LanClient::broadcastBundle() {
    const InputBundle bundle = session_->buildInputBundle();
    sendTo(HrmpMessage::InputBundle, encodeInputBundle(bundle));
}

int LanClient::advance(int maxTicks) {
    const int ran = session_ ? session_->advance(maxTicks) : 0;
    if (ran > 0) { resolvePendingChecks(); }
    return ran;
}

} // namespace heroroad
