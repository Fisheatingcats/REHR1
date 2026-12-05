#include "game/net_rooms.hpp"

#include <algorithm>
#include <cctype>

namespace heroroad {
namespace {

// 与 net_lan.cpp 一致的小端基础编码。
void putU8(std::vector<std::uint8_t>& out, std::uint8_t value) { out.push_back(value); }
void putU16(std::vector<std::uint8_t>& out, std::uint16_t value) {
    out.push_back(std::uint8_t(value)); out.push_back(std::uint8_t(value >> 8));
}
void putU32(std::vector<std::uint8_t>& out, std::uint32_t value) {
    out.push_back(std::uint8_t(value)); out.push_back(std::uint8_t(value >> 8));
    out.push_back(std::uint8_t(value >> 16)); out.push_back(std::uint8_t(value >> 24));
}
void putNetAddress(std::vector<std::uint8_t>& out, const NetAddress& address) {
    putU32(out, address.ipv4);
    putU16(out, address.port);
}
void putBytes(std::vector<std::uint8_t>& out, const std::vector<std::uint8_t>& bytes) {
    // 载荷长度用 u16:一帧 HRMP 包远小于 64KB,快照分片也限制在 1200 字节。
    putU16(out, std::uint16_t(std::min<std::size_t>(bytes.size(), 65535u)));
    out.insert(out.end(), bytes.begin(), bytes.begin() + long(std::min<std::size_t>(bytes.size(), 65535u)));
}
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
    value = std::uint16_t(in[pos] | (std::uint16_t(in[pos + 1]) << 8));
    pos += 2;
    return true;
}
bool getU32(const std::vector<std::uint8_t>& in, std::size_t& pos, std::uint32_t& value) {
    if (pos + 4 > in.size()) { return false; }
    value = std::uint32_t(in[pos]) | (std::uint32_t(in[pos + 1]) << 8) |
            (std::uint32_t(in[pos + 2]) << 16) | (std::uint32_t(in[pos + 3]) << 24);
    pos += 4;
    return true;
}
bool getNetAddress(const std::vector<std::uint8_t>& in, std::size_t& pos, NetAddress& address) {
    std::uint32_t ipv4 = 0;
    std::uint16_t port = 0;
    if (!getU32(in, pos, ipv4) || !getU16(in, pos, port)) { return false; }
    address = NetAddress{ipv4, port};
    return true;
}
bool getBytes(const std::vector<std::uint8_t>& in, std::size_t& pos, std::vector<std::uint8_t>& out) {
    std::uint16_t length = 0;
    if (!getU16(in, pos, length)) { return false; }
    if (pos + length > in.size()) { return false; }
    out.assign(in.begin() + long(pos), in.begin() + long(pos + length));
    pos += length;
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

bool codeIsValid(const std::string& code) {
    if (code.size() != std::size_t(kRoomCodeLength)) { return false; }
    for (char c : code) {
        if (std::string(kRoomCodeAlphabet).find(c) == std::string::npos) { return false; }
    }
    return true;
}
} // namespace

bool normalizeRoomCode(const std::string& input, std::string& out) {
    std::string code;
    code.reserve(std::size_t(kRoomCodeLength));
    for (char c : input) {
        // 忽略空白与连字符,方便用户按 "A7K-9M2" 或 "a7k 9m2" 输入。
        if (c == ' ' || c == '\t' || c == '-' || c == '_') { continue; }
        const unsigned char value = static_cast<unsigned char>(c);
        if (value < 0x20 || value > 0x7E) { return false; } // 非 ASCII 一律拒绝
        code.push_back(char(std::toupper(value)));
    }
    if (!codeIsValid(code)) { return false; }
    out = code;
    return true;
}

std::string makeRoomCode(std::uint32_t& rng) {
    // xorshift32:与会话测试用的确定性随机保持一致,便于复现。
    if (rng == 0) { rng = 0x9E3779B9u; }
    rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5;
    std::string code(std::size_t(kRoomCodeLength), 'A');
    const std::size_t alphabet = std::string(kRoomCodeAlphabet).size();
    std::uint32_t state = rng;
    for (int i = 0; i < kRoomCodeLength; ++i) {
        state ^= state << 13; state ^= state >> 17; state ^= state << 5;
        code[std::size_t(i)] = kRoomCodeAlphabet[state % alphabet];
    }
    rng = state;
    return code;
}

std::vector<std::uint8_t> encodeRoomAnnounce(const RoomAnnounce& info) {
    std::vector<std::uint8_t> out;
    putString(out, info.hostName);
    putU16(out, info.levelId);
    putU32(out, info.resourceCrc);
    putU8(out, info.playerCount);
    return out;
}

bool decodeRoomAnnounce(const std::vector<std::uint8_t>& bytes, RoomAnnounce& out) {
    std::size_t pos = 0;
    RoomAnnounce info;
    if (!getString(bytes, pos, info.hostName) || !getU16(bytes, pos, info.levelId) ||
        !getU32(bytes, pos, info.resourceCrc) || !getU8(bytes, pos, info.playerCount) ||
        !atEnd(bytes, pos)) {
        return false;
    }
    out = std::move(info);
    return true;
}

std::vector<std::uint8_t> encodeRoomCreated(const RoomCreatedInfo& info) {
    std::vector<std::uint8_t> out;
    putString(out, info.code);
    putU32(out, info.token);
    return out;
}

bool decodeRoomCreated(const std::vector<std::uint8_t>& bytes, RoomCreatedInfo& out) {
    std::size_t pos = 0;
    RoomCreatedInfo info;
    if (!getString(bytes, pos, info.code) || !getU32(bytes, pos, info.token) || !atEnd(bytes, pos) ||
        !codeIsValid(info.code)) {
        return false;
    }
    out = info;
    return true;
}

std::vector<std::uint8_t> encodeRoomResolve(const RoomResolve& info) {
    std::vector<std::uint8_t> out;
    putString(out, info.code);
    return out;
}

bool decodeRoomResolve(const std::vector<std::uint8_t>& bytes, RoomResolve& out) {
    std::size_t pos = 0;
    RoomResolve info;
    if (!getString(bytes, pos, info.code) || !atEnd(bytes, pos) || !codeIsValid(info.code)) { return false; }
    out = info;
    return true;
}

std::vector<std::uint8_t> encodePeerEndpoint(const PeerEndpointInfo& info) {
    std::vector<std::uint8_t> out;
    putString(out, info.code);
    putU8(out, std::uint8_t(info.role));
    putNetAddress(out, info.peer);
    putU32(out, info.token);
    return out;
}

bool decodePeerEndpoint(const std::vector<std::uint8_t>& bytes, PeerEndpointInfo& out) {
    std::size_t pos = 0;
    PeerEndpointInfo info;
    std::uint8_t role = 0;
    if (!getString(bytes, pos, info.code) || !getU8(bytes, pos, role) ||
        !getNetAddress(bytes, pos, info.peer) || !getU32(bytes, pos, info.token) ||
        !atEnd(bytes, pos) || !codeIsValid(info.code) || role > 1) {
        return false;
    }
    info.role = role == 0 ? RoomRole::Host : RoomRole::Client;
    out = info;
    return true;
}

std::vector<std::uint8_t> encodePunch(const PunchInfo& info) {
    std::vector<std::uint8_t> out;
    putString(out, info.code);
    putU32(out, info.nonce);
    return out;
}

bool decodePunch(const std::vector<std::uint8_t>& bytes, PunchInfo& out) {
    std::size_t pos = 0;
    PunchInfo info;
    if (!getString(bytes, pos, info.code) || !getU32(bytes, pos, info.nonce) ||
        !atEnd(bytes, pos) || !codeIsValid(info.code)) {
        return false;
    }
    out = info;
    return true;
}

std::vector<std::uint8_t> encodeRelayEnvelope(const RelayEnvelope& info) {
    std::vector<std::uint8_t> out;
    putString(out, info.code);
    putU8(out, std::uint8_t(info.from));
    putBytes(out, info.payload);
    return out;
}

bool decodeRelayEnvelope(const std::vector<std::uint8_t>& bytes, RelayEnvelope& out) {
    std::size_t pos = 0;
    RelayEnvelope info;
    std::uint8_t from = 0;
    if (!getString(bytes, pos, info.code) || !getU8(bytes, pos, from) ||
        !getBytes(bytes, pos, info.payload) || !atEnd(bytes, pos) ||
        !codeIsValid(info.code) || from > 1 || info.payload.empty()) {
        return false;
    }
    info.from = from == 0 ? RoomRole::Host : RoomRole::Client;
    out = std::move(info);
    return true;
}

std::vector<std::uint8_t> encodeSignalError(const SignalErrorInfo& info) {
    std::vector<std::uint8_t> out;
    putString(out, info.code);
    putU8(out, std::uint8_t(info.error));
    return out;
}

bool decodeSignalError(const std::vector<std::uint8_t>& bytes, SignalErrorInfo& out) {
    std::size_t pos = 0;
    SignalErrorInfo info;
    std::uint8_t error = 0;
    if (!getString(bytes, pos, info.code) || !getU8(bytes, pos, error) || !atEnd(bytes, pos)) {
        return false;
    }
    info.error = static_cast<SignalErrorCode>(error);
    out = std::move(info);
    return true;
}

} // namespace heroroad
