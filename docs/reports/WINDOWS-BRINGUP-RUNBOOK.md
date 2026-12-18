# Windows 到位启动手册（Bring-up Runbook）

> 汇总人：lead · 2026-12-19 · 状态：等待 Windows 新电脑
> 用途：新电脑到手后**照此顺序执行**，把六个区块的 TODO(win) 一次跑通。
> 各区块细节见 `docs/reports/BLOCK-0X-status.md`；代码问题史见
> `docs/reports/REVIEW-windows-code-2026-12-19.md`。

---

## 阶段 0：环境准备（约 1–2 小时，一次性）

1. **VS2022 社区版**：勾选「使用 C++ 的桌面开发」（免费，含 MSVC + Windows SDK，
   DirectShow/WASAPI 头文件都在 SDK 里）
2. **CMake ≥ 3.20**（VS 自带）+ **vcpkg**：
   ```
   git clone https://github.com/microsoft/vcpkg && vcpkg\bootstrap-vcpkg.bat
   vcpkg install opus:x64-windows
   ```
   FFmpeg 用 LGPL 共享构建（BtbN/FFmpeg-Builds 的 win64 GPL-shared **不可**，
   选 `ffmpeg-master-latest-win64-gpl-shared` 里只取 LGPL 组件，或 gyan.dev 的
   shared 构建），把 avcodec/avutil/swscale/swresample 的 dll+lib+include 放入
   `pc/third_party/ffmpeg/`
3. **strmbase（DirectShow baseclasses）**：SDK 7.1A 之后不再附带。二选一：
   - 从 GitHub `microsoft/Windows-classic-samples` 的 DirectShow baseclasses 源码编译
   - 或装 Windows SDK 7.1A 只取 Samples\multimedia\directshow\baseclasses
   编出 `strmbase.lib` 放到 BLOCK-03 CMake 能找到的位置（见其 CMakeLists 注释）
4. **Python 3.10+**（跑 tests/ 脚本）：`pip install sounddevice numpy`
5. **VoiceMeeter Banana** 官方安装包 + **platform-tools**（adb）放
   `pc/third_party/`（仓库不带二进制）
6. 手机侧：Hinova ALH-BD00 装 BLOCK-02 APK，开 USB 调试并授权这台新电脑

## 阶段 1：BLOCK-03 滤镜编译 + M0b 生死门禁（**最优先**）

```
cd pc\filter
cmake -B build-x64 -G "Visual Studio 17 2022" -A x64
cmake --build build-x64 --config Release
cmake -B build-x86 -G "Visual Studio 17 2022" -A Win32
cmake --build build-x86 --config Release
```

已知风险点（编译报错时先看这里）：
- `CSource` 构造函数 4 参/3 参随 strmbase 版本差异 → 报错就删第 4 参 `pHr`
- `MEDIASUBTYPE_NV12` 已在 guid_defs.h 自定义 → 若未来 SDK 提供同名定义，删自定义段
- strmbase 头路径：CMake 的 `DSHOW_BASECLASS_DIR` 指到含 streams.h 的目录

然后（管理员 CMD）：
```
regsvr32 pc\out\wbscam_x64.dll
regsvr32 pc\out\wbscam_x86.dll   （32 位 regsvr32，即 SysWOW64 下那个）
```

验证注册：GraphStudioNext（免费）→ Insert Filter → Video Capture Sources
应看到「WBS 摄像头·后置」「WBS 摄像头·前置」，插入后应出彩条+滚动毫秒时间戳。

**M0b 门禁**：按 `tests/compat_matrix.md` 矩阵一逐软件测试
（微信视频/腾讯会议/钉钉/OBS/B站直播姬/抖音直播伴侣）。
- 全过 → 继续阶段 2
- **任一选不到 → 停。写报告回 lead 对话，与用户重谈（不得擅自加驱动/扩范围）**
- 顺手记录各软件进程位数与请求格式（矩阵一最后两列）

## 阶段 2：BLOCK-04 核心库编译 + 联调

```
cd pc\core
cmake -B build -G "Visual Studio 17 2022" -A x64 ^
  -DCMAKE_TOOLCHAIN_FILE=<vcpkg>\scripts\buildsystems\vcpkg.cmake
cmake --build build --config Release
```

待接线的 TODO(win)（代码里都有标记，grep `TODO(win)`）：
1. `video/decoder.cpp`：FFmpeg avcodec 初始化 + D3D11VA 硬解 + 软解兜底，
   解码回调接到 `wbscore.cpp` 主循环（占位注释已写好接线形状）
2. `audio/audio_router.cpp`：Opus 编解码 + WASAPI 渲染/环回采集四个函数体
3. `control/default_device.cpp`：IPolicyConfig COM（SetDefaultEndpoint ×2 角色）
4. 首帧发布后 `shm_writer.SetOnline()`（接线点已在 wbscore.cpp 注释）

联调顺序：
```
wbscore_cli.exe
> start                     # 手机 USB 插入 → 应看到 state/link=usb 事件
> state                     # 快照 JSON
> switch cam on / lens 1    # 指令回包
```
配合 BLOCK-03 滤镜：OBS 选「WBS 摄像头·后置」应出手机画面（不再是彩条）。
再跑 `tests\protocol_conformance.py --listen`（cli 里 wifi_connect 127.0.0.1 触发）。

## 阶段 3：BLOCK-05 UI + 安装器

```
cd pc\ui
cmake -B build -G "Visual Studio 17 2022" -A x64 -DUSE_STUB_CORE=OFF ...
```
- 先 `USE_STUB_CORE=ON` 验证 UI 布局/托盘/事件流（stub 自动发假事件）
- 再 OFF 链真 wbscore.lib 全链路联调
- Inno Setup 6 编译 `pc\installer\WbsBridge.iss`（先确认 BuildRoot 产物齐全；
  ChineseSimplified.isl 需从 Inno 官网 Unofficial 翻译页下载放入 Languages）
- 干净 Win10/Win11 虚拟机实测：双击装 → 设备列表出现两个 WBS 摄像头 +
  VoiceMeeter 端点 → 卸载干净

## 阶段 4：BLOCK-06 集成验收（M1→M4）

按 `tests\README.md` 顺序：
1. M1：`adb_replug_timing.ps1`（≤5s×10）→ `video_latency_stopwatch.md`（≤150ms）
2. M2：`audio_latency_click.py --mode cable`（**声卡选型门禁**：>80ms → 报 lead
   问用户是否换 VB-CABLE A+B，不得自行购买）→ 30min 会议实弹
3. M3：WiFi 模式 `longrun_monitor.py --minutes 60`
4. M4：安装器全新装 → compat_matrix 三张矩阵全量 → 四条成功标准逐条出记录

所有原始数据+截图+结论归档 `docs/test-records/<日期>-<项目>/`。

## 回传通道

新电脑接入方式（USB adb / SSH）确认后告知本对话：可以远程跑的就远程跑，
需要人工的（插拔线、手机授权、会议实弹）列清单给用户。
