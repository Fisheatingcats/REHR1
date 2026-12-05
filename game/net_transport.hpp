#pragma once

// 传输层抽象(联机架构文档 §2 的 net/transport 层)。
//
// 会话层只认识"把一段字节发给某个地址"和"非阻塞地取一个数据报",因此同一套
// 帧同步逻辑既能在单元测试里跑在 LoopbackTransport(内存链路 + 可控丢包/抖动)
// 上,也能在真机上跑在 UdpTransport(platform/net_udp)上。本文件是纯 C++:
// 不包含 socket、SDL 或 libnx 头文件,由核心测试直接编译。

#include <cstddef>
#include <cstdint>
#include <deque>
#include <vector>

namespace heroroad {

// IPv4 地址。ipv4 用主机字节序保存(例如 192.168.1.20 == 0xC0A80114)。
struct NetAddress {
    std::uint32_t ipv4 = 0;
    std::uint16_t port = 0;

    bool operator==(const NetAddress& other) const { return ipv4 == other.ipv4 && port == other.port; }
    bool operator!=(const NetAddress& other) const { return !(*this == other); }
};

// 收到的一个数据报:载荷字节与来源地址(用于回包与分流)。
struct NetDatagram {
    NetAddress from;
    std::vector<std::uint8_t> bytes;
};

// 传输接口。send 不保证送达;receive 必须是非阻塞的,主循环每帧调用一次,
// 直到返回 false 为止。
class INetTransport {
public:
    virtual ~INetTransport() = default;

    // 向指定端点发送一个数据报。返回 false 表示发送失败(网络错误/未打开)。
    virtual bool send(const NetAddress& to, const std::uint8_t* data, std::size_t size) = 0;
    bool send(const NetAddress& to, const std::vector<std::uint8_t>& bytes) {
        return send(to, bytes.data(), bytes.size());
    }

    // 向广播地址发送(局域网房间探测)。不支持广播的传输返回 false。
    virtual bool sendBroadcast(std::uint16_t port, const std::uint8_t* data, std::size_t size) = 0;
    bool sendBroadcast(std::uint16_t port, const std::vector<std::uint8_t>& bytes) {
        return sendBroadcast(port, bytes.data(), bytes.size());
    }

    // 取出一个已到达的数据报;没有数据时返回 false 且不修改 out。
    virtual bool receive(NetDatagram& out) = 0;

    // 本端端点。端口 0 表示尚未绑定(测试用内存传输可以给出伪造地址)。
    virtual NetAddress localAddress() const = 0;
};

class LoopbackLink;

// 环回传输:两端通过共享的 LoopbackLink 互相投递,可注入丢包率与抖动(以逻辑
// 毫秒计的固定延迟)。链路自带逻辑时钟,测试用 advanceMs 推进,完全可复现。
class LoopbackTransport : public INetTransport {
public:
    // link: 共享链路;endpointIndex 由 link.addEndpoint() 分配。
    LoopbackTransport(LoopbackLink& link, int endpointIndex);

    // 派生类重载会隐藏基类的 vector 便捷重载,显式引入。
    using INetTransport::send;
    using INetTransport::sendBroadcast;

    bool send(const NetAddress& to, const std::uint8_t* data, std::size_t size) override;
    bool sendBroadcast(std::uint16_t port, const std::uint8_t* data, std::size_t size) override;
    bool receive(NetDatagram& out) override;
    NetAddress localAddress() const override { return local_; }

    // 推进共享链路的逻辑时间,让在途数据报按各自延迟到期。
    void advanceMs(int ms);

    // 链路统计:便于断言丢包路径确实被执行过。
    int droppedCount() const;
    int deliveredCount() const;

private:
    LoopbackLink& link_;
    int index_ = 0;
    NetAddress local_;
};

// 两端共享的内存链路。构造时即可注入丢包率(千分比)与固定/随机延迟(毫秒)。
class LoopbackLink {
public:
    // lossPermille: 每个数据报被丢弃的概率(0..1000)。
    // latencyMs: 基础延迟; jitterMs: 额外随机延迟 0..jitterMs。
    LoopbackLink(int lossPermille = 0, int latencyMs = 0, int jitterMs = 0,
                 std::uint32_t seed = 0x5EED1234u)
        : lossPermille_(clampPermille(lossPermille)),
          latencyMs_(latencyMs < 0 ? 0 : latencyMs),
          jitterMs_(jitterMs < 0 ? 0 : jitterMs),
          random_(seed ? seed : 1u) {}

    int addEndpoint() {
        inboxes_.emplace_back();
        return int(inboxes_.size()) - 1;
    }
    int endpointCount() const { return int(inboxes_.size()); }
    NetAddress addressOf(int index) const {
        return NetAddress{0xA0000001u + std::uint32_t(index), 24024u};
    }
    int endpointOf(const NetAddress& address) const;

    // 投递一个点对点数据报(可能按丢包率丢弃)。端口/地址不匹配返回 false。
    bool enqueue(int fromIndex, const NetAddress& to, const std::vector<std::uint8_t>& bytes);
    // 广播给除发送者外的所有端点,返回成功排队的端点数。
    int deliverBroadcast(int fromIndex, const std::vector<std::uint8_t>& bytes);
    // 从指定端点取出一个已到期数据报;没有则返回 false。
    bool popInbox(int endpointIndex, NetDatagram& out);
    // 推进逻辑时间,把到期的在途数据报搬进各端点收件箱。
    void pump();

    int now() const { return nowMs_; }
    void advance(int ms) { if (ms > 0) { nowMs_ += ms; } }

    int droppedCount() const { return dropped_; }
    int deliveredCount() const { return delivered_; }

private:
    struct Packet {
        int to = 0;
        int arriveMs = 0;
        NetAddress from;
        std::vector<std::uint8_t> bytes;
    };
    static int clampPermille(int value) { return value < 0 ? 0 : value > 1000 ? 1000 : value; }
    unsigned nextRandom();
    bool shouldDrop();
    int arrivalDelay();

    int lossPermille_ = 0;
    int latencyMs_ = 0, jitterMs_ = 0;
    std::uint32_t random_ = 0;
    int nowMs_ = 0;
    int dropped_ = 0, delivered_ = 0;
    std::vector<Packet> inFlight_;
    std::vector<std::deque<NetDatagram>> inboxes_;
};

} // namespace heroroad
