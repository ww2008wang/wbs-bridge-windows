// wbscam_stream.cpp — WBS DirectShow 输出引脚实现
//
// 帧生成核心：
// - 阶段一（测试图）：TestPattern 生成彩条+时间戳
// - 阶段二（正式版）：ShmReader 读共享内存，无数据时离线帧
//
// 格式协商：NV12 首选，YUY2/RGB32 备选；
// 消费者请求与源不一致时，滤镜内转换。

#include "wbscam_stream.h"

#ifdef _WIN32
#include <initguid.h>
#include <streams.h>
#include <ks.h>
#include <ksmedia.h>

// ── 静态辅助 ──

namespace wbscam {

// CONTRACTS C4: IAMStreamConfig 能力档
const std::vector<FormatDesc>& CWbsCamStream::GetSupportedFormats() {
    static const std::vector<FormatDesc> formats = {
        // NV12 首选
        {FOURCC_NV12, 1920, 1080, 30},
        {FOURCC_NV12, 1920, 1080, 15},
        {FOURCC_NV12, 1280,  720, 30},
        {FOURCC_NV12,  640,  480, 30},
        // YUY2 备选
        {FOURCC_YUY2, 1920, 1080, 30},
        {FOURCC_YUY2, 1280,  720, 30},
        {FOURCC_YUY2,  640,  480, 30},
        // RGB32 备选
        {FOURCC_RGB32, 1920, 1080, 30},
        {FOURCC_RGB32, 1280,  720, 30},
        {FOURCC_RGB32,  640,  480, 30},
    };
    return formats;
}

size_t CWbsCamStream::CalcFrameSize(uint32_t fourcc, uint32_t w, uint32_t h) {
    switch (fourcc) {
        case FOURCC_NV12:
            return (size_t)w * h + (size_t)w * (h / 2); // Y + UV
        case FOURCC_YUY2:
            return (size_t)w * 2 * h;
        case FOURCC_RGB32:
        default:
            return (size_t)w * 4 * h;
    }
}

// ── 构造/析构 ──

CWbsCamStream::CWbsCamStream(HRESULT* pHr, CWbsCamFilter* pFilter,
                               const DeviceConfig& config)
    : CSourceStream(L"WBS Cam Output", pHr, pFilter, L"Output")
    , filter_(pFilter)
    , config_(config)
    , cur_fourcc_(FOURCC_NV12)
    , cur_width_(640)
    , cur_height_(480)
    , cur_fps_(30)
    , test_pattern_({640, 480, 30})
    , shm_reader_(config.shm_name, config.evt_name)
{
    if (FAILED(*pHr)) return;

    // 分配快照缓冲区
    size_t max_size = CalcFrameSize(FOURCC_NV12, 1920, 1080);
    snapshot_buf_.resize(max_size);
    offline_frame_.resize(max_size);
}

CWbsCamStream::~CWbsCamStream() = default;

// ── IUnknown ──

STDMETHODIMP CWbsCamStream::NonDelegatingQueryInterface(REFIID riid,
                                                         void** ppv) {
    if (riid == IID_IAMStreamConfig) {
        return GetInterface(static_cast<IAMStreamConfig*>(this), ppv);
    }
    return CSourceStream::NonDelegatingQueryInterface(riid, ppv);
}

STDMETHODIMP_(ULONG) CWbsCamStream::NonDelegatingAddRef() {
    return CSourceStream::NonDelegatingAddRef();
}

STDMETHODIMP_(ULONG) CWbsCamStream::NonDelegatingRelease() {
    return CSourceStream::NonDelegatingRelease();
}

// ── CSourceStream overrides ──

HRESULT CWbsCamStream::GetMediaType(int iPosition, CMediaType* pMediaType) {
    const auto& formats = GetSupportedFormats();
    if (iPosition < 0) return E_INVALIDARG;
    if (iPosition >= (int)formats.size()) return VFW_S_NO_MORE_ITEMS;

    const auto& fmt = formats[iPosition];

    pMediaType->InitMediaType();
    pMediaType->SetType(&MEDIATYPE_Video);
    pMediaType->SetSubtype(
        fmt.fourcc == FOURCC_NV12 ? &MEDIASUBTYPE_NV12 :
        fmt.fourcc == FOURCC_YUY2 ? &MEDIASUBTYPE_YUY2 :
                                    &MEDIASUBTYPE_RGB32);
    pMediaType->SetFormatType(&FORMAT_VideoInfo);
    pMediaType->SetTemporalCompression(FALSE);
    pMediaType->SetSampleSize((LONG)CalcFrameSize(fmt.fourcc, fmt.width, fmt.height));

    VIDEOINFOHEADER vih = {};
    FillVideoInfo(&vih, fmt.fourcc, fmt.width, fmt.height, fmt.fps);
    pMediaType->AllocFormatBuffer(sizeof(VIDEOINFOHEADER));
    std::memcpy(pMediaType->Format(), &vih, sizeof(VIDEOINFOHEADER));

    return S_OK;
}

HRESULT CWbsCamStream::CheckMediaType(const CMediaType* pMediaType) {
    if (!pMediaType) return E_POINTER;
    if (*pMediaType->Type() != MEDIATYPE_Video) return VFW_E_TYPE_NOT_SET;

    // 检查 subtype
    const GUID* sub = pMediaType->Subtype();
    uint32_t fourcc = 0;
    if (*sub == MEDIASUBTYPE_NV12) fourcc = FOURCC_NV12;
    else if (*sub == MEDIASUBTYPE_YUY2) fourcc = FOURCC_YUY2;
    else if (*sub == MEDIASUBTYPE_RGB32) fourcc = FOURCC_RGB32;
    else return VFW_E_SUBTYPE_NOT_SET;

    // 检查尺寸是否在支持范围内
    VIDEOINFOHEADER* pvi = (VIDEOINFOHEADER*)pMediaType->Format();
    if (!pvi) return VFW_E_INVALIDMEDIATYPE;

    uint32_t w = pvi->bmiHeader.biWidth;
    uint32_t h = abs(pvi->bmiHeader.biHeight);

    // 接受常见分辨率
    if ((w == 1920 && h == 1080) ||
        (w == 1280 && h == 720) ||
        (w == 640 && h == 480) ||
        (w == 320 && h == 240)) {
        return S_OK;
    }

    return VFW_E_INVALIDMEDIATYPE;
}

HRESULT CWbsCamStream::SetMediaType(const CMediaType* pMediaType) {
    VIDEOINFOHEADER* pvi = (VIDEOINFOHEADER*)pMediaType->Format();
    if (!pvi) return E_FAIL;

    const GUID* sub = pMediaType->Subtype();
    if (*sub == MEDIASUBTYPE_NV12) cur_fourcc_ = FOURCC_NV12;
    else if (*sub == MEDIASUBTYPE_YUY2) cur_fourcc_ = FOURCC_YUY2;
    else cur_fourcc_ = FOURCC_RGB32;

    cur_width_ = pvi->bmiHeader.biWidth;
    cur_height_ = abs(pvi->bmiHeader.biHeight);

    // 计算帧率
    if (pvi->AvgTimePerFrame > 0) {
        cur_fps_ = (uint32_t)(10000000LL / pvi->AvgTimePerFrame);
        if (cur_fps_ > 60) cur_fps_ = 30;
        if (cur_fps_ < 1) cur_fps_ = 30;
    }

    test_pattern_.Reconfigure({(int)cur_width_, (int)cur_height_, (int)cur_fps_});

    // 重新分配缓冲
    size_t needed = CalcFrameSize(cur_fourcc_, cur_width_, cur_height_);
    std::lock_guard<std::mutex> lock(buf_mutex_);
    snapshot_buf_.resize(needed);
    offline_frame_.resize(needed);

    return CSourceStream::SetMediaType(pMediaType);
}

HRESULT CWbsCamStream::DecideBufferSize(IMemAllocator* pAlloc,
                                         ALLOCATOR_PROPERTIES* pRequest) {
    size_t frame_size = CalcFrameSize(cur_fourcc_, cur_width_, cur_height_);

    ALLOCATOR_PROPERTIES actual;
    if (pRequest->cBuffers < 2) pRequest->cBuffers = 2;
    if ((ULONG)pRequest->cbBuffer < frame_size) {
        pRequest->cbBuffer = (LONG)frame_size;
    }

    HRESULT hr = pAlloc->SetProperties(pRequest, &actual);
    if (FAILED(hr)) return hr;

    if ((ULONG)actual.cbBuffer < frame_size) return E_FAIL;

    return S_OK;
}

HRESULT CWbsCamStream::FillBuffer(IMediaSample* pSample) {
    if (!pSample) return E_POINTER;

    BYTE* pBuffer = nullptr;
    HRESULT hr = pSample->GetPointer(&pBuffer);
    if (FAILED(hr) || !pBuffer) return S_FALSE;

    long bufSize = pSample->GetSize();

    // 尝试从共享内存读帧
    FrameSnapshot snap = {};
    bool got_frame = false;

    {
        std::lock_guard<std::mutex> lock(buf_mutex_);
        got_frame = shm_reader_.ReadFrame(
            snapshot_buf_.data(), snapshot_buf_.size(), snap, 500);
    }

    if (got_frame && snap.connected && snap.valid) {
        // ── 在线帧：从共享内存转换到输出格式 ──

        // 如果格式/尺寸匹配，直接拷贝
        if (snap.fourcc == cur_fourcc_ &&
            snap.width == cur_width_ &&
            snap.height == cur_height_) {
            size_t copy_size = std::min((size_t)bufSize,
                CalcFrameSize(snap.fourcc, snap.width, snap.height));
            std::memcpy(pBuffer, snapshot_buf_.data(), copy_size);
        } else {
            // 需要格式转换
            FrameInfo src_info = {
                snap.width, snap.height,
                snap.stride_y, snap.stride_uv,
                snap.fourcc
            };
            FrameInfo dst_info = {
                cur_width_, cur_height_,
                cur_width_, // stride
                cur_width_,
                cur_fourcc_
            };
            FormatConverter::Convert(
                snapshot_buf_.data(), src_info,
                pBuffer, dst_info,
                cur_width_ * (cur_fourcc_ == FOURCC_RGB32 ? 4 :
                              cur_fourcc_ == FOURCC_YUY2 ? 2 : 1));
        }

        // 设置时间戳
        REFERENCE_TIME start = snap.pts_us * 10; // us → 100ns units
        REFERENCE_TIME end = start + (10000000LL / cur_fps_);
        pSample->SetTime(&start, &end);
        pSample->SetSyncPoint(TRUE);

    } else {
        // ── 离线帧 ──
        GenerateOfflineFrame(pBuffer, cur_fourcc_, cur_width_, cur_height_);

        // 本地时钟时间戳
        static LARGE_INTEGER freq = {};
        static LARGE_INTEGER start_time = {};
        if (freq.QuadPart == 0) {
            QueryPerformanceFrequency(&freq);
            QueryPerformanceCounter(&start_time);
        }
        LARGE_INTEGER now;
        QueryPerformanceCounter(&now);
        REFERENCE_TIME start = ((now.QuadPart - start_time.QuadPart) * 10000000LL)
                               / freq.QuadPart;
        REFERENCE_TIME end = start + (10000000LL / cur_fps_);
        pSample->SetTime(&start, &end);
        pSample->SetSyncPoint(TRUE);
    }

    pSample->SetActualDataLength(bufSize);
    return S_OK;
}

HRESULT CWbsCamStream::OnThreadCreate() {
    // 线程启动时尝试打开共享内存
    shm_reader_.Open();
    return S_OK;
}

HRESULT CWbsCamStream::OnThreadStartPlay() {
    return S_OK;
}

// ── IAMStreamConfig ──

STDMETHODIMP CWbsCamStream::SetFormat(AM_MEDIA_TYPE* pmt) {
    if (!pmt) return E_POINTER;

    HRESULT hr = CheckMediaType((CMediaType*)pmt);
    if (FAILED(hr)) return hr;

    hr = SetMediaType((CMediaType*)pmt);
    if (FAILED(hr)) return hr;

    // 如果滤镜已连接，需要重新连接下游
    CSourceStream::SetMediaType((CMediaType*)pmt);

    return S_OK;
}

STDMETHODIMP CWbsCamStream::GetFormat(AM_MEDIA_TYPE** ppmt) {
    if (!ppmt) return E_POINTER;

    // 复查修复 2026-12-19：旧版把栈上 CMediaType 浅拷贝给调用方，
    // mt 析构会释放 pbFormat → *ppmt 悬垂。改用 CreateMediaType 深拷贝。
    CMediaType mt;
    HRESULT hr = GetMediaType(0, &mt);   // 返回第一个（NV12 1080p30）
    if (FAILED(hr)) return hr;

    *ppmt = mt.CreateMediaType();
    return *ppmt ? S_OK : E_OUTOFMEMORY;
}

STDMETHODIMP CWbsCamStream::GetNumberOfCapabilities(int* piCount,
                                                      int* piSize) {
    if (!piCount || !piSize) return E_POINTER;
    *piCount = (int)GetSupportedFormats().size();
    *piSize = sizeof(VIDEO_STREAM_CONFIG_CAPS);
    return S_OK;
}

STDMETHODIMP CWbsCamStream::GetStreamCaps(int iIndex,
                                           AM_MEDIA_TYPE** ppmt,
                                           BYTE* pSCC) {
    const auto& formats = GetSupportedFormats();
    if (iIndex < 0 || iIndex >= (int)formats.size()) return S_FALSE;
    if (!ppmt) return E_POINTER;

    const auto& fmt = formats[iIndex];

    CMediaType mt;
    mt.InitMediaType();
    mt.SetType(&MEDIATYPE_Video);
    mt.SetSubtype(
        fmt.fourcc == FOURCC_NV12 ? &MEDIASUBTYPE_NV12 :
        fmt.fourcc == FOURCC_YUY2 ? &MEDIASUBTYPE_YUY2 :
                                    &MEDIASUBTYPE_RGB32);
    mt.SetFormatType(&FORMAT_VideoInfo);
    mt.SetTemporalCompression(FALSE);
    mt.SetSampleSize((LONG)CalcFrameSize(fmt.fourcc, fmt.width, fmt.height));

    VIDEOINFOHEADER vih = {};
    FillVideoInfo(&vih, fmt.fourcc, fmt.width, fmt.height, fmt.fps);
    mt.AllocFormatBuffer(sizeof(VIDEOINFOHEADER));
    std::memcpy(mt.Format(), &vih, sizeof(VIDEOINFOHEADER));

    *ppmt = mt.CreateMediaType();
    if (!*ppmt) return E_OUTOFMEMORY;

    // 填充 VIDEO_STREAM_CONFIG_CAPS
    if (pSCC) {
        auto* caps = (VIDEO_STREAM_CONFIG_CAPS*)pSCC;
        std::memset(caps, 0, sizeof(*caps));
        caps->guid = FORMAT_VideoInfo;
        caps->VideoStandard = 0;
        caps->InputSize.cx = fmt.width;
        caps->InputSize.cy = fmt.height;
        caps->MinCroppingSize.cx = fmt.width;
        caps->MinCroppingSize.cy = fmt.height;
        caps->MaxCroppingSize.cx = fmt.width;
        caps->MaxCroppingSize.cy = fmt.height;
        caps->CropGranularityX = 1;
        caps->CropGranularityY = 1;
        caps->CropAlignX = 1;
        caps->CropAlignY = 1;
        caps->MinOutputSize.cx = fmt.width;
        caps->MinOutputSize.cy = fmt.height;
        caps->MaxOutputSize.cx = fmt.width;
        caps->MaxOutputSize.cy = fmt.height;
        caps->OutputGranularityX = 1;
        caps->OutputGranularityY = 1;
        caps->MinFrameInterval = 10000000LL / fmt.fps;
        caps->MaxFrameInterval = 10000000LL / 1; // 1fps
        caps->MinBitsPerSecond = fmt.width * fmt.height * 8 * 1;
        caps->MaxBitsPerSecond = fmt.width * fmt.height * 24 * fmt.fps;
    }

    return S_OK;
}

// ── 离线帧生成 ──

void CWbsCamStream::GenerateOfflineFrame(uint8_t* buf, uint32_t fourcc,
                                          uint32_t width, uint32_t height) {
    // 简单黑色帧 + 文字「WBS Bridge · 手机未连接」
    // 这里用简易实现：黑色背景 + 白色文字区域
    size_t frame_size = CalcFrameSize(fourcc, width, height);
    std::memset(buf, 0, frame_size);

    switch (fourcc) {
        case FOURCC_NV12: {
            // Y 面 = 16 (黑色), UV 面 = 128 (中性)
            uint8_t* y_plane = buf;
            uint8_t* uv_plane = buf + (size_t)width * height;
            std::memset(y_plane, 16, (size_t)width * height);
            std::memset(uv_plane, 128, (size_t)width * (height / 2));
            break;
        }
        case FOURCC_YUY2: {
            // Y=16, U=128, V=128
            for (size_t i = 0; i < frame_size; i += 4) {
                buf[i + 0] = 16;   // Y
                buf[i + 1] = 128;  // U
                buf[i + 2] = 16;   // Y
                buf[i + 3] = 128;  // V
            }
            break;
        }
        case FOURCC_RGB32:
        default: {
            // BGRA: B=0, G=0, R=0, A=255
            for (size_t i = 0; i < frame_size; i += 4) {
                buf[i + 0] = 0;    // B
                buf[i + 1] = 0;    // G
                buf[i + 2] = 0;    // R
                buf[i + 3] = 0xFF; // A
            }
            break;
        }
    }

    // TODO(win): 用 GDI 绘制「WBS Bridge · 手机未连接」文字
    // 需要创建内存 DC 绘制到位图上再拷贝到帧缓冲
    // 当前输出纯黑色作为离线帧，M0b 验证时再完善文字渲染
}

// ── VIDEOINFOHEADER 填充 ──

void CWbsCamStream::FillVideoInfo(VIDEOINFOHEADER* pvi, uint32_t fourcc,
                                   uint32_t w, uint32_t h, uint32_t fps) {
    std::memset(pvi, 0, sizeof(VIDEOINFOHEADER));

    pvi->AvgTimePerFrame = 10000000LL / fps; // 100ns units

    auto& bmi = pvi->bmiHeader;
    bmi.biSize = sizeof(BITMAPINFOHEADER);
    bmi.biWidth = w;
    bmi.biHeight = h;
    bmi.biPlanes = 1;
    bmi.biCompression = fourcc; // BI_RGB=0, others are FOURCC
    bmi.biSizeImage = (DWORD)CalcFrameSize(fourcc, w, h);

    if (fourcc == FOURCC_RGB32) {
        bmi.biBitCount = 32;
        bmi.biHeight = -(LONG)h; // top-down
    } else if (fourcc == FOURCC_YUY2) {
        bmi.biBitCount = 16;
    } else { // NV12
        bmi.biBitCount = 12;
    }
}

} // namespace wbscam

#else
// ── 非 Windows 语法桩 ──
namespace wbscam {

const std::vector<FormatDesc>& CWbsCamStream::GetSupportedFormats() {
    static const std::vector<FormatDesc> formats = {
        {FOURCC_NV12, 1920, 1080, 30},
        {FOURCC_NV12, 1280, 720, 30},
        {FOURCC_NV12, 640, 480, 30},
    };
    return formats;
}

size_t CWbsCamStream::CalcFrameSize(uint32_t fourcc, uint32_t w, uint32_t h) {
    switch (fourcc) {
        case FOURCC_NV12: return (size_t)w * h + (size_t)w * (h / 2);
        case FOURCC_YUY2: return (size_t)w * 2 * h;
        default: return (size_t)w * 4 * h;
    }
}

void CWbsCamStream::GenerateOfflineFrame(uint8_t*, uint32_t, uint32_t, uint32_t) {}

} // namespace wbscam
#endif
