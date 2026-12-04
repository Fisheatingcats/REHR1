#pragma once
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <string>

namespace heroroad {
// Two alternating records: an interrupted write leaves the previous valid slot.
// This is native preview progress, not the original Flash SharedObject format.
struct Progress {
    std::uint32_t generation = 0;
    bool level1Cleared = false;
    bool level2Cleared = false;
    // Levels 3/11/12 reuse the same record; bits 4/8/16 are appended after the
    // original two so older files still validate.
    bool level3Cleared = false;
    bool level11Cleared = false;
    bool level12Cleared = false;
    int active = -1;
};
enum class ProgressRead { Missing, Valid, Invalid };

inline unsigned progressChecksumForMask(std::uint32_t generation, unsigned mask) {
    // Masks 0 and 1 keep the original V1 salt, so files written before level 2
    // existed still validate. Higher bits use their own constant.
    const unsigned salt = mask == 0 ? 0x85ebca6bu : mask == 1 ? 0x9e3779b9u :
                          mask == 2 ? 0x27d4eb2fu : 0x165667b1u;
    return (generation ^ salt) * 16777619u;
}
inline unsigned progressMask(const Progress& progress) {
    return (progress.level1Cleared ? 1u : 0u) | (progress.level2Cleared ? 2u : 0u) |
           (progress.level3Cleared ? 4u : 0u) | (progress.level11Cleared ? 8u : 0u) |
           (progress.level12Cleared ? 16u : 0u);
}
inline unsigned progressChecksum(std::uint32_t generation, bool cleared) {
    return progressChecksumForMask(generation, cleared ? 1u : 0u);
}
inline ProgressRead readProgressSlot(const std::string& path, Progress& out) {
    errno = 0;
    FILE* file = std::fopen(path.c_str(), "rb");
    if (!file) { return errno == ENOENT ? ProgressRead::Missing : ProgressRead::Invalid; }
    char magic[32]{}, extra = 0;
    unsigned generation = 0, cleared = 0, checksum = 0;
    const int fields = std::fscanf(file, "%31s %u %u %x %c", magic, &generation, &cleared, &checksum, &extra);
    const bool valid = fields == 4 && std::string(magic) == "YONGZHE_PROGRESS_V1" && generation > 0 && cleared <= 31 &&
                       checksum == progressChecksumForMask(generation, cleared) && !std::ferror(file);
    std::fclose(file);
    if (!valid) { return ProgressRead::Invalid; }
    out.generation = generation;
    out.level1Cleared = (cleared & 1u) != 0;
    out.level2Cleared = (cleared & 2u) != 0;
    out.level3Cleared = (cleared & 4u) != 0;
    out.level11Cleared = (cleared & 8u) != 0;
    out.level12Cleared = (cleared & 16u) != 0;
    return ProgressRead::Valid;
}
inline bool loadProgress(const std::string& base, Progress& out) {
    Progress slots[2];
    const ProgressRead a = readProgressSlot(base + ".a", slots[0]), b = readProgressSlot(base + ".b", slots[1]);
    if (a == ProgressRead::Valid || b == ProgressRead::Valid) {
        const int index = a == ProgressRead::Valid && (b != ProgressRead::Valid || slots[0].generation >= slots[1].generation) ? 0 : 1;
        out = slots[index]; out.active = index; return true;
    }
    out = {};
    return a == ProgressRead::Missing && b == ProgressRead::Missing;
}
inline bool saveProgress(const std::string& base, Progress& progress) {
    if (base.empty() || progress.generation == std::numeric_limits<std::uint32_t>::max()) { return false; }
    const int target = progress.active == 0 ? 1 : 0;
    const std::string path = base + (target == 0 ? ".a" : ".b");
    Progress existing;
    const auto targetStatus = readProgressSlot(path, existing);
    // Do not overwrite an unknown or damaged file, even if another slot is valid.
    if (targetStatus == ProgressRead::Invalid) { return false; }
    FILE* file = std::fopen(path.c_str(), "wb");
    if (!file) { return false; }
    const std::uint32_t next = progress.generation + 1;
    const unsigned mask = progressMask(progress);
    const bool written = std::fprintf(file, "YONGZHE_PROGRESS_V1 %u %u %08x\n", next,
                        mask, progressChecksumForMask(next, mask)) > 0 && std::fflush(file) == 0;
    const bool closed = std::fclose(file) == 0;
    if (!written || !closed) { return false; }
    progress.generation = next; progress.active = target;
    return true;
}
}
