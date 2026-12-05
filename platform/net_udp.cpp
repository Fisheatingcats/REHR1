#include "platform/net_udp.hpp"

#include <cstring>
#include <vector>

#if defined(_WIN32)
// ---- Windows(Winsock2) ----
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#pragma comment(lib, "ws2_32.lib")
#elif defined(__SWITCH__)
// ---- Nintendo Switch(libnx bsd) ----
#include <switch.h>
#include <arpa/inet.h>   // libnx 提供 htonl/htons/ntohl/ntohs 与 inet_pton
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#else
// ---- POSIX(Linux/macOS) ----
#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#include <errno.h>
#endif

namespace heroroad {
namespace {

#if defined(_WIN32)
using SocketHandle = SOCKET;
constexpr SocketHandle kInvalidSocket = INVALID_SOCKET;
// Windows 上 close 是 closesocket,且 errno 语义不同。
void closeSocket(SocketHandle handle) { closesocket(handle); }
int lastSocketError() { return WSAGetLastError(); }
#else
using SocketHandle = int;
constexpr SocketHandle kInvalidSocket = -1;
void closeSocket(SocketHandle handle) { ::close(handle); }
int lastSocketError() { return errno; }
#endif

// heroroad::NetAddress 与 sockaddr_in 的互转。ipv4 用主机字节序保存。
sockaddr_in toSockAddr(const NetAddress& address) {
    sockaddr_in out{};
    out.sin_family = AF_INET;
    out.sin_port = htons(address.port);
    // NetAddress.ipv4 是主机字节序,s_addr 需要网络字节序。
    out.sin_addr.s_addr = htonl(address.ipv4);
    return out;
}

NetAddress fromSockAddr(const sockaddr_in& address) {
    return NetAddress{ntohl(address.sin_addr.s_addr), ntohs(address.sin_port)};
}
} // namespace

bool UdpTransport::platformInit() {
#if defined(_WIN32)
    static bool ready = false;
    if (ready) { return true; }
    WSADATA data{};
    if (WSAStartup(MAKEWORD(2, 2), &data) != 0) { return false; }
    ready = true;
    return true;
#elif defined(__SWITCH__)
    // socketInitializeDefault 初始化 bsd:u 服务与 nifm;可重复调用。
    static bool ready = false;
    if (ready) { return true; }
    if (R_FAILED(socketInitializeDefault())) { return false; }
    ready = true;
    return true;
#else
    return true; // POSIX 无需初始化
#endif
}

void UdpTransport::platformShutdown() {
#if defined(_WIN32)
    WSACleanup();
#elif defined(__SWITCH__)
    socketExit();
#endif
}

UdpTransport::UdpTransport() = default;

UdpTransport::~UdpTransport() { close(); }

bool UdpTransport::open(std::uint16_t port, std::string* error) {
    close();
    if (!platformInit()) {
        if (error) { *error = "socket subsystem init failed"; }
        return false;
    }
    platformReady_ = true;
    const SocketHandle handle = ::socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (handle == kInvalidSocket) {
        if (error) { *error = "socket() failed: " + std::to_string(lastSocketError()); }
        return false;
    }
    socket_ = int(handle);
    // 允许端口复用(多账号/快速重连)。
    int reuse = 1;
    setsockopt(handle, SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const char*>(&reuse), sizeof(reuse));
    // 加大收发缓冲:帧同步每个逻辑 tick 都会发包,默认缓冲(Windows 64KB)在
    // 高速循环下容易溢出丢包。系统可能把请求值砍半,尽力而为即可。
    int bufferBytes = 512 * 1024;
    setsockopt(handle, SOL_SOCKET, SO_RCVBUF, reinterpret_cast<const char*>(&bufferBytes), sizeof(bufferBytes));
    setsockopt(handle, SOL_SOCKET, SO_SNDBUF, reinterpret_cast<const char*>(&bufferBytes), sizeof(bufferBytes));
    // 非阻塞:主循环绝不能因为等包而卡住 appletMainLoop。
#if defined(_WIN32)
    u_long nonBlocking = 1;
    ioctlsocket(handle, FIONBIO, &nonBlocking);
#else
    const int flags = fcntl(int(handle), F_GETFL, 0);
    fcntl(int(handle), F_SETFL, flags | O_NONBLOCK);
#endif
    sockaddr_in local{};
    local.sin_family = AF_INET;
    local.sin_addr.s_addr = htonl(INADDR_ANY);
    local.sin_port = htons(port);
    if (bind(handle, reinterpret_cast<sockaddr*>(&local), sizeof(local)) != 0) {
        if (error) { *error = "bind() failed: " + std::to_string(lastSocketError()); }
        closeSocket(handle);
        socket_ = -1;
        return false;
    }
    // 读回实际绑定端口(port=0 时由系统分配)。
    sockaddr_in bound{};
    socklen_t length = sizeof(bound);
    if (getsockname(handle, reinterpret_cast<sockaddr*>(&bound), &length) == 0) {
        local_ = fromSockAddr(bound);
    } else {
        local_ = NetAddress{0u, port};
    }
    setBroadcast(true);
    return true;
}

void UdpTransport::close() {
    if (socket_ >= 0) {
        closeSocket(SocketHandle(socket_));
        socket_ = -1;
    }
    local_ = NetAddress{};
}

void UdpTransport::setBroadcast(bool enabled) {
    broadcast_ = enabled;
    if (socket_ < 0) { return; }
    int value = enabled ? 1 : 0;
    setsockopt(SocketHandle(socket_), SOL_SOCKET, SO_BROADCAST,
               reinterpret_cast<const char*>(&value), sizeof(value));
}

bool UdpTransport::send(const NetAddress& to, const std::uint8_t* data, std::size_t size) {
    if (socket_ < 0 || !data || size == 0) { return false; }
    const sockaddr_in target = toSockAddr(to);
    const int sent = int(::sendto(SocketHandle(socket_), reinterpret_cast<const char*>(data),
                                  int(size), 0, reinterpret_cast<const sockaddr*>(&target),
                                  sizeof(target)));
    return sent == int(size);
}

bool UdpTransport::sendBroadcast(std::uint16_t port, const std::uint8_t* data, std::size_t size) {
    if (!broadcast_) { return false; }
    return send(NetAddress{0xFFFFFFFFu, port}, data, size);
}

bool UdpTransport::receive(NetDatagram& out) {
    if (socket_ < 0) { return false; }
    std::uint8_t buffer[2048];
    sockaddr_in from{};
    socklen_t length = sizeof(from);
    const int received = int(::recvfrom(SocketHandle(socket_), reinterpret_cast<char*>(buffer),
                                        int(sizeof(buffer)), 0,
                                        reinterpret_cast<sockaddr*>(&from), &length));
    if (received <= 0) { return false; } // 非阻塞:没有数据或暂时 EWOULDBLOCK
    out.from = fromSockAddr(from);
    out.bytes.assign(buffer, buffer + received);
    return true;
}

bool UdpTransport::parseIpv4(const std::string& text, std::uint16_t port, NetAddress& out) {
    std::uint32_t address = 0;
#if defined(_WIN32)
    // InetPtonA 需要先初始化 Winsock。
    if (!platformInit()) { return false; }
    if (InetPtonA(AF_INET, text.c_str(), &address) != 1) { return false; }
#else
    if (inet_pton(AF_INET, text.c_str(), &address) != 1) { return false; }
#endif
    out = NetAddress{ntohl(address), port};
    return true;
}

std::string UdpTransport::formatIpv4(const NetAddress& address) {
    return std::to_string((address.ipv4 >> 24) & 0xFFu) + "." +
           std::to_string((address.ipv4 >> 16) & 0xFFu) + "." +
           std::to_string((address.ipv4 >> 8) & 0xFFu) + "." +
           std::to_string(address.ipv4 & 0xFFu);
}

} // namespace heroroad
