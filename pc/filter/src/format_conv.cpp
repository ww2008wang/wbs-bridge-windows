// format_conv.cpp — 视频格式转换器实现
//
// 手写 NV12/YUY2/RGB32 互转，不依赖 FFmpeg。
// 用于消费者请求格式与共享内存源格式不一致时的转换。

#include "format_conv.h"
#include <cstring>
#include <algorithm>

namespace wbscam {

size_t FormatConverter::Convert(const uint8_t* src, const FrameInfo& src_info,
                                uint8_t* dst, const FrameInfo& dst_info,
                                uint32_t dst_stride) {
    // 同格式直通
    if (src_info.fourcc == dst_info.fourcc &&
        src_info.width == dst_info.width &&
        src_info.height == dst_info.height) {
        size_t sz;
        if (src_info.fourcc == FOURCC_NV12) {
            sz = (size_t)src_info.stride_y * src_info.height
               + (size_t)src_info.stride_uv * (src_info.height / 2);
        } else if (src_info.fourcc == FOURCC_YUY2) {
            sz = (size_t)src_info.width * 2 * src_info.height;
        } else {
            sz = (size_t)src_info.width * 4 * src_info.height;
        }
        std::memcpy(dst, src, sz);
        return sz;
    }

    // 同 fourcc 但尺寸不同：NV12 走最近邻缩放（C4：尺寸不符滤镜内转换）
    // 复查修复 2026-12-19：旧版此场景返回 0（黑帧），1080p 源→720p 消费者会黑屏
    if (src_info.fourcc == dst_info.fourcc &&
        src_info.fourcc == FOURCC_NV12 &&
        (src_info.width != dst_info.width ||
         src_info.height != dst_info.height)) {
        const uint8_t* src_y  = src;
        const uint8_t* src_uv = src + (size_t)src_info.stride_y * src_info.height;
        uint8_t* dst_y  = dst;
        uint8_t* dst_uv = dst + (size_t)dst_info.width * dst_info.height;
        ScaleNv12(src_y, src_info.stride_y, src_uv, src_info.stride_uv,
                  src_info.width, src_info.height,
                  dst_y, dst_info.width, dst_uv, dst_info.width,
                  dst_info.width, dst_info.height);
        return (size_t)dst_info.width * dst_info.height * 3 / 2;
    }

    // NV12 → YUY2
    if (src_info.fourcc == FOURCC_NV12 && dst_info.fourcc == FOURCC_YUY2) {
        const uint8_t* src_y  = src;
        const uint8_t* src_uv = src + (size_t)src_info.stride_y * src_info.height;
        Nv12ToYuy2(src_y, src_info.stride_y,
                   src_uv, src_info.stride_uv,
                   dst, dst_stride,
                   src_info.width, src_info.height);
        return (size_t)dst_stride * src_info.height;
    }

    // NV12 → RGB32
    if (src_info.fourcc == FOURCC_NV12 && dst_info.fourcc == FOURCC_RGB32) {
        const uint8_t* src_y  = src;
        const uint8_t* src_uv = src + (size_t)src_info.stride_y * src_info.height;
        Nv12ToRgb32(src_y, src_info.stride_y,
                    src_uv, src_info.stride_uv,
                    dst, dst_stride,
                    src_info.width, src_info.height);
        return (size_t)dst_stride * src_info.height;
    }

    // YUY2 → RGB32
    if (src_info.fourcc == FOURCC_YUY2 && dst_info.fourcc == FOURCC_RGB32) {
        Yuy2ToRgb32(src, src_info.width * 2,
                    dst, dst_stride,
                    src_info.width, src_info.height);
        return (size_t)dst_stride * src_info.height;
    }

    return 0; // 不支持的转换
}

void FormatConverter::Nv12ToYuy2(
    const uint8_t* src_y, uint32_t src_stride_y,
    const uint8_t* src_uv, uint32_t src_stride_uv,
    uint8_t* dst, uint32_t dst_stride,
    uint32_t width, uint32_t height)
{
    for (uint32_t row = 0; row < height; row++) {
        const uint8_t* y_row  = src_y  + row * src_stride_y;
        const uint8_t* uv_row = src_uv + (row / 2) * src_stride_uv;
        uint8_t* out = dst + row * dst_stride;

        for (uint32_t col = 0; col < width; col += 2) {
            uint8_t y0 = y_row[col];
            uint8_t y1 = (col + 1 < width) ? y_row[col + 1] : y0;
            uint8_t u  = uv_row[col];       // U 在偶数列
            uint8_t v  = uv_row[col + 1];   // V 在奇数列

            out[col * 2 + 0] = y0;
            out[col * 2 + 1] = u;
            out[col * 2 + 2] = y1;
            out[col * 2 + 3] = v;
        }
    }
}

void FormatConverter::Nv12ToRgb32(
    const uint8_t* src_y, uint32_t src_stride_y,
    const uint8_t* src_uv, uint32_t src_stride_uv,
    uint8_t* dst, uint32_t dst_stride,
    uint32_t width, uint32_t height)
{
    for (uint32_t row = 0; row < height; row++) {
        const uint8_t* y_row  = src_y  + row * src_stride_y;
        const uint8_t* uv_row = src_uv + (row / 2) * src_stride_uv;
        uint8_t* out = dst + row * dst_stride;

        for (uint32_t col = 0; col < width; col++) {
            int y = y_row[col];
            int u = uv_row[(col & ~1u)] - 128;     // U 在偶数列
            int v = uv_row[(col & ~1u) + 1] - 128;  // V 在奇数列

            uint8_t r, g, b;
            YuvToRgb(y, u, v, r, g, b);

            out[col * 4 + 0] = b; // B
            out[col * 4 + 1] = g; // G
            out[col * 4 + 2] = r; // R
            out[col * 4 + 3] = 0xFF; // A
        }
    }
}

void FormatConverter::Yuy2ToRgb32(
    const uint8_t* src, uint32_t src_stride,
    uint8_t* dst, uint32_t dst_stride,
    uint32_t width, uint32_t height)
{
    for (uint32_t row = 0; row < height; row++) {
        const uint8_t* in  = src + row * src_stride;
        uint8_t* out = dst + row * dst_stride;

        for (uint32_t col = 0; col < width; col += 2) {
            int y0 = in[col * 2 + 0];
            int u  = in[col * 2 + 1] - 128;
            int y1 = in[col * 2 + 2];
            int v  = in[col * 2 + 3] - 128;

            uint8_t r0, g0, b0, r1, g1, b1;
            YuvToRgb(y0, u, v, r0, g0, b0);
            YuvToRgb(y1, u, v, r1, g1, b1);

            out[col * 4 + 0] = b0;
            out[col * 4 + 1] = g0;
            out[col * 4 + 2] = r0;
            out[col * 4 + 3] = 0xFF;
            out[col * 4 + 4] = b1;
            out[col * 4 + 5] = g1;
            out[col * 4 + 6] = r1;
            out[col * 4 + 7] = 0xFF;
        }
    }
}

void FormatConverter::ScaleNv12(
    const uint8_t* src_y, uint32_t src_stride_y,
    const uint8_t* src_uv, uint32_t src_stride_uv,
    uint32_t src_w, uint32_t src_h,
    uint8_t* dst_y, uint32_t dst_stride_y,
    uint8_t* dst_uv, uint32_t dst_stride_uv,
    uint32_t dst_w, uint32_t dst_h)
{
    // 最近邻缩放 Y 面
    for (uint32_t row = 0; row < dst_h; row++) {
        uint32_t src_row = row * src_h / dst_h;
        for (uint32_t col = 0; col < dst_w; col++) {
            uint32_t src_col = col * src_w / dst_w;
            dst_y[row * dst_stride_y + col] =
                src_y[src_row * src_stride_y + src_col];
        }
    }

    // 最近邻缩放 UV 面
    uint32_t dst_h_uv = dst_h / 2;
    uint32_t src_h_uv = src_h / 2;
    for (uint32_t row = 0; row < dst_h_uv; row++) {
        uint32_t src_row = row * src_h_uv / dst_h_uv;
        for (uint32_t col = 0; col < dst_w; col += 2) {
            uint32_t src_col = (col / 2) * 2 * src_w / dst_w;
            if (src_col + 1 >= src_stride_uv) src_col = src_stride_uv - 2;
            dst_uv[row * dst_stride_uv + col]     =
                src_uv[src_row * src_stride_uv + src_col];
            dst_uv[row * dst_stride_uv + col + 1] =
                src_uv[src_row * src_stride_uv + src_col + 1];
        }
    }
}

inline void FormatConverter::YuvToRgb(int y, int u, int v,
                                      uint8_t& r, uint8_t& g, uint8_t& b) {
    // BT.601 整数近似
    int c = y - 16;
    int d = u;
    int e = v;

    int ri = (298 * c + 409 * e + 128) >> 8;
    int gi = (298 * c - 100 * d - 208 * e + 128) >> 8;
    int bi = (298 * c + 516 * d + 128) >> 8;

    r = Clamp(ri);
    g = Clamp(gi);
    b = Clamp(bi);
}

inline uint8_t FormatConverter::Clamp(int val) {
    if (val < 0) return 0;
    if (val > 255) return 255;
    return (uint8_t)val;
}

} // namespace wbscam
