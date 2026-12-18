#include "c2_protocol.h"

#include <cstring>

namespace wbsbd {
namespace c2 {
namespace {

/* 小端读写：不依赖主机字节序，也不触发未对齐访问 UB */
inline void put_u16(uint8_t* p, uint16_t v) {
    p[0] = static_cast<uint8_t>(v & 0xFF);
    p[1] = static_cast<uint8_t>((v >> 8) & 0xFF);
}

inline void put_u32(uint8_t* p, uint32_t v) {
    p[0] = static_cast<uint8_t>(v & 0xFF);
    p[1] = static_cast<uint8_t>((v >> 8) & 0xFF);
    p[2] = static_cast<uint8_t>((v >> 16) & 0xFF);
    p[3] = static_cast<uint8_t>((v >> 24) & 0xFF);
}

inline void put_i64(uint8_t* p, int64_t v) {
    uint64_t u = static_cast<uint64_t>(v);
    for (int i = 0; i < 8; ++i) {
        p[i] = static_cast<uint8_t>((u >> (8 * i)) & 0xFF);
    }
}

inline uint16_t get_u16(const uint8_t* p) {
    return static_cast<uint16_t>(p[0] | (static_cast<uint16_t>(p[1]) << 8));
}

inline uint32_t get_u32(const uint8_t* p) {
    return static_cast<uint32_t>(p[0])
         | (static_cast<uint32_t>(p[1]) << 8)
         | (static_cast<uint32_t>(p[2]) << 16)
         | (static_cast<uint32_t>(p[3]) << 24);
}

inline int64_t get_i64(const uint8_t* p) {
    uint64_t u = 0;
    for (int i = 0; i < 8; ++i) {
        u |= static_cast<uint64_t>(p[i]) << (8 * i);
    }
    return static_cast<int64_t>(u);
}

} // namespace

/* ------------------------------- pack ------------------------------- */

std::vector<uint8_t> pack(const Frame& frame) {
    const size_t payload_len = frame.payload.size();
    std::vector<uint8_t> out(kHeaderSize + payload_len, 0);

    put_u16(&out[0], kMagic);
    out[2] = kVersion;
    out[3] = static_cast<uint8_t>(frame.type);
    out[4] = frame.flags;
    put_u16(&out[5], frame.seq);
    put_i64(&out[7], frame.pts_us);
    put_u32(&out[15], static_cast<uint32_t>(payload_len));
    out[19] = 0; // reserved

    if (payload_len > 0) {
        std::memcpy(&out[kHeaderSize], frame.payload.data(), payload_len);
    }
    return out;
}

std::vector<uint8_t> pack_json(Type type, const std::string& json,
                               uint16_t seq, int64_t pts_us) {
    Frame f;
    f.type   = type;
    f.flags  = 0;
    f.seq    = seq;
    f.pts_us = pts_us;
    f.payload.assign(json.begin(), json.end());
    return pack(f);
}

/* --------------------------- StreamParser --------------------------- */

void StreamParser::feed(const uint8_t* data, size_t size) {
    if (!data || size == 0) return;

    // 回收已消费的前缀，避免缓冲无限增长
    if (read_pos_ > 0 && read_pos_ >= buffer_.size() / 2) {
        buffer_.erase(buffer_.begin(), buffer_.begin() + static_cast<long>(read_pos_));
        read_pos_ = 0;
    }
    buffer_.insert(buffer_.end(), data, data + size);
}

bool StreamParser::parse_header(const uint8_t* p, Frame& out,
                                uint32_t& payload_len) const {
    const uint16_t magic = get_u16(p);
    if (magic != kMagic) return false;
    if (p[2] != kVersion) return false;

    const uint8_t type = p[3];
    if (type < static_cast<uint8_t>(Type::Hello) ||
        type > static_cast<uint8_t>(Type::Stats)) {
        return false;
    }

    out.type   = static_cast<Type>(type);
    out.flags  = p[4];
    out.seq    = get_u16(&p[5]);
    out.pts_us = get_i64(&p[7]);
    payload_len = get_u32(&p[15]);
    return true;
}

bool StreamParser::next(Frame& out) {
    if (failed_) return false;

    const size_t avail = buffer_.size() - read_pos_;
    if (avail < kHeaderSize) return false;

    const uint8_t* p = buffer_.data() + read_pos_;
    uint32_t payload_len = 0;
    if (!parse_header(p, out, payload_len)) {
        failed_ = true;
        error_  = "invalid frame header (magic/version/type)";
        return false;
    }

    if (payload_len > kMaxPayload) {
        failed_ = true;
        error_  = "payload length exceeds limit";
        return false;
    }

    const size_t total = kHeaderSize + static_cast<size_t>(payload_len);
    if (avail < total) return false; // 数据还不够，等下次 feed

    out.payload.assign(p + kHeaderSize, p + total);
    read_pos_ += total;
    return true;
}

void StreamParser::reset() {
    buffer_.clear();
    read_pos_ = 0;
    failed_   = false;
    error_.clear();
}

/* --------------------------- 便捷构造 --------------------------- */

Frame make_hello(const std::string& hello_json) {
    Frame f;
    f.type = Type::Hello;
    f.payload.assign(hello_json.begin(), hello_json.end());
    return f;
}

Frame make_ctrl(const std::string& cmd_json, uint16_t seq) {
    Frame f;
    f.type   = Type::Ctrl;
    f.seq    = seq;
    f.pts_us = 0; // CTRL 用 0（C2.1）
    f.payload.assign(cmd_json.begin(), cmd_json.end());
    return f;
}

Frame make_ping(int64_t local_us) {
    Frame f;
    f.type   = Type::Ping;
    f.pts_us = local_us;
    f.payload.resize(8);
    put_i64(f.payload.data(), local_us);
    return f;
}

Frame make_pong(const Frame& ping, int64_t local_us) {
    Frame f;
    f.type   = Type::Pong;
    f.pts_us = local_us;
    // 回显 PING 的 8 字节 + 追加本端 8 字节
    f.payload = ping.payload;
    f.payload.resize(16);
    put_i64(f.payload.data() + 8, local_us);
    return f;
}

Frame make_video(const uint8_t* data, size_t size, int64_t pts_us,
                 uint16_t seq, bool keyframe) {
    Frame f;
    f.type   = Type::Video;
    f.flags  = keyframe ? kFlagKeyframe : 0;
    f.pts_us = pts_us;
    f.seq    = seq;
    if (data && size > 0) f.payload.assign(data, data + size);
    return f;
}

Frame make_audio(Type type, const uint8_t* data, size_t size,
                 int64_t pts_us, uint16_t seq) {
    Frame f;
    f.type   = type;
    f.pts_us = pts_us;
    f.seq    = seq;
    if (data && size > 0) f.payload.assign(data, data + size);
    return f;
}

Frame make_stats(const std::string& stats_json) {
    Frame f;
    f.type = Type::Stats;
    f.payload.assign(stats_json.begin(), stats_json.end());
    return f;
}

/* --------------------------- 时钟同步 --------------------------- */

int64_t estimate_clock_offset(int64_t t0, int64_t t1, int64_t t2, int64_t t3) {
    // 手机处理时间 = t2 - t1；网络往返 = (t3 - t0) - (t2 - t1)
    // 单向 = 往返 / 2；offset 取两个方向估计的均值
    return ((t1 - t0) - (t3 - t2)) / 2;
}

} // namespace c2
} // namespace wbsbd
