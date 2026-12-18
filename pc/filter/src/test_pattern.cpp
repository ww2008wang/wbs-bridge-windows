// test_pattern.cpp — 测试图生成器实现
//
// 输出 SMPTE 风格彩条 + 底部滚动毫秒时间戳。
// 阶段一（M0b 生死门禁）使用此生成器，不依赖共享内存。

#include "test_pattern.h"
#include "format_conv.h"

#ifdef _WIN32
#include <windows.h>
#else
#include <sys/time.h>
#include <cstring>
#endif

namespace wbscam {

// SMPTE 彩条 RGB 值（白、黄、青、绿、紫、红、蓝、黑）
static constexpr uint8_t kBarR[kBarCount] = {235, 235,  21,  21, 235, 235,  21,  16};
static constexpr uint8_t kBarG[kBarCount] = {235, 235, 235, 235,  21,  21,  21,  16};
static constexpr uint8_t kBarB[kBarCount] = {235,  21, 235,  21, 235,  21, 235,  16};

// 简易 8x12 数字位图（0-9 + 冒号），每数字 12 行，每行 8 bit
// 1=亮, 0=暗
static const uint8_t kDigitBitmap[11][12] = {
    // 0
    {0x3C, 0x66, 0x6E, 0x76, 0x66, 0x66, 0x66, 0x66, 0x6E, 0x66, 0x3C, 0x00},
    // 1
    {0x18, 0x38, 0x18, 0x18, 0x18, 0x18, 0x18, 0x18, 0x18, 0x18, 0x7E, 0x00},
    // 2
    {0x3C, 0x66, 0x06, 0x0C, 0x18, 0x30, 0x60, 0x60, 0x60, 0x66, 0x7E, 0x00},
    // 3
    {0x3C, 0x66, 0x06, 0x06, 0x1C, 0x06, 0x06, 0x06, 0x06, 0x66, 0x3C, 0x00},
    // 4
    {0x06, 0x0E, 0x1E, 0x36, 0x66, 0x66, 0x7F, 0x06, 0x06, 0x06, 0x06, 0x00},
    // 5
    {0x7E, 0x60, 0x60, 0x60, 0x7C, 0x06, 0x06, 0x06, 0x06, 0x66, 0x3C, 0x00},
    // 6
    {0x1C, 0x30, 0x60, 0x60, 0x7C, 0x66, 0x66, 0x66, 0x66, 0x66, 0x3C, 0x00},
    // 7
    {0x7E, 0x66, 0x06, 0x06, 0x0C, 0x0C, 0x18, 0x18, 0x18, 0x18, 0x18, 0x00},
    // 8
    {0x3C, 0x66, 0x66, 0x66, 0x3C, 0x66, 0x66, 0x66, 0x66, 0x66, 0x3C, 0x00},
    // 9
    {0x3C, 0x66, 0x66, 0x66, 0x66, 0x3E, 0x06, 0x06, 0x06, 0x0C, 0x38, 0x00},
    // 10 = 冒号 (:)
    {0x00, 0x00, 0x18, 0x18, 0x00, 0x00, 0x00, 0x18, 0x18, 0x00, 0x00, 0x00},
};

TestPattern::TestPattern(const TestPatternConfig& cfg)
    : cfg_(cfg), start_us_(NowUs()), pts_us_(0), frame_seq_(0) {}

void TestPattern::Reconfigure(const TestPatternConfig& cfg) {
    cfg_ = cfg;
    // 重置起始时钟让时间戳从 0 开始
    start_us_ = NowUs();
    frame_seq_ = 0;
}

int64_t TestPattern::NowUs() {
#ifdef _WIN32
    LARGE_INTEGER freq, now;
    QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&now);
    return (now.QuadPart * 1000000LL) / freq.QuadPart;
#else
    struct timeval tv;
    gettimeofday(&tv, nullptr);
    return (int64_t)tv.tv_sec * 1000000LL + tv.tv_usec;
#endif
}

void TestPattern::GenerateFrame(uint8_t* out_buf, uint32_t fourcc) {
    pts_us_ = NowUs() - start_us_;

    switch (fourcc) {
        case FOURCC_NV12:
            GenerateNV12(out_buf);
            break;
        case FOURCC_YUY2:
            GenerateYUY2(out_buf);
            break;
        case FOURCC_RGB32:
        default:
            GenerateRGB32(out_buf);
            break;
    }

    frame_seq_++;
}

void TestPattern::GenerateNV12(uint8_t* buf) {
    const int w = cfg_.width;
    const int h = cfg_.height;
    const int stride_y = w;   // NV12 Y plane stride
    const int stride_uv = w;  // NV12 UV plane stride (interleaved, same width as Y)

    // Y plane: 写彩条
    uint8_t* y_plane = buf;
    for (int row = 0; row < h; row++) {
        for (int col = 0; col < w; col++) {
            int bar = (col * kBarCount) / w;
            if (bar >= kBarCount) bar = kBarCount - 1;
            // RGB → Y (BT.601): Y = 0.299*R + 0.587*G + 0.114*B
            int y_val = (int)(0.299f * kBarR[bar] + 0.587f * kBarG[bar] + 0.114f * kBarB[bar]);
            y_plane[row * stride_y + col] = (uint8_t)(y_val & 0xFF);
        }
    }

    // UV plane: 写色度
    uint8_t* uv_plane = buf + stride_y * h;
    for (int row = 0; row < h / 2; row++) {
        for (int col = 0; col < w / 2; col++) {
            int bar = (col * 2 * kBarCount) / w;
            if (bar >= kBarCount) bar = kBarCount - 1;
            int r = kBarR[bar], g = kBarG[bar], b = kBarB[bar];
            // U = -0.169*R - 0.331*G + 0.500*B + 128
            // V =  0.500*R - 0.419*G - 0.081*B + 128
            int u = (int)(-0.169f * r - 0.331f * g + 0.500f * b + 128.0f);
            int v = (int)( 0.500f * r - 0.419f * g - 0.081f * b + 128.0f);
            uv_plane[row * stride_uv + col * 2]     = (uint8_t)(u & 0xFF); // U
            uv_plane[row * stride_uv + col * 2 + 1] = (uint8_t)(v & 0xFF); // V
        }
    }

    // 绘制时间戳（覆盖在彩条上）
    DrawTimestamp(buf, FOURCC_NV12, stride_y);
}

