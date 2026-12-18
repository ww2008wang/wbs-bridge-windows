# BLOCK-03 状态报告 · PC DirectShow 虚拟摄像头滤镜

> 最后更新：2026-12-19（lead 全量复查修订）
> **复查注记 2026-12-19**：lead 复查发现本块 6 处问题（致命 3：CLSID 链接失败 / AMOVIESETUP_FILTER 字段数编译错误 / 手写注册表+伪 FilterData 导致设备无法枚举；高危 1：def 缺 DllGetClassObject 导出；中低 2：GetFormat 悬垂指针 / NV12 异尺寸黑屏），已全部修复，详见 [REVIEW-windows-code-2026-12-19.md](REVIEW-windows-code-2026-12-19.md)。注册方式已改为 IFilterMapper2 标准路径。
> 区块：BLOCK-03（pc/filter/ + docs/reports/BLOCK-03*）
> 契约版本：CONTRACTS v1（冻结）

---

## 总体进度

| 阶段 | 状态 | 说明 |
|------|------|------|
| 阶段一：测试图滤镜 | ✅ 源码完成 | 彩条 + 滚动毫秒时间戳，不依赖共享内存 |
| 阶段二：正式版 | ✅ 源码完成 | C3 共享内存读帧 + C4 格式协商 |
| Windows 编译验证 | ⏳ TODO(win) | 需要 MSVC + Windows SDK |
| M0b 兼容矩阵实测 | ⏳ TODO(win) | 生死门禁：微信/腾讯会议/钉钉/OBS/直播伴侣 |

---

## 文件清单

### 源码（pc/filter/src/）

| 文件 | 用途 | 语法检查 |
|------|------|----------|
| `guid_defs.h` | CLSID/友好名/共享内存名定义（CONTRACTS C1/C3） | ✅ Termux clang |
| `wbscam_filter.h/.cpp` | 滤镜类（CSource 派生） | ✅ |
| `wbscam_stream.h/.cpp` | 输出引脚类（CSourceStream + IAMStreamConfig） | ✅ |
| `test_pattern.h/.cpp` | 测试图生成器（彩条 + 时间戳） | ✅ |
| `shm_reader.h/.cpp` | 共享内存读取器（CONTRACTS C3 三缓冲环形结构） | ✅ |
| `format_conv.h/.cpp` | 格式转换（NV12→YUY2/RGB32，手写不依赖 FFmpeg） | ✅ |
| `dllmain.cpp` | DLL 入口 + COM 注册 + VideoInputDeviceCategory | ✅ |

### 构建系统

| 文件 | 用途 |
|------|------|
| `CMakeLists.txt` | CMake 构建配置（x86 + x64，MSVC + VS2022） |
| `wbscam.def` | DLL 导出定义（regsvr32 函数） |
| `register/register.bat` | 注册脚本（管理员运行，x86/x64 自动检测） |
| `register/unregister.bat` | 反注册脚本 |

### 产物（待 Windows 编译后产出）

| 文件 | 说明 |
|------|------|
| `pc/out/wbscam_x86.dll` | 32 位滤镜 DLL |
| `pc/out/wbscam_x64.dll` | 64 位滤镜 DLL |

---

## 语法检查结果

所有 6 个 .cpp 文件已通过 Termux clang 21.1.8 (C++20, aarch64-linux-android) 的语法检查：

```
✅ src/format_conv.cpp
✅ src/test_pattern.cpp
✅ src/shm_reader.cpp
✅ src/wbscam_filter.cpp
✅ src/wbscam_stream.cpp
✅ src/dllmain.cpp
```

此外，所有非 Windows 路径的代码已在本机编译链接为测试二进制并成功运行（exit 0）。

**注意**：Windows 专属代码（#ifdef _WIN32 内的 DirectShow/COM/strmbase 调用）无法在本机验证，只能在 Windows MSVC 环境下编译检查。

---

## 架构设计

### 类层次

```
wbscam::CWbsCamFilter (CSource)
  └─ wbscam::CWbsCamStream (CSourceStream, IAMStreamConfig)
       ├─ TestPattern (阶段一：本地生成彩条帧)
       ├─ ShmReader (阶段二：读共享内存帧)
       └─ FormatConverter (格式转换)
```

### 帧生成流程

```
FillBuffer()
  → ShmReader.ReadFrame()
    → connected? → 拷贝帧数据 → 格式转换(如需要) → 推样本
    → timeout/offline? → GenerateOfflineFrame(黑屏) → 本地时钟时间戳
  → (阶段一) TestPattern.GenerateFrame() → 彩条+时间戳
```

### 共享内存读取（CONTRACTS C3）

```
ShmReader::Open()
  → OpenFileMappingW("WBSBridge.Video.{slot}.Ring")
  → MapViewOfFile(只读)
  → 验证 magic=0x57425356, version=1
  → OpenEventW("WBSBridge.Video.{slot}.Frame")

ShmReader::ReadFrame(timeout_ms=500)
  → WaitForSingleObject(frame_event, 500)
  → 读 header: connected, active_slot, width, height, fourcc
  → connected==1: 按 active_slot 拷贝帧缓冲
  → connected==0: 返回离线状态
  → 超时: 返回离线
```

### 注册（CONTRACTS C1/C4）

