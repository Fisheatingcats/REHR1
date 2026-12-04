#pragma once

#include <array>
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <sstream>
#include <string>

namespace heroroad {

/**
 * 可自由重映射的游戏输入动作枚举。
 */
enum class BindAction : int {
    MoveLeft = 0,
    MoveRight,
    Up,
    Down,
    Jump,
    Attack,
    Skill,
    Fast1,
    Fast2,
    Fast3,
    Fast4,
    Bag,
    Pause,
    Reset,
    Mute,
    Count
};

/**
 * 手柄虚拟键码定义：0..14 对应 SDL_GameControllerButton，100/101 对应模拟扳机 ZL/ZR。
 */
namespace padcode {
constexpr int kUnbound = -1;
constexpr int kButtonA = 0;
constexpr int kButtonB = 1;
constexpr int kButtonX = 2;
constexpr int kButtonY = 3;
constexpr int kButtonBack = 4;
constexpr int kButtonGuide = 5;
constexpr int kButtonStart = 6;
constexpr int kButtonLeftStick = 7;
constexpr int kButtonRightStick = 8;
constexpr int kButtonLeftShoulder = 9;
constexpr int kButtonRightShoulder = 10;
constexpr int kButtonDpadUp = 11;
constexpr int kButtonDpadDown = 12;
constexpr int kButtonDpadLeft = 13;
constexpr int kButtonDpadRight = 14;
constexpr int kTriggerLeft = 100;
constexpr int kTriggerRight = 101;
} // namespace padcode

/**
 * 单个动作的键盘主/副扫描码与手柄键码绑定。
 */
struct ActionBinding {
    int key = 0;     ///< 主键盘扫描码（0 表示未绑定）
    int altKey = 0;  ///< 备用键盘扫描码（0 表示无）
    int pad = padcode::kUnbound; ///< 手柄键码（-1 表示未绑定）
};

/**
 * 动作元信息，供按键设置界面显示。
 */
struct ActionMeta {
    BindAction action;
    const char* id;
    const char* label;
};

/**
 * 返回全部可映射动作的只读描述表。
 * @return 包含 15 个动作名称的固定数组。
 */
inline const std::array<ActionMeta, int(BindAction::Count)>& actionMetaTable() {
    static constexpr std::array<ActionMeta, int(BindAction::Count)> kTable{{
        {BindAction::MoveLeft, "move_left", "向左移动"},
        {BindAction::MoveRight, "move_right", "向右移动"},
        {BindAction::Up, "up", "向上 / 交互"},
        {BindAction::Down, "down", "向下 / 下梯"},
        {BindAction::Jump, "jump", "跳跃"},
        {BindAction::Attack, "attack", "普通攻击"},
        {BindAction::Skill, "skill", "技能 (runskill)"},
        {BindAction::Fast1, "fast1", "快捷技能 1"},
        {BindAction::Fast2, "fast2", "快捷技能 2"},
        {BindAction::Fast3, "fast3", "快捷技能 3"},
        {BindAction::Fast4, "fast4", "快捷技能 4"},
        {BindAction::Bag, "bag", "背包 / 强化"},
        {BindAction::Pause, "pause", "暂停 / 菜单"},
        {BindAction::Reset, "reset", "重置场景"},
        {BindAction::Mute, "mute", "静音开关"},
    }};
    return kTable;
}

/**
 * 计算键位配置的 FNV-1a 32 位校验值，防止写入截断或损坏文件被静默误读。
 * @param body 待校验的文本主体。
 * @return 32 位无符号校验和。
 */
inline std::uint32_t keymapChecksum(const std::string& body) {
    std::uint32_t value = 2166136261u;
    for (unsigned char byte : body) { value = (value ^ byte) * 16777619u; }
    return value;
}

/**
 * 判断手柄键码是否为可绑定的按钮或模拟扳机。
 * @param code 待检查的手柄键码。
 * @return 有效键码返回 true。
 */
inline bool isValidPadCode(int code) {
    return (code >= 0 && code <= padcode::kButtonDpadRight && code != padcode::kButtonGuide) ||
           code == padcode::kTriggerLeft || code == padcode::kTriggerRight;
}

/**
 * 键盘与手柄自由映射表：维护默认键位、冲突交换、清除与文本序列化。
 */
class InputMapping {
public:
    static constexpr int kActionCount = int(BindAction::Count);

    /**
     * 构造并初始化为默认键盘与手柄键位。
     */
    InputMapping() { resetDefaults(); }

