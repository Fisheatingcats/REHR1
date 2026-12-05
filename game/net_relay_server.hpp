#pragma once

// 进程内信令/中继服务器(联机架构文档 §6.1)。用于:
//   1. 核心测试:在没有真实网络的情况下跑通注册 -> 解析 -> 打洞 -> 中继整条流程;
//   2. tools/relay_server:PC 本地联调用的最小可用服务端(见 net_rooms_server.cpp)。
//
// 服务器只做三件事:房间登记、房间码解析、按房间码转发中继信封。它不解析 HRMP
// 包,因此帧同步协议演进不需要改服务器。

#include "game/net_rooms.hpp"
#include "game/net_transport.hpp"

#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <vector>

namespace heroroad {

// 一个已登记的房间。
struct RelayRoom {
    std::string code;
    std::uint32_t token = 0;
    NetAddress host;              // 房主观察到的公网端点
    NetAddress client{};          // 客机(未加入时 port==0)
    RoomAnnounce announce;
    std::uint32_t createdMs = 0;
    std::uint32_t lastSeenMs = 0;
};

// 服务器侧状态机。纯 C++:时间由调用方传入,数据报由调用方喂进 handle(),
// 出站包通过 sendOut 回调交回调用方发送。
class RelayServerCore {
public:
    // 房间码生成种子(测试可固定以复现房间码)。
    explicit RelayServerCore(std::uint32_t codeSeed = 0x51E6C0DEu,
                             std::uint32_t roomTtlMs = 120000)
        : codeSeed_(codeSeed ? codeSeed : 1u), roomTtlMs_(roomTtlMs) {}

    // 处理一个到达服务器的数据报。sendOut(to, bytes) 用于把应答排出去。
    using SendFn = std::function<void(const NetAddress&, const std::vector<std::uint8_t>&)>;
    void handle(const NetDatagram& datagram, std::uint32_t nowMs, const SendFn& sendOut);

    // 清理超时房间并向双方发送 ROOM_CLOSED(主循环每帧调用)。
    void sweep(std::uint32_t nowMs, const SendFn& sendOut);

    std::size_t roomCount() const { return rooms_.size(); }
    // 仅供测试:查一个房间(不存在返回 nullptr)。
    const RelayRoom* find(const std::string& code) const {
        const auto it = rooms_.find(code);
        return it == rooms_.end() ? nullptr : &it->second;
    }
    int relayedCount() const { return relayed_; }

private:
    void send(const SendFn& sendOut, const NetAddress& to, SignalMessage type,
              const std::vector<std::uint8_t>& payload);
    RelayRoom* peerRoom(const std::string& code, RoomRole from);

    std::uint32_t codeSeed_ = 1u;
    std::uint32_t roomTtlMs_ = 120000;
    std::uint32_t nextToken_ = 0x7A3C0000u;
    std::map<std::string, RelayRoom> rooms_;
    int relayed_ = 0;
};

} // namespace heroroad
