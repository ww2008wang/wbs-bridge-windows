// test_pattern.h — 测试图生成器（阶段一用）
//
// 输出 SMPTE 风格彩条 + 底部滚动毫秒时间戳。
// 支持 NV12、YUY2、RGB32 三种输出格式。
// 不依赖共享内存，自走本地时钟。

#pragma once

#include <cstdint>
#include <cstring>

namespace wbscam {

// SMPTE 彩条颜色（8 条，RGB 值）
// 白、黄、青、绿、紫、红、蓝、黑
static constexpr int kBarCount = 8;

struct TestPatternConfig {
    int width  = 640;
    int height = 480;
    int fps    = 30;
};

class TestPattern {
public:
    explicit TestPattern(const TestPatternConfig& cfg);

    // 生成一帧到 out_buf（调用方保证足够大小）
    // fourcc: 'NV12' / 'YUY2' / 'RGB ' (BI_RGB 32bit)
    // pts_us: 当前时间戳（微秒），自动递增
    void GenerateFrame(uint8_t* out_buf, uint32_t fourcc);

    // 获取当前帧的 pts（微秒）
    int64_t CurrentPtsUs() const { return pts_us_; }

    // 获取帧序号
    uint64_t FrameSeq() const { return frame_seq_; }

    // 更新配置（分辨率变更时调用）
    void Reconfigure(const TestPatternConfig& cfg);

private:
    TestPatternConfig cfg_;
    int64_t  start_us_;     // 起始时钟
    int64_t  pts_us_;       // 当前帧 pts
    uint64_t frame_seq_;    // 帧序号

    // 内部生成方法
    void GenerateNV12(uint8_t* buf);
    void GenerateYUY2(uint8_t* buf);
    void GenerateRGB32(uint8_t* buf);

    // 绘制滚动时间戳文字（简易位图字体）
    void DrawTimestamp(uint8_t* buf, uint32_t fourcc, int stride);

    // 简易数字绘制（0-9，每个数字 8x12 像素块）
    void DrawDigit(uint8_t* buf, uint32_t fourcc, int stride,
                   int x, int y, int digit);

    // 时间戳辅助
    static int64_t NowUs();
};

} // namespace wbscam
