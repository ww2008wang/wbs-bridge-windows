/**
 * @file decoder.cpp
 * @brief FFmpeg H.264 解码器实现（骨架）
 *
 * TODO(win): 链接 avcodec / avutil（LGPL 动态库），
 * D3D11VA 硬件加速通过 av_hwdevice_ctx_create(AV_HWDEVICE_TYPE_D3D11VA)，
 * 软解兜底 avcodec_find_decoder(AV_CODEC_ID_H264)。
 *
 * 复查三轮 2026-12-19：删除旧版手写 parse_sps——位域跳序错误
 * （漏掉 log2_max_frame_num / pic_order_cnt_type / max_num_ref_frames /
 * scaling list 等条件字段，解出的宽高不可信），且属死代码。
 * 帧尺寸以 FFmpeg avcodec 上下文为唯一事实来源：接线时在收到首个
 * 解码帧后从 AVFrame->width/height 更新 width_/height_，再由
 * wbscore.cpp 据此 Create/Resize 共享内存。
 */

#include "decoder.h"

namespace wbsbd {
namespace video {

/* ---- Decoder 桩实现（不含 FFmpeg 时仍可编译） ---- */

struct Decoder::Impl {
    bool init = false;
    // TODO(win): AVCodecContext* / AVFrame* / AVPacket* / sws_context /
    //             AVBufferRef* hw_device_ctx
};

Decoder::Decoder() : impl_(std::make_unique<Impl>()) {}
Decoder::~Decoder() { Shutdown(); }

bool Decoder::Init(std::string& err) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (impl_->init) { err.clear(); return true; }   // 幂等
    // TODO(win):
    //   1. avcodec_alloc_context3(avcodec_find_decoder(AV_CODEC_ID_H264))
    //   2. av_hwdevice_ctx_create(&hw_ctx, AV_HWDEVICE_TYPE_D3D11VA, ...)
    //      失败 → 软解兜底（不置 hw_ctx）
    //   3. avcodec_open2(ctx, dec, nullptr)
    //   4. 低延迟：ctx->flags |= AV_CODEC_FLAG_LOW_DELAY;
    //      ctx->thread_count = 1;（单帧线程，避免重排延迟）
    impl_->init = true;
    err.clear();
    return true;
}

void Decoder::Shutdown() {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!impl_) return;
    impl_->init = false;
    width_ = height_ = 0;
    // TODO(win): avcodec_free_context + av_buffer_unref(hw_device_ctx)
}

} // namespace video
} // namespace wbsbd
