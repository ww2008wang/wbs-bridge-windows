/**
 * @file audio_router.h
 * @brief WASAPI 音频双通路路由（CONTRACTS C6）
 *
 * 麦克风通路（上行）：收 C2 AUDIO_MIC（Opus）→ 解码 → WASAPI 渲染到 mic_endpoint
 * 扬声器通路（下行）：WASAPI 环回采集 spk_endpoint → Opus 编码 → 送 C2 AUDIO_SPK
 *
 * 全链路 48kHz，端点名走 config 不硬编码。
 * 调用方负责喂入 Opus 包与取走编码后的 Opus 包。
 */

#ifndef WBSCORE_AUDIO_ROUTER_H
#define WBSCORE_AUDIO_ROUTER_H

#include <cstdint>
#include <cstddef>
#include <string>
#include <vector>
#include <functional>
#include <mutex>

namespace wbsbd {
namespace audio {

/** 音频格式描述 */
struct AudioSpec {
    uint32_t sample_rate    = 48000;
    uint32_t channels       = 1;   // Mic=1, Spk=2
    uint32_t frame_duration_ms = 10; // Opus 帧长：mic 10ms, spk 20ms
};

/** 音频管线状态 */
enum class AudioState {
    Stopped = 0,
    Running,
    Error,
};

/**
 * @brief 麦克风渲染端（Host → 虚拟声卡 Input）
 *
 * 收到 Opus 包后解码为 PCM，通过 WASAPI 共享模式渲染到指定端点。
 */
class MicRenderer {
public:
    MicRenderer();
    ~MicRenderer();

    MicRenderer(const MicRenderer&) = delete;
    MicRenderer& operator=(const MicRenderer&) = delete;

    /**
     * @brief 打开 WASAPI 渲染流
     * @param endpoint_friendly 端点友好名，如 "VoiceMeeter Input"
     */
    bool Open(const std::string& endpoint_friendly, const AudioSpec& spec,
              std::string& err);

    void Close();
    bool IsOpen() const;

    /** 喂入一包 Opus 数据（10ms 帧） */
    bool FeedOpus(const uint8_t* data, size_t size, std::string& err);

    /** 冲刷内部缓冲 */
    bool Flush(std::string& err);

    AudioState state() const { return state_; }

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
    AudioState state_ = AudioState::Stopped;
    AudioSpec  spec_;
    std::mutex mutex_;
};

/**
 * @brief 扬声器采集端（虚拟声卡 → Host）
 *
 * 用 WASAPI 环回模式采集 spk_endpoint 播放的音频，
 * 编码为 Opus 后通过回调送出。
 *
 * 回调签名：void(const uint8_t* opus_data, size_t size, int64_t pts_us)
 */
class SpkCapturer {
public:
    SpkCapturer();
    ~SpkCapturer();

    SpkCapturer(const SpkCapturer&) = delete;
    SpkCapturer& operator=(const SpkCapturer&) = delete;

    /**
     * @brief 打开 WASAPI 环回采集
     * @param endpoint_friendly 端点友好名，如 "VoiceMeeter Aux Input"
     * @param on_opus  收到编码后的 Opus 包时回调
     */
    bool Open(const std::string& endpoint_friendly, const AudioSpec& spec,
              std::string& err);

    void Close();
    bool IsOpen() const;

    AudioState state() const { return state_; }

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
    AudioState state_ = AudioState::Stopped;
    AudioSpec  spec_;
    std::mutex mutex_;
};

/**
 * @brief Opus 编解码粘合层
 *
 * 不引入 libopus 公共头到核心库 API 中，所有 Opus 操作在此内部完成。
 * 编码器：PCM int16 → Opus；解码器：Opus → PCM int16。
 *
 * TODO(win): 链接 vcpkg 提供的 opus.lib（BSD 许可）。
 */
class OpusCodec {
public:
    explicit OpusCodec(uint32_t sample_rate, uint32_t channels);
    ~OpusCodec();

    OpusCodec(const OpusCodec&) = delete;
    OpusCodec& operator=(const OpusCodec&) = delete;

    /** 初始化编码器 @param bitrate_bps 如 24000 (mic) / 64000 (spk) */
    bool InitEncoder(int bitrate_bps, std::string& err);
    /** 初始化解码器 */
    bool InitDecoder(std::string& err);

    /** PCM → Opus；返回编码后的数据大小；0 或负为错误 */
    int Encode(const int16_t* pcm, int frame_size_samples,
               uint8_t* out, int out_cap);

    /** Opus → PCM；返回解码后的采样数；负为错误 */
    int Decode(const uint8_t* opus_data, int size,
               int16_t* pcm_out, int max_samples);

    /** 重置状态（断流后恢复） */
    void Reset();

    uint32_t sample_rate() const { return sample_rate_; }
    uint32_t channels()    const { return channels_; }

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
    uint32_t sample_rate_;
    uint32_t channels_;
    mutable std::mutex mutex_;
};

} // namespace audio
} // namespace wbsbd

#endif // WBSCORE_AUDIO_ROUTER_H