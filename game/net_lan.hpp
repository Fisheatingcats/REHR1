#pragma once

// 局域网联机编排层(联机架构文档 §5.2 / §7 M3)。
//
// 本层把"传输层(INetTransport)+ 协议编解码(HRMP/1)+ 帧同步会话
// (LockstepSession)"串起来:
//   - LanHost:广播房间、接受加入、维护权威哈希与关键帧快照;
//   - LanClient:发现房间、发起加入、跟随主机同步、按需采纳权威快照。
//
// 全部逻辑都是纯 C++:时间由调用方传入(逻辑毫秒),因此测试可以把整个握手与
// 同步过程跑在 LoopbackLink 上,用可控的丢包/抖动复现。真机上由
// platform/net_udp 提供 UdpTransport,主循环每帧调用 poll()。
//
// 快照分片:STATE_SNAPSHOT 载荷按 ~1200 字节分片,避免超过 UDP MTU。分片携带
// (tick, index, count, totalSize),接收端按发送方重组。

#include "game/net_protocol.hpp"
#include "game/net_session.hpp"
#include "game/net_transport.hpp"

#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <vector>

namespace heroroad {

// 玩家档案:握手时交换,用于双方选中相同的职业外观。
struct LanProfile {
    std::string name;
    bool mage = false;
    bool female = false;
    int appearance = 1;
};

// LAN_ADVERTISE 载荷。
struct LanAdvertiseInfo {
    std::string hostName;
    std::uint16_t port = 24024;
    std::uint16_t levelId = 1;
    std::uint8_t playerCount = 1; // 1 = 还有空位,2 = 已满
    std::uint32_t resourceCrc = 0;
    bool inGame = false;
};

// JOIN_REQ 载荷。
struct LanJoinInfo {
    LanProfile profile;
    std::uint32_t resourceCrc = 0;
};

// JOIN_ACK 载荷。result: 0 接受,1 房间已满,2 资源版本不符,3 协议错误。
struct LanJoinAck {
    std::uint8_t result = 0;
    std::uint8_t slot = 1;        // 客机固定使用 1 号槽(主机是 0 号槽)
    std::uint32_t sessionToken = 0;
    LanProfile hostProfile;
};

// START_GAME 载荷:双方据此构造完全相同的场景。
struct LanStartInfo {
    std::uint16_t levelId = 1;
    std::uint32_t seed = 0x594F4E47u;
    LanProfile hostProfile;
    LanProfile clientProfile;
};

// 载荷编解码(小端,字符串用 u8 长度前缀)。解码失败返回 false。
std::vector<std::uint8_t> encodeLanAdvertise(const LanAdvertiseInfo& info);
bool decodeLanAdvertise(const std::vector<std::uint8_t>& bytes, LanAdvertiseInfo& out);
std::vector<std::uint8_t> encodeLanJoin(const LanJoinInfo& info);
bool decodeLanJoin(const std::vector<std::uint8_t>& bytes, LanJoinInfo& out);
std::vector<std::uint8_t> encodeLanJoinAck(const LanJoinAck& ack);
bool decodeLanJoinAck(const std::vector<std::uint8_t>& bytes, LanJoinAck& out);
std::vector<std::uint8_t> encodeLanStart(const LanStartInfo& info);
bool decodeLanStart(const std::vector<std::uint8_t>& bytes, LanStartInfo& out);

// STATE_SNAPSHOT 分片载荷。
constexpr std::size_t kLanSnapshotChunkSize = 1200;
std::vector<std::uint8_t> encodeLanSnapshotChunk(std::uint32_t tick, std::uint16_t index,
                                                std::uint16_t count, std::uint32_t totalBytes,
                                                const std::uint8_t* data, std::size_t size);
// 解出的分片。totalBytes 用于校验重组完整性。
struct LanSnapshotChunk {
    std::uint32_t tick = 0;
    std::uint16_t index = 0, count = 0;
    std::uint32_t totalBytes = 0;
    std::vector<std::uint8_t> data;
};
bool decodeLanSnapshotChunk(const std::vector<std::uint8_t>& bytes, LanSnapshotChunk& out);

// §6.3:把完整快照切成分片并逐片交给 sender(通常就是 transport.send)。
void sendLanSnapshot(std::uint32_t tick, const std::vector<std::uint8_t>& snapshot,
                     const std::function<void(const std::vector<std::uint8_t>&)>& sender);

// 分片重组缓冲。receive() 收齐整份快照时返回 true 并填好 out。
class LanSnapshotAssembler {
public:
    bool receive(const LanSnapshotChunk& chunk, std::vector<std::uint8_t>& out);
    void reset();

private:
    struct Entry {
        std::uint16_t count = 0;
        std::uint32_t totalBytes = 0;
        std::uint16_t received = 0;
        std::vector<std::vector<std::uint8_t>> parts;
    };
    std::map<std::uint32_t, Entry> pending_;
};

// 一个已完成的握手:对端地址、会话令牌、开赛信息。
struct LanHandshake {
    NetAddress peer;
    std::uint32_t sessionToken = 0;
    LanStartInfo start;
    bool complete = false;
};

// 主机侧:响应发现与加入,并在开赛后维护权威哈希/快照。会话是引用:应用层
// 可以在关卡载入后才把新会话绑定进来(见 setSession),从而让"场景重建 ->
// 新会话抓初始快照"的顺序正确。
class LanHost {
public:
    LanHost(INetTransport& transport, LockstepSession& session, LanProfile profile,
            int levelId, std::uint32_t resourceCrc, std::uint32_t seed = 0x594F4E47u);
    LanHost(INetTransport& transport, LanProfile profile, int levelId,
            std::uint32_t resourceCrc, std::uint32_t seed = 0x594F4E47u);
    // 换绑会话(关卡重建后)。会清空握手进度,让客机重新加入。
    void setSession(LockstepSession& session);
    // 换绑传输(互联网打洞完成后从 UDP 切到 RelayTransport)。
    void setTransport(INetTransport& transport);
    void setLevel(int levelId) { levelId_ = levelId; }
    void resetHandshake();