void TestPattern::GenerateYUY2(uint8_t* buf) {
    const int w = cfg_.width;
    const int h = cfg_.height;
    const int stride = w * 2; // YUY2: 每像素 2 字节

    for (int row = 0; row < h; row++) {
        for (int col = 0; col < w; col += 2) {
            int bar = (col * kBarCount) / w;
            if (bar >= kBarCount) bar = kBarCount - 1;
            int r = kBarR[bar], g = kBarG[bar], b = kBarB[bar];

            int y0 = (int)(0.299f * r + 0.587f * g + 0.114f * b);
            int u  = (int)(-0.169f * r - 0.331f * g + 0.500f * b + 128.0f);
            int v  = (int)( 0.500f * r - 0.419f * g - 0.081f * b + 128.0f);

            int off = row * stride + col * 2;
            buf[off + 0] = (uint8_t)(y0 & 0xFF); // Y0
            buf[off + 1] = (uint8_t)(u  & 0xFF); // U
            buf[off + 2] = (uint8_t)(y0 & 0xFF); // Y1 (same for simplicity)
            buf[off + 3] = (uint8_t)(v  & 0xFF); // V
        }
    }

    DrawTimestamp(buf, FOURCC_YUY2, stride);
}

void TestPattern::GenerateRGB32(uint8_t* buf) {
    const int w = cfg_.width;
    const int h = cfg_.height;
    const int stride = w * 4; // BGRA, 4 bytes per pixel

    for (int row = 0; row < h; row++) {
        for (int col = 0; col < w; col++) {
            int bar = (col * kBarCount) / w;
            if (bar >= kBarCount) bar = kBarCount - 1;
            int off = row * stride + col * 4;
            buf[off + 0] = kBarB[bar]; // B
            buf[off + 1] = kBarG[bar]; // G
            buf[off + 2] = kBarR[bar]; // R
            buf[off + 3] = 0xFF;       // A
        }
    }

    DrawTimestamp(buf, FOURCC_RGB32, stride);
}

void TestPattern::DrawTimestamp(uint8_t* buf, uint32_t fourcc, int stride) {
    // 将 pts_us 格式化为 "HH:MM:SS.mmm"
    int64_t total_ms = pts_us_ / 1000;
    int ms  = (int)(total_ms % 1000);
    int sec = (int)((total_ms / 1000) % 60);
    int min = (int)((total_ms / 60000) % 60);
    int hr  = (int)((total_ms / 3600000) % 24);

    // 字符序列: H H : M M : S S . m m m
    int digits[12];
    digits[0]  = hr / 10;
    digits[1]  = hr % 10;
    digits[2]  = 10; // colon
    digits[3]  = min / 10;
    digits[4]  = min % 10;
    digits[5]  = 10; // colon
    digits[6]  = sec / 10;
    digits[7]  = sec % 10;
    digits[8]  = 10; // dot (reuse colon glyph, close enough)
    digits[9]  = ms / 100;
    digits[10] = (ms / 10) % 10;
    digits[11] = ms % 10;

    // 绘制位置：底部居中
    const int digit_w = 8;
    const int digit_h = 12;
    const int total_w = 12 * (digit_w + 2); // 12 chars with 2px gap
    int start_x = (cfg_.width - total_w) / 2;
    int start_y = cfg_.height - digit_h - 4; // 4px from bottom

    for (int i = 0; i < 12; i++) {
        DrawDigit(buf, fourcc, stride,
                  start_x + i * (digit_w + 2), start_y,
                  digits[i]);
    }
}

void TestPattern::DrawDigit(uint8_t* buf, uint32_t fourcc, int stride,
                            int x, int y, int digit) {
    if (digit < 0 || digit > 10) return;

    for (int row = 0; row < 12; row++) {
        if (y + row >= cfg_.height) break;
        uint8_t bits = kDigitBitmap[digit][row];
        for (int col = 0; col < 8; col++) {
            if (x + col >= cfg_.width) break;
            if (!(bits & (0x80 >> col))) continue; // skip dark pixels

            switch (fourcc) {
                case FOURCC_NV12: {
                    // 直接在 Y 面上画白点
                    buf[(y + row) * stride + (x + col)] = 240; // bright Y
                    break;
                }
                case FOURCC_YUY2: {
                    int off = (y + row) * stride + (x + col) * 2;
                    buf[off + 0] = 240; // Y
                    buf[off + 1] = 128; // U (neutral)
                    // 下一像素的 V 也设中性
                    break;
                }
                case FOURCC_RGB32:
                default: {
                    int off = (y + row) * stride + (x + col) * 4;
                    buf[off + 0] = 0xFF; // B
                    buf[off + 1] = 0xFF; // G
                    buf[off + 2] = 0xFF; // R
                    buf[off + 3] = 0xFF; // A
                    break;
                }
            }
        }
    }
}

} // namespace wbscam
