#include "game/net_relay_server.hpp"

#include <algorithm>

namespace heroroad {
namespace {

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
} // namespace

void RelayServerCore::send(const SendFn& sendOut, const NetAddress& to, SignalMessage type,
                           const std::vector<std::uint8_t>& payload) {
    sendOut(to, wrapSignal(type, payload));
}

RelayRoom* RelayServerCore::peerRoom(const std::string& code, RoomRole from) {
    const auto it = rooms_.find(code);
    if (it == rooms_.end()) { return nullptr; }
    // 从房主发出的包要找客机;从客机发出的包要找房主。
    RelayRoom& room = it->second;
    (void)from;
    return &room;
}

void RelayServerCore::handle(const NetDatagram& datagram, std::uint32_t nowMs, const SendFn& sendOut) {
    SignalMessage type;
    std::vector<std::uint8_t> payload;
    if (!unwrapSignal(datagram.bytes, type, payload)) { return; }

    switch (type) {
        case SignalMessage::RegisterRoom: {
            RoomAnnounce announce;
            if (!decodeRoomAnnounce(payload, announce)) {
                send(sendOut, datagram.from, SignalMessage::SignalError,
                     encodeSignalError(SignalErrorInfo{"", SignalErrorCode::BadRequest}));
                return;
            }
            const std::string code = makeRoomCode(codeSeed_);
            RelayRoom room;
            room.code = code;
            room.token = nextToken_++;
            room.host = datagram.from;
            room.announce = announce;
            room.createdMs = nowMs;
            room.lastSeenMs = nowMs;
            rooms_[code] = room;
            send(sendOut, datagram.from, SignalMessage::RoomCreated,
                 encodeRoomCreated(RoomCreatedInfo{code, room.token}));
            return;
        }
        case SignalMessage::ResolveRoom: {
            RoomResolve resolve;
            if (!decodeRoomResolve(payload, resolve)) {
                send(sendOut, datagram.from, SignalMessage::SignalError,
                     encodeSignalError(SignalErrorInfo{"", SignalErrorCode::BadRequest}));
                return;
            }
            const auto it = rooms_.find(resolve.code);
            if (it == rooms_.end()) {
                send(sendOut, datagram.from, SignalMessage::SignalError,
                     encodeSignalError(SignalErrorInfo{resolve.code, SignalErrorCode::UnknownRoom}));
                return;
            }
            RelayRoom& room = it->second;
            if (room.client.port != 0) {
                send(sendOut, datagram.from, SignalMessage::SignalError,
                     encodeSignalError(SignalErrorInfo{resolve.code, SignalErrorCode::RoomFull}));
                return;
            }
            room.client = datagram.from;
            room.lastSeenMs = nowMs;
            // 双方各收到一份"对端端点",随后各自发起并行的 UDP 打洞。
            send(sendOut, room.host, SignalMessage::PeerEndpoint,
                 encodePeerEndpoint(PeerEndpointInfo{room.code, RoomRole::Host, room.client, room.token}));
            send(sendOut, room.client, SignalMessage::PeerEndpoint,
                 encodePeerEndpoint(PeerEndpointInfo{room.code, RoomRole::Client, room.host, room.token}));
            return;
        }
        case SignalMessage::RelayForward: {
            RelayEnvelope envelope;
            if (!decodeRelayEnvelope(payload, envelope)) { return; }
            const auto it = rooms_.find(envelope.code);
            if (it == rooms_.end()) { return; }
            RelayRoom& room = it->second;
            room.lastSeenMs = nowMs;
            // 按来源角色转发给另一端;来源由信封字段决定,不信任源地址。
            const NetAddress& target = envelope.from == RoomRole::Host ? room.client : room.host;
            if (target.port == 0) { return; }
            ++relayed_;
            send(sendOut, target, SignalMessage::RelayForward, payload);
            return;
        }
        case SignalMessage::Punch:
        case SignalMessage::PunchAck: {
            // 打洞探测:服务器把非本房间的探测包直接忽略;若客户端把探测误发到
            // 服务器(端口写错),这里静默吞掉即可。
            return;
        }
        default:
            return;
    }
}

void RelayServerCore::sweep(std::uint32_t nowMs, const SendFn& sendOut) {
    for (auto it = rooms_.begin(); it != rooms_.end();) {
        if (nowMs - it->second.lastSeenMs <= roomTtlMs_) { ++it; continue; }
        // 超时:先通知仍在线的双方房间已失效,再删除。
        const RelayRoom& room = it->second;
        const std::vector<std::uint8_t> closed =
            encodeSignalError(SignalErrorInfo{room.code, SignalErrorCode::UnknownRoom});
        send(sendOut, room.host, SignalMessage::RoomClosed, closed);
        if (room.client.port != 0) { send(sendOut, room.client, SignalMessage::RoomClosed, closed); }
        it = rooms_.erase(it);
    }
}

} // namespace heroroad
