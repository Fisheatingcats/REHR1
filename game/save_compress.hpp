#pragma once

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace heroroad {

/// 存档压缩编码方式。
enum class SaveCodec : std::uint8_t {
    Raw = 0,  ///< 原始未压缩存储（数据极短或不可压缩时回退）。
    Lzss = 1, ///< 自研 4KB 滑动窗口 LZSS 无损压缩。
};

/// 压缩统计信息（用于映射表与设置界面展示压缩率）。
struct CompressStats {
    SaveCodec codec = SaveCodec::Raw;
    std::uint32_t rawBytes = 0;
    std::uint32_t packedBytes = 0;

    /// 返回压缩后体积占原始体积的百分比（1..100+）。
    int ratioPercent() const {
        if (rawBytes == 0) { return 100; }
        return int((static_cast<std::uint64_t>(packedBytes) * 100u + rawBytes / 2u) / rawBytes);
    }
};

namespace detail {

inline std::uint32_t fnv1a32(const std::uint8_t* data, std::size_t len) {
    std::uint32_t h = 2166136261u;
    for (std::size_t i = 0; i < len; ++i) {
        h ^= data[i];
        h *= 16777619u;
    }
    return h;
}

inline void appendU32Le(std::string& out, std::uint32_t v) {
    out.push_back(static_cast<char>(v & 0xFFu));
    out.push_back(static_cast<char>((v >> 8) & 0xFFu));
    out.push_back(static_cast<char>((v >> 16) & 0xFFu));
    out.push_back(static_cast<char>((v >> 24) & 0xFFu));
}

inline std::uint32_t readU32Le(const std::uint8_t* p) {
    return std::uint32_t(p[0]) | (std::uint32_t(p[1]) << 8) |
           (std::uint32_t(p[2]) << 16) | (std::uint32_t(p[3]) << 24);
}

inline std::string encodeLzssPayload(const std::uint8_t* src, std::size_t size) {
    std::string body;
    body.reserve(size);
    std::size_t pos = 0;
    while (pos < size) {
        const std::size_t flagIdx = body.size();
        body.push_back(0);
        std::uint8_t flags = 0;
        for (int bit = 0; bit < 8 && pos < size; ++bit) {
            const std::size_t winStart = pos > 4096u ? pos - 4096u : 0u;
            std::size_t bestLen = 0;
            std::size_t bestDist = 0;
            const std::size_t maxLen = std::min<std::size_t>(18u, size - pos);
            if (maxLen >= 3u) {
                for (std::size_t cand = pos; cand > winStart;) {
                    --cand;
                    if (src[cand] != src[pos] || src[cand + 1] != src[pos + 1] ||
                        src[cand + 2] != src[pos + 2]) {
                        continue;
                    }
                    std::size_t matchLen = 3u;
                    while (matchLen < maxLen && src[cand + matchLen] == src[pos + matchLen]) {
                        ++matchLen;
                    }
                    if (matchLen > bestLen) {
                        bestLen = matchLen;
                        bestDist = pos - cand;
                        if (bestLen == 18u) { break; }
                    }
                }
            }
            if (bestLen >= 3u) {
                flags |= static_cast<std::uint8_t>(1u << bit);
                const std::uint16_t token =
                    static_cast<std::uint16_t>(((bestDist - 1u) & 0x0FFFu) | (((bestLen - 3u) & 0x0Fu) << 12));
                body.push_back(static_cast<char>(token & 0xFFu));
                body.push_back(static_cast<char>((token >> 8) & 0xFFu));
                pos += bestLen;
            } else {
                body.push_back(static_cast<char>(src[pos]));
                ++pos;
            }
        }
        body[flagIdx] = static_cast<char>(flags);
    }
    return body;
}

inline bool decodeLzssPayload(const std::uint8_t* src, std::size_t srcSize,
                              std::size_t expectedSize, std::string& out) {
    out.clear();
    out.reserve(expectedSize);
    std::size_t pos = 0;
    while (pos < srcSize && out.size() < expectedSize) {
        const std::uint8_t flags = src[pos++];
        for (int bit = 0; bit < 8 && out.size() < expectedSize; ++bit) {
            if ((flags & (1u << bit)) == 0u) {
                if (pos >= srcSize) { return false; }
                out.push_back(static_cast<char>(src[pos++]));
            } else {
                if (pos + 1u >= srcSize) { return false; }
                const std::uint16_t token =
                    static_cast<std::uint16_t>(src[pos]) | (static_cast<std::uint16_t>(src[pos + 1u]) << 8);
                pos += 2u;
                const std::size_t dist = std::size_t(token & 0x0FFFu) + 1u;
                const std::size_t len = std::size_t((token >> 12) & 0x0Fu) + 3u;
                if (dist > out.size() || out.size() + len > expectedSize) { return false; }
                for (std::size_t k = 0; k < len; ++k) {
                    out.push_back(out[out.size() - dist]);
                }
            }
        }
    }
    return pos == srcSize && out.size() == expectedSize;
}

} // namespace detail

/// 自含存档压缩容器头部尺寸：'H''R''L''Z' + version/codec + rawSize + payloadSize + fnv32 = 20 字节。
inline constexpr std::size_t kCompressedHeaderBytes = 20u;
inline constexpr std::uint32_t kMaxUncompressedSaveBytes = 4u * 1024u * 1024u;

/**
 * 压缩存档明文载荷为带校验的 HRLZ 二进制容器。
 * 自动比较 LZSS 压缩结果与原文长度：压缩更短则写 Lzss，否则回退 Raw 存储。
 * @param raw 原始存档明文或二进制字节。
 * @param outPacked 输出压缩后的容器字节（含 20B 头部与 FNV-1a 校验）。
 * @param statsOut 可选输出压缩前/后体积与编码统计。
 */
inline void packSaveBytes(const std::string& raw, std::string& outPacked, CompressStats* statsOut = nullptr) {
    const auto* src = reinterpret_cast<const std::uint8_t*>(raw.data());
    const std::uint32_t rawSize = static_cast<std::uint32_t>(raw.size());
    const std::uint32_t checksum = detail::fnv1a32(src, raw.size());

    std::string lzBody = detail::encodeLzssPayload(src, raw.size());
    SaveCodec codec = SaveCodec::Raw;
    const std::string* chosenBody = &raw;
    if (!raw.empty() && lzBody.size() < raw.size()) {
        codec = SaveCodec::Lzss;
        chosenBody = &lzBody;
    }

    outPacked.clear();
    outPacked.reserve(kCompressedHeaderBytes + chosenBody->size());
    outPacked.push_back('H');
    outPacked.push_back('R');
    outPacked.push_back('L');
    outPacked.push_back('Z');
    outPacked.push_back(1); // 容器版本 v1
    outPacked.push_back(static_cast<char>(codec));
    outPacked.push_back(0);
    outPacked.push_back(0);
    detail::appendU32Le(outPacked, rawSize);
    detail::appendU32Le(outPacked, static_cast<std::uint32_t>(chosenBody->size()));
    detail::appendU32Le(outPacked, checksum);
    outPacked.append(*chosenBody);

    if (statsOut) {
        statsOut->codec = codec;
        statsOut->rawBytes = rawSize;
        statsOut->packedBytes = static_cast<std::uint32_t>(outPacked.size());
    }
}

/**
 * 解压 HRLZ 二进制容器并校验长度与 FNV-1a 校验和。
 * @param packed 输入 HRLZ 容器字节。
 * @param outRaw 解压还原的原始数据。
 * @param statsOut 可选输出压缩前/后体积统计。
 * @return 容器格式合法、解压完整且校验匹配返回 true；否则返回 false。
 */
inline bool unpackSaveBytes(const std::string& packed, std::string& outRaw, CompressStats* statsOut = nullptr) {
    if (packed.size() < kCompressedHeaderBytes) { return false; }
    const auto* p = reinterpret_cast<const std::uint8_t*>(packed.data());
    if (p[0] != 'H' || p[1] != 'R' || p[2] != 'L' || p[3] != 'Z' || p[4] != 1) { return false; }

    const auto codec = static_cast<SaveCodec>(p[5]);
    const std::uint32_t rawSize = detail::readU32Le(p + 8);
    const std::uint32_t payloadSize = detail::readU32Le(p + 12);
    const std::uint32_t expectedChecksum = detail::readU32Le(p + 16);
    if (rawSize > kMaxUncompressedSaveBytes ||
        kCompressedHeaderBytes + static_cast<std::size_t>(payloadSize) != packed.size()) {
        return false;
    }

    const std::uint8_t* payload = p + kCompressedHeaderBytes;
    if (codec == SaveCodec::Raw) {
        if (payloadSize != rawSize) { return false; }
        outRaw.assign(reinterpret_cast<const char*>(payload), payloadSize);
    } else if (codec == SaveCodec::Lzss) {
        if (!detail::decodeLzssPayload(payload, payloadSize, rawSize, outRaw)) { return false; }
    } else {
        return false;
    }

    const std::uint32_t actual =
        detail::fnv1a32(reinterpret_cast<const std::uint8_t*>(outRaw.data()), outRaw.size());
    if (actual != expectedChecksum) {
        outRaw.clear();
        return false;
    }
    if (statsOut) {
        statsOut->codec = codec;
        statsOut->rawBytes = rawSize;
        statsOut->packedBytes = static_cast<std::uint32_t>(packed.size());
    }
    return true;
}

} // namespace heroroad
