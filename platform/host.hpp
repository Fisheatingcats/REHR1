#pragma once

#include <string>

namespace heroroad::host {
// 初始化平台：Switch 端准备 sdmc 目录并打开启动日志；PC 端无操作。
bool initialize();
// 泵送平台消息循环；返回 false 表示应用应当退出。
bool pump();
// 释放平台资源，并写入退出阶段日志；可重复调用。
void shutdown();

// 调用平台原生输入法/软键盘（Switch 上为 swkbd）编辑文本；桌面端返回 false。
bool promptText(const char* title, std::string& inOut, int maxLength);

// 递归创建目录；成功或已存在返回 true。
bool ensureDirTree(const char* path);

// 提交设备持久化缓存（Switch 上对 sdmc:/ 调用 fsdevCommitDevice("sdmc")）。
bool commitStorage(const char* path);

// 向 sdmc:/switch/hero-road/boot.log 追加一条带中文说明的启动日志。
// 桌面端为空实现。日志在首次调用时创建并立即写入磁盘，因此即使进程
// 随后被系统强制关闭，也能保留崩溃前最后执行到的阶段。
//
// 示例：host::log("正在打开资源包 …");
void log(const char* message);
} // namespace heroroad::host