    /**
     * 恢复出厂默认键位配置（与 README 默认键位兼容并补齐手柄技能键）。
     */
    void resetDefaults() {
        bindings_[int(BindAction::MoveLeft)] = {4, 80, padcode::kButtonDpadLeft};    // A / Left
        bindings_[int(BindAction::MoveRight)] = {7, 79, padcode::kButtonDpadRight}; // D / Right
        bindings_[int(BindAction::Up)] = {26, 82, padcode::kButtonDpadUp};          // W / Up
        bindings_[int(BindAction::Down)] = {22, 81, padcode::kButtonDpadDown};      // S / Down
        bindings_[int(BindAction::Jump)] = {14, 44, padcode::kButtonA};             // K / Space
        bindings_[int(BindAction::Attack)] = {13, 0, padcode::kButtonX};            // J
        bindings_[int(BindAction::Skill)] = {15, 0, padcode::kButtonY};             // L
        bindings_[int(BindAction::Fast1)] = {30, 0, padcode::kButtonRightShoulder}; // 1 / R
        bindings_[int(BindAction::Fast2)] = {31, 0, padcode::kTriggerLeft};         // 2 / ZL
        bindings_[int(BindAction::Fast3)] = {32, 0, padcode::kTriggerRight};        // 3 / ZR
        bindings_[int(BindAction::Fast4)] = {33, 0, padcode::kButtonRightStick};    // 4 / R3
        bindings_[int(BindAction::Bag)] = {5, 0, padcode::kButtonLeftShoulder};     // B / L
        bindings_[int(BindAction::Pause)] = {19, 0, padcode::kButtonStart};         // P / Start(+)
        bindings_[int(BindAction::Reset)] = {21, 0, padcode::kButtonB};             // R / B
        bindings_[int(BindAction::Mute)] = {16, 0, padcode::kButtonBack};           // M / Back(-)
    }

    /**
     * 读取指定动作的当前绑定。
     * @param action 目标动作。
     * @return 只读绑定结构；越界时回退首项。
     */
    const ActionBinding& binding(BindAction action) const {
        const int idx = int(action);
        return bindings_[std::size_t(idx >= 0 && idx < kActionCount ? idx : 0)];
    }

    /**
     * 判断给定键盘扫描码是否命中指定动作（主绑定或备用绑定）。
     * @param action 目标动作。
     * @param scancode SDL 扫描码。
     * @return 命中返回 true。
     */
    bool matchesKey(BindAction action, int scancode) const {
        if (scancode <= 0) { return false; }
        const ActionBinding& b = binding(action);
        return b.key == scancode || b.altKey == scancode;
    }

    /**
     * 将某个动作的主键盘键重映射到指定扫描码，并与冲突动作交换旧键位。
     * 重映射后该动作的备用键会被清空，以免旧副键继续误触发。
     * @param action 要修改的动作。
     * @param scancode 新的键盘扫描码（必须 > 0）。
     * @return 成功修改返回 true。
     */
    bool bindKey(BindAction action, int scancode) {
        const int targetIdx = int(action);
        if (targetIdx < 0 || targetIdx >= kActionCount || scancode <= 0) { return false; }
        const int previousKey = bindings_[std::size_t(targetIdx)].key;
        for (int i = 0; i < kActionCount; ++i) {
            if (i == targetIdx) { continue; }
            auto& other = bindings_[std::size_t(i)];
            if (other.key == scancode) {
                other.key = (previousKey != scancode) ? previousKey : 0;
            }
            if (other.altKey == scancode) {
                other.altKey = 0;
            }
        }
        bindings_[std::size_t(targetIdx)].key = scancode;
        bindings_[std::size_t(targetIdx)].altKey = 0;
        return true;
    }

    /**
     * 将某个动作的手柄键位重映射到指定键码，并与冲突动作交换旧键位。
     * @param action 要修改的动作。
     * @param padCode 手柄按钮或虚拟扳机键码。
     * @return 成功修改返回 true。
     */
    bool bindPad(BindAction action, int padCode) {
        const int targetIdx = int(action);
        if (targetIdx < 0 || targetIdx >= kActionCount || !isValidPadCode(padCode)) { return false; }
        const int previousPad = bindings_[std::size_t(targetIdx)].pad;
        for (int i = 0; i < kActionCount; ++i) {
            if (i == targetIdx) { continue; }
            auto& other = bindings_[std::size_t(i)];
            if (other.pad == padCode) {
                other.pad = (previousPad != padCode) ? previousPad : padcode::kUnbound;
            }
        }
        bindings_[std::size_t(targetIdx)].pad = padCode;
        return true;
    }

