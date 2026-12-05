#pragma once

// 互联网直连/中继传输层(联机架构文档 §6.1 的 M4 部分)。
//
// 关键设计:中继被封装成一个普通的 INetTransport,对上层(LanHost/LanClient
// 与帧同步会话)完全透明。于是"局域网发现 + 帧同步 + 快照纠偏"这套已经验证过的
// 编排逻辑可以原样跑在互联网上,只需要换一个传输实现:
//
//   1. RelayPunch::punch() 先向对端公网端点做 UDP 打洞(并发探测,最长 2.5 秒)。
//   2. 打洞成功 -> RelayTransport 直接点对点发送(零额外延迟)。
//   3. 打洞超时 -> RelayTransport 把每个 HRMP 包封装进 RELAY_FORWARD 发给服务器,
//      由服务器按房间码转发给对端。
//
// 上层看到的始终是"发给对端地址的数据报",只是对端地址在失败时指向中继服务器。

#include "game/net_rooms.hpp"
#include "game/net_transport.hpp"

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace heroroad {

// 打洞结果。
enum class PunchResult {
    Pending = 0,     // 还在探测
    Direct = 1,      // 打洞成功,可以直连
    Relay = 2,       // 打洞超时,降级中继
    Failed = 3,      // 服务器拒绝/房间失效
};

// 打洞状态机。纯逻辑:时间由调用方传入,数据报由调用方喂进来(pumpDatagram),
// 因此单元测试可以在内存链路上精确复现"直连成功"与"降级中继"两条路径。
//
// peer 是对端的逻辑地址(直连时发往这里、也是上报给上层的数据报来源),
// punchTarget 是实际发起探测的目标(默认等于 peer;测试把它指向服务器即可
// 模拟"对称型 NAT 下探测不可达"的场景)。
class RelayPunch {
public:
    RelayPunch() = default;
    RelayPunch(const NetAddress& peer, const NetAddress& punchTarget, std::uint32_t nonce,
               std::uint32_t startMs, std::uint32_t timeoutMs = 2500)
        : peer_(peer), punchTarget_(punchTarget), nonce_(nonce), startMs_(startMs),
          timeoutMs_(timeoutMs) {}

    // 需要发送的探测包。调用方发给 target()。
    std::vector<std::uint8_t> buildProbe(const std::string& code) const;
    const NetAddress& target() const { return punchTarget_; }
    const NetAddress& peer() const { return peer_; }
    std::uint32_t nonce() const { return nonce_; }

    // 把一个到达的数据报喂进来:识别到对端探测/确认时更新结果并返回 true。
    bool observe(const NetDatagram& datagram, const std::string& code);

    // 推进时间:超时则降级中继。返回本 tick 是否应当发送新的探测包。
    PunchResult tick(std::uint32_t nowMs, bool& shouldProbe);

    PunchResult result() const { return result_; }
    bool done() const { return result_ != PunchResult::Pending; }
    int probeCount() const { return probes_; }

private:
    NetAddress peer_{};
    NetAddress punchTarget_{};
    std::uint32_t nonce_ = 0;
    std::uint32_t startMs_ = 0, timeoutMs_ = 2500;
    std::uint32_t lastProbeMs_ = 0;
    int probes_ = 0;
    PunchResult result_ = PunchResult::Pending;
};

// 远端传输:对上层表现为"发给 peer 的点对点通道",内部按打洞结果选择直连或中继。
class RelayTransport : public INetTransport {
public:
    // base: 真正发收字节的传输(通常是 UdpTransport)。
    // relayServer: 信令/中继服务器端点。
    // roomCode / role / token: 服务器分配的房间身份。
    // peer: 对端公网端点(来自 PEER_ENDPOINT)。
    RelayTransport(INetTransport& base, NetAddress relayServer, std::string roomCode,
                   RoomRole role, std::uint32_t token, NetAddress peer, std::uint32_t nonce,
                   std::uint32_t nowMs);
    // 测试/特殊网络拓扑:把打洞探测发往 punchTarget 而不是 peer。
    RelayTransport(INetTransport& base, NetAddress relayServer, std::string roomCode,
                   RoomRole role, std::uint32_t token, NetAddress peer, NetAddress punchTarget,
                   std::uint32_t nonce, std::uint32_t nowMs);

    using INetTransport::send;
    using INetTransport::sendBroadcast;

    bool send(const NetAddress& to, const std::uint8_t* data, std::size_t size) override;
    // 互联网上没有广播;返回 false,让上层退回"按房间码加入"。
    bool sendBroadcast(std::uint16_t port, const std::uint8_t* data, std::size_t size) override;
    bool receive(NetDatagram& out) override;
    NetAddress localAddress() const override { return base_.localAddress(); }

    // 每帧调用:推进打洞、发送探测、把中继信封拆回内层 HRMP 包。
    void poll(std::uint32_t nowMs);
    // 打洞完成前上层应暂缓收发(避免把帧同步包塞进还没建立的中继)。
    bool ready() const { return punch_.done(); }
    bool direct() const { return punch_.result() == PunchResult::Direct; }
    PunchResult result() const { return punch_.result(); }
    int probesSent() const { return punch_.probeCount(); }
    // 对端逻辑地址。上层(LanHost/LanClient)按这个地址收发与过滤。
    const NetAddress& peerAddress() const { return punch_.peer(); }

private:
    void pumpBase();

    INetTransport& base_;
    NetAddress relayServer_{};
    std::string code_;
    RoomRole role_ = RoomRole::Host;
    std::uint32_t token_ = 0;
    RelayPunch punch_;
    std::vector<NetDatagram> pendingInbox_; // 已到达、等待上层取走的数据报
    std::uint32_t lastPollMs_ = 0;
    std::uint32_t sentRelayed_ = 0;   // 经中继发出的包
    std::uint32_t sentDirect_ = 0;    // 直连发出的包
    std::uint32_t recvRelayed_ = 0;   // 经中继收到的包
    std::uint32_t recvDirect_ = 0;    // 直连收到的包
    std::uint32_t filteredOwn_ = 0;   // 因发给自己而被过滤的中继信封

public:
    std::uint32_t relayedSent() const { return sentRelayed_; }
    std::uint32_t directSent() const { return sentDirect_; }
    std::uint32_t relayedReceived() const { return recvRelayed_; }
    std::uint32_t directReceived() const { return recvDirect_; }
    std::uint32_t filteredOwn() const { return filteredOwn_; }
};

} // namespace heroroad
