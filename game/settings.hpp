#pragma once

#include <cstdint>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <sstream>
#include <string>

namespace heroroad {

/**
 * 应用界面显示语言枚举（默认简体中文）。
 */
enum class AppLanguage : int {
    ZhCn = 0,
    EnUs = 1
};

/**
 * 持久化系统设置模型，当前包含界面语言选择并预留后续扩展字段。
 */
struct SettingsConfig {
    AppLanguage language = AppLanguage::ZhCn;

    /**
     * 恢复为出厂默认设置（简体中文）。
     */
    void resetDefaults() {
        language = AppLanguage::ZhCn;
    }

    /**
     * 序列化为带版本号与校验和的文本格式。
     * @return 可写入磁盘的设置文本。
     */
    std::string serialize() const {
        const char* langToken = language == AppLanguage::EnUs ? "en-US" : "zh-CN";
        std::ostringstream body;
        body << "language " << langToken << '\n';
        const std::string bodyText = body.str();
        std::uint32_t hash = 2166136261u;
        for (unsigned char ch : bodyText) {
            hash ^= ch;
            hash *= 16777619u;
        }
        std::ostringstream out;
        out << "YONGZHE_SETTINGS_V1\n" << bodyText << "checksum " << std::hex << hash << '\n';
        return out.str();
    }

    /**
     * 解析并校验设置文本；格式或校验和异常时保持调用前状态不变。
     * @param text 设置文件原始内容。
     * @return 校验通过返回 true。
     */
    bool parse(const std::string& text) {
        std::istringstream input(text);
        std::string header;
        if (!std::getline(input, header)) { return false; }
        if (!header.empty() && header.back() == '\r') { header.pop_back(); }
        if (header != "YONGZHE_SETTINGS_V1") { return false; }

        std::string key;
        std::string value;
        if (!(input >> key >> value) || key != "language") { return false; }
        AppLanguage parsedLang = AppLanguage::ZhCn;
        if (value == "zh-CN") { parsedLang = AppLanguage::ZhCn; }
        else if (value == "en-US") { parsedLang = AppLanguage::EnUs; }
        else { return false; }

        std::string tag;
        std::uint32_t expected = 0;
        if (!(input >> tag >> std::hex >> expected) || tag != "checksum") { return false; }
        std::ostringstream body;
        body << "language " << value << '\n';
        const std::string bodyText = body.str();
        std::uint32_t actual = 2166136261u;
        for (unsigned char ch : bodyText) {
            actual ^= ch;
            actual *= 16777619u;
        }
        if (actual != expected) { return false; }
        language = parsedLang;
        return true;
    }
};

/**
 * 拼装系统设置文件完整路径（<saveBase>.settings）。
 * @param saveBase 存档基址。
 * @return 设置文件路径；saveBase 为空时返回空串。
 */
inline std::string settingsPathForSaveBase(const char* saveBase) {
    if (!saveBase || !*saveBase) { return {}; }
    return std::string(saveBase) + ".settings";
}

/**
 * 从磁盘加载系统设置；文件缺失或校验失败时保留默认值（简体中文）。
 * @param saveBase 存档基址。
 * @param out 输出设置对象。
 * @return 成功读取并校验通过返回 true。
 */
inline bool loadSettings(const char* saveBase, SettingsConfig& out) {
    const std::string path = settingsPathForSaveBase(saveBase);
    if (path.empty()) { return false; }
    std::ifstream file(path, std::ios::binary);
    if (!file) { return false; }
    const std::string text((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
    return out.parse(text);
}

/**
 * 将系统设置原子写入磁盘（先写临时文件再替换）。
 * @param saveBase 存档基址。
 * @param config 待保存的设置对象。
 * @return 落盘成功返回 true。
 */
inline bool saveSettings(const char* saveBase, const SettingsConfig& config) {
    const std::string path = settingsPathForSaveBase(saveBase);
    if (path.empty()) { return false; }
    const std::string tempPath = path + ".tmp";
    const std::string text = config.serialize();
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
