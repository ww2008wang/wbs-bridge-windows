# BLOCK-05 状态报告 · PC 界面（wxWidgets）+ 安装器（Inno Setup）

> 最后更新：2026-12-19（lead 全量复查修订）
> **复查注记 2026-12-19**：lead 复查发现本块 5 处问题（致命 1：wxEVT_WBS_EVENT 从未 Bind → UI 永不更新；高危 3：tray_icon_ 基类指针调派生方法编译错误 / stub 头文件名与真头不一致致 USE_STUB_CORE=OFF 断裂 / SendSwitch 单键 JSON 误关另两开关；中低 2：整卡禁用级联致开关不可预置+事件对象泄漏、托盘图标未初始化内存作画），已全部修复，详见 [REVIEW-windows-code-2026-12-19.md](REVIEW-windows-code-2026-12-19.md)。stub 头已改名 `stub/wbscore.h`，CMake include 目录按模式二选一。
> 契约版本：CONTRACTS v1（C1/C4/C5/C6/C7）
> 目录所有权：pc/ui/ · pc/installer/ · docs/reports/BLOCK-05*

## 进度概览

| 模块 | 状态 | 说明 |
|------|------|------|
| stub wbscore（开发期假核心） | ✅ | 按 C5 签名完整实现，自动发事件流，cmd 有回包 |
| App 入口 + 托盘 | ✅ | 四色圆点图标（灰/绿/蓝/黄）、右键菜单六项 |
| 主面板 560×680 | ✅ | 状态栏 + 三卡片 + WiFi 区 + 设置行，对齐 §5.1 线框图 |
| C5 事件 marshal | ✅ | wxQueueEvent 核心线程 → UI 线程 |
| CMake 构建 | ✅ | USE_STUB_CORE 开关：stub/真实 wbscore.lib 一键切换 |
| Inno Setup 安装脚本 | ✅ | 双位数 regsvr32、声卡引导、免签名、不自启 |
| 联调（真实核心） | ⏳ TODO(win) | 等 BLOCK-03/04 产物 + VS2022 |

## 文件清单

### stub（pc/ui/stub/）
- `wbscore.h` — C5 C ABI 完整声明（与 pc/core/include/wbscore.h 同签名同 guard；复查修复 2026-12-19 由 wbscore_stub.h 改名，源码 include 两种模式零改动）
- `wbscore_stub_impl.cpp` — 假核心：启动后台线程每 2s 发 state、4s 发 stats、6s 发 switch，3 秒后模拟 USB 上线并发 lenses；cmd 解析 set_switch/set_lens/set_video/takeover/restore_default 并回事件

### UI（pc/ui/src/）
- `App.h/.cpp` — WbsBridgeApp（单实例、手动启动）+ WbsBridgeTray（四色图标、弹出菜单：状态行/三开关/打开面板/退出）；核心回调仅拷贝字符串 + wxQueueEvent
- `MainPanel.h/.cpp` — 560×680 单面板：
  - 状态栏：● 色点 + 「USB 已连接 · ALH-BD00」 + 「视频 96ms / 音频 42ms」
  - 📷 摄像头卡：开关 / 镜头·分辨率·帧率下拉 / 可折叠预览（≤15fps 定时器）/ 虚拟设备名（WBS 摄像头·后置/前置）/ 推流状态
  - 🎤 麦克风卡：开关 / 电平条 / AEC 文案 / 「VoiceMeeter Output（手机麦克风）」映射
  - 🔊 扬声器卡：开关 / 接管状态 / 电平条 / 音画漂移 / 「立即恢复系统默认设备」
  - WiFi 区：[扫描] [IP:端口] [连接]
  - 设置行：☑最小化到托盘 [打开日志] + 错误红字条
  - 交互：关面板≠退出；未连接三卡置灰但开关可预置；接管/恢复 toast

### 构建（pc/ui/CMakeLists.txt）
- wxWidgets 3.2 静态链接；USE_STUB_CORE=ON（默认）链 stub，OFF 链 pc/out/wbscore.lib
- 产物 WbsBridge.exe 自动复制到 pc/out/

### 安装器（pc/installer/WbsBridge.iss）
- Inno Setup 6，x64 安装模式，管理员权限（regsvr32 + 驱动安装）
- Files：WbsBridge.exe、wbscam_x86/x64.dll（{sys}/{syswow64} 双份）、wbscore_cli.exe、platform-tools、FFmpeg LGPL DLL、VoiceMeeter 官方安装包
- Run：regsvr32 双位数注册（C4）→ VoiceMeeter 引导安装 → 可选启动
- UninstallRun：regsvr32 /u 反注册；声卡驱动提示用户自行卸载
- Win11 提示：Smart App Control + 相机隐私开关检查文案（§8）
- **不写开机自启**（用户确认：手动启动）
- **免签名**：无 SignTool（零预算硬约束）

## TODO(win) 清单（等新电脑 + VS2022）

1. wxWidgets 3.2 静态库构建/vcpkg 安装，CMake 编译 WbsBridge.exe
2. stub → 真实 wbscore.lib 切换联调（USE_STUB_CORE=OFF），全事件流走真链路
3. 预览区接共享内存 RGB 帧（BLOCK-04 提供预览通道后；当前为占位刷新）
4. 电平条接真实音频电平（C5 stats 扩展或核心事件，需与 BLOCK-04 协商 → 若有字段缺口写契约变更请求）
5. Inno Setup 6 打包：确认各产物路径（platform-tools / VoiceMeeter 安装包需手动放入 pc/third_party/，本仓库不带二进制）
6. 干净 Win10/Win11 实机安装验证：设备列表出现「WBS 摄像头·后置/前置」+ 声卡端点；卸载干净
7. 托盘图标美化（当前为纯色圆点占位，可换 .ico 资源）

## 契约合规

| CONTRACTS 条目 | 状态 |
|---|---|
| C1 产物名 WbsBridge.exe | ✅ |
| C4 安装器 regsvr32 x86/x64 各一次 | ✅ |
| C5 UI 只经 wbscore.h C ABI 交互 | ✅（stub 同签名，切换零改动） |
| C6 端点名走 config 不硬编码 | ✅（config_json 传入，界面仅显示映射文案） |
| C7 只改 pc/ui/、pc/installer/、docs/reports/BLOCK-05* | ✅ |

## 变更请求

暂无。潜在一项（第 4 条 TODO）：若电平数据需要核心上报，C5 event_json 目前无音频电平字段，联调时若确认需要，将提交契约变更请求给 lead（候选：stats 事件扩展 mic_level/spk_level 字段）。

## 给下游（BLOCK-06）的话

- 安装器验证需要干净虚拟机；WbsBridge.iss 中 BuildRoot 默认 ../out，打包前把 BLOCK-03/04 产物放齐
- UI 自动化可用 wbscore_cli 驱动核心（cmd_json 全覆盖三开关/切镜头/接管），面板断言以 §5.1 线框图为准
