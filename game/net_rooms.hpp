#pragma once

// 互联网房间码与信令协议(联机架构文档 §6.1 的 M4 部分)。
//
// 局域网靠广播发现房间;互联网上没有广播可用,于是由一台公共信令/中继服务器
// 撮合:房主向服务器登记房间,服务器分配 6 位房间码;客机用房间码解析出房主的
// 公网端点,双方先尝试 UDP 打洞直连,打洞失败则自动改用服务器中继。
//
// 本文件只放纯数据与编解码:不含 socket、不含时间源,因此核心测试可以直接编译
// 并在内存链路上跑通整条注册/解析/打洞/中继流程。

#include "game/net_transport.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace heroroad {

// 房间码长度与字母表。刻意剔除容易看错的 I/O/0/1,方便口头报码与手柄输入。
constexpr int kRoomCodeLength = 6;
constexpr const char* kRoomCodeAlphabet = "ABCDEFGHJKLMNPQRSTUVWXYZ23456789";

// 把用户输入规范化成标准房间码:去空白与连字符、转大写。
// 例如 "a7k-9m2" -> "A7K9M2"。含非法字符时返回 false。
bool normalizeRoomCode(const std::string& input, std::string& out);

// 由随机源生成一个房间码。rng 由调用方提供(会话种子/系统随机均可),保证
// 测试可复现。
std::string makeRoomCode(std::uint32_t& rng);

// 信令服务器与对端之间的消息类型。数值段刻意避开已有的 0x01..0x1F HRMP 消息,
// 这样同一条 UDP 端口上即便混入了广播包也不会被误判。
enum class SignalMessage : std::uint8_t {
    RegisterRoom = 0x40,  // 房主 -> 服务器:登记房间
    RoomCreated = 0x41,   // 服务器 -> 房主:分配房间码与令牌
    ResolveRoom = 0x42,   // 客机 -> 服务器:按房间码查询房主
    PeerEndpoint = 0x43,  // 服务器 -> 双方:对方公网端点与角色
    Punch = 0x44,         // 对端 <-> 对端:打洞探测
    PunchAck = 0x45,      // 对端 <-> 对端:打洞确认
    RelayForward = 0x46,  // 对端 -> 服务器 -> 对端:中继封装
    RoomClosed = 0x47,    // 服务器 -> 双方:房间失效(超时/主动关闭)
    SignalError = 0x48,   // 服务器 -> 客户端:拒绝原因
};

// 角色:决定服务器往谁转发、以及房间码由谁持有。
enum class RoomRole : std::uint8_t { Host = 0, Client = 1 };

// 信令错误码。
enum class SignalErrorCode : std::uint8_t {
    None = 0,
    UnknownRoom = 1,   // 房间码不存在或已过期
    RoomFull = 2,      // 房间已有客机
    BadVersion = 3,    // 资源包/协议版本不一致
    BadRequest = 4,    // 载荷无法解析
};

// REGISTER_ROOM 载荷:房主登记时公布给服务器的房间信息。
struct RoomAnnounce {
    std::string hostName;
    std::uint16_t levelId = 1;
    std::uint32_t resourceCrc = 0;
    std::uint8_t playerCount = 1;
};

// ROOM_CREATED 载荷:服务器分配的房间码与令牌。
struct RoomCreatedInfo {
    std::string code;
    std::uint32_t token = 0;
};

// RESOLVE_ROOM 载荷。
struct RoomResolve {
    std::string code;
};

// PEER_ENDPOINT 载荷:服务器告知本端的对端端点与角色。
struct PeerEndpointInfo {
    std::string code;
    RoomRole role = RoomRole::Client;
    NetAddress peer;        // 对端观察到的公网端点
    std::uint32_t token = 0;
};

// PUNCH 载荷:打洞探测。nonce 用于区分"是我方发出的探测被原样弹回"还是
// "对端主动发来的探测"。
struct PunchInfo {
    std::string code;
    std::uint32_t nonce = 0;
};

// RELAY_FORWARD 载荷:中继封装。内层字节就是完整的 HRMP 包,服务器不解析,
// 只按房间码与角色转发,因此帧同步层对"直连还是中继"完全无感知。
struct RelayEnvelope {
    std::string code;
    RoomRole from = RoomRole::Host;
    std::vector<std::uint8_t> payload;
};

// SIGNAL_ERROR / ROOM_CLOSED 载荷。
struct SignalErrorInfo {
    std::string code;
    SignalErrorCode error = SignalErrorCode::None;
};

// ---- 编解码(小端;字符串用 u8 长度前缀)----
std::vector<std::uint8_t> encodeRoomAnnounce(const RoomAnnounce& info);
bool decodeRoomAnnounce(const std::vector<std::uint8_t>& bytes, RoomAnnounce& out);

std::vector<std::uint8_t> encodeRoomCreated(const RoomCreatedInfo& info);
bool decodeRoomCreated(const std::vector<std::uint8_t>& bytes, RoomCreatedInfo& out);

std::vector<std::uint8_t> encodeRoomResolve(const RoomResolve& info);
bool decodeRoomResolve(const std::vector<std::uint8_t>& bytes, RoomResolve& out);

std::vector<std::uint8_t> encodePeerEndpoint(const PeerEndpointInfo& info);
bool decodePeerEndpoint(const std::vector<std::uint8_t>& bytes, PeerEndpointInfo& out);

std::vector<std::uint8_t> encodePunch(const PunchInfo& info);
bool decodePunch(const std::vector<std::uint8_t>& bytes, PunchInfo& out);

std::vector<std::uint8_t> encodeRelayEnvelope(const RelayEnvelope& info);
bool decodeRelayEnvelope(const std::vector<std::uint8_t>& bytes, RelayEnvelope& out);

std::vector<std::uint8_t> encodeSignalError(const SignalErrorInfo& info);
bool decodeSignalError(const std::vector<std::uint8_t>& bytes, SignalErrorInfo& out);

} // namespace heroroad
