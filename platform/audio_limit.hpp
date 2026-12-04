#pragma once
#include <cstdint>

namespace heroroad {
// Overlapping effects can sum past 16-bit full scale. Hard clipping turns
// those peaks into a crackle (audible when, for example, an attack sound and
// the jump-attack sound overlap), so the mixer accumulates in 32-bit and runs
// the result through this limiter instead of saturating it.
constexpr std::int32_t kAudioLimitKnee = 27852; // 85% of 16-bit full scale

// Samples at or below the knee pass through bit-exactly. The excess above it
// is compressed towards full scale asymptotically, so the output never
// exceeds 32767 and loud overlaps stay smooth rather than buzzing.
inline std::int16_t audioSoftLimit(std::int32_t value) {
    const std::int32_t magnitude = value < 0 ? -value : value;
    if (magnitude <= kAudioLimitKnee) { return static_cast<std::int16_t>(value); }
    constexpr float span = 32767.0f - static_cast<float>(kAudioLimitKnee);
    const float over = static_cast<float>(magnitude - kAudioLimitKnee);
    const float limited = static_cast<float>(kAudioLimitKnee) + span * over / (over + span);
    return static_cast<std::int16_t>(value < 0 ? -limited : limited);
}
}
