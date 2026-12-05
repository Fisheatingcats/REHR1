#pragma once

// 多人联机共享的值类型:每个玩家的输入帧编解码,以及两种模式都喂给仿真的
// 双输入数组。位布局刻意与 platform/sdl_main.cpp 里 --record/--replay 的行格式
// 保持一致,这样一段已录制的单人输入文件依然是合法的单人输入流,网络 bundle
// 也直接复用同一套布局。
//
// 本文件是纯 C++(无 socket、无 SDL),因此既能在 Switch 上用 -fno-rtti
// -fno-exceptions 编译,也能在 PC 核心测试目标里做单元测试。

#include <array>
#include <cstdint>

namespace heroroad {

// Original SWF cadence is confirmed as 24 FPS. Rules below are prototype rules,
// not a claim that original collision, damage or animation has been recovered.
constexpr int kLogicHz = 24;
constexpr int kStageWidth = 960;
constexpr int kStageHeight = 600;
constexpr int kWorldWidth = 1920;

struct InputFrame {
    bool left = false;
    bool right = false;
    bool jumpPressed = false;
    bool attackPressed = false;
    bool jumpHeld = false;
    bool attackHeld = false;
    bool up = false;
    bool down = false;
    // keyArr[6] runskill plus keyArr[7..10] fastSkill("1".."4") in fightMain.as.
    bool skillHeld = false;
    bool fast1 = false;
    bool fast2 = false;
    bool fast3 = false;
    bool fast4 = false;
};

// 对应 fightMain.as 中 teamArr 的顺序:第一位玩家后第二位玩家。0 号槽在每种
// 模式下都是主机/主玩家,这让单人模式退化为"1 位玩家"特例,1 号槽从不被使用。
constexpr int kMaxPlayers = 2;

using PlayerInputs = std::array<InputFrame, kMaxPlayers>;

// 位位置与回放位图一致:left=0, right=1, jumpPressed=2, attackPressed=3,
// jumpHeld=4, attackHeld=5, up=6, down=7, skillHeld=8, fast1=9, fast2=10,
// fast3=11, fast4=12。
constexpr std::uint16_t encodeInputFrame(const InputFrame& frame) {
    return static_cast<std::uint16_t>(
        (frame.left         ? 1u << 0 : 0u) |
        (frame.right        ? 1u << 1 : 0u) |
        (frame.jumpPressed  ? 1u << 2 : 0u) |
        (frame.attackPressed? 1u << 3 : 0u) |
        (frame.jumpHeld     ? 1u << 4 : 0u) |
        (frame.attackHeld   ? 1u << 5 : 0u) |
        (frame.up           ? 1u << 6 : 0u) |
        (frame.down         ? 1u << 7 : 0u) |
        (frame.skillHeld    ? 1u << 8 : 0u) |
        (frame.fast1        ? 1u << 9 : 0u) |
        (frame.fast2        ? 1u << 10 : 0u) |
        (frame.fast3        ? 1u << 11 : 0u) |
        (frame.fast4        ? 1u << 12 : 0u));
}

constexpr InputFrame decodeInputFrame(std::uint16_t bits) {
    InputFrame frame;
    frame.left          = (bits & (1u << 0)) != 0;
    frame.right         = (bits & (1u << 1)) != 0;
    frame.jumpPressed   = (bits & (1u << 2)) != 0;
    frame.attackPressed = (bits & (1u << 3)) != 0;
    frame.jumpHeld      = (bits & (1u << 4)) != 0;
    frame.attackHeld    = (bits & (1u << 5)) != 0;
    frame.up            = (bits & (1u << 6)) != 0;
    frame.down          = (bits & (1u << 7)) != 0;
    frame.skillHeld     = (bits & (1u << 8)) != 0;
    frame.fast1         = (bits & (1u << 9)) != 0;
    frame.fast2         = (bits & (1u << 10)) != 0;
    frame.fast3         = (bits & (1u << 11)) != 0;
    frame.fast4         = (bits & (1u << 12)) != 0;
    return frame;
}

} // namespace heroroad