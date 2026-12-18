/**
 * @file transport.h
 * @brief 传输层公共接口：USB(ADB forward) 与 WiFi(TCP) 共用一条字节流
 *
 * CONTRACTS C1：USB 走 adb forward tcp:27183 localabstract:wbsbd；
 * WiFi 走局域网 TCP 同端口。两者之上都是 C2 协议，故本层只提供字节流。
 */

#ifndef WBSCORE_TRANSPORT_H
#define WBSCORE_TRANSPORT_H

#include <cstdint>
#include <cstddef>
#include <string>
#include <vector>

namespace wbsbd {
namespace transport {

/** 连接种类，用于事件回报里的 link 字段 */
enum class LinkKind {
    None = 0,
    Usb  = 1,
    Wifi = 2,
};

const char* link_kind_name(LinkKind kind);   // "offline" / "usb" / "wifi"

/**
 * @brief 已建立的字节流连接
 *
 * 语义：send 不保证一次写完（内部会循环），recv 在超时内没数据返回 0，
 * 返回 -1 表示连接已坏，调用方应关闭并走重连。
 */
class ILink {
public:
    virtual ~ILink() = default;

    virtual bool is_open() const = 0;
    virtual void close() = 0;

    /** 发送全部字节，成功返回 true */
    virtual bool send(const uint8_t* data, size_t size) = 0;

    /**
     * @brief 接收数据
     * @return >0 实收字节数；0 超时无数据；-1 连接错误
     */
    virtual int recv(uint8_t* buf, size_t cap, int timeout_ms) = 0;

    /** 对端描述（IP:port 或 serial），用于日志 */
    virtual const std::string& peer() const = 0;
};

/**
 * @brief 通用 TCP 连接（USB forward 与 WiFi 都是 127.0.0.1/lan IP 的 TCP）
 */
class TcpLink : public ILink {
public:
    TcpLink();
    ~TcpLink() override;

    TcpLink(const TcpLink&) = delete;
    TcpLink& operator=(const TcpLink&) = delete;

    /** 建链；host 可为 IPv4 字面量或主机名 */
    bool open(const std::string& host, uint16_t port, int timeout_ms,
              std::string& err);

    bool is_open() const override;
    void close() override;
    bool send(const uint8_t* data, size_t size) override;
    int  recv(uint8_t* buf, size_t cap, int timeout_ms) override;
    const std::string& peer() const override { return peer_; }

    /** 关闭 Nagle，视频小帧也要求低延迟 */
    bool set_nodelay(bool enable);

private:
    // Win64 socket 是 UINT_PTR，这里用定长整型避免引入 winsock 头到公共接口
    uintptr_t sock_ = ~static_cast<uintptr_t>(0);
    std::string peer_;
};

/** Winsock 全局初始化（进程内幂等）；核心库 create 时调用一次 */
bool net_init(std::string& err);
void net_shutdown();

/** 毫秒级单调时钟（核心库要求不受系统时间跳变影响） */
int64_t now_us();

} // namespace transport
} // namespace wbsbd

#endif // WBSCORE_TRANSPORT_H
