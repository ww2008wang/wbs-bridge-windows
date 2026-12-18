#include "transport.h"

#include <cstring>

#if defined(_WIN32)
#  ifndef WIN32_LEAN_AND_MEAN
#    define WIN32_LEAN_AND_MEAN
#  endif
#  ifndef NOMINMAX
#    define NOMINMAX
#  endif
#  include <winsock2.h>
#  include <ws2tcpip.h>
#  include <windows.h>
#  pragma comment(lib, "ws2_32.lib")
#endif

namespace wbsbd {
namespace transport {
namespace {

// 复查二轮 2026-12-19：旧版此常量在 #if _WIN32 内，
// 但 TcpLink 构造初始化列表无条件引用 → 非 Windows 编译断裂。移出守卫。
constexpr uintptr_t kInvalidSocket = ~static_cast<uintptr_t>(0);

#if defined(_WIN32)
static bool g_wsa_ready = false;
#endif

} // namespace

const char* link_kind_name(LinkKind kind) {
    switch (kind) {
        case LinkKind::Usb:  return "usb";
        case LinkKind::Wifi: return "wifi";
        default:             return "offline";
    }
}

/* ---------------------------- net_init ---------------------------- */

bool net_init(std::string& err) {
#if defined(_WIN32)
    if (g_wsa_ready) return true;
    WSADATA wsa{};
    const int rc = WSAStartup(MAKEWORD(2, 2), &wsa);
    if (rc != 0) {
        err = "WSAStartup failed: " + std::to_string(rc);
        return false;
    }
    g_wsa_ready = true;
    return true;
#else
    (void)err;
    return true;
#endif
}

void net_shutdown() {
#if defined(_WIN32)
    if (g_wsa_ready) {
        WSACleanup();
        g_wsa_ready = false;
    }
#endif
}

int64_t now_us() {
#if defined(_WIN32)
    static LARGE_INTEGER freq{};
    if (freq.QuadPart == 0) {
        QueryPerformanceFrequency(&freq);
    }
    LARGE_INTEGER counter{};
    QueryPerformanceCounter(&counter);
    if (freq.QuadPart <= 0) return 0;
    // 先算整秒部分再算余数，避免 64 位乘法溢出
    const int64_t secs = counter.QuadPart / freq.QuadPart;
    const int64_t rem  = counter.QuadPart % freq.QuadPart;
    return secs * 1000000LL + rem * 1000000LL / freq.QuadPart;
#else
    struct timespec ts{};
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return static_cast<int64_t>(ts.tv_sec) * 1000000LL + ts.tv_nsec / 1000;
#endif
}

/* ---------------------------- TcpLink ---------------------------- */

TcpLink::TcpLink() : sock_(kInvalidSocket) {}

TcpLink::~TcpLink() {
    close();
}

bool TcpLink::open(const std::string& host, uint16_t port, int timeout_ms,
                   std::string& err) {
    close();

#if defined(_WIN32)
    std::string net_err;
    if (!net_init(net_err)) {
        err = net_err;
        return false;
    }

    addrinfo hints{};
    hints.ai_family   = AF_INET;       // C2 只要求 IPv4 局域网/loopback
    hints.ai_socktype = SOCK_STREAM;
    hints.ai_protocol = IPPROTO_TCP;

    addrinfo* result = nullptr;
    const std::string port_str = std::to_string(port);
    const int rc = getaddrinfo(host.c_str(), port_str.c_str(), &hints, &result);
    if (rc != 0 || result == nullptr) {
        err = "resolve failed for " + host + ":" + port_str;
        return false;
    }

    SOCKET s = ::socket(result->ai_family, result->ai_socktype, result->ai_protocol);
    if (s == INVALID_SOCKET) {
        freeaddrinfo(result);
        err = "socket() failed: " + std::to_string(WSAGetLastError());
        return false;
    }

    // 用非阻塞 connect + select 实现超时建链
    u_long nonblocking = 1;
    ioctlsocket(s, FIONBIO, &nonblocking);

    const int cr = ::connect(s, result->ai_addr, static_cast<int>(result->ai_addrlen));
    bool connected = (cr == 0);
    if (!connected) {
        const int last = WSAGetLastError();
        if (last == WSAEWOULDBLOCK || last == WSAEINPROGRESS) {
            fd_set write_set;
            FD_ZERO(&write_set);
            FD_SET(s, &write_set);
            timeval tv{};
            tv.tv_sec  = timeout_ms / 1000;
            tv.tv_usec = (timeout_ms % 1000) * 1000;
            const int sel = select(0, nullptr, &write_set, nullptr, &tv);
            if (sel > 0) {
                int so_error = 0;
                int so_len = sizeof(so_error);
                getsockopt(s, SOL_SOCKET, SO_ERROR,
                           reinterpret_cast<char*>(&so_error), &so_len);
                connected = (so_error == 0);
                if (!connected) {
                    err = "connect so_error=" + std::to_string(so_error);
                }
            } else {
                err = (sel == 0) ? "connect timeout" : "connect select failed";
            }
        } else {
            err = "connect failed: " + std::to_string(last);
        }
    }

    if (!connected) {
        closesocket(s);
        freeaddrinfo(result);
        if (err.empty()) err = "connect failed";
        return false;
    }

    // 恢复阻塞模式并设置收发超时为短值（recv 自己再用 select 控制等待）
    nonblocking = 0;
    ioctlsocket(s, FIONBIO, &nonblocking);

    int rcv_timeout = 200;
    setsockopt(s, SOL_SOCKET, SO_RCVTIMEO,
               reinterpret_cast<const char*>(&rcv_timeout), sizeof(rcv_timeout));

    freeaddrinfo(result);

    sock_ = static_cast<uintptr_t>(s);
    peer_ = host + ":" + port_str;
    return true;
#else
    (void)host; (void)port; (void)timeout_ms;
    err = "TCP transport is Windows-only";
    return false;
#endif
}

bool TcpLink::is_open() const {
#if defined(_WIN32)
    return sock_ != kInvalidSocket;
#else
    return false;
#endif
}

void TcpLink::close() {
#if defined(_WIN32)
    if (sock_ != kInvalidSocket) {
        closesocket(static_cast<SOCKET>(sock_));
        sock_ = kInvalidSocket;
    }
    peer_.clear();
#endif
}

bool TcpLink::set_nodelay(bool enable) {
#if defined(_WIN32)
    if (sock_ == kInvalidSocket) return false;
    BOOL v = enable ? TRUE : FALSE;
    return setsockopt(static_cast<SOCKET>(sock_), IPPROTO_TCP, TCP_NODELAY,
                      reinterpret_cast<const char*>(&v), sizeof(v)) == 0;
#else
    (void)enable;
    return false;
#endif
}

bool TcpLink::send(const uint8_t* data, size_t size) {
#if defined(_WIN32)
    if (sock_ == kInvalidSocket || data == nullptr) return false;

    size_t offset = 0;
    while (offset < size) {
        const int chunk = static_cast<int>(
            (size - offset) > 0x40000000u ? 0x40000000u : (size - offset));
        const int sent = ::send(static_cast<SOCKET>(sock_),
                                reinterpret_cast<const char*>(data + offset),
                                chunk, 0);
        if (sent <= 0) {
            return false;   // 对端关闭或网络错误
        }
        offset += static_cast<size_t>(sent);
    }
    return true;
#else
    (void)data; (void)size;
    return false;
#endif
}

int TcpLink::recv(uint8_t* buf, size_t cap, int timeout_ms) {
#if defined(_WIN32)
    if (sock_ == kInvalidSocket || buf == nullptr || cap == 0) return -1;

    fd_set read_set;
    FD_ZERO(&read_set);
    FD_SET(static_cast<SOCKET>(sock_), &read_set);
    timeval tv{};
    tv.tv_sec  = timeout_ms / 1000;
    tv.tv_usec = (timeout_ms % 1000) * 1000;

    const int sel = select(0, &read_set, nullptr, nullptr, &tv);
    if (sel == 0)  return 0;    // 超时：合法的"暂时没有数据"
    if (sel < 0)   return -1;   // select 出错

    const int rcv_cap = static_cast<int>(
        cap > 0x40000000u ? 0x40000000u : cap);
    const int got = ::recv(static_cast<SOCKET>(sock_),
                           reinterpret_cast<char*>(buf), rcv_cap, 0);
    if (got == 0)  return -1;   // 对端正常关闭，视为连接结束
    if (got < 0) {
        const int e = WSAGetLastError();
        if (e == WSAEWOULDBLOCK || e == WSAETIMEDOUT) return 0;
        return -1;
    }
    return got;
#else
    (void)buf; (void)cap; (void)timeout_ms;
    return -1;
#endif
}

} // namespace transport
} // namespace wbsbd
