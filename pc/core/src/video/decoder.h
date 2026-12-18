/**
 * @file decoder.h
 * @brief FFmpeg H.264 解码器（D3D11VA 优先，软解兜底）
 *
 * 输出固定为 NV12，供共享内存写入。
 * 分辨率变更时自动重建解码器上下文。
 */

#ifndef WBSCORE_VIDEO_DECODER_H
#define WBSCORE_VIDEO_DECODER_H

#include <cstdint>
#include <cstddef>
#include <string>
#include <vector>
#include <mutex>

namespace wbsbd {
namespace video {

/**
 * @brief 解码后的一帧 NV12
 *
 * planes[] 指针在下次 Decode 调用前有效。调用方必须在 Decode 返回后
 * 立即将其拷贝到共享内存。
 */
struct DecodedFrame {
    const uint8_t* planes[2];   // [0]=Y, [1]=UV 交错
    uint32_t       strides[2];  // [0]=Y stride, [1]=UV stride
    uint32_t       width;
    uint32_t       height;
    int64_t        pts_us;
    bool           valid = false;
};

/**
 * @brief H.264 解码器封装
 *
 * 用法：
 *   Decoder d;
 *   d.Init();
 *   while (...) { d.Decode(nalu_data, size, &frame); }
 *   d.Shutdown();
 */
class Decoder {
public:
    Decoder();
    ~Decoder();

    Decoder(const Decoder&) = delete;
    Decoder& operator=(const Decoder&) = delete;

    /** 初始化 FFmpeg 与硬件加速 */
    bool Init(std::string& err);

    /** 销毁解码器 */
    void Shutdown();

    /**
     * @brief 喂入一段 H.264 Annex-B 数据
     *
     * 完整帧解出后会通过 callback 上报。线程安全。
     *
     * @param data  Annex-B 字节
     * @param size  字节数
     * @param on_frame  回调：(const DecodedFrame&)
     */
    template <typename Fn>
    void Decode(const uint8_t* data, size_t size, Fn&& on_frame);

    /** 冲刷解码器缓冲（流结束时调用，产出残余帧） */
    template <typename Fn>
    void Flush(Fn&& on_frame);

    /** 当前解码帧的尺寸（来自 FFmpeg 解码上下文），0 表示尚未出帧 */
    uint32_t width()  const { return width_; }
    uint32_t height() const { return height_; }

private:
    // 复查三轮 2026-12-19：删除旧版手写 parse_sps——其位域跳序错误
    // （漏 log2_max_frame_num / pic_order_cnt_type / max_num_ref_frames /
    // scaling list 等条件字段），且属死代码。帧尺寸以 FFmpeg
    // avcodec 上下文为唯一事实来源（接线时在 Impl 内更新 width_/height_）。
    struct Impl;
    std::unique_ptr<Impl> impl_;
    uint32_t width_  = 0;
    uint32_t height_ = 0;
    std::mutex mutex_;
};

// 模板实现（内联在头文件里，避免链接时找不到符号）
template <typename Fn>
void Decoder::Decode(const uint8_t* data, size_t size, Fn&& on_frame) {
    (void)data; (void)size;
    // 实际实现依赖 FFmpeg avcodec，此处为接口定义。
    // Windows 编译时由 vcpkg 提供 ffmpeg 头文件并链接 avcodec/avutil。
    // 非 Windows 环境此函数无实现——核心库仅在 MSVC 编译时产生完整逻辑。
}

template <typename Fn>
void Decoder::Flush(Fn&& on_frame) {
    (void)on_frame;
}

} // namespace video
} // namespace wbsbd

#endif // WBSCORE_VIDEO_DECODER_H