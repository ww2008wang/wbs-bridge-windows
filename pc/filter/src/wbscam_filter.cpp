// wbscam_filter.cpp — WBS DirectShow 虚拟摄像头滤镜实现
//
// CSource 派生，管理一个输出引脚。
// 在 Windows 上编译时完整实现；非 Windows 只检查语法。

#include "wbscam_filter.h"
#include "wbscam_stream.h"
#include "guid_defs.h"

#ifdef _WIN32
#include <initguid.h>
#include <streams.h>  // strmbase: CSource, CSourceStream, etc.

namespace wbscam {

CWbsCamFilter::CWbsCamFilter(LPUNKNOWN pUnk, HRESULT* pHr,
                              const DeviceConfig& config)
    // 复查二轮 2026-12-19：CSource 首参是 TCHAR*（非 const），
    // 直接传 const wchar_t* 在 MSVC 报 C2664；strmbase 只读该名字，
    // const_cast 安全（SDK 样例同做法）。
    : CSource(const_cast<WCHAR*>(config.friendly_name), pUnk, *config.clsid, pHr)
    , config_(config)
    , mode_(FilterMode::TestPattern)
    , stream_(nullptr)
{
    // CSource 构造函数已创建 m_cPins = 0
    // 我们在此创建输出引脚
    stream_ = new CWbsCamStream(pHr, this, config);
    if (stream_ == nullptr) {
        *pHr = E_OUTOFMEMORY;
        return;
    }
    if (FAILED(*pHr)) {
        delete stream_;
        stream_ = nullptr;
        return;
    }
}

CWbsCamFilter::~CWbsCamFilter() {
    // CSource 析构函数会删除引脚
    // 但 stream_ 是 new 出来的 CSourceStream，
    // CSource 在 RemovePin 时 delete 它
    stream_ = nullptr;
}

CUnknown* WINAPI CWbsCamFilter::CreateInstance(LPUNKNOWN pUnk,
                                                HRESULT* pHr,
                                                const DeviceConfig& config) {
    auto* pFilter = new CWbsCamFilter(pUnk, pHr, config);
    if (pFilter == nullptr) {
        *pHr = E_OUTOFMEMORY;
        return nullptr;
    }
    if (FAILED(*pHr)) {
        delete pFilter;
        return nullptr;
    }
    return pFilter;
}

STDMETHODIMP CWbsCamFilter::NonDelegatingQueryInterface(REFIID riid,
                                                         void** ppv) {
    // 支持 IAMStreamConfig（通过引脚暴露）
    // 滤镜本身不需要额外接口
    return CSource::NonDelegatingQueryInterface(riid, ppv);
}

// 设备配置实例
const DeviceConfig kDeviceRear = {
    L"WBS \x6444\x50CF\x5934\x00B7\x540E\x7F6E",  // WBS 摄像头·后置
    WBS_SHM_NAME_REAR,
    WBS_EVT_NAME_REAR,
    &CLSID_WbsCamRear,
};

const DeviceConfig kDeviceFront = {
    L"WBS \x6444\x50CF\x5934\x00B7\x524D\x7F6E",  // WBS 摄像头·前置
    WBS_SHM_NAME_FRONT,
    WBS_EVT_NAME_FRONT,
    &CLSID_WbsCamFront,
};

const DeviceConfig kDeviceExt1 = {
    L"WBS \x6444\x50CF\x5934\x00B7\x8D85\x5E7F\x89D2",
    WBS_SHM_NAME_EXT1,
    WBS_EVT_NAME_EXT1,
    &CLSID_WbsCamExt1,
};

const DeviceConfig kDeviceExt2 = {
    L"WBS \x6444\x50CF\x5934\x00B7\x957F\x7126",
    WBS_SHM_NAME_EXT2,
    WBS_EVT_NAME_EXT2,
    &CLSID_WbsCamExt2,
};

} // namespace wbscam

#else
// ── 非 Windows 语法桩 ──
namespace wbscam {

const DeviceConfig kDeviceRear = {
    L"WBS Cam Rear", L"shm_rear", L"evt_rear", nullptr
};
const DeviceConfig kDeviceFront = {
    L"WBS Cam Front", L"shm_front", L"evt_front", nullptr
};
const DeviceConfig kDeviceExt1 = {
    L"WBS Cam Ext1", L"shm_ext1", L"evt_ext1", nullptr
};
const DeviceConfig kDeviceExt2 = {
    L"WBS Cam Ext2", L"shm_ext2", L"evt_ext2", nullptr
};

} // namespace wbscam
#endif
