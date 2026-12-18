// dllmain.cpp — wbscam DLL 入口 + COM 注册
//
// 一个 DLL 包含四个滤镜（后置/前置/扩展1/扩展2），
// 每个滤镜有独立的 CLSID 和工厂函数。
// 注册到 CLSID_VideoInputDeviceCategory（视频采集设备类）。
//
// 注册方式（2026-12-19 复查后重写）：
//   1. AMovieDllRegisterServer2 写 HKCR\CLSID\{...}\InprocServer32（strmbase 标准）
//   2. IFilterMapper2::RegisterFilter 注册到 CLSID_VideoInputDeviceCategory——
//      由系统组件生成合法的 FILTER_DATA blob。
//   ✗ 旧版手写注册表路径（缺花括号）+ 伪造 4 字节 FilterData 会导致
//     ICreateDevEnum 解析失败、设备永远枚举不到（M0b 门禁必挂），已废弃。
//
// 参考 OBS win-dshow / Windows SDK PushSource 的注册方式。

#include "wbscam_filter.h"
#include "guid_defs.h"
#include "test_pattern.h"

#ifdef _WIN32

#include <windows.h>
#include <dshow.h>
#include <strmif.h>
#include <streams.h>

// ── 工厂函数 ──
// 每个 CLSID 对应一个 CreateInstance 变体

static CUnknown* WINAPI CreateRearInstance(LPUNKNOWN pUnk, HRESULT* pHr) {
    return wbscam::CWbsCamFilter::CreateInstance(pUnk, pHr,
                                                  wbscam::kDeviceRear);
}

static CUnknown* WINAPI CreateFrontInstance(LPUNKNOWN pUnk, HRESULT* pHr) {
    return wbscam::CWbsCamFilter::CreateInstance(pUnk, pHr,
                                                  wbscam::kDeviceFront);
}

static CUnknown* WINAPI CreateExt1Instance(LPUNKNOWN pUnk, HRESULT* pHr) {
    return wbscam::CWbsCamFilter::CreateInstance(pUnk, pHr,
                                                  wbscam::kDeviceExt1);
}

static CUnknown* WINAPI CreateExt2Instance(LPUNKNOWN pUnk, HRESULT* pHr) {
    return wbscam::CWbsCamFilter::CreateInstance(pUnk, pHr,
                                                  wbscam::kDeviceExt2);
}

// ── AMovieSetup 注册信息 ──

// 引脚媒体类型（所有滤镜共享同一引脚配置）
static const AMOVIESETUP_MEDIATYPE sudPinTypes[] = {
    { &MEDIATYPE_Video, &MEDIASUBTYPE_NV12 },
    { &MEDIATYPE_Video, &MEDIASUBTYPE_YUY2 },
    { &MEDIATYPE_Video, &MEDIASUBTYPE_RGB32 },
};

static const AMOVIESETUP_PIN sudPins[] = {
    {
        L"Output",          // 引脚名
        FALSE,              // bRendered
        TRUE,               // bOutput
        FALSE,              // bZero
        FALSE,              // bMany
        &CLSID_NULL,        // clsConnectsToFilter
        nullptr,            // strConnectsToPin
        ARRAYSIZE(sudPinTypes),
        sudPinTypes         // lpMediaType
    }
};

// 四个滤镜的 Setup 结构
// 注意：AMOVIESETUP_FILTER 只有 5 个字段（旧版误加第 6 字段导致编译错误，已修）
static const AMOVIESETUP_FILTER sudRear = {
    &CLSID_WbsCamRear,
    wbscam::kDeviceRear.friendly_name,
    MERIT_NORMAL,
    ARRAYSIZE(sudPins),
    sudPins
};

static const AMOVIESETUP_FILTER sudFront = {
    &CLSID_WbsCamFront,
    wbscam::kDeviceFront.friendly_name,
    MERIT_NORMAL,
    ARRAYSIZE(sudPins),
    sudPins
};

static const AMOVIESETUP_FILTER sudExt1 = {
    &CLSID_WbsCamExt1,
    wbscam::kDeviceExt1.friendly_name,
    MERIT_NORMAL,
    ARRAYSIZE(sudPins),
    sudPins
};

static const AMOVIESETUP_FILTER sudExt2 = {
    &CLSID_WbsCamExt2,
    wbscam::kDeviceExt2.friendly_name,
    MERIT_NORMAL,
    ARRAYSIZE(sudPins),
    sudPins
};

// ── COM 类工厂表 ──
// strmbase 的 dllentry.cpp 通过 extern 引用这两个全局符号

static const CFactoryTemplate g_Templates[] = {
    {
        wbscam::kDeviceRear.friendly_name,
        &CLSID_WbsCamRear,
        CreateRearInstance,
        nullptr,            // LPFNNewFilterObject
        &sudRear
    },
    {
        wbscam::kDeviceFront.friendly_name,
        &CLSID_WbsCamFront,
        CreateFrontInstance,
        nullptr,
        &sudFront
    },
    {
        wbscam::kDeviceExt1.friendly_name,
        &CLSID_WbsCamExt1,
        CreateExt1Instance,
        nullptr,
        &sudExt1
    },
    {
        wbscam::kDeviceExt2.friendly_name,
        &CLSID_WbsCamExt2,
        CreateExt2Instance,
        nullptr,
        &sudExt2
    },
};

static const int g_cTemplates = ARRAYSIZE(g_Templates);

// ── 注册到 VideoInputDeviceCategory（IFilterMapper2 标准方式） ──

