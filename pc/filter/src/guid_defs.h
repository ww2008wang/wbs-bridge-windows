// guid_defs.h — WBS Bridge DirectShow 虚拟摄像头 CLSID 定义
// CONTRACTS C1: 标识与命名
//
// 本文件定义所有滤镜 CLSID，被 dllmain.cpp 和 filter/stream 类引用。
// 必须在 #include 前定义 INITGUID 或使用 #include <initguid.h>。

#pragma once

#ifdef _WIN32
#include <guiddef.h>
#else
// 非 Windows 桩: 最小 GUID 定义（仅供语法检查）
#include <cstdint>

#ifndef _GUID_DEFINED
#define _GUID_DEFINED
struct GUID {
    uint32_t Data1;
    uint16_t Data2;
    uint16_t Data3;
    uint8_t  Data4[8];
};
#endif

#ifndef DEFINE_GUID
#define DEFINE_GUID(name, l, w1, w2, b1,b2,b3,b4,b5,b6,b7,b8) \
    static const GUID name = { l, w1, w2, {b1,b2,b3,b4,b5,b6,b7,b8} }
#endif

typedef GUID CLSID;
typedef GUID IID;
#endif // _WIN32

// ──────────────────────────────────────────────────────────────
// 滤镜 CLSID（CONTRACTS C1）
// ──────────────────────────────────────────────────────────────

// 后置摄像头: {75C4EB3E-7347-4AF5-A09D-CD73BE0721CD}
DEFINE_GUID(CLSID_WbsCamRear,
    0x75C4EB3E, 0x7347, 0x4AF5, 0xA0, 0x9D, 0xCD, 0x73, 0xBE, 0x07, 0x21, 0xCD);

// 前置摄像头: {1A5A61DB-8BB8-4FF9-A85D-2920ED2C4F9A}
DEFINE_GUID(CLSID_WbsCamFront,
    0x1A5A61DB, 0x8BB8, 0x4FF9, 0xA8, 0x5D, 0x29, 0x20, 0xED, 0x2C, 0x4F, 0x9A);

// P1 扩展1（预留）: {51E29136-A434-4DEE-903F-7A4BECA5668B}
DEFINE_GUID(CLSID_WbsCamExt1,
    0x51E29136, 0xA434, 0x4DEE, 0x90, 0x3F, 0x7A, 0x4B, 0xEC, 0xA5, 0x66, 0x8B);

// P1 扩展2（预留）: {2B553569-99DD-4F6C-AE8C-11D626716D6B}
DEFINE_GUID(CLSID_WbsCamExt2,
    0x2B553569, 0x99DD, 0x4F6C, 0xAE, 0x8C, 0x11, 0xD6, 0x26, 0x71, 0x6D, 0x6B);

// ──────────────────────────────────────────────────────────────
// 共享内存段名（CONTRACTS C3）
// ──────────────────────────────────────────────────────────────

#define WBS_SHM_NAME_REAR   L"WBSBridge.Video.rear.Ring"
#define WBS_SHM_NAME_FRONT  L"WBSBridge.Video.front.Ring"
#define WBS_SHM_NAME_EXT1   L"WBSBridge.Video.ext1.Ring"
#define WBS_SHM_NAME_EXT2   L"WBSBridge.Video.ext2.Ring"

#define WBS_EVT_NAME_REAR   L"WBSBridge.Video.rear.Frame"
#define WBS_EVT_NAME_FRONT  L"WBSBridge.Video.front.Frame"
#define WBS_EVT_NAME_EXT1   L"WBSBridge.Video.ext1.Frame"
#define WBS_EVT_NAME_EXT2   L"WBSBridge.Video.ext2.Frame"

// ──────────────────────────────────────────────────────────────
// 友好名（宽字符串，显示给消费者软件）
// ──────────────────────────────────────────────────────────────

#define WBS_FRIENDLY_REAR   L"WBS \x6444\x50CF\x5934\x00B7\x540E\x7F6E"  // WBS 摄像头·后置
#define WBS_FRIENDLY_FRONT  L"WBS \x6444\x50CF\x5934\x00B7\x524D\x7F6E"  // WBS 摄像头·前置
#define WBS_FRIENDLY_EXT1   L"WBS \x6444\x50CF\x5934\x00B7\x8D85\x5E7F\x89D2"  // WBS 摄像头·超广角
#define WBS_FRIENDLY_EXT2   L"WBS \x6444\x50CF\x5934\x00B7\x957F\x7126"  // WBS 摄像头·长焦

// ──────────────────────────────────────────────────────────────
// DLL 文件名
// ──────────────────────────────────────────────────────────────

#ifdef _WIN64
#define WBS_DLL_NAME L"wbscam_x64.dll"
#else
#define WBS_DLL_NAME L"wbscam_x86.dll"
#endif
