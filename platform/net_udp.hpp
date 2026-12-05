#pragma once

// 真实 UDP 传输(联机架构文档 §6.2 的 net_udp)。
//
// 实现 game/net_transport.hpp 的 INetTransport:PC 走 Winsock / POSIX BSD
// socket,Switch 走 libnx bsd(socketInitializeDefault)。所有 socket 都设为
// 非阻塞(O_NONBLOCK),并在主循环帧边界用 poll 拉包,绝不阻塞 appletMainLoop。
//
// 本文件只在应用目标(platform/sdl_main.cpp、PC host)里编译;单元测试使用
// LoopbackTransport,不依赖任何系统 socket 头。

#include "game/net_transport.hpp"

#include <cstdint>
#include <memory>
#include <string>

namespace heroroad {

class UdpTransport : public INetTransport {
public:
    using INetTransport::send;
    using INetTransport::sendBroadcast;

    UdpTransport();
    ~UdpTransport() override;
    UdpTransport(const UdpTransport&) = delete;
    UdpTransport& operator=(const UdpTransport&) = delete;

    // 绑定本地端口(0 = 由系统分配)。Switch/PC 上的 socket 子系统也在首次
    // 调用时初始化。返回是否成功;失败时 error 给出原因。
    bool open(std::uint16_t port, std::string* error = nullptr);
    void close();
    bool isOpen() const { return socket_ >= 0; }

    bool send(const NetAddress& to, const std::uint8_t* data, std::size_t size) override;
    bool sendBroadcast(std::uint16_t port, const std::uint8_t* data, std::size_t size) override;
    bool receive(NetDatagram& out) override;
    NetAddress localAddress() const override { return local_; }

    // 启用/关闭广播发送。部分平台需要显式 SO_BROADCAST。
    void setBroadcast(bool enabled);

    // 解析主机名/IPv4 文本(如 "192.168.1.20")到地址。返回 false 表示无效。
    static bool parseIpv4(const std::string& text, std::uint16_t port, NetAddress& out);
    // 把地址格式化为 "a.b.c.d" 文本。
    static std::string formatIpv4(const NetAddress& address);

    // 平台 socket 子系统生命周期(Windows WSAStartup / Switch socketInitialize)。
    // 由 open() 惰性调用,shutdown 在 host 退出前调用。
    static bool platformInit();
    static void platformShutdown();

private:
    // 原始 socket 句柄;-1 表示未打开。类型在 .cpp 里按平台定义。
    int socket_ = -1;
    NetAddress local_{};
    bool broadcast_ = false;
    bool platformReady_ = false;
};

} // namespace heroroad