- 4 个 CLSID：Rear / Front / Ext1 / Ext2
- 每个 CLSID 对应一个 CFactoryTemplate（类工厂）
- DllRegisterServer：
  1. AMovieDllRegisterServer2(TRUE) — 注册 COM 类
  2. RegisterAsVideoCaptureDevice() — 注册到 CLSID_VideoInputDeviceCategory
- 友好名：「WBS 摄像头·后置」「WBS 摄像头·前置」

---

## TODO(win) 清单（需在 Windows 上验证）

### 编译相关

1. **strmbase 依赖**：CMakeLists.txt 配置了查找 DirectShow base classes（streams.h），但 Windows SDK 7.1A 之后的版本不再附带 strmbase.lib。需要：
   - 从 Windows SDK Samples 下载 baseclasses 源码编译
   - 或使用 vcpkg `vcpkg install directshowbaseclasses`
   - 或从 Windows SDK 7.1A 提取

2. **MSVC 编译验证**：`cmake -B build-x64 -G "Visual Studio 17 2022" -A x64` 然后 `cmake --build build-x64 --config Release`

3. **MEDIASUBTYPE_NV12 GUID**：确认 ksmedia.h 中定义了此 GUID；若无则需手动 DEFINE_GUID

### 注册与枚举

4. **regsvr32 注册**：`regsvr32 wbscam_x64.dll` 返回成功，无错误弹窗
5. **GraphStudioNext / GraphEdit**：能在 Video Input 类别看到「WBS 摄像头·后置」和「WBS 摄像头·前置」
6. **x86/x64 双位数**：两个 DLL 分别注册后，32 位和 64 位进程都能枚举到

### M0b 生死门禁（TECH_DESIGN §3 风险1）

7. **微信视频**：枚举可见 ⬜ / 可选 ⬜ / 出画面 ⬜（注意 32/64 位）
8. **腾讯会议**：枚举可见 ⬜ / 可选 ⬜ / 出画面 ⬜
9. **钉钉**：枚举可见 ⬜ / 可选 ⬜ / 出画面 ⬜
10. **OBS**：枚举可见 ⬜ / 可选 ⬜ / 出画面 ⬜（基本无风险）
11. **B站直播姬**：枚举可见 ⬜ / 可选 ⬜ / 出画面 ⬜
12. **抖音直播伴侣**：枚举可见 ⬜ / 可选 ⬜ / 出画面 ⬜

**门禁规则**：任一必保软件选不到 → 停止后续开发，报告 lead，与用户重谈（不得自行加驱动或扩范围）。

### 待完善

13. **离线帧文字渲染**：当前离线帧为纯黑色，需用 GDI 绘制「WBS Bridge · 手机未连接」文字
14. **各软件位数/格式偏好记录**：M0b 实测时记录每个软件请求的媒体类型和分辨率
15. **FilterData 注册**：当前注册使用简化版 FilterData，完整 FilterData 由 AMovieSetup 写入，需验证

---

## 已知限制

1. **非 Windows 语法检查**：只能在 `#ifndef _WIN32` 路径验证，Windows 专属代码（CSource/CSourceStream/strmbase）需 MSVC 编译才能检查。
2. **strmbase 版本兼容**：CSource/CSourceStream 在不同 Windows SDK 版本中的头文件路径和宏定义可能不同，首次 MSVC 编译可能需要微调。
3. **测试图精度**：彩条颜色使用 BT.601 近似转换，非精确 SMPTE 标准值（足够 M0b 验证用）。
4. **时间戳字体**：使用简易 8x12 位图字体，不支持中文（离线帧文字渲染待 TODO 13）。

---

## 契约合规检查

| CONTRACTS 条目 | 状态 | 说明 |
|---|---|---|
| C1 滤镜 CLSID | ✅ | Rear/Front/Ext1/Ext2 四个 CLSID 与文档一致 |
| C1 友好名 | ✅ | 「WBS 摄像头·后置/前置」 |
| C1 DLL 文件名 | ✅ | wbscam_x86.dll / wbscam_x64.dll |
| C3 共享内存段名 | ✅ | WBSBridge.Video.{slot}.Ring / .Frame |
| C3 共享内存头布局 | ✅ | 4096 字节头 + 3×3110400 帧缓冲，static_assert 验证 |
| C3 超时 500ms | ✅ | ReadFrame 默认 timeout_ms=500 |
| C3 离线帧 | ✅ | connected=0 或超时 → 黑屏帧 |
| C4 NV12 首选 | ✅ | GetSupportedFormats() 中 NV12 排在前面 |
| C4 IAMStreamConfig | ✅ | 支持 SetFormat/GetFormat/GetStreamCaps |
| C4 能力档 | ✅ | 1080p30/15, 720p30, 480p30 |
| C4 进程内约束 | ✅ | 无网络/adb/文件写/弹窗 |
| C7 目录所有权 | ✅ | 只改 pc/filter/ 和 docs/reports/BLOCK-03* |

---

## 变更请求（提交给 lead）

暂无。当前代码完全对齐 CONTRACTS v1，无需修改接口。

---

## 下一步

1. 等 Windows 电脑到位（VS2022 + 编译环境）
2. 编译 x86 + x64 DLL（解决 strmbase 依赖）
3. 注册并跑 M0b 兼容矩阵
4. 根据实测结果更新本报告
5. 若门禁通过 → 进入正式版完善（离线帧文字渲染、格式转换优化等）
