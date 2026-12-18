/**
 * @file c2_protocol.h
 * @brief CONTRACTS C2 线路协议：20 字节帧头 + 打包/解包
 *
 * 帧头布局（小端，共 20 字节）：
 *   偏移 0  magic        u16  0x4257 ("WB")
 *   偏移 2  ver          u8   1
 *   偏移 3  type         u8   见 C2.2
 *   偏移 4  flags        u8   bit0=关键帧(VIDEO)
 *   偏移 5  seq          u16  每 type 独立递增
 *   偏移 7  pts_us       i64  微秒时间戳（CTRL 用 0）
 *   偏移 15 payload_len  u32
 *   偏移 19 reserved     u8   0
 */

#ifndef WBSCORE_C2_PROTOCOL_H
#define WBSCORE_C2_PROTOCOL_H

#include <cstdint>
#include <cstddef>
#include <vector>
#include <string>

namespace wbsbd {
namespace c2 {

/* C2.1 常量 */
constexpr uint16_t kMagic      = 0x4257u;
constexpr uint8_t  kVersion    = 1u;
constexpr size_t   kHeaderSize = 20u;

/* 单帧载荷上限，超过视为协议错误（防止恶意长度导致巨量分配） */
constexpr uint32_t kMaxPayload = 8u * 1024u * 1024u;

/* C2.2 type */
enum class Type : uint8_t {
    Hello     = 0x01,
    Ctrl      = 0x02,
    Video     = 0x03,
    AudioMic  = 0x04,
    AudioSpk  = 0x05,
    Ping      = 0x06,
    Pong      = 0x07,
    Stats     = 0x08,
};

/* flags 位定义 */
constexpr uint8_t kFlagKeyframe = 0x01u;

/** 一帧（头 + 载荷） */
struct Frame {
    Type     type     = Type::Ctrl;
    uint8_t  flags    = 0;
    uint16_t seq      = 0;
    int64_t  pts_us   = 0;
    std::vector<uint8_t> payload;

    bool is_keyframe() const { return (flags & kFlagKeyframe) != 0; }
};

/**
 * @brief 把 Frame 序列化成可直接写入 socket 的字节流
 */
std::vector<uint8_t> pack(const Frame& frame);

/**
 * @brief 把 JSON 文本作为载荷打包（HELLO/CTRL/STATS 用）
 */
std::vector<uint8_t> pack_json(Type type, const std::string& json,
                               uint16_t seq = 0, int64_t pts_us = 0);

/**
 * @brief 增量解包器
 *
 * TCP 是字节流，一次 recv 可能只到半个帧头、或多个帧粘在一起。
 * 调用方把读到的字节喂给 feed()，再用 next() 反复取完整帧。
 */
class StreamParser {
public:
    /** 追加原始字节 */
    void feed(const uint8_t* data, size_t size);

    /**
     * @brief 取下一个完整帧
     * @return true 表示 out 有效；false 表示数据还不够或出错
     */
    bool next(Frame& out);

    /** 是否出现过不可恢复的协议错误（magic/version/长度异常） */
    bool failed() const { return failed_; }

    /** 最近一次错误描述 */
    const std::string& last_error() const { return error_; }

    /** 清空缓冲与错误态 */
    void reset();

    /** 缓冲区当前字节数（调试用） */
    size_t pending() const { return buffer_.size() - read_pos_; }

private:
    bool parse_header(const uint8_t* p, Frame& out, uint32_t& payload_len) const;

    std::vector<uint8_t> buffer_;
    size_t  read_pos_ = 0;
    bool    failed_   = false;
    std::string error_;
};

/* ----------------------------- 便捷构造 ----------------------------- */

/** HELLO：载荷为 C2.3 hello JSON */
Frame make_hello(const std::string& hello_json);

/** CTRL：载荷为 C2.3 指令 JSON */
Frame make_ctrl(const std::string& cmd_json, uint16_t seq = 0);

/** PING：载荷 8 字节发送端时钟（i64 微秒） */
Frame make_ping(int64_t local_us);

/** PONG：回显 PING 载荷 + 8 字节接收端时钟 */
Frame make_pong(const Frame& ping, int64_t local_us);

/** VIDEO：H.264 Annex-B */
Frame make_video(const uint8_t* data, size_t size, int64_t pts_us,
                 uint16_t seq, bool keyframe);

/** AUDIO_MIC / AUDIO_SPK：Opus 单包 */
Frame make_audio(Type type, const uint8_t* data, size_t size,
                 int64_t pts_us, uint16_t seq);

/** STATS：载荷为 C2.3 stats JSON */
Frame make_stats(const std::string& stats_json);

/* ----------------------------- 时钟同步 ----------------------------- */

/**
 * @brief 由一次 PING/PONG 往返估算钟差
 * @param t0 Host 发出 PING 的本地时刻
 * @param t1 手机收到 PING 的时刻（PONG 回显）
 * @param t2 手机发出 PONG 的时刻
 * @param t3 Host 收到 PONG 的本地时刻
 * @return offset = ((t1 - t0) - (t3 - t2)) / 2，单位微秒；
 *         Host 时钟 + offset ≈ 手机时钟
 */
int64_t estimate_clock_offset(int64_t t0, int64_t t1, int64_t t2, int64_t t3);

} // namespace c2
} // namespace wbsbd

#endif // WBSCORE_C2_PROTOCOL_H
