# BLOCK-02 · 手机 App（WBS Bridge Android）

> 承接对话必读：[REQUIREMENTS.md](../REQUIREMENTS.md) → [TECH_DESIGN.md](../TECH_DESIGN.md)（§2、§4.1/4.2、§5.2）→ [CONTRACTS.md](../CONTRACTS.md)（C1/C2/C6/C7）→ 本包。
> 状态：待用户「开工」指令 · **无需电脑，本机可构建 APK** · 与 BLOCK-01 可并行（参数先用设计默认值，报告出来后调）。

## 目标

交付完整手机 App：手机成为摄像头/麦克风/扬声器三合一外设端，USB(ADB) 与 WiFi 双通道，极简 UI。

## 范围（只拥有 `android/`）

包名 `com.wbsbd.bridge`；minSdk 28 / targetSdk 30 / Kotlin + NDK(libopus)。

| 模块 | 要点 |
|---|---|
| `net/` | LocalServerSocket("wbsbd") + TCP 27183 双监听；CONTRACTS C2 帧协议完整实现（打包/解包/HELLO/CTRL/PING/STATS）；NSD 注册 `_wbsbd._tcp`；断线退避重连 |
| `camera/` | LensEnumerator（逻辑+物理镜头，过滤深度/黑白）；Camera2Controller 按 set_lens/set_video 开流，TEMPLATE_RECORD |
| `video/` | MediaCodec H.264 低延迟（C2 参数）；按需 IDR；发热降级 1080p30→720p30→720p15 并上报 |
| `audio/` | MicCapture（VOICE_COMMUNICATION + AEC/NS/AGC；纯麦克风用 VOICE_RECOGNITION）；SpeakerPlayer（AudioTrack 低延迟 + USAGE_VOICE_COMMUNICATION + ±0.3% 速度微调闭环，目标水位听 audio_feedback）；Opus JNI |
| `service/` | BridgeForegroundService（camera\|microphone\|connectedDevice）；三开关状态机；USB 插入广播触发；常驻通知显示状态 |
| `ui/` | **极简单页**（TECH_DESIGN §5.2 线框图）：状态卡 + 三开关，无预览无设置页；深浅色随系统 |
| `settings/` | DataStore 只存三开关；镜头/分辨率/帧率由 PC 下发 |

## 明确不做

PC 端任何代码；预览窗；美颜/录制；账号/云；targetSdk 34 适配（本期不需要）。

## 关键验收（自测）

1. 双监听可连：本机 `adb forward tcp:27183 localabstract:wbsbd` 后，用脚本/nc 完成 HELLO→welcome→set_video→收到 VIDEO/STATS 帧（无 PC 正式 Host 时用自写最小测试脚本，放 `android/test-scripts/`）。
2. 三开关独立生效且状态同步正确（最后操作生效）。
3. 扬声器闭环：模拟 audio_feedback 下水位收敛到 40±10ms。
4. 前台服务杀后台不死；拔线/断 WiFi 自动重连。
5. 编码参数与 BLOCK-01 报告对齐（报告未出先用默认 1080p30/6Mbps）。

## 交付物

`android/` 完整工程 + 可安装 APK + `docs/reports/BLOCK-02-status.md`（进度/产物/问题/契约变更请求/给 BLOCK-04 的话：实测行为偏差）。

## 交接指令（复制给新对话）

> 工作区：安卓手机变电脑外设。依次读 REQUIREMENTS.md、TECH_DESIGN.md、CONTRACTS.md、blocks/BLOCK-02-android-app.md，承接 BLOCK-02。只改 android/ 与 docs/reports/BLOCK-02*。接口只认 CONTRACTS v1，要改先提请求等 lead。先向我复述范围与验收标准，确认后开工。
