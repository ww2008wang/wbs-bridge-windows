// wbscam_filter.h — WBS DirectShow 虚拟摄像头滤镜（CSource）
//
// 每个 CLSID（后置/前置/扩展）对应一个滤镜实例。
// 滤镜包含一个输出引脚（CWbsCamStream）。
// 参考 OBS win-dshow / SDK PushSource。

#pragma once

#include "guid_defs.h"

#ifdef _WIN32
#include <windows.h>
#include <dshow.h>
#include <strmif.h>
// strmbase headers (CSource, CSourceStream)
// 在 Windows SDK 7.1A 中包含，新版 SDK 需自行编译
// 这里前向声明，实际编译时由 CMake 提供 strmbase
class CSource;
#endif

#include <cstdint>
#include <atomic>

namespace wbscam {

// 滤镜工作模式
enum class FilterMode {
    TestPattern,  // 阶段一：测试图（彩条+时间戳），不依赖共享内存
    Production,   // 阶段二：读共享内存帧
};

// 设备配置（与 CLSID 绑定）
struct DeviceConfig {
    const wchar_t* friendly_name;   // 显示名
    const wchar_t* shm_name;        // 共享内存段名
    const wchar_t* evt_name;        // 帧事件名
    const GUID*    clsid;           // 滤镜 CLSID
};

// 前向声明
class CWbsCamStream;

class CWbsCamFilter
#ifdef _WIN32
    : public CSource
#endif
{
public:
    // COM IUnknown
#ifdef _WIN32
    static CUnknown* WINAPI CreateInstance(LPUNKNOWN pUnk, HRESULT* pHr,
                                            const DeviceConfig& config);

    DECLARE_IUNKNOWN;
    STDMETHODIMP NonDelegatingQueryInterface(REFIID riid, void** ppv) override;
#endif

    // 获取当前工作模式
    FilterMode GetMode() const { return mode_; }

    // 获取设备配置
    const DeviceConfig& GetConfig() const { return config_; }

    // 获取输出流指针
    CWbsCamStream* GetStream() { return stream_; }

private:
#ifdef _WIN32
    CWbsCamFilter(LPUNKNOWN pUnk, HRESULT* pHr, const DeviceConfig& config);
    ~CWbsCamFilter();
#endif

    DeviceConfig config_;
    FilterMode   mode_;
    CWbsCamStream* stream_;  // 拥有但不持有 COM 引用
};

// ──────────────────────────────────────────────────────────────
// 四种设备的配置表
// ──────────────────────────────────────────────────────────────

// 外部定义（dllmain.cpp）
extern const DeviceConfig kDeviceRear;
extern const DeviceConfig kDeviceFront;
extern const DeviceConfig kDeviceExt1;
extern const DeviceConfig kDeviceExt2;

} // namespace wbscam
