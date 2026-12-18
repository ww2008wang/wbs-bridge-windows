// format_conv.h — 视频格式转换器
//
// CONTRACTS C4: 消费者请求的格式/尺寸与源不符时，滤镜内转换。
// 支持转换: NV12 → YUY2, NV12 → RGB32, YUY2 → RGB32
// 也支持等比例缩放（最近邻或双线性）。
//
// 本模块不依赖 FFmpeg，手写转换以避免额外依赖。
// 性能要求不高（单消费者独立转换，≤30fps）。

#pragma once

#include <cstdint>
#include <cstddef>

namespace wbscam {

// FOURCC 常量
static constexpr uint32_t FOURCC_NV12  = 0x3231564E; // 'NV12'
static constexpr uint32_t FOURCC_YUY2  = 0x32595559; // 'YUY2'
static constexpr uint32_t FOURCC_RGB32 = 0x00000000;  // BI_RGB, 32-bit

struct FrameInfo {
    uint32_t width;
    uint32_t height;
    uint32_t stride_y;
    uint32_t stride_uv;
    uint32_t fourcc;
};

class FormatConverter {
public:
    // 转换 src 到 dst
    // src_info / dst_info 描述输入输出帧
    // dst_stride: 目标行字节数（对齐要求）
    // 返回写入的字节数，0 表示不支持的转换
    static size_t Convert(const uint8_t* src, const FrameInfo& src_info,
                          uint8_t* dst, const FrameInfo& dst_info,
                          uint32_t dst_stride);

    // NV12 → YUY2
    static void Nv12ToYuy2(const uint8_t* src_y, uint32_t src_stride_y,
                           const uint8_t* src_uv, uint32_t src_stride_uv,
                           uint8_t* dst, uint32_t dst_stride,
                           uint32_t width, uint32_t height);

    // NV12 → RGB32 (BGRA)
    static void Nv12ToRgb32(const uint8_t* src_y, uint32_t src_stride_y,
                            const uint8_t* src_uv, uint32_t src_stride_uv,
                            uint8_t* dst, uint32_t dst_stride,
                            uint32_t width, uint32_t height);

    // YUY2 → RGB32 (BGRA)
    static void Yuy2ToRgb32(const uint8_t* src, uint32_t src_stride,
                            uint8_t* dst, uint32_t dst_stride,
                            uint32_t width, uint32_t height);

    // 简单最近邻缩放（NV12）
    static void ScaleNv12(const uint8_t* src_y, uint32_t src_stride_y,
                          const uint8_t* src_uv, uint32_t src_stride_uv,
                          uint32_t src_w, uint32_t src_h,
                          uint8_t* dst_y, uint32_t dst_stride_y,
                          uint8_t* dst_uv, uint32_t dst_stride_uv,
                          uint32_t dst_w, uint32_t dst_h);

private:
    // YUV→RGB 转换辅助
    static inline void YuvToRgb(int y, int u, int v,
                                uint8_t& r, uint8_t& g, uint8_t& b);

    static inline uint8_t Clamp(int val);
};

} // namespace wbscam
