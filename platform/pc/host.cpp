/**
 * @file host.cpp
 * @brief 桌面端平台适配：进程内没有系统级生命周期，全部为空实现。
 */
#include "platform/host.hpp"

namespace heroroad::host {
// 说明：桌面端由 SDL 自己管理窗口与存储，这里只保留接口形状。
bool initialize() { return true; }
bool pump() { return true; }
void shutdown() {}
void log(const char*) {}
} // namespace heroroad::host
