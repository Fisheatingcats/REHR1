#include "game/net_relay.hpp"

#include "game/net_protocol.hpp"

#include <algorithm>

namespace heroroad {
namespace {

// 信令包的线上格式:1 字节消息类型 + 载荷。信令跑在同一条 UDP 上,但用独立的
// 消息类型段(0x40+),与 HRMP 的 0x01..0x1F 不冲突。
std::vector<std::uint8_t> wrapSignal(SignalMessage type, const std::vector<std::uint8_t>& payload) {
    std::vector<std::uint8_t> out;
    out.reserve(payload.size() + 1);
    out.push_back(std::uint8_t(type));
    out.insert(out.end(), payload.begin(), payload.end());
    return out;
}

bool unwrapSignal(const std::vector<std::uint8_t>& bytes, SignalMessage& type,
                  std::vector<std::uint8_t>& payload) {
    if (bytes.empty()) { return false; }
    type = static_cast<SignalMessage>(bytes[0]);
    payload.assign(bytes.begin() + 1, bytes.end());
    return true;
}

// HRMP 包头 magic,用来区分"内层帧同步包"与"信令包"(两者共用一条端口)。
std::uint32_t magicOf(const std::uint8_t* data, std::size_t size) {
    if (size < 4) { return 0; }
    return std::uint32_t(data[0]) | (std::uint32_t(data[1]) << 8) |
           (std::uint32_t(data[2]) << 16) | (std::uint32_t(data[3]) << 24);
}

bool sameAddress(const NetAddress& a, const NetAddress& b) {
    // 端口可能因 NAT 映射而不同,因此只按 IP 判断"是不是对端"。
    return a.ipv4 == b.ipv4;
}
} // namespace

std::vector<std::uint8_t> RelayPunch::buildProbe(const std::string& code) const {
    return wrapSignal(SignalMessage::Punch, encodePunch(PunchInfo{code, nonce_}));
}

bool RelayPunch::observe(const NetDatagram& datagram, const std::string& code) {
    SignalMessage type;
    std::vector<std::uint8_t> payload;
    if (!unwrapSignal(datagram.bytes, type, payload)) { return false; }
    PunchInfo info;
    if (!decodePunch(payload, info) || info.code != code) { return false; }
    if (type == SignalMessage::Punch) {
        // 对端发来的探测:我们的包显然已经到达了对端的 NAT,对端随即也会收到
        // 我们的探测。两边都这样做,双方的 NAT 映射就都建立了。
        if (result_ == PunchResult::Pending) { result_ = PunchResult::Direct; }
        return true;
    }
    if (type == SignalMessage::PunchAck && info.nonce == nonce_) {
        // 对端确认了我们的探测:双向通路已打通。
        if (result_ != PunchResult::Relay) { result_ = PunchResult::Direct; }
        return true;
    }
    return false;
}

PunchResult RelayPunch::tick(std::uint32_t nowMs, bool& shouldProbe) {
    shouldProbe = false;
    if (result_ != PunchResult::Pending) { return result_; }
    // 每 200ms 重发一次探测(直到超时),覆盖单个探测包丢失的情况。
    if (probes_ == 0 || nowMs - lastProbeMs_ >= 200) {
        lastProbeMs_ = nowMs;
        ++probes_;
        shouldProbe = true;
    }
    if (nowMs - startMs_ >= timeoutMs_) { result_ = PunchResult::Relay; }
    return result_;
}

RelayTransport::RelayTransport(INetTransport& base, NetAddress relayServer, std::string roomCode,
                               RoomRole role, std::uint32_t token, NetAddress peer,
                               std::uint32_t nonce, std::uint32_t nowMs)
    : RelayTransport(base, relayServer, std::move(roomCode), role, token, peer, peer, nonce, nowMs) {}

RelayTransport::RelayTransport(INetTransport& base, NetAddress relayServer, std::string roomCode,
                               RoomRole role, std::uint32_t token, NetAddress peer,
                               NetAddress punchTarget, std::uint32_t nonce, std::uint32_t nowMs)
    : base_(base), relayServer_(relayServer), code_(std::move(roomCode)), role_(role),
      token_(token), punch_(peer, punchTarget, nonce, nowMs) {
    (void)token_;
}

void RelayTransport::pumpBase() {
    NetDatagram datagram;
    while (base_.receive(datagram)) {
        // 先看是不是信令/打洞包。
        SignalMessage type;
        std::vector<std::uint8_t> payload;
        if (!unwrapSignal(datagram.bytes, type, payload)) { continue; }
        switch (type) {
            case SignalMessage::Punch:
            case SignalMessage::PunchAck:
                punch_.observe(datagram, code_);
                continue;
            case SignalMessage::RelayForward: {
                RelayEnvelope envelope;
                if (!decodeRelayEnvelope(payload, envelope) || envelope.code != code_ ||
                    envelope.from == role_) {
                    ++filteredOwn_;
                    continue; // 过滤发给自己/别的房间的信封
                }
                // 中继包装下所有包都来自对端逻辑地址,便于上层按地址过滤。
                ++recvRelayed_;
                pendingInbox_.push_back(NetDatagram{punch_.peer(), std::move(envelope.payload)});
                continue;
            }
            default:
                break;
        }
        // 不是信令包,但可能是直连打洞后对端直接发来的 HRMP 包(包头 magic 匹配)。
        // 只有来自对端 IP 的才收,避免同一端口上其它玩家的包混入。
        if (magicOf(datagram.bytes.data(), datagram.bytes.size()) == kHrmpMagic &&
            sameAddress(datagram.from, punch_.peer())) {
            ++recvDirect_;
            pendingInbox_.push_back(std::move(datagram));
        }
    }
}

void RelayTransport::poll(std::uint32_t nowMs) {
    lastPollMs_ = nowMs;
    pumpBase();
    if (punch_.result() == PunchResult::Pending) {
        bool shouldProbe = false;
        punch_.tick(nowMs, shouldProbe);
        if (shouldProbe) {
            const std::vector<std::uint8_t> probe = punch_.buildProbe(code_);
            base_.send(punch_.target(), probe);
        }
    }
}

bool RelayTransport::send(const NetAddress& to, const std::uint8_t* data, std::size_t size) {
    if (!data || size == 0) { return false; }
    (void)to; // 上层只会有"发给对端"这一种目标;实际端点由本层决定。
    if (!punch_.done()) { return false; }
    const std::vector<std::uint8_t> bytes(data, data + size);
    if (punch_.result() == PunchResult::Direct) {
        ++sentDirect_;
        return base_.send(punch_.peer(), bytes);
    }
    // 中继:把完整的 HRMP 包封装进信封交给服务器。
    ++sentRelayed_;
    RelayEnvelope envelope;
    envelope.code = code_;
    envelope.from = role_;
    envelope.payload = bytes;
    std::vector<std::uint8_t> wire = wrapSignal(SignalMessage::RelayForward, encodeRelayEnvelope(envelope));
    return base_.send(relayServer_, wire);
}

bool RelayTransport::sendBroadcast(std::uint16_t, const std::uint8_t*, std::size_t) {
    return false; // 互联网上没有广播发现
}

bool RelayTransport::receive(NetDatagram& out) {
    if (pendingInbox_.empty()) { return false; }
    out = std::move(pendingInbox_.front());
    pendingInbox_.erase(pendingInbox_.begin());
    return true;
}

} // namespace heroroad
