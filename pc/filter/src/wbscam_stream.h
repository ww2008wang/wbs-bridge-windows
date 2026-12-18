// wbscam_stream.h — WBS DirectShow 输出引脚（CSourceStream）
//
// 负责帧生成：阶段一用 TestPattern，阶段二用 ShmReader。
// 实现 IAMStreamConfig 供消费者协商格式。
// 参考 OBS win-dshow / SDK PushSource。

#pragma once

#include "test_pattern.h"
#include "shm_reader.h"
#include "format_conv.h"
#include "wbscam_filter.h"

#include <cstdint>
#include <vector>
#include <mutex>

#ifdef _WIN32
#include <windows.h>
#include <dshow.h>
#include <strmif.h>
class CSourceStream;
#endif

namespace wbscam {

// 支持的格式描述
struct FormatDesc {
    uint32_t fourcc;
    uint32_t width;
    uint32_t height;
    uint32_t fps;
};

class CWbsCamStream
#ifdef _WIN32
    : public CSourceStream
    , public IAMStreamConfig
#endif
{
public:
#ifdef _WIN32
    CWbsCamStream(HRESULT* pHr, CWbsCamFilter* pFilter,
                  const DeviceConfig& config);
    ~CWbsCamStream();

    // ── IUnknown ──
    DECLARE_IUNKNOWN;
    STDMETHODIMP NonDelegatingQueryInterface(REFIID riid, void** ppv) override;
    STDMETHODIMP_(ULONG) NonDelegatingAddRef() override;
    STDMETHODIMP_(ULONG) NonDelegatingRelease() override;

    // ── CSourceStream overrides ──
    HRESULT DecideBufferSize(IMemAllocator* pAlloc,
                             ALLOCATOR_PROPERTIES* pRequest) override;
    HRESULT FillBuffer(IMediaSample* pSample) override;
    HRESULT GetMediaType(int iPosition, CMediaType* pMediaType) override;
    HRESULT CheckMediaType(const CMediaType* pMediaType) override;
    HRESULT SetMediaType(const CMediaType* pMediaType) override;
    HRESULT OnThreadStartPlay() override;
    HRESULT OnThreadCreate() override;

    // ── IAMStreamConfig ──
    STDMETHODIMP SetFormat(AM_MEDIA_TYPE* pmt) override;
    STDMETHODIMP GetFormat(AM_MEDIA_TYPE** ppmt) override;
    STDMETHODIMP GetNumberOfCapabilities(int* piCount, int* piSize) override;
    STDMETHODIMP GetStreamCaps(int iIndex, AM_MEDIA_TYPE** ppmt,
                               BYTE* pSCC) override;
#endif

    // 获取父滤镜
    CWbsCamFilter* GetFilter() { return filter_; }

private:
    CWbsCamFilter* filter_;
    DeviceConfig   config_;

    // 当前输出格式
    uint32_t cur_fourcc_;
    uint32_t cur_width_;
    uint32_t cur_height_;
    uint32_t cur_fps_;

    // 帧生成器
    TestPattern    test_pattern_;
    ShmReader      shm_reader_;

    // 帧缓冲区（快照用）
    std::vector<uint8_t> snapshot_buf_;
    std::mutex           buf_mutex_;

    // 离线帧缓冲
    std::vector<uint8_t> offline_frame_;

    // 格式协商
    static const std::vector<FormatDesc>& GetSupportedFormats();

    // 填充离线帧（"WBS Bridge · 手机未连接"）
    void GenerateOfflineFrame(uint8_t* buf, uint32_t fourcc,
                              uint32_t width, uint32_t height);

    // 计算帧大小（字节）
    static size_t CalcFrameSize(uint32_t fourcc, uint32_t w, uint32_t h);

#ifdef _WIN32
    // 辅助：填充 VIDEOINFOHEADER
    void FillVideoInfo(VIDEOINFOHEADER* pvi, uint32_t fourcc,
                       uint32_t w, uint32_t h, uint32_t fps);
#endif
};

} // namespace wbscam
