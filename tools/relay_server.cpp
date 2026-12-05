// 互联网房间码信令/中继服务器(最小可用版)。
//
// 用法:
//   relay_server [--port 24025] [--ttl 120]
//
// 它是局域网玩法之外的"公网撮合"组件:房主向它登记得到 6 位房间码,客机用房间码
// 解析出房主地址后双方并发 UDP 打洞;打洞失败则把 HRMP 帧同步包封装成
// RELAY_FORWARD 交给它转发。服务器完全不解析 HRMP 包,因此帧同步协议演进无需
// 改动服务端。
//
// 该程序不属于游戏本体,也不参与 Switch 构建;PC 本地联调与将来部署公网时使用。

#include "game/net_relay_server.hpp"
#include "platform/net_udp.hpp"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <thread>

using namespace heroroad;

int main(int argc, char** argv) {
    std::uint16_t port = 24025;
    std::uint32_t ttlSeconds = 120;
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--port") == 0 && i + 1 < argc) {
            const long value = std::strtol(argv[++i], nullptr, 10);
            if (value < 1 || value > 65535) { std::fprintf(stderr, "invalid --port\n"); return 2; }
            port = std::uint16_t(value);
        } else if (std::strcmp(argv[i], "--ttl") == 0 && i + 1 < argc) {
            const long value = std::strtol(argv[++i], nullptr, 10);
            if (value < 1 || value > 86400) { std::fprintf(stderr, "invalid --ttl\n"); return 2; }
            ttlSeconds = std::uint32_t(value);
        } else {
            std::fprintf(stderr, "usage: relay_server [--port 24025] [--ttl 120]\n");
            return 2;
        }
    }

    UdpTransport transport;
    std::string error;
    if (!transport.open(port, &error)) {
        std::fprintf(stderr, "relay_server: cannot bind UDP %u: %s\n", unsigned(port), error.c_str());
        return 1;
    }
    std::printf("relay_server listening on UDP %u (room ttl %us)\n", unsigned(port), unsigned(ttlSeconds));

    RelayServerCore server(0x51E6C0DEu, ttlSeconds * 1000u);
    // 逻辑时间按真实墙钟推进:房间 TTL 与超时通知都依赖它。
    const auto start = std::chrono::steady_clock::now();
    const auto elapsedMs = [&start]() -> std::uint32_t {
        return std::uint32_t(std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - start).count());
    };
    std::uint32_t lastSweep = 0;
    // 单线程轮询:每轮收完所有已到达的包,然后小睡避免空转吃满一个核。
    for (;;) {
        NetDatagram datagram;
        while (transport.receive(datagram)) {
            const std::uint32_t now = elapsedMs();
            server.handle(datagram, now, [&transport](const NetAddress& to,
                                                      const std::vector<std::uint8_t>& bytes) {
                transport.send(to, bytes);
            });
        }
        const std::uint32_t now = elapsedMs();
        if (now - lastSweep >= 1000u) {
            lastSweep = now;
            server.sweep(now, [&transport](const NetAddress& to, const std::vector<std::uint8_t>& bytes) {
                transport.send(to, bytes);
            });
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    return 0;
}
