#include "game/net_protocol.hpp"

#include <algorithm>
#include <array>
#include <utility>

namespace heroroad {
namespace {

std::uint32_t readU32(const std::uint8_t* p) {
    return std::uint32_t(p[0]) | std::uint32_t(p[1]) << 8 |
           std::uint32_t(p[2]) << 16 | std::uint32_t(p[3]) << 24;
}

std::uint16_t readU16(const std::uint8_t* p) {
    return std::uint16_t(std::uint16_t(p[0]) | std::uint16_t(p[1]) << 8);
}

void writeU32(std::uint8_t* p, std::uint32_t v) {
    p[0] = std::uint8_t(v); p[1] = std::uint8_t(v >> 8);
    p[2] = std::uint8_t(v >> 16); p[3] = std::uint8_t(v >> 24);
}

void writeU16(std::uint8_t* p, std::uint16_t v) {
    p[0] = std::uint8_t(v); p[1] = std::uint8_t(v >> 8);
}

} // namespace

std::uint32_t crc32Ieee(const std::uint8_t* data, std::size_t size) {
    static std::array<std::uint32_t, 256> table{};
    static bool ready = false;
    if (!ready) {
        for (std::uint32_t i = 0; i < 256; ++i) {
            std::uint32_t c = i;
            for (int k = 0; k < 8; ++k) {
                c = (c & 1u) ? (0xEDB88320u ^ (c >> 1)) : (c >> 1);
            }
            table[i] = c;
        }
        ready = true;
    }
    std::uint32_t crc = 0xFFFFFFFFu;
    for (std::size_t i = 0; i < size; ++i) {
        crc = table[(crc ^ data[i]) & 0xFFu] ^ (crc >> 8);
    }
    return crc ^ 0xFFFFFFFFu;
}

std::vector<std::uint8_t> encodeHrmpPacket(const HrmpPacket& packet) {
    const bool hasPayload = !packet.payload.empty();
    const std::size_t size = kHrmpHeaderSize + packet.payload.size() + (hasPayload ? 4 : 0);
    std::vector<std::uint8_t> wire(size, 0);
    writeU32(&wire[0x00], packet.header.magic);
    wire[0x04] = packet.header.version;
    wire[0x05] = static_cast<std::uint8_t>(packet.header.type);
    writeU16(&wire[0x06], packet.header.flags);
    writeU16(&wire[0x08], packet.header.seq);
    writeU16(&wire[0x0A], packet.header.ack);
    writeU32(&wire[0x0C], packet.header.ackBits);
    writeU32(&wire[0x10], packet.header.sessionToken);
    std::size_t offset = kHrmpHeaderSize;
    if (hasPayload) {
        for (std::uint8_t byte : packet.payload) { wire[offset++] = byte; }
        writeU32(&wire[offset], crc32Ieee(packet.payload));
    }
    return wire;
}

bool decodeHrmpPacket(const std::uint8_t* data, std::size_t size, HrmpPacket& out) {
    if (size < kHrmpHeaderSize) { return false; }
    if (readU32(&data[0x00]) != kHrmpMagic) { return false; }
    if (data[0x04] != kHrmpVersion) { return false; }
    HrmpPacket packet;
    packet.header.magic = kHrmpMagic;
    packet.header.version = data[0x04];
    packet.header.type = static_cast<HrmpMessage>(data[0x05]);
    packet.header.flags = readU16(&data[0x06]);
    packet.header.seq = readU16(&data[0x08]);
    packet.header.ack = readU16(&data[0x0A]);
    packet.header.ackBits = readU32(&data[0x0C]);
    packet.header.sessionToken = readU32(&data[0x10]);

    const std::size_t body = size - kHrmpHeaderSize;
    if (body == 0) {
        out = std::move(packet);
        return true;
    }
    if (body < 4) { return false; } // 有载荷就必须带 CRC 尾
    const std::size_t payloadSize = body - 4;
    const std::uint32_t expected = readU32(data + kHrmpHeaderSize + payloadSize);
    const std::uint8_t* payload = data + kHrmpHeaderSize;
    if (crc32Ieee(payload, payloadSize) != expected) { return false; }
    // 压缩载荷需要协议层之外的编解码器,尚未实现;直接拒绝而不是误解字节。
    if (packet.header.flags & kHrmpFlagCompressed) { return false; }
    packet.payload.assign(payload, payload + payloadSize);
    out = std::move(packet);
    return true;
}

std::vector<std::uint8_t> encodeInputBundle(const InputBundle& bundle) {
    const int samples = std::min<int>(bundle.sampleCount, kInputBundleRedundancy);
    std::size_t size = 1; // sampleCount
    for (int i = 0; i < samples; ++i) {
        size += 5 + std::size_t(bundle.samples[std::size_t(i)].count) * 2;
    }
    std::vector<std::uint8_t> out(size, 0);
    out[0] = std::uint8_t(samples);
    std::size_t offset = 1;
    for (int i = 0; i < samples; ++i) {
        const InputSample& sample = bundle.samples[std::size_t(i)];
        writeU32(&out[offset], sample.tick);
        out[offset + 4] = sample.count;
        offset += 5;
        for (std::uint8_t p = 0; p < sample.count && p < kMaxPlayers; ++p) {
            writeU16(&out[offset], encodeInputFrame(sample.frames[std::size_t(p)]));
            offset += 2;
        }
    }
    return out;
}

bool decodeInputBundle(const std::uint8_t* data, std::size_t size, InputBundle& out) {
    if (size < 1) { return false; }
    InputBundle bundle;
    const int samples = data[0];
    if (samples < 0 || samples > kInputBundleRedundancy) { return false; }
    bundle.sampleCount = std::uint8_t(samples);
    std::size_t offset = 1;
    for (int i = 0; i < samples; ++i) {
        if (offset + 5 > size) { return false; }
        InputSample& sample = bundle.samples[std::size_t(i)];
        sample.tick = readU32(&data[offset]);
        sample.count = data[offset + 4];
        offset += 5;
        if (sample.count > kMaxPlayers) { return false; }
        if (offset + std::size_t(sample.count) * 2 > size) { return false; }
        for (std::uint8_t p = 0; p < sample.count; ++p) {
            sample.frames[std::size_t(p)] = decodeInputFrame(readU16(&data[offset]));
            offset += 2;
        }
    }
    if (offset != size) { return false; }
    out = bundle;
    return true;
}

} // namespace heroroad