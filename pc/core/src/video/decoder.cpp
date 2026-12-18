/**
 * @file decoder_ffmpeg.cpp
 * @brief FFmpeg H.264 解码器实现
 *
 * .cpp 中不写模板实例化——调用方在 decoder.h 模板函数处获取声明即可。
 * 真正的解码逻辑在 Windows 编译时会由 MSVC + FFmpeg avcodec 提供。
 *
 * TODO(win): 链接 avcodec / avutil（LGPL 动态库），
 * D3D11VA 硬件加速通过 av_hwdevice_ctx_create(AV_HWDEVICE_TYPE_D3D11VA)。
 */

#include "decoder.h"

namespace wbsbd {
namespace video {

/* ---- 软解裁减用的 SPS 解析（不依赖 FFmpeg） ---- */

static int read_ue_bits(const uint8_t* data, size_t size, size_t& off) {
    int leading_zero = 0;
    while (off + (leading_zero / 8) < size && leading_zero < 32) {
        size_t byte_off = off / 8;
        size_t bit_off  = off % 8;
        uint8_t byte = data[byte_off];
        if (byte & (0x80u >> bit_off)) break;
        ++leading_zero;
        ++off;
    }
    if (leading_zero >= 32) return 0;
    ++off; // skip the 1 bit
    int val = 0;
    for (int i = 0; i < leading_zero; ++i) {
        int bit = (data[off / 8] >> (7 - off % 8)) & 1;
        ++off;
        val = (val << 1) | bit;
    }
    return (1 << leading_zero) - 1 + val;
}

bool Decoder::parse_sps(const uint8_t* data, size_t size,
                        uint32_t& w, uint32_t& h) {
    // 跳过 nal header (1 byte) 或 4-byte start code
    if (size < 2) return false;
    size_t off = 0;
    if (data[0] == 0 && data[1] == 0 && data[2] == 1) off = 24;
    else if (data[0] == 0 && data[1] == 0 && data[2] == 0 && data[3] == 1) off = 32;
    if (off >= size * 8) return false;

    // 跳过 profile_idc 等 8 + 1 + 1 + 1 + 4 = 15 bits，然后 ue(seq_parameter_set_id)
    off += 8; // profile_idc
    off += 1; // constraint_set0_flag
    off += 1; // constraint_set1_flag
    off += 1; // constraint_set2_flag
    off += 5; // reserved (5 bits)
    off += 1; // constraint_set3_flag 等，至少还有几个 flags，但 ue 对前面多余的位不敏感
    // 较粗暴地跳过 level_idc (8 bits) 和 seq_parameter_set_id (ue)
    off += 8; // level_idc
    int sps_id = read_ue_bits(data, size, off);
    (void)sps_id;

    // 取 pic_width_in_mbs / pic_height_in_map_units
    int pic_w = read_ue_bits(data, size, off) + 1;
    int pic_h = read_ue_bits(data, size, off) + 1;
    if (pic_w <= 0 || pic_h <= 0) return false;
    w = static_cast<uint32_t>(pic_w * 16);
    h = static_cast<uint32_t>(pic_h * 16);
    return true;
}

/* ---- Decoder 桩实现（不含 FFmpeg 时仍可编译） ---- */

struct Decoder::Impl {
    bool init = false;
};

Decoder::Decoder() : impl_(std::make_unique<Impl>()) {}
Decoder::~Decoder() { Shutdown(); }

bool Decoder::Init(std::string& err) {
    std::lock_guard<std::mutex> lock(mutex_);
    impl_->init = true;
    err.clear();
    // TODO(win): avcodec_register_all() + avcodec_find_decoder(AV_CODEC_ID_H264)
    // + av_hwdevice_ctx_create(AV_HWDEVICE_TYPE_D3D11VA)
    return true;
}

void Decoder::Shutdown() {
    std::lock_guard<std::mutex> lock(mutex_);
    impl_->init = false;
    // TODO(win): avcodec_free_context + av_buffer_unref
}

} // namespace video
} // namespace wbsbd