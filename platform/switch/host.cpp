/**
 * @file host.cpp
 * @brief Switch 端平台初始化：准备 SD 卡目录、写启动日志，并驱动 applet 主循环。
 *
 * 安装版 NSP 不内嵌素材（全部来自 sdmc:/switch/hero-road/resources.bin），
 * 因此这里不会因为 RomFS 缺失而中止。所有关键阶段都写入
 * sdmc:/switch/hero-road/boot.log，真机出现问题时可直接查看最后执行到哪一步。
 */
#include "platform/host.hpp"
#include <switch.h>

#include <cerrno>
#include <cstdio>
#include <sys/stat.h>

namespace heroroad::host {
namespace {

bool initialized = false;
std::FILE* bootLog = nullptr;

constexpr const char* kBootLogPath = "sdmc:/switch/hero-road/boot.log";

/**
 * 创建目录，已存在且确实是目录时视为成功。
 * @param path 目标路径（如 "sdmc:/switch/hero-road"）。
 * @return 新建成功或目录已存在返回 true。
 */
bool ensureDirectory(const char* path) {
    if (mkdir(path, 0777) == 0) { return true; }
    struct stat status{};
    if (errno == EEXIST && stat(path, &status) == 0 && S_ISDIR(status.st_mode)) { return true; }
    return false;
}

/**
 * 尽力打开启动日志；打开失败只影响诊断，不影响游戏。
 * 每次写入后立即刷新，保证强制关闭前的内容已经落盘。
 * @return 日志文件可用返回 true。
 */
bool openBootLog() {
    if (bootLog) { return true; }
    bootLog = std::fopen(kBootLogPath, "w");
    return bootLog != nullptr;
}

/**
 * 挂载 SD 卡到 sdmc: 设备。
 *
 * libnx 不会自动挂载 SD 卡，SDL2 的 Switch 后端也不挂载。缺少这一步时
 * 所有 sdmc:/ 路径（资源包、日志、存档）都会失败；旧版本正是在这里失败后
 * 直接 return 2，真机表现就是「由于发生错误，软件已关闭」。
 * @return 挂载成功返回 true。
 */
bool mountSdCard() {
    // libnx 默认 __appInit 通常已提前挂载 sdmc；已存在时直接复用，
    // 避免重复 fsdevMountSdmc() 误报失败并跳过目录初始化。
    if (fsdevGetDeviceFileSystem("sdmc") != nullptr) { return true; }
    const Result rc = fsdevMountSdmc();
    if (R_FAILED(rc)) { return false; }
    return true;
}

/**
 * 尝试挂载本进程的 RomFS，仅用于 Homebrew Menu 直启 NRO 的场景。
 * 安装版没有 RomFS 内容，挂载失败是预期结果，不能当成致命错误。
 * @return 挂载成功返回 true。
 */
bool tryMountRomFs() {
    const Result rc = romfsInit();
    log(rc == 0 ? "RomFS 挂载成功（Homebrew 直启）" : "RomFS 不存在，按安装版继续（预期行为）");
    return R_SUCCEEDED(rc);
}

} // namespace

/**
 * 向 SD 卡追加一条带时间戳与中文说明的启动日志。
 * 日志第一条会写入标题、应用版本与系统版本，便于对照真机环境。
 * @param message 中文说明；必须是非空短字符串。
 */
void log(const char* message) {
    if (!message) { return; }
    if (!openBootLog()) { return; }
    std::fprintf(bootLog, "[%llu] %s\n", static_cast<unsigned long long>(svcGetSystemTick()), message);
    std::fflush(bootLog);
}

/**
 * 准备 SD 卡目录并开始写启动日志。
 * 只创建目录、不下载任何资源；素材来自
 * sdmc:/switch/hero-road/resources.bin。
 * @return sdmc 可写时返回 true；失败时仍会继续运行（只是没有存档与日志）。
 */
bool initialize() {
    if (initialized) { return true; }
    // 必须先挂载 SD 卡，否则 sdmc:/ 下的一切（资源包、日志、存档）都不存在。
    const bool sdMounted = mountSdCard();
    const bool switchDir = sdMounted && ensureDirectory("sdmc:/switch");
    const bool appDir = sdMounted && ensureDirectory("sdmc:/switch/hero-road");
    const bool saveDir = sdMounted && ensureDirectory("sdmc:/switch/hero-road/save");
    const bool savesDir = sdMounted && ensureDirectory("sdmc:/switch/hero-road/saves");
    if (openBootLog()) {
        std::fprintf(bootLog, "=== 勇者之路启动日志 ===\n");
        std::fprintf(bootLog, "应用版本 0.1.0\n");
        std::fprintf(bootLog, "SD 卡挂载=%s\n", sdMounted ? "OK" : "失败");
        std::fprintf(bootLog, "sdmc:/switch 目录=%s\n", switchDir ? "OK" : "失败");
        std::fprintf(bootLog, "sdmc:/switch/hero-road 目录=%s\n", appDir ? "OK" : "失败");
        std::fprintf(bootLog, "sdmc:/switch/hero-road/save 目录=%s\n", saveDir ? "OK" : "失败");
        std::fprintf(bootLog, "sdmc:/switch/hero-road/saves 目录=%s\n", savesDir ? "OK" : "失败");
        std::fflush(bootLog);
    }
    tryMountRomFs();
    initialized = true;
    return sdMounted && switchDir && appDir;
}

/**
 * 泵送 applet 主循环。
 * @return 仍需运行返回 true；用户退出或进入睡眠切换时返回 false。
 */
bool pump() { return appletMainLoop(); }

/**
 * 弹出 Switch 系统软键盘编辑 UTF-8 文本（如角色名）。
 * @param title 软键盘标题提示。
 * @param inOut 输入初始文本；确认后更新为输入结果。
 * @param maxLength 最大字符长度。
 * @return 用户确认并输出非空文本返回 true。
 */
bool promptText(const char* title, std::string& inOut, int maxLength) {
    SwkbdConfig kbd{};
    if (R_FAILED(swkbdCreate(&kbd, 0))) { return false; }
    swkbdConfigMakePresetUserName(&kbd);
    if (title && *title) { swkbdConfigSetHeaderText(&kbd, title); }
    if (!inOut.empty()) { swkbdConfigSetInitialText(&kbd, inOut.c_str()); }
    swkbdConfigSetStringLenMax(&kbd, maxLength > 0 ? u32(maxLength) : 14u);
    char buffer[128]{};
    const Result rc = swkbdShow(&kbd, buffer, sizeof(buffer));
    swkbdClose(&kbd);
    if (R_FAILED(rc) || buffer[0] == '\0') { return false; }
    inOut = buffer;
    return true;
}

/**
 * 递归创建 sdmc:/ 或常规目录树。
 * @param path 目标目录路径。
 * @return 创建成功或已存在返回 true。
 */
bool ensureDirTree(const char* path) {
    if (!path || !*path) { return false; }
    std::string cur(path);
    while (cur.size() > 1 && cur.back() == '/') { cur.pop_back(); }
    if (cur.empty()) { return false; }
    std::size_t pos = 0;
    if (cur.rfind("sdmc:/", 0) == 0) {
        pos = 6;
    } else if (cur[0] == '/') {
        pos = 1;
    }
    while (pos <= cur.size()) {
        const std::size_t slash = cur.find('/', pos);
        const std::string sub = slash == std::string::npos ? cur : cur.substr(0, slash);
        if (!sub.empty() && sub != "sdmc:" && !ensureDirectory(sub.c_str())) { return false; }
        if (slash == std::string::npos) { break; }
        pos = slash + 1;
    }
    return true;
}

/**
 * 提交 SD 卡文件系统日志与元数据，确保断电前落盘（参考 Switch persistence 规范）。
 * @param path 触发提交的文件或目录路径。
 * @return 提交成功返回 true。
 */
bool commitStorage(const char* path) {
    if (!path) { return false; }
    if (std::string(path).rfind("sdmc:/", 0) == 0 || std::string(path).find(':') == std::string::npos) {
        return R_SUCCEEDED(fsdevCommitDevice("sdmc"));
    }
    return true;
}

/**
 * 写入退出阶段日志并释放资源；可重复调用。
 */
void shutdown() {
    if (!initialized) { return; }
    log("应用正常退出");
    if (bootLog) { std::fclose(bootLog); bootLog = nullptr; }
    romfsExit();
    // 不提前调用 fsdevUnmountDevice("sdmc")，交由 libnx __appExit 在所有
    // C++ 全局/静态对象（如 ResourceStore）析构完成后统一卸载。
    initialized = false;
}

} // namespace heroroad::host
