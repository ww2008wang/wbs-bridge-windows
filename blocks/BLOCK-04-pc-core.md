# BLOCK-04 · PC 核心库（wbscore）+ CLI 验证台

> 承接对话必读：[REQUIREMENTS.md](../REQUIREMENTS.md) → [TECH_DESIGN.md](../TECH_DESIGN.md)（§4.3、§4.5–4.9、§3 风险2/3）→ [CONTRACTS.md](../CONTRACTS.md)（C2/C3/C5/C6/C7）→ 本包。
> 状态：待用户「开工」指令 · **代码可先写；编译与实测等新电脑** · 与 BLOCK-02/03 完全并行。

## 目标

实现 PC 宿主的全部"无 UI 内核"：连接管理、视频解码入共享内存、音频双通路路由、默认设备接管，按 CONTRACTS C5 交付 C ABI 静态库 + 无头 CLI 验证台。

## 范围（只拥有 `pc/core/`、`pc/host_cli/`、`pc/third_party/`、`docs/reports/BLOCK-04*`）

| 模块 | 要点 |
|---|---|
| `transport/AdbManager` | 内置 adb.exe 管理（5037/5038 冲突处理）；track-devices 监听；设备到达→forward tcp:27183 localabstract:wbsbd→连接→HELLO 握手；指数退避重连；拔线即离线 |
| `transport/WifiLink` | NSD 发现 `_wbsbd._tcp` + 手动 IP；同协议 TCP；USB 优先、断 USB 自动切已配 WiFi |
| `video/` | FFmpeg h264 解码（D3D11VA 优先，软解兜底）→ NV12 → 按 C3 写共享内存（每镜头一段，三缓冲无锁发布）；分辨率变更按 C3 流程 |
| `audio/` | 麦克风上行：Opus 解码→WASAPI 渲染到 mic_endpoint；扬声器下行：WASAPI 环回采集 spk_endpoint→Opus 编码→下发；48kHz；端点名走 config（C6） |
| `control/DefaultDevice` | IPolicyConfig 设 eConsole+eCommunications 默认为 spk_endpoint；保存/恢复原值；退出/崩溃残留恢复；失败发 error 事件带手动指引 |
| `control/Session` | C2 协议会话、开关状态机（最后操作生效）、audio_feedback 闭环下发、takeover 通知、STATS 汇聚 |
| `protocol/` | C2 帧打包解包（与 BLOCK-02 互为镜像，只认契约） |
| `host_cli/` | 无头验证台：命令行连接/切镜头/开关/打印统计，用于无 UI 阶段自测与 BLOCK-06 自动化 |

## M0b 实测任务（新电脑到位后，与 BLOCK-03 并行）

1. **ADB 实测**：Hinova 插线→首帧耗时（10 次取最大，目标 ≤5s）；forward 带宽压测；拔插重连。
2. **音频双缆实测**：VoiceMeeter Banana 双 VAIO 开「Enable Loopback Streaming」后不跑调音台直通延迟（咔嗒脉冲互相关法，TECH_DESIGN §7）；≤80ms 预算判定；**不达标 → 报告 lead，由 lead 问用户是否 ~$5 换 VB-CABLE A+B，不得自行购买/换方案**。
3. 默认设备接管/恢复在 Win10/Win11 实际版本验证（IPolicyConfig 可用性）。

## 工具链与交付

- C++20 / MSVC / CMake + vcpkg（ffmpeg[core] LGPL 动态、opus）；独立工程。
- 发布到 `pc/out/`：`wbscore.lib`、`include/wbscore.h`（严格按 C5）、`wbscore_cli.exe`、依赖 DLL 清单。
- `docs/reports/BLOCK-04-status.md` + `BLOCK-04-m0b-report.md`（ADB/音频/接管实测数据）。

## 验收

1. CLI 台与 BLOCK-02 App 全链路打通：HELLO→视频入共享内存（用 BLOCK-03 测试图版或自写读端验证）→麦克风/扬声器双通路出声。
2. 三开关、切镜头、分辨率下发、断线重连、默认设备接管/恢复全部可经 cmd_json 驱动并有事件回报。
3. M0b 报告三项数据齐全；音频不达标时按门禁流程上报。

## 交接指令（复制给新对话）

> 工作区：安卓手机变电脑外设。依次读 REQUIREMENTS.md、TECH_DESIGN.md、CONTRACTS.md、blocks/BLOCK-04-pc-core.md，承接 BLOCK-04。只改 pc/core/、pc/host_cli/、pc/third_party/ 与 docs/reports/BLOCK-04*，产物放 pc/out/。接口只认 CONTRACTS v1（尤其 C5 C ABI）。新电脑未到位时只写代码不编译。先向我复述范围与验收标准，确认后开工。

### 分两种情况（按当时 Windows 是否到位选开头那段）

**A. Windows 已装好 VS2022 社区版并已接入（adb/SSH）** → 用 blocks 里原话术，一路编译 + 跑 M0b 实测（ADB 插线耗时/双缆延迟/接管验证）。

**B. Windows 还没到位（当前默认）** → 粘贴下面这段（纯写码待命版）：

> 工作区：安卓手机变电脑外设。请依次读取 REQUIREMENTS.md、TECH_DESIGN.md、CONTRACTS.md、blocks/BLOCK-04-pc-core.md，承接 BLOCK-04（PC 核心库）。
>
> 当前无带 C++ 环境的 Windows 电脑，按「手机端先写码、Windows 到位再验」工作流：用本机 Termux clang 把 PC 源码完整写出并做力所能及的语法自检，严格按 CONTRACTS v1 接口，不在本机链接 .lib/.exe、不运行；只能在 Windows 验证的点（ADB 插线耗时、VoiceMeeter 双缆延迟、IPolicyConfig 接管）写成 TODO(win) 留进 docs/reports/BLOCK-04*，不要卡住。
>
> 任务：实现无 UI 内核——AdbManager（track-devices/forward tcp:27183 localabstract:wbsbd/重连退避）、WiFi TCP、FFmpeg h264 解码→CONTRACTS C3 共享内存写入、WASAPI 音频双通路（麦克风渲染到 mic_endpoint / 扬声器环回采集 spk_endpoint，端点名走 config 不硬编码）、IPolicyConfig 默认设备接管/恢复、C2 协议会话，全部按 C5 交付 C ABI 静态库 wbscore.lib + include/wbscore.h + 无头 CLI 验证台 wbscore_cli.exe。技术栈 C++20/MSVC/CMake/vcpkg(ffmpeg LGPL, opus)。
>
> 纪律：只改 pc/core/、pc/host_cli/、pc/third_party/ 与 docs/reports/BLOCK-04*；接口只认 CONTRACTS v1（尤其 C5），要改先提请求等 lead；与 BLOCK-03 完全并行、互不依赖对方代码。VoiceMeeter 直通延迟实测若不达标（日后 Windows 才测得出），停下报告 lead 由用户定夺是否 ~$5 换 VB-CABLE A+B，不得自行购买或换方案。零预算/免签名硬约束。开工前先向我复述范围与模块清单，确认后动手。现在开工。
