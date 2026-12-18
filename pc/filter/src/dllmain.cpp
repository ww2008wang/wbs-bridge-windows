// dllmain.cpp — wbscam DLL 入口 + COM 注册
//
// 一个 DLL 包含四个滤镜（后置/前置/扩展1/扩展2），
// 每个滤镜有独立的 CLSID 和工厂函数。
// 注册到 CLSID_VideoInputDeviceCategory（视频采集设备类）。
//
// 参考 OBS win-dshow / Windows SDK PushSource 的注册方式。

#include "wbscam_filter.h"
#include "guid_defs.h"
#include "test_pattern.h"

#ifdef _WIN32

#include <initguid.h>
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
// 使用 AMovieSetupRegisterFilter2 注册到 VideoInputDeviceCategory

// 引脚描述（所有滤镜共享同一引脚配置）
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
static const AMOVIESETUP_FILTER sudRear = {
    &CLSID_WbsCamRear,
    wbscam::kDeviceRear.friendly_name,
    MERIT_NORMAL,
    ARRAYSIZE(sudPins),
    sudPins,
    CLSID_LegacyAmFilterCategory
};

static const AMOVIESETUP_FILTER sudFront = {
    &CLSID_WbsCamFront,
    wbscam::kDeviceFront.friendly_name,
    MERIT_NORMAL,
    ARRAYSIZE(sudPins),
    sudPins,
    CLSID_LegacyAmFilterCategory
};

static const AMOVIESETUP_FILTER sudExt1 = {
    &CLSID_WbsCamExt1,
    wbscam::kDeviceExt1.friendly_name,
    MERIT_NORMAL,
    ARRAYSIZE(sudPins),
    sudPins,
    CLSID_LegacyAmFilterCategory
};

static const AMOVIESETUP_FILTER sudExt2 = {
    &CLSID_WbsCamExt2,
    wbscam::kDeviceExt2.friendly_name,
    MERIT_NORMAL,
    ARRAYSIZE(sudPins),
    sudPins,
    CLSID_LegacyAmFilterCategory
};

// ── COM 类工厂表 ──
// CFactoryTemplate 数组，DllGetClassObject 遍历此表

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

// ── 注册到 VideoInputDeviceCategory ──
// AMovieSetupRegisterFilter2 默认注册到 LegacyAmFilterCategory，
// 我们需要额外注册到 VideoInputDeviceCategory 以被采集软件枚举。

static HRESULT RegisterAsVideoCaptureDevice(const CLSID& clsid,
                                             const wchar_t* friendly_name) {
    // 在 CLSID_VideoInputDeviceCategory 下创建子键
    // HKCR\CLSID\{VideoInputDeviceCategory}\Instance\{our_clsid}
    //   -> CLSID = {our_clsid}
    //   -> FriendlyName = friendly_name

    HKEY hKeyCat = nullptr;
    HRESULT hr = S_OK;

    // 打开 VideoInputDeviceCategory 的 Instance 子键
    wchar_t catPath[256];
    wsprintfW(catPath,
        L"CLSID\\%08lX-%04X-%04X-%02X%02X-%02X%02X%02X%02X%02X%02X\\Instance",
        CLSID_VideoInputDeviceCategory.Data1,
        CLSID_VideoInputDeviceCategory.Data2,
        CLSID_VideoInputDeviceCategory.Data3,
        CLSID_VideoInputDeviceCategory.Data4[0],
        CLSID_VideoInputDeviceCategory.Data4[1],
        CLSID_VideoInputDeviceCategory.Data4[2],
        CLSID_VideoInputDeviceCategory.Data4[3],
        CLSID_VideoInputDeviceCategory.Data4[4],
        CLSID_VideoInputDeviceCategory.Data4[5],
        CLSID_VideoInputDeviceCategory.Data4[6],
        CLSID_VideoInputDeviceCategory.Data4[7]);

    LONG ret = RegCreateKeyExW(HKEY_CLASSES_ROOT, catPath, 0, nullptr,
                                REG_OPTION_NON_VOLATILE, KEY_ALL_ACCESS,
                                nullptr, &hKeyCat, nullptr);
    if (ret != ERROR_SUCCESS) return HRESULT_FROM_WIN32(ret);

    // 创建 {our_clsid} 子键
    wchar_t clsidStr[64];
    wsprintfW(clsidStr,
        L"%08lX-%04X-%04X-%02X%02X-%02X%02X%02X%02X%02X%02X",
        clsid.Data1, clsid.Data2, clsid.Data3,
        clsid.Data4[0], clsid.Data4[1], clsid.Data4[2], clsid.Data4[3],
        clsid.Data4[4], clsid.Data4[5], clsid.Data4[6], clsid.Data4[7]);

    HKEY hKeyInst = nullptr;
    ret = RegCreateKeyExW(hKeyCat, clsidStr, 0, nullptr,
                           REG_OPTION_NON_VOLATILE, KEY_ALL_ACCESS,
                           nullptr, &hKeyInst, nullptr);
    RegCloseKey(hKeyCat);

    if (ret != ERROR_SUCCESS) return HRESULT_FROM_WIN32(ret);

    // 设置 CLSID 和 FriendlyName
    wchar_t clsidValue[64];
    wsprintfW(clsidValue,
        L"{%08lX-%04X-%04X-%02X%02X-%02X%02X%02X%02X%02X%02X}",
        clsid.Data1, clsid.Data2, clsid.Data3,
        clsid.Data4[0], clsid.Data4[1], clsid.Data4[2], clsid.Data4[3],
        clsid.Data4[4], clsid.Data4[5], clsid.Data4[6], clsid.Data4[7]);

    RegSetValueExW(hKeyInst, L"CLSID", 0, REG_SZ,
                    (const BYTE*)clsidValue,
                    (DWORD)(wcslen(clsidValue) + 1) * sizeof(wchar_t));

    RegSetValueExW(hKeyInst, L"FriendlyName", 0, REG_SZ,
                    (const BYTE*)friendly_name,
                    (DWORD)(wcslen(friendly_name) + 1) * sizeof(wchar_t));

    // FilterData: 简化版，仅设置 Merit（完整 FilterData 由 AMovieSetup 写入）
    DWORD merit = MERIT_NORMAL;
    RegSetValueExW(hKeyInst, L"FilterData", 0, REG_BINARY,
                    (const BYTE*)&merit, sizeof(merit));

    RegCloseKey(hKeyInst);
    return hr;
}