    // 开始监听:记录开播时间,用于周期广播(可选)。
    void open(std::uint32_t nowMs);
    // 每帧调用:处理发现/加入握手;已开赛后转发输入、校验哈希、下发快照。
    void poll(std::uint32_t nowMs);
    // 本机在显示 tick 上的输入:写入会话并立即广播 bundle。
    void publishInput(const InputFrame& frame);
    // 推进会话(返回实际模拟的 tick 数),并记录权威哈希供 client 校验。
    int advance(int maxTicks = 1);

    bool clientJoined() const { return peerJoined_; }
    bool started() const { return started_; }
    // 诊断:客机是否已回送输入(START_GAME 已送达)。
    bool peerBundleArrived() const { return peerBundleArrived_; }
    // 诊断:publishInput 调用次数 / 实际广播的输入包数。
    std::uint32_t publishCount() const { return publishCount_; }
    std::uint32_t bundlesSent() const { return bundlesSent_; }
    const LanHandshake& handshake() const { return handshake_; }
    std::uint32_t nextTick() const;
    SessionStats stats() const { return session_ ? session_->stats() : SessionStats{}; }
    // 强制下发一份当前 tick 的权威快照(测试/重连用)。
    void sendSnapshotNow();
    // 应用层选好关卡后调用:向客机发送 START_GAME 并进入开赛状态。客机据此
    // 载入同一关卡。
    void sendStartGame(const LanProfile& hostProfile, int levelId, std::uint32_t seed = 0x594F4E47u);
    // 需要"客机加入后自动补发 START_GAME"时调用(主机已开赛、房间仍在等待)。
    void setAutoStart(bool enabled) { autoStart_ = enabled; }

private:
    void handleDatagram(const NetDatagram& datagram, std::uint32_t nowMs);
    void handleJoin(const HrmpPacket& packet, const NetAddress& from);
    void beginGame();
    void sendTo(const NetAddress& to, HrmpMessage type, const std::vector<std::uint8_t>& payload,
                std::uint16_t flags = 0);
    void broadcastBundle();

    // 传输层指针:局域网绑 UdpTransport;互联网打洞完成后可换绑 RelayTransport。
    // 用指针而不是引用,是因为引用成员无法重新绑定,setTransport(互联网切换)无效。
    INetTransport* transport_ = nullptr;
    LockstepSession* session_ = nullptr;
    LanProfile profile_;
    int levelId_ = 1;
    std::uint32_t resourceCrc_ = 0, seed_ = 0;
    std::uint32_t nextToken_ = 0x1A2B0000u;
    std::uint32_t nowMs_ = 0;
    bool opened_ = false;
    bool peerJoined_ = false;
    bool started_ = false;
    // 主机已选好关卡(游戏进行中),客机加入后自动补发 START_GAME。
    bool autoStart_ = false;
    LanHandshake handshake_;
    // 开赛后的周期任务。
    std::uint32_t lastHashCheckTick_ = 0;
    std::uint32_t lastSnapshotTick_ = 0;
    std::uint16_t seq_ = 0;
    std::uint32_t lastStartMs_ = 0;     // 上次发送 START_GAME 的时间(重发用)
    std::uint32_t lastSnapshotMs_ = 0;  // 上次按真实时间补发快照的时间(死锁兜底)
    bool peerBundleArrived_ = false;    // 客机已回送输入(START_GAME 已送达)
    std::uint32_t publishCount_ = 0;    // 诊断:publishInput 调用次数
    std::uint32_t bundlesSent_ = 0;     // 诊断:实际广播的输入包数
};

// 客机侧:发现、加入、跟随主机。会话同样可以晚绑定。
class LanClient {
public:
    LanClient(INetTransport& transport, LockstepSession& session, LanProfile profile,
              std::uint32_t resourceCrc);
    LanClient(INetTransport& transport, LanProfile profile, std::uint32_t resourceCrc);
    void setSession(LockstepSession& session);
    // 换绑传输(互联网打洞完成后从 UDP 切到 RelayTransport)。
    void setTransport(INetTransport& transport);