namespace {

struct DeviceRegEntry {
    const CLSID*  clsid;
    const WCHAR*  friendly_name;
};

const DeviceRegEntry kDevices[] = {
    { &CLSID_WbsCamRear,  wbscam::kDeviceRear.friendly_name },
    { &CLSID_WbsCamFront, wbscam::kDeviceFront.friendly_name },
    { &CLSID_WbsCamExt1,  wbscam::kDeviceExt1.friendly_name },
    { &CLSID_WbsCamExt2,  wbscam::kDeviceExt2.friendly_name },
};

// REGFILTER2（version 1）所需的引脚与媒体类型描述
const REGPINTYPES kRegPinTypes[] = {
    { &MEDIATYPE_Video, &MEDIASUBTYPE_NV12 },
    { &MEDIATYPE_Video, &MEDIASUBTYPE_YUY2 },
    { &MEDIATYPE_Video, &MEDIASUBTYPE_RGB32 },
};

const REGFILTERPINS kRegPins[] = {
    {
        L"Output",          // strName
        FALSE,              // bRendered
        TRUE,               // bOutput
        FALSE,              // bZero
        FALSE,              // bMany
        &CLSID_NULL,        // connectsToFilter
        nullptr,            // connectsToPin
        ARRAYSIZE(kRegPinTypes),
        kRegPinTypes
    }
};

HRESULT RegisterDeviceCategory(IFilterMapper2* pFM2, const DeviceRegEntry& dev) {
    REGFILTER2 rf2 = {};
    rf2.dwVersion = 1;
    rf2.dwMerit   = MERIT_NORMAL;
    rf2.cPins     = ARRAYSIZE(kRegPins);
    rf2.rgPins    = kRegPins;

    // moniker 输出参数传 NULL：只注册到类别，不返回 IMoniker
    return pFM2->RegisterFilter(*dev.clsid, dev.friendly_name, nullptr,
                                &CLSID_VideoInputDeviceCategory, nullptr,
                                &rf2);
}

HRESULT UnregisterDeviceCategory(IFilterMapper2* pFM2, const CLSID& clsid) {
    return pFM2->UnregisterFilter(&CLSID_VideoInputDeviceCategory, nullptr,
                                  clsid);
}

} // namespace

// ── DLL 导出函数 ──

STDAPI DllRegisterServer() {
    HRESULT hr = CoInitialize(nullptr);
    const bool com_inited = SUCCEEDED(hr);
    // RPC_E_CHANGED_MODE 表示已有别的套间模式——仍可使用 FM2，继续
    if (FAILED(hr) && hr != RPC_E_CHANGED_MODE) return hr;

    // 1) strmbase 标准注册：HKCR\CLSID\{...}\InprocServer32 + 合法 FilterData
    hr = AMovieDllRegisterServer2(TRUE);
    if (FAILED(hr)) {
        if (com_inited) CoUninitialize();
        return hr;
    }

    // 2) 注册到视频采集设备类别（微信/OBS 等枚举走这里）
    IFilterMapper2* pFM2 = nullptr;
    hr = CoCreateInstance(CLSID_FilterMapper2, nullptr, CLSCTX_INPROC_SERVER,
                          IID_IFilterMapper2, reinterpret_cast<void**>(&pFM2));
    if (FAILED(hr) || !pFM2) {
        AMovieDllRegisterServer2(FALSE);   // 回滚第 1 步
        if (com_inited) CoUninitialize();
        return hr;
    }

    for (const auto& dev : kDevices) {
        hr = RegisterDeviceCategory(pFM2, dev);
        if (FAILED(hr)) {
            // 回滚已注册的设备类别项
            for (const auto& d2 : kDevices) {
                if (d2.clsid == dev.clsid) break;
                UnregisterDeviceCategory(pFM2, *d2.clsid);
            }
            pFM2->Release();
            AMovieDllRegisterServer2(FALSE);
            if (com_inited) CoUninitialize();
            return hr;
        }
    }

    pFM2->Release();
    if (com_inited) CoUninitialize();
    return S_OK;
}

STDAPI DllUnregisterServer() {
    HRESULT hr = CoInitialize(nullptr);
    const bool com_inited = SUCCEEDED(hr);
    if (FAILED(hr) && hr != RPC_E_CHANGED_MODE) return hr;

    IFilterMapper2* pFM2 = nullptr;
    HRESULT hr2 = CoCreateInstance(CLSID_FilterMapper2, nullptr,
                                   CLSCTX_INPROC_SERVER, IID_IFilterMapper2,
                                   reinterpret_cast<void**>(&pFM2));
    if (SUCCEEDED(hr2) && pFM2) {
        for (const auto& dev : kDevices) {
            UnregisterDeviceCategory(pFM2, *dev.clsid);
        }
        pFM2->Release();
    }

    // 移除 COM 注册（strmbase）
    HRESULT hrUnreg = AMovieDllRegisterServer2(FALSE);

    if (com_inited) CoUninitialize();
    return FAILED(hrUnreg) ? hrUnreg : S_OK;
}

// ── strmbase 要求的 DLL 入口 ──

extern "C" BOOL WINAPI DllEntryPoint(HINSTANCE, ULONG, LPVOID);

BOOL APIENTRY DllMain(HINSTANCE hInst, DWORD reason, LPVOID reserved) {
    return DllEntryPoint(hInst, reason, reserved);
}

#else
// ── 非 Windows 语法桩 ──
// 在非 Windows 上提供桩定义以验证语法

int main() {
    // 验证关键结构可实例化
    wbscam::TestPatternConfig cfg = {640, 480, 30};
    wbscam::TestPattern tp(cfg);

    // 验证 GUID 定义可引用
    (void)wbscam::kDeviceRear.friendly_name;
    (void)wbscam::kDeviceFront.friendly_name;

    return 0;
}
#endif