static HRESULT UnregisterVideoCaptureDevice(const CLSID& clsid) {
    wchar_t catPath[512];
    wsprintfW(catPath,
        L"CLSID\\%08lX-%04X-%04X-%02X%02X-%02X%02X%02X%02X%02X%02X\\Instance\\%08lX-%04X-%04X-%02X%02X-%02X%02X%02X%02X%02X%02X",
        CLSID_VideoInputDeviceCategory.Data1,
        CLSID_VideoInputDeviceCategory.Data2,
        CLSID_VideoInputDeviceCategory.Data3,
        CLSID_VideoInputDeviceCategory.Data4[0],
        CLSID_VideoInputDeviceCategory.Data4[1],
        CLSID_VideoInputDeviceCategory.Data4[2],
        CLSID_VideoInputDeviceCategory.Data4[3],
        CLSID_VideoInputDeviceCategory.Data4[4],
        CLSID_VideoInputDeviceCategory.Data4[5],
        CLSID_VideoInputDeviceCategory.Data4[6],
        CLSID_VideoInputDeviceCategory.Data4[7],
        clsid.Data1, clsid.Data2, clsid.Data3,
        clsid.Data4[0], clsid.Data4[1], clsid.Data4[2], clsid.Data4[3],
        clsid.Data4[4], clsid.Data4[5], clsid.Data4[6], clsid.Data4[7]);

    RegDeleteKeyW(HKEY_CLASSES_ROOT, catPath);
    return S_OK;
}

// ── DLL 导出函数 ──

STDAPI DllRegisterServer() {
    HRESULT hr;

    // 注册所有 COM 类（AMovieSetup 处理 CLSID\InprocServer32）
    hr = AMovieDllRegisterServer2(TRUE);
    if (FAILED(hr)) return hr;

    // 额外注册到 VideoInputDeviceCategory
    struct { const CLSID* clsid; const wchar_t* name; } devices[] = {
        { &CLSID_WbsCamRear,  wbscam::kDeviceRear.friendly_name },
        { &CLSID_WbsCamFront, wbscam::kDeviceFront.friendly_name },
        { &CLSID_WbsCamExt1,  wbscam::kDeviceExt1.friendly_name },
        { &CLSID_WbsCamExt2,  wbscam::kDeviceExt2.friendly_name },
    };

    for (auto& dev : devices) {
        hr = RegisterAsVideoCaptureDevice(*dev.clsid, dev.name);
        if (FAILED(hr)) {
            // 回滚已注册的
            // TODO(win): 完善回滚逻辑
            return hr;
        }
    }

    return S_OK;
}

STDAPI DllUnregisterServer() {
    // 移除 VideoInputDeviceCategory 注册
    UnregisterVideoCaptureDevice(CLSID_WbsCamRear);
    UnregisterVideoCaptureDevice(CLSID_WbsCamFront);
    UnregisterVideoCaptureDevice(CLSID_WbsCamExt1);
    UnregisterVideoCaptureDevice(CLSID_WbsCamExt2);

    // 移除 COM 注册
    return AMovieDllRegisterServer2(FALSE);
}

// ── strmbase 要求的 DLL 入口 ──

extern "C" BOOL WINAPI DllEntryPoint(HINSTANCE, ULONG, LPVOID);

BOOL APIENTRY DllMain(HINSTANCE hInst, DWORD reason, LPVOID reserved) {
    return DllEntryPoint(hInst, reason, reserved);
}

// ── strmbase 全局变量 ──
// strmbase 要求以下全局变量存在

const AMOVIESETUP_FILTER* g_amovieSetupFilter = &sudRear; // 默认值
int g_amovieSetupFilterCount = g_cTemplates;

// CFactoryTemplate 的全局访问
const CFactoryTemplate* GetFactoryTemplates(int& count) {
    count = g_cTemplates;
    return g_Templates;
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