    /**
     * 清空指定动作的键盘主/副绑定。
     * @param action 目标动作。
     */
    void clearKey(BindAction action) {
        const int idx = int(action);
        if (idx < 0 || idx >= kActionCount) { return; }
        bindings_[std::size_t(idx)].key = 0;
        bindings_[std::size_t(idx)].altKey = 0;
    }

    /**
     * 清空指定动作的手柄绑定。
     * @param action 目标动作。
     */
    void clearPad(BindAction action) {
        const int idx = int(action);
        if (idx < 0 || idx >= kActionCount) { return; }
        bindings_[std::size_t(idx)].pad = padcode::kUnbound;
    }

    /**
     * 将全部键位序列化为带版本号与 FNV-1a 校验和的文本格式。
     * @return 完整的配置文件文本。
     */
    std::string serialize() const {
        std::ostringstream body;
        const auto& meta = actionMetaTable();
        for (int i = 0; i < kActionCount; ++i) {
            const auto& b = bindings_[std::size_t(i)];
            body << meta[std::size_t(i)].id << ' ' << b.key << ' ' << b.altKey << ' ' << b.pad << '\n';
        }
        const std::string bodyText = body.str();
        std::ostringstream out;
        out << "YONGZHE_KEYMAP_V1\n" << bodyText << "checksum " << std::hex << keymapChecksum(bodyText) << '\n';
        return out.str();
    }

    /**
     * 解析并校验文本格式的键位配置；校验失败时保持调用前状态不变。
     * @param text 配置文件内容。
     * @return 头部、字段与校验和均合法时返回 true。
     */
    bool parse(const std::string& text) {
        std::istringstream input(text);
        std::string header;
        if (!std::getline(input, header)) { return false; }
        if (!header.empty() && header.back() == '\r') { header.pop_back(); }
        if (header != "YONGZHE_KEYMAP_V1") { return false; }

        std::array<ActionBinding, kActionCount> parsed{};
        const auto& meta = actionMetaTable();
        std::ostringstream body;
        for (int i = 0; i < kActionCount; ++i) {
            std::string name;
            ActionBinding b;
            if (!(input >> name >> b.key >> b.altKey >> b.pad)) { return false; }
            if (name != meta[std::size_t(i)].id) { return false; }
            if (b.key < 0 || b.key > 512 || b.altKey < 0 || b.altKey > 512) { return false; }
            if (b.pad != padcode::kUnbound && !isValidPadCode(b.pad)) { return false; }
            parsed[std::size_t(i)] = b;
            body << name << ' ' << b.key << ' ' << b.altKey << ' ' << b.pad << '\n';
        }
        std::string tag;
        std::uint32_t expected = 0;
        if (!(input >> tag >> std::hex >> expected) || tag != "checksum") { return false; }
        if (keymapChecksum(body.str()) != expected) { return false; }
        bindings_ = parsed;
        return true;
    }

private:
    std::array<ActionBinding, kActionCount> bindings_{};
};

/**
 * 根据存档前缀拼出键位配置文件路径。
 * @param saveBase 如 "sdmc:/switch/hero-road/save/progress"。
 * @return 对应 ".keymap" 文件路径；saveBase 为空时返回空串。
 */
inline std::string keymapPathForSaveBase(const char* saveBase) {
    if (!saveBase || !*saveBase) { return {}; }
    return std::string(saveBase) + ".keymap";
}

/**
 * 从磁盘加载键位配置；文件不存在或损坏时保留默认配置。
 * @param saveBase 存档基路径。
 * @param out 输出映射表。
 * @return 成功读取并校验通过返回 true。
 */
inline bool loadKeymap(const char* saveBase, InputMapping& out) {
    const std::string path = keymapPathForSaveBase(saveBase);
    if (path.empty()) { return false; }
    std::ifstream file(path, std::ios::binary);
    if (!file) { return false; }
    const std::string text((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
    return out.parse(text);
}

/**
 * 将键位配置写入磁盘（先写临时文件再替换，避免掉电半写）。
 * @param saveBase 存档基路径。
 * @param mapping 待保存的映射表。
 * @return 写入并落盘成功返回 true。
 */
inline bool saveKeymap(const char* saveBase, const InputMapping& mapping) {
    const std::string path = keymapPathForSaveBase(saveBase);
    if (path.empty()) { return false; }
    const std::string tempPath = path + ".tmp";
    const std::string text = mapping.serialize();
    {
        std::ofstream file(tempPath, std::ios::binary | std::ios::trunc);
        if (!file) { return false; }
        file.write(text.data(), std::streamsize(text.size()));
        file.flush();
        if (!file.good()) { return false; }
    }
    std::remove(path.c_str());
    return std::rename(tempPath.c_str(), path.c_str()) == 0;
}

} // namespace heroroad