    void open(std::uint32_t nowMs);
    // 发起一次房间发现广播。
    void discover(std::uint32_t nowMs);
    // 请求加入某个已发现房间。
    void join(const NetAddress& host, std::uint32_t nowMs);
    // 每帧调用:处理握手回包、输入、哈希与权威快照。
    void poll(std::uint32_t nowMs);
    void publishInput(const InputFrame& frame);
    int advance(int maxTicks = 1);

    // 握手(收到 JOIN_ACK)完成,可以等待 START_GAME。
    bool ackReceived() const { return handshake_.peer.port != 0 && handshake_.sessionToken != 0; }
    bool joined() const { return handshake_.complete; }
    bool started() const { return started_; }
    const LanHandshake& handshake() const { return handshake_; }
    const std::vector<std::pair<NetAddress, LanAdvertiseInfo>>& rooms() const { return rooms_; }
    SessionStats stats() const { return session_ ? session_->stats() : SessionStats{}; }
    void clearRooms() { rooms_.clear(); }
    std::uint32_t nextTick() const;
    // 诊断计数:收到的对端输入包 / 采纳的权威快照。互联网联调时用来区分
    // "包没到"与"包到了但会话用不上"两种卡死。
    std::uint32_t bundlesReceived() const { return bundlesReceived_; }
    std::uint32_t snapshotsAdopted() const { return snapshotsAdopted_; }

private:
    void handleDatagram(const NetDatagram& datagram, std::uint32_t nowMs);
    void resendJoin(std::uint32_t nowMs);
    void sendTo(HrmpMessage type, const std::vector<std::uint8_t>& payload,
                std::uint16_t flags = 0);
    void broadcastBundle();
    void checkAuthoritative(std::uint32_t tick, std::uint64_t hash);
    void resolvePendingChecks();
    // 会话尚未绑定时(客机刚收到 START_GAME、还没载入关卡)先缓存对端输入与
    // 完整快照,等 setSession 后回放。否则这些包会被静默丢弃,客机永久停在
    // tick 0 等主机的早期输入,而主机等客机的输入,双方卡死。
    void bufferBeforeSession(const InputBundle& bundle);
    void bufferBeforeSession(std::uint32_t tick, const std::vector<std::uint8_t>& snapshot);
    void flushBeforeSession();

    // 传输层指针:局域网绑 UdpTransport;互联网打洞完成后可换绑 RelayTransport。
    INetTransport* transport_ = nullptr;
    LockstepSession* session_ = nullptr;
    LanProfile profile_;
    std::uint32_t resourceCrc_ = 0;
    std::uint32_t nowMs_ = 0;
    bool opened_ = false;
    bool started_ = false;
    NetAddress joinTarget_{};
    std::uint32_t lastJoinMs_ = 0;
    std::uint32_t lastDiscoverMs_ = 0;
    LanHandshake handshake_;
    std::vector<std::pair<NetAddress, LanAdvertiseInfo>> rooms_;
    LanSnapshotAssembler snapshots_;
    std::uint16_t seq_ = 0;
    struct TickHash { std::uint32_t tick; std::uint64_t hash; };
    std::vector<TickHash> pendingChecks_; // 主机先于本机模拟到达的哈希
    bool needsResync_ = false;
    // 会话绑定前的缓存(见 bufferBeforeSession 注释)。
    std::vector<InputBundle> preSessionBundles_;
    std::vector<std::pair<std::uint32_t, std::vector<std::uint8_t>>> preSessionSnapshots_;
    std::uint32_t bundlesReceived_ = 0;
    std::uint32_t snapshotsAdopted_ = 0;
};

} // namespace heroroad
