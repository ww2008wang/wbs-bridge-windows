#include "audio_router.h"

namespace wbsbd {
namespace audio {

/* ============= OpusCodec ============= */

struct OpusCodec::Impl {
    // OpusEncoder* enc / OpusDecoder* dec 在 Windows 编译时持有
    void* enc = nullptr;
    void* dec = nullptr;
    bool  enc_init = false;
    bool  dec_init = false;
};

OpusCodec::OpusCodec(uint32_t sample_rate, uint32_t channels)
    : impl_(std::make_unique<Impl>()),
      sample_rate_(sample_rate),
      channels_(channels) {}

OpusCodec::~OpusCodec() {
    // TODO(win): opus_encoder_destroy(impl_->enc); opus_decoder_destroy(impl_->dec);
}

bool OpusCodec::InitEncoder(int bitrate_bps, std::string& err) {
    std::lock_guard<std::mutex> lock(mutex_);
    // TODO(win): enc = opus_encoder_create(sample_rate_, channels_,
    //              OPUS_APPLICATION_VOIP); opus_encoder_ctl(enc, OPUS_SET_BITRATE(bitrate_bps));
    impl_->enc_init = true;
    (void)bitrate_bps;
    err.clear();
    return true;
}

bool OpusCodec::InitDecoder(std::string& err) {
    std::lock_guard<std::mutex> lock(mutex_);
    // TODO(win): dec = opus_decoder_create(sample_rate_, channels_);
    impl_->dec_init = true;
    err.clear();
    return true;
}

int OpusCodec::Encode(const int16_t* pcm, int frame_size_samples,
                      uint8_t* out, int out_cap) {
    // TODO(win): return opus_encode(enc, pcm, frame_size_samples, out, out_cap);
    (void)pcm; (void)frame_size_samples; (void)out; (void)out_cap;
    return 0;
}

int OpusCodec::Decode(const uint8_t* opus_data, int size,
                      int16_t* pcm_out, int max_samples) {
    // TODO(win): return opus_decode(dec, opus_data, size, pcm_out, max_samples, 0);
    (void)opus_data; (void)size; (void)pcm_out; (void)max_samples;
    return 0;
}

void OpusCodec::Reset() {
    // TODO(win): opus_encoder_ctl(enc, OPUS_RESET_STATE);
    //             opus_decoder_ctl(dec, OPUS_RESET_STATE);
}

/* ============= MicRenderer ============= */

struct MicRenderer::Impl {
    bool open = false;
    // TODO(win): IAudioClient*, IAudioRenderClient*, OpusCodec decoder
};

MicRenderer::MicRenderer() : impl_(std::make_unique<Impl>()) {}
MicRenderer::~MicRenderer() { Close(); }

bool MicRenderer::Open(const std::string& endpoint_friendly,
                       const AudioSpec& spec, std::string& err) {
    (void)endpoint_friendly;
    std::lock_guard<std::mutex> lock(mutex_);
    spec_ = spec;
    // TODO(win):
    //   1. IMMDeviceEnumerator::GetDefaultAudioEndpoint(eRender, eConsole, &dev)
    //      or find by friendly name
    //   2. dev->Activate(IID_IAudioClient, CLSCTX_ALL, &client)
    //   3. client->Initialize(AUDCLNT_SHAREMODE_SHARED, 0, hnsBufferDuration, 0,
    //                         &wfExt, nullptr)
    //   4. client->GetService(IID_IAudioRenderClient, &render)
    //   5. OpusCodec decoder(48000, 1); decoder.InitDecoder()
    impl_->open = true;
    state_ = AudioState::Running;
    err.clear();
    return true;
}

void MicRenderer::Close() {
    std::lock_guard<std::mutex> lock(mutex_);
    impl_->open = false;
    state_ = AudioState::Stopped;
    // TODO(win): IAudioRenderClient release, IAudioClient release
}

bool MicRenderer::IsOpen() const { return impl_->open; }

bool MicRenderer::FeedOpus(const uint8_t* data, size_t size, std::string& err) {
    if (!impl_->open) { err = "not open"; return false; }
    (void)data; (void)size;
    // TODO(win): decode Opus → PCM → IAudioRenderClient::GetBuffer/ReleaseBuffer
    err.clear();
    return true;
}

bool MicRenderer::Flush(std::string& err) {
    (void)err;
    return true;
}

/* ============= SpkCapturer ============= */

struct SpkCapturer::Impl {
    bool open = false;
    // TODO(win): IAudioClient*, IAudioCaptureClient*, OpusCodec encoder,
    //             std::thread capture_thread, std::function on_opus
};

SpkCapturer::SpkCapturer() : impl_(std::make_unique<Impl>()) {}
SpkCapturer::~SpkCapturer() { Close(); }

bool SpkCapturer::Open(const std::string& endpoint_friendly,
                       const AudioSpec& spec, std::string& err) {
    (void)endpoint_friendly;
    std::lock_guard<std::mutex> lock(mutex_);
    spec_ = spec;
    // TODO(win):
    //   1. 找到 spk endpoint（AUX Input）
    //   2. IMMDevice::Activate(IID_IAudioClient, ...)
    //   3. client->Initialize(AUDCLNT_SHAREMODE_SHARED,
    //        AUDCLNT_STREAMFLAGS_LOOPBACK, hnsDuration, 0, &wfExt, nullptr)
    //   4. client->GetService(IID_IAudioCaptureClient, &capture)
    //   5. 启动采集线程：GetBuffer → Opus 编码 → 回调
    impl_->open = true;
    state_ = AudioState::Running;
    err.clear();
    return true;
}

void SpkCapturer::Close() {
    std::lock_guard<std::mutex> lock(mutex_);
    impl_->open = false;
    state_ = AudioState::Stopped;
    // TODO(win): 停采集线程
}

bool SpkCapturer::IsOpen() const { return impl_->open; }

} // namespace audio
} // namespace wbsbd