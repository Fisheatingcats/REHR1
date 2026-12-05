#pragma once

// HRMP/1 线上协议:固定 20 字节小端头 + 可选的 CRC32 校验载荷。本文件是纯 C++,
// 同一套编码/解码器既能在 Switch(devkitA64 + libnx bsd)上运行,也能在 PC
// (WinSock/POSIX)上运行,并可在核心测试目标里做模糊/单元测试。协议与传输无关:
// UdpTransport 将这些包作为数据报封装,RelayClient(后续)对它们做透明转发。
//
// 设计依据见 docs/multiplayer-architecture.md 第 5.1–5.3 节。

#include "game/net_types.hpp"

#include <cstddef>
#include <cstdint>
#include <vector>

namespace heroroad {

// 固定头部的字节偏移。所有多字节字段都是小端。
constexpr std::size_t kHrmpHeaderSize = 20;
constexpr std::uint32_t kHrmpMagic = 0x504D5248u; // 'HRMP'
constexpr std::uint8_t kHrmpVersion = 1;

constexpr std::uint16_t kHrmpFlagReliable = 1u << 0;
constexpr std::uint16_t kHrmpFlagCompressed = 1u << 1;
constexpr std::uint16_t kHrmpFlagRelayWrapped = 1u << 2;

// 控制面与数据面消息 id(§5.2)。
enum class HrmpMessage : std::uint8_t {
    LanDiscover = 0x01,
    LanAdvertise = 0x02,
    JoinRequest = 0x03,
    JoinAck = 0x04,
    LobbySync = 0x05,
    StartGame = 0x06,
    InputBundle = 0x10,
    HashCheck = 0x11,
    StateSnapshot = 0x12,
    Ping = 0x13,
    Pong = 0x14,
    Leave = 0x1F,
};

struct HrmpHeader {
    std::uint32_t magic = kHrmpMagic;
    std::uint8_t version = kHrmpVersion;
    HrmpMessage type = HrmpMessage::Ping;
    std::uint16_t flags = 0;
    std::uint16_t seq = 0;
    std::uint16_t ack = 0;
    std::uint32_t ackBits = 0;
    std::uint32_t sessionToken = 0;
};

struct HrmpPacket {
    HrmpHeader header;
    // 载荷字节。当 flagCompressed 置位时这些字节是压缩过的,接收方必须先解压
    // 再按 `type` 的语义解析(当前版本尚未实现压缩)。
    std::vector<std::uint8_t> payload;
};

// CRC32(IEEE 802.3,反射,多项式 0xEDB88320)。与项目其它部分用于载荷完整性
// 校验的实现保持一致。
std::uint32_t crc32Ieee(const std::uint8_t* data, std::size_t size);
inline std::uint32_t crc32Ieee(const std::vector<std::uint8_t>& data) {
    return crc32Ieee(data.data(), data.size());
}

// 将包序列化为线上字节格式:head || payload || crc32(payload)。带载荷的包都
// 带 CRC 尾;空载荷没有可保护的字节,因此不追加 CRC。
std::vector<std::uint8_t> encodeHrmpPacket(const HrmpPacket& packet);

// 解析一份线上缓冲。magic/版本/长度/CRC 不匹配都会返回 false,以避免恶意或
// 损坏的数据报进入会话逻辑。成功后 `out` 被完整填充(头部 + 解压后或原始的
// 载荷,取决于 flags,见 .cpp 中的说明)。
bool decodeHrmpPacket(const std::uint8_t* data, std::size_t size, HrmpPacket& out);
inline bool decodeHrmpPacket(const std::vector<std::uint8_t>& data, HrmpPacket& out) {
    return decodeHrmpPacket(data.data(), data.size(), out);
}

// §5.3:一个 INPUT_BUNDLE 携带发送方"最新 tick + 之前若干 tick"的冗余窗口,
// 这样单个数据报丢失可被下一个数据报补回。每个样本按小端编码为
// tick(u32) || count(u8) || count * InputFrame(u16 每个),槽位顺序与
// teamArr 一致。count 表示发送方拥有的槽位数(客户端为 1,主机转发整队为 2)。
// 注:冗余窗口取 4 而非 3,让"单个包丢失"在 24Hz 下必有两次后续补发覆盖。
constexpr int kInputBundleRedundancy = 4; // 每个 bundle 的采样数

struct InputSample {
    std::uint32_t tick = 0;
    std::uint8_t count = 0;
    std::array<InputFrame, kMaxPlayers> frames{};
};

struct InputBundle {
    std::uint8_t sampleCount = 0;
    // 最新采样在前。
    std::array<InputSample, kInputBundleRedundancy> samples{};
};

std::vector<std::uint8_t> encodeInputBundle(const InputBundle& bundle);
bool decodeInputBundle(const std::uint8_t* data, std::size_t size, InputBundle& out);
inline bool decodeInputBundle(const std::vector<std::uint8_t>& data, InputBundle& out) {
    return decodeInputBundle(data.data(), data.size(), out);
}

} // namespace heroroad