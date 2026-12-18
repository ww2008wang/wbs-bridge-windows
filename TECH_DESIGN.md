# WBS Bridge（手机变电脑外设）· 技术方案设计

> 项目正式名：**WBS Bridge**，简称 **WBS BD**（代码标识 `wbsbd`）。
> 状态：✅ **设计定稿**（2026-12-12）· 上游：[REQUIREMENTS.md](REQUIREMENTS.md)（已确认，含变更记录）
> **本阶段纯设计、零实现代码**；决策方式（2026-12-12 用户澄清）：**设计方提选项+推荐，与用户对话拍板**，不单方面敲定。开工实现需用户明确指令。
> 目标系统：**Windows 10 + Windows 11 x64**（2026-12-12 用户确认扩展）× Android（基准机 Hinova ALH-BD00 / Android 11）。
> **多对话分工**：[BLOCKS.md](BLOCKS.md)（6 个功能区块任务包，blocks/ 目录）· [CONTRACTS.md](CONTRACTS.md)（接口契约 v1 已冻结，跨块边界只认它）。

---

## 0. 设计总原则（对齐需求）

1. **低延迟第一 > 稳定（不断连/自动重连）> 画质 > 美观**。
2. **零预算、全免费、免驱动签名、免测试模式、双击安装**。视频=自研 DirectShow 滤镜（普通 COM 组件）；音频=借用 VB-Audio 已签名虚拟声卡。
3. **风险前置**：生死题（必保软件能否看见 DirectShow 摄像头）在 M0b 第一个实测；不通过就停下与用户重谈，不擅自扩范围。
4. **纯本地直连**，无云、无账号、无联网依赖。
5. 新电脑未到位：M0 拆为 **M0a 手机端（可先行）** 与 **M0b PC 端（等新电脑）**。

---

## 1. 总体架构

```
┌─────────────────────────── Android 手机 (Hinova ALH-BD00 / Android 11) ───────────────────────────┐
│  极简 UI：连接状态 + 三功能独立开关(摄像头/麦克风/扬声器)，无预览(用户确认)                            │
│  前台服务(保活) + 发热降级(降帧率/分辨率)                                                            │
│                                                                                                    │
│  [摄像头] Camera2(选定镜头) → MediaCodec H.264 硬编(低延迟) ─┐                                       │
│  [麦克风] AudioRecord(VOICE_COMMUNICATION + HW AEC/NS/AGC) → Opus 编码 ─┤→ 复用/打包 → 传输层        │
│  [扬声器] 传输层 → Opus 解码 → AudioTrack(低延迟, VOICE_COMMUNICATION 用途, 作 AEC 参考) ─┘          │
│                                                                                                    │
│  传输层：LocalServerSocket(供 ADB 转发)  /  TCP Server(供 WiFi)                                     │
└───────────────────────────────────────────────┬──────────────────────────────────────────────────┘
                                                 │  USB(ADB forward, 主)  /  WiFi TCP(备)
┌────────────────────────────────────────────────┴──────────────────────────────────────────────────┐
│  PC 宿主程序 WbsBridge.exe (常驻托盘, 普通用户态进程, 64-bit)                                        │
│   · 连接管理：内置 adb.exe，track-devices 监听插拔 → 自动建链/重连；WiFi 走 IP 直连                   │
│   · 视频：收 H.264 → FFmpeg 解码(硬解优先) → 写入【命名共享内存环形缓冲】(每镜头一个通道)             │
│   · 麦克风上行：收 Opus → 解码 → WASAPI 播放到「麦克风缆 Input」                                     │
│   · 扬声器下行：WASAPI 环回采集「扬声器缆 Input」(=接管的默认播放) → Opus 编码 → 下发手机             │
│   · 默认设备接管/恢复(F3)：IPolicyConfig 设默认播放/通信设备，断开恢复原值                            │
│   · 控制 UI(为主)：切镜头 / 分辨率帧率 / 静音 / 三开关 / 状态                                         │
└───────────────┬───────────────────────────────────────────────────────────────────────────────────┘
                │ 命名共享内存(帧) + 命名事件                          │ WASAPI
┌───────────────┴──────────────────────────────┐      ┌──────────────┴───────────────────────────────┐
│  DirectShow 虚拟摄像头滤镜 DLL (x86 + x64)    │      │  借用已签名虚拟声卡(双缆, M0 实测定型)          │
│   · 每镜头一个滤镜/CLSID/友好名：               │      │   · 麦克风缆：Host 播放→Input；会议读 Output   │
│     「WBS 摄像头·后置」「WBS 摄像头·前置」(+P1) │      │   · 扬声器缆：默认播放=Input；Host 环回采集     │
│   · 注册于 VideoInputDeviceCategory            │      │   · 默认 VoiceMeeter Banana($0)，备选 A+B     │
│   · 从共享内存读帧 → 推 IMediaSample            │      └──────────────────────────────────────────────┘
│   · 支持 IAMStreamConfig / 多媒体类型           │
│   · 无手机时输出黑屏/离线帧(F7 常驻)            │      第三方软件(微信/腾讯会议/OBS/钉钉/直播伴侣)
│   · 被宿主进程加载，自身不碰 USB                │      直接枚举到上述虚拟摄像头 + 虚拟麦克风/扬声器
└──────────────────────────────────────────────┘
```

**关键解耦**：DirectShow 滤镜是被消费进程（微信.exe / obs64.exe …）**加载进其进程内**的 COM DLL，不能自己持有 USB 连接。由独立 **Host** 持链、解码、写共享内存；滤镜只读共享内存推帧（OBS VirtualCam 同款成熟做法）。多个消费者可同时读同一路画面。

---

## 2. 技术栈定版（全部经对话确认，含理由）

| 层 | 定版 | 理由 |
|---|---|---|
| 手机端语言 | **Kotlin 2.x**（UI/服务/相机/音频胶水）+ **NDK C++**（libopus JNI） | Kotlin 官方首选；Opus 用 C 库最稳 |
| 手机端 SDK | **minSdk 28 · targetSdk 30 · compileSdk 34** | 物理镜头 API 28+；基准机 Android 11；target 30 避开 Android 14 前台服务新规（自用不上架） |
| 手机相机 | **Camera2**（不用 CameraX） | 需要物理镜头 id / OutputConfiguration.setPhysicalId 细粒度控制 |
| 手机视频编码 | **MediaCodec H.264 硬编**（低延迟参数见 §4.2） | 硬编延迟最低；MJPEG 仅备选 |
| 手机音频 | **AudioRecord/AudioTrack + libopus 1.5**；HW AEC 优先，WebRTC AEC3 仅兜底 | 系统语音通路自带 AEC/NS/AGC |
| 手机 UI | ✅ **Material Components + XML，极简单页：状态卡+三开关，无预览无设置页**（用户确认） | 轻量、省内存、保活场景更稳 |
| PC 端语言 | **C++20，MSVC（VS2022 Build Tools，免费）+ CMake + vcpkg** | DirectShow 滤镜必须 C++ COM；全端单工具链；静态链接零运行库依赖 |
| PC 视频解码 | **FFmpeg 7.x（LGPL 构建，动态库）h264 + D3D11VA 硬解优先，swscale 格式转换** | 免费、硬解省 CPU |
| PC 音频 | **WASAPI（共享模式）+ libopus** | 环回采集/低延迟渲染的系统原生能力 |
| PC UI | ✅ **wxWidgets 3.2（静态链接）托盘 + 原生简洁面板**（用户确认） | 原生 Win32 观感、零运行时依赖、自带 wxTaskBarIcon |
| 虚拟摄像头 | **自研 DirectShow 推源滤镜**（strmbase：CSource/CSourceStream），**x86+x64 双版本** | 免签名免测试模式；位数必须匹配消费进程 |
| 虚拟声卡 | **VoiceMeeter Banana（$0）优先，M0b 实测延迟后定**；不达标再问用户是否 ~$5 换 VB-CABLE A+B | 零预算硬约束；双 VAIO 当两根缆 |
| USB 通道 | **ADB forward**（内置 platform-tools adb.exe） | 已确认；Win10/11 免装驱动，scrcpy 同款 |
| WiFi 备用 | 同一协议走局域网 TCP；发现用 **NSD/mDNS**，手动 IP 兜底 | 功能不缩水，允许更高延迟 |
| 安装器 | **Inno Setup 6**（免费） | 双击安装、注册滤镜、引导装声卡、设自启 |
| 构建地点 | 手机 APK：本机（Termux 工具链 + gradle）或新电脑；PC 端：**新电脑 MSVC** | PC 端编译与 M0b 实测都等新电脑 |

---

## 3. 五大技术风险：结论与依据（按杀伤力排序）

### 风险1 ⚠️ 必保软件兼容性（生死题，M0b 第一验证）

**结论**：DirectShow 路线对必保清单**大概率可行**，必须 M0b 逐个实测后才算数。

**依据**：
- OBS Virtual Camera 即 DirectShow 实现，被微信/腾讯会议/钉钉广泛识别。**微信 PC 4.0.5 官方更新日志直接出现「选择摄像头 OBS Virtual Camera」**（[微信 4.0.5 发布](http://mp.weixin.qq.com/s?__biz=MjM5NjYwMDkwMg==&mid=2649096219&idx=1&sn=72a8c3016c8a0ec53ad16593842a9421)）。
- 直播伴侣：EV 虚拟摄像头专门提供「Dshow 模式」以在直播伴侣中显示画面，说明直播伴侣接受 DirectShow（[EV 虚拟摄像头说明](https://mydown.yesky.com/pcsoft/725855648.html)）。
- 多个 DirectShow 虚拟摄像头方案声称腾讯会议/微信/钉钉/OBS 通吃（[vcam_dshow 说明](https://blog.csdn.net/peach/article/details/161503769)）。

**兼容性增强措施**：
1. **x86 + x64 双滤镜都注册**（微信/腾讯会议有 32/64 位之分，滤镜位数必须与消费进程一致）。
2. 滤镜实现 `IAMStreamConfig`、`IAMVideoControl`，支持 **NV12 / YUY2 / RGB32**（+MJPG 可选）多媒体类型。
3. 注册到 `CLSID_VideoInputDeviceCategory`，友好名清晰（「WBS 摄像头·后置/前置」）。

**M0b 验证矩阵**（最小测试图滤镜，先于一切功能；在新电脑实际系统上跑）：

| 软件 | 枚举可见 | 可选项 | 出画面 | 备注 |
|---|---|---|---|---|
| 微信视频 | ⬜ | ⬜ | ⬜ | 注意 32/64 位 |
| 腾讯会议 | ⬜ | ⬜ | ⬜ | |
| 钉钉 | ⬜ | ⬜ | ⬜ | |
| OBS | ⬜ | ⬜ | ⬜ | 基本无风险 |
| B站直播姬 / 抖音直播伴侣 | ⬜ | ⬜ | ⬜ | 可能需 Dshow 模式 |

**门禁**：若某必保软件只认内核摄像头（Media Foundation）而选不到 → **停下，按需求「兼容性风险预案」与用户重谈是否加可选测试模式驱动包，不擅自扩范围**。Chrome/Teams/Zoom 等 MF-only 软件不在保证范围。

### 风险2 ✅⚠️ 音频双通路 + AEC（策略已确认：M0b 实测后定选型）

**双缆结论**：麦克风与扬声器是两条独立音频流，**单根虚拟缆会冲突**。**必须两根独立虚拟缆**（纯软件设备，手机仍只插一根 USB 线）：
- **麦克风缆**：Host 把手机麦克风音频播放到「麦克风缆 Input」→ 会议软件选「麦克风缆 Output」当麦克风。
- **扬声器缆**：默认播放设为「扬声器缆 Input」→ Host 用 WASAPI 环回采集该 Input → 下发手机扬声器。
- 两缆彼此隔离；会议软件把麦克风送网络而非本地播放，**不构成本地反馈回环**。

**选型（用户确认：M0b 实测后再定）**：
- **方案A：VoiceMeeter Banana（$0，已签名）**——VAIO + AUX 两组虚拟 I/O 当两根缆。M0b 验证：开启驱动「Enable Loopback Streaming」后 Input→Output 能否**不跑调音台**直通（[OBS 论坛线索](https://obsproject.com/forum/threads/no-audio-from-voicemeeter.189156/)），延迟是否 ≤80ms 预算。
- **方案B：VB-CABLE A+B（~$5 捐赠，已签名）**——纯驱动、更薄更低延迟（[VB-CABLE A+B](https://shop.vb-audio.com/en/win-apps/12-vb-cable-ab.html)）。A 不达标时再问用户是否接受。

**AEC ✅：放手机端**。回声路径（手机扬声器→空气→手机麦克风）完全在手机上：
- 录音 `AudioSource.VOICE_COMMUNICATION` + `AcousticEchoCanceler` + `NoiseSuppressor` + `AutomaticGainControl`。
- 扬声器播放 `AudioTrack`、`USAGE_VOICE_COMMUNICATION`，让芯片级 AEC 拿到正确参考。
- 纯麦克风（扬声器关）用 `VOICE_RECOGNITION` 源；两者同开切 `VOICE_COMMUNICATION`。
- 硬件 AEC 不可用 → NDK **WebRTC AEC3** 兜底；会议软件自身 AEC 再兜残余。

### 风险3 ✅⚠️ USB 通道（已确认：ADB）

| 维度 | ADB forward（已选） | AOA | USB 网络共享 |
|---|---|---|---|
| 免驱动 | ✅ Win10/11 自带/自动装，无需额外驱动 | ❌ 需 libwdi 装 WinUSB，**挤占 MTP 传文件驱动**（[Udp2cal 实测踩坑](https://meta-edge.appinn.com/t/topic/97073/15)） | 改 PC 网络配置 |
| 首次配置 | 开 USB 调试 + RSA 授权（一次性，需求允许） | 装驱动 + accessory 授权 | 开 tethering |
| 插线即用 | ✅ track-devices 秒级建链（scrcpy ~1–2s） | 一般 | 需 tethering 常开 |
| 自动重连 | ✅ adb 设备状态跟踪 | 较脆 | 一般 |

**实现**：Host 内置 `adb.exe`；手机 App 内跑 `LocalServerSocket("wbsbd")`；Host `adb forward tcp:27183 localabstract:wbsbd` 后连 `127.0.0.1:27183`，得到 USB 承载的 TCP 管道（端口 27183 取 scrcpy 习惯，可配）。1080p30 H.264(~6Mbps)+音频远低于 USB2 上限。
**5 秒即用**：adb 服务常驻 + 枚举 + forward + 连接 + 首帧 ≤5s（首配除外）。**重连**：`adb track-devices` 监听，设备重现即重建 forward + 重连。⚠️ M0b 在 Hinova+新电脑实测。

### 风险4 ✅⚠️ 多镜头枚举（Android 11 / Hinova）

- `getCameraIdList()` 拿逻辑相机；`LOGICAL_MULTI_CAMERA` 用 `getPhysicalCameraIds()` 拿物理镜头（API 28+ 物理镜头可能不在 id 列表，经 `getCameraCharacteristics` + `OutputConfiguration.setPhysicalId` 访问，[Android NDK 文档](https://developer.android.google.cn/ndk/reference/group/camera)）。
- 过滤深度/纯黑白 sensor；每个可用镜头一个 DirectShow 滤镜。**MVP 保证前置+后置主摄两独立设备**；超广角/长焦/微距 P1 尽力，厂商隐藏的跳过不算失败。
- Hinova ALH-BD00（Hi nova 10）：后置 50MP 主摄 + 8MP 超广角(+可能微距/景深)，前置 32MP（[京东规格](https://item.jd.com/10040241373491.html)）。M0a 实测枚举。
- ⚠️ **并发前后双开**：API 30 `isConcurrentSessionConfigurationSupported` 判定；中端机大概率不支持。**MVP 单活跃镜头流**，两设备常驻注册，切镜头即重路由；同时双开列 P1/风险。

### 风险5 ✅⚠️ 低延迟编码

- **H.264 硬编为主，MJPEG 备选**。低延迟参数：Baseline/Main、`KEY_MAX_B_FRAMES=0`、CBR ~6Mbps@1080p30、`KEY_LATENCY=0`（Android 11+）、`KEY_I_FRAME_INTERVAL=2s` + 按需请求同步帧、支持则开 intra-refresh、`KEY_PREPEND_HEADER_TO_SYNC_FRAMES=true`（[低延迟优化参考](https://www.volcengine.com/article/3580670)）。
- PC FFmpeg D3D11VA 硬解优先，输出 NV12 入共享内存。
- **延迟预算（USB 视频）**：采集~33ms + 硬编~10–20ms + USB~5–10ms + 硬解~10–20ms + 渲染~16ms ≈ **80–120ms ≤150ms** ✅。
- **音频**：Opus 48kHz，麦克风 10ms 帧/单声道 24kbps，扬声器 20ms 帧/立体声 64kbps；小抖动缓冲(目标 40ms) ≈ **30–60ms ≤80ms** ✅；`AudioTrack` `PERFORMANCE_MODE_LOW_LATENCY`。
- **音画同步（音箱模式）**：漂移有时钟补偿兜底（§4.7），长期漂移 ≤40ms；固定管线偏移目标 ≤60ms（音频滞后方向，人眼不敏感区）。
- ⚠️ M0a/M0b 实测编码与端到端延迟。

---

## 4. 详细设计

### 4.1 代码仓库与模块结构（开工时照此落目录）

```
wbsbd/
├─ android/                      # 手机 App（Kotlin + NDK）
│  └─ app/src/main/
│     ├─ java/…/wbsbd/
│     │  ├─ ui/                  # MainActivity 状态页（单 Activity）
│     │  ├─ service/             # BridgeForegroundService（保活、三开关状态机）
│     │  ├─ camera/              # LensEnumerator / Camera2Controller
│     │  ├─ video/               # H264Encoder（MediaCodec 封装）
│     │  ├─ audio/               # MicCapture / SpeakerPlayer / AecController
│     │  ├─ net/                 # SocketServer(localabstract+TCP) / Protocol / NsdDiscovery
│     │  └─ settings/            # DataStore 本地配置（分辨率/帧率/开关/默认镜头）
│     └─ cpp/                    # libopus JNI（+可选 WebRTC AEC3）
├─ pc/
│  ├─ core/                      # C++20 静态库
│  │  ├─ transport/              # AdbManager(track-devices/forward) / TcpLink / WifiLink
│  │  ├─ video/                  # H264Decoder(FFmpeg) / ShmRingWriter / Scaler(swscale)
│  │  ├─ audio/                  # WasapiMicSink / WasapiLoopback / OpusCodec
│  │  ├─ control/                # DefaultDevice(IPolicyConfig) / Session / Stats
│  │  └─ protocol/               # Frame 打包解包 / CtrlJson
│  ├─ filter/                    # DirectShow 滤镜 DLL（同一源码编 x86+x64）
│  ├─ ui/                        # wxWidgets 托盘 + 面板
│  ├─ installer/                 # Inno Setup 脚本 + 离线资源(adb/声卡安装包)
│  └─ third_party/               # vcpkg：ffmpeg[core]/opus/wxwidgets
├─ probes/                       # M0 探针（手机探针 APK + PC 测试图滤镜）
└─ docs/                         # 本方案、协议规格、测试记录
```

### 4.2 手机端要点

- **前台服务**：`foregroundServiceType="camera|microphone|connectedDevice"`；常驻通知显示连接状态；USB 插入广播 + adb 建链双触发启动。
- **相机**：LensEnumerator 启动时枚举（逻辑+物理），上报镜头清单给 Host；Camera2Controller 按 Host 指令开选定镜头，`TEMPLATE_RECORD`，自动曝光/对焦，输出尺寸取最接近请求的 sensor 支持档。
- **编码**：§3 风险5 参数；分辨率/帧率/码率由 Host 下发；发热降级（thermal API 或温度阈值）自动 1080p30→720p30→720p15 并上报。
- **音频**：麦克风/扬声器按三开关独立启停；AEC 策略见 §3 风险2；扬声器 `AudioTrack` 低延迟模式 + 播放速度微调（§4.7）。
- **本地配置**：DataStore 只存三开关状态；镜头/分辨率/帧率全部由 PC 端控制（手机极简化，用户确认）；开关状态与 Host 双向同步，最后操作生效。

### 4.3 PC 端要点

- **单实例 Host**（互斥体）；**手动启动**（用户确认，不设开机自启）；启动后托盘常驻，关面板≠退出。
- **AdbManager**：自带 adb.exe（独立 adb server 端口 5037 冲突时改用 5038 并提示）；`track-devices` 长连接监听；设备到达→建 forward→连 socket→HELLO 握手→上线；设备消失→离线态（滤镜黑屏、音频静音、恢复默认设备）→等待重插。
- **视频**：FFmpeg 解码线程 → 每镜头一个 ShmRingWriter（三缓冲）；面板预览开启时 swscale 转 RGB 绘制（≤15fps，省 CPU）。
- **音频**：麦克风上行 = Opus 解码 → WASAPI 渲染到麦克风缆 Input；扬声器下行 = WASAPI 环回采集扬声器缆 Input → Opus 编码 → 下发。两线程独立，互不阻塞。
- **控制**：所有指令走 CTRL 通道 JSON；状态/统计 500ms 上报一次。

### 4.4 DirectShow 滤镜规格

| 项 | 规格 |
|---|---|
| 基类 | strmbase `CSource` + `CSourceStream`（推源），参考 OBS `win-dshow` / SDK PushSource |
| 设备数 | MVP 2 个：「WBS 摄像头·后置」「WBS 摄像头·前置」（显示名用户确认：中文；代码标识 wbsbd）；P1 每多一个可用镜头加一个 |
| 注册 | 各自 CLSID；`CLSID_VideoInputDeviceCategory` 实例 + FilterData；Merit=MERIT_NORMAL；安装器 regsvr32 **x86 与 x64 各注册一次** |
| 媒体类型 | 首选 **NV12**，备选 YUY2、RGB32；`IAMStreamConfig` 报告能力档：1920×1080@30/15、1280×720@30、640×480@30 |
| 帧来源 | 命名共享内存 `WBSBridge.Video.{rear|front|…}.Ring`（三缓冲+元数据：宽/高/stride/pts/seq/connected）；命名事件 `…Frame` 通知 |
| 格式适配 | 消费者请求的格式/尺寸与源不一致时，滤镜内 swscale 转换（每消费者独立，互不影响） |
| 离线行为 | 无帧超时(500ms) → 输出预置黑屏帧（GDI 绘制「WBS Bridge · 手机未连接」字样），设备仍常驻列表（F7） |
| 进程内约束 | 滤镜 DLL 只做：读共享内存、格式转换、推样本；**不做网络/adb/文件写**；崩溃隔离不影响 Host |
| 时间戳 | 用帧 pts 映射到参考时钟；无手机时按本地时钟走黑屏帧 |

### 4.5 传输协议规格（USB 与 WiFi 共用）

- **承载**：USB=adb forward 的 TCP；WiFi=局域网 TCP（同端口 27183）。MVP 全 TCP（有线可靠低延迟）；WiFi 音频若实测卡顿，M3 再加 UDP 通道（预留 type 位）。
- **帧头（20 字节，小端）**：`magic u16=0x4257("WB") · ver u8=1 · type u8 · flags u8 · seq u16 · pts_us i64 · payload_len u32 · reserved u8`。
- **type**：`0x01 HELLO · 0x02 CTRL(JSON) · 0x03 VIDEO(H.264 Annex-B) · 0x04 AUDIO_MIC(Opus) · 0x05 AUDIO_SPK(Opus) · 0x06 PING · 0x07 PONG · 0x08 STATS`。
- **CTRL 指令集（JSON）**：
  - 手机→Host：`hello{ver, model, lenses:[{id,name,facing,caps}], switches}`、`stats{enc_ms, buffer_ms, thermal, bitrate}`、`switch_changed{…}`
  - Host→手机：`set_lens{id}`、`set_video{w,h,fps,bitrate}`、`set_switch{cam,mic,spk}`、`request_keyframe`、`audio_feedback{target_buffer_ms}`、`takeover{on|off}`
- **时钟同步**：PING/PONG 每 2s，`offset = ((t1-t0)-(t3-t2))/2` 估算钟差，pts 统一折算到 Host 时钟。
- **断线判定**：心跳 3 次丢失（6s）判断链；USB 侧以 track-devices 为准更快。

### 4.6 音频路由与默认设备接管（F3）

- **设备映射（VoiceMeeter Banana 方案）**：麦克风缆=VAIO（Host 播放→「VoiceMeeter Input」；会议麦克风选「VoiceMeeter Output」）；扬声器缆=AUX（默认播放=「VoiceMeeter Aux Input」；Host 环回采集它）。UI 中显示中文映射（「手机麦克风 = VoiceMeeter Output」），不改驱动设备名（避免改注册表风险）。
- **接管**：连接且扬声器开关开 → `IPolicyConfig::SetDefaultEndpoint` 同时设 **eConsole + eCommunications** 两个默认为扬声器缆 Input；保存原值；**断开/关开关/退出 Host → 恢复原值**（Host 崩溃兜底：下次启动检测到残留接管则恢复）。
- **兜底**：IPolicyConfig 失败（Win11 变更等）→ 面板提示手动设置路径，不静默失败。
- **采样率**：全链路 48kHz；WASAPI 共享模式；缆端点格式不匹配时由 Host 重采样（FFmpeg swresample）。

### 4.7 时钟漂移与音画同步（音箱模式 ≤40ms）

- 漂移源：PC 采集时钟 vs 手机播放时钟（两台设备晶振差，~±50ppm，1 分钟可漂 ~3ms）。
- **闭环**：手机每 500ms 上报 `AudioTrack` 缓冲水位 `buffer_ms`；Host 下发目标水位 40ms；手机用 `AudioTrack.setPlaybackParams(speed)` 在 **±0.3%** 内微调播放速度（±0.3% 音调变化不可闻），把水位拉回目标 → **长期漂移有界 ≤40ms**。
- 水位越限（>120ms 或 <10ms）：快进/补帧重置到目标，面板显示「同步校正」。
- 固定管线偏移（采集+编码+传输+缓冲 ≈50–70ms，音频滞后于 PC 画面）：属可接受区（音频滞后方向人眼不敏感），不做 PC 画面延迟补偿。

### 4.8 连接管理与自动重连（F5/F6）

- **USB 状态机**：`等待设备 → 建 forward → TCP 连接 → HELLO → 上线`；任一环节失败指数退避重试（0.5s/1s/2s，封顶 5s）；track-devices 报设备消失立即转离线。
- **拔线**：滤镜 500ms 内转黑屏离线帧；音频静音；恢复默认播放设备；设备保留在列表（F7）。
- **重插**：自动走状态机，目标 **≤5s 出画面**（前提 Host 已运行——手动启动模式，用户已知悉取舍）。
- **WiFi**：NSD 发现 `_wbsbd._tcp`；面板列出可连设备，也支持手动 IP；USB 在线时 WiFi 待命，USB 断开且 WiFi 已配 → 自动切 WiFi（提示延迟更高）。
- **adb 冲突**：检测到其它 adb server（手机助手类）→ 提示并可选复用/重启 adb server。

### 4.9 三独立开关与状态同步（F8）

- 摄像头/麦克风/扬声器各自开关，**两端都可操作**，CTRL 通道即时同步，最后操作生效。
- 摄像头关：滤镜输出黑屏离线帧（设备仍在）；麦克风关：会议读到静音；扬声器关：恢复系统默认播放、手机停播。
- 开关状态持久化（两端各存本地），重连后按 Host 侧状态恢复。

---

## 5. UI 设计（✅ 已经对话确认，开工照此实现）

### 5.1 PC 端：托盘 + 单面板（✅ 用户确认：原生简洁风格，wxWidgets，约 560×680）

**托盘图标**：灰=未连接 / 绿=USB 已连 / 蓝=WiFi 已连 / 黄=降级(发热/弱网)。
**托盘右键菜单**：状态行（设备名+延迟）· 摄像头开关 · 麦克风开关 · 扬声器开关 · 打开面板 · 退出。

```
┌ WBS Bridge ─────────────────────────────────────── ─ □ ✕ ┐
│ ● USB 已连接 · Hinova ALH-BD00 · 视频 96ms / 音频 42ms    │
├──────────────────────────────────────────────────────────┤
│ 📷 摄像头                                    [开关 ● 开] │
│   镜头 [后置主摄 ▾]   分辨率 [1080p ▾]   帧率 [30 ▾]      │
│   ┌──────────────┐   虚拟设备：WBS 摄像头·后置            │
│   │  实时小预览   │   状态：推流中 · 4.2 Mbps              │
│   └──────────────┘   （预览可折叠，默认开）                │
├──────────────────────────────────────────────────────────┤
│ 🎤 麦克风                                    [开关 ● 开] │
│   电平 ▂▄▆█▆▄▂   AEC：已开启（手机硬件）                  │
│   虚拟设备：VoiceMeeter Output（手机麦克风）              │
├──────────────────────────────────────────────────────────┤
│ 🔊 扬声器                                    [开关 ● 开] │
│   已接管默认播放 → 手机扬声器   电平 ▂▄▆█▄▂               │
│   音画漂移 +6ms（自动校正中）                             │
│   [立即恢复系统默认设备]                                  │
├──────────────────────────────────────────────────────────┤
│ WiFi 备用：[扫描 ▾]  [192.168.1.2 : 27183]  [连接]        │
│ ⚙ 最小化到托盘 ☑   日志 [打开]   （手动启动，无开机自启）  │
└──────────────────────────────────────────────────────────┘
```

**交互规则**：关面板≠退出（托盘常驻）；未连接时三卡置灰但开关可预置；接管/恢复有 toast 提示；所有异常（adb 冲突、声卡缺失、接管失败）在状态栏红字+处置建议。

### 5.2 手机端：极简单页（✅ 用户确认：状态+三开关，无预览无设置页；Material，深浅色随系统）

```
┌ WBS Bridge ──────────────────────┐
│ ┌──────────────────────────────┐ │
│ │ ● USB 已连接 · 我的电脑       │ │
│ │ 视频 96ms · 音频 42ms · 34℃  │ │
│ └──────────────────────────────┘ │
│ 摄像头                [● 开]     │
│ 麦克风                [● 开]     │
│ 扬声器                [● 开]     │
│ 未连接时：显示「插上 USB 或连 WiFi」引导 │
└──────────────────────────────────┘
```

**控制以电脑端为主**：镜头/分辨率/帧率等全部在 PC 面板调；手机页只有状态+三开关。开关与 Host 冲突时最后操作生效。前台服务通知同步显示连接状态。

---

## 6. 数据流（四场景）

1. **视频会议（三功能同开）**：手机摄像头→H.264→Host→共享内存→微信选「WBS 摄像头」；手机麦克风(带AEC)→Opus→Host→麦克风缆→微信麦克风；微信扬声器输出→扬声器缆(默认播放)→Host 环回→Opus→手机扬声器(AEC 参考)。手机 AEC 消回声。
2. **直播/录制**：OBS 选「WBS 摄像头」读共享内存；可只开摄像头。
3. **手机当电脑音箱**：默认播放=扬声器缆→Host 环回→手机扬声器；断开恢复原默认设备。
4. **手机当电脑麦克风**：手机麦克风→麦克风缆→录音/语音输入软件选「VoiceMeeter Output」。

**离线/常驻(F7)**：滤镜与虚拟声卡始终在设备列表；无手机时摄像头黑屏离线帧、音频静音；连上自动出画面/声音。

---

## 7. 里程碑与测试验收

> M0 拆为 **M0a（手机端，无需电脑，可先行）** 与 **M0b（PC 端，等新电脑）**。手机探针若本机非基准机，装到 Hinova 上跑。

| 里程碑 | 内容 | 验收/门禁 |
|---|---|---|
| **M0a 手机端风险验证** | P1 镜头枚举报告；P2 MediaCodec 1080p30/720p30 低延迟编码探针（逐帧编码耗时/码率）；P3 VOICE_COMMUNICATION 录放 + HW AEC 可用性探针；P4 Opus 往返延迟探针 | 镜头清单落档；编码延迟预算成立；AEC 可用或有 AEC3 兜底 |
| **M0b PC 端风险验证**（等新电脑） | ① 测试图滤镜(x86+x64)→必保软件矩阵实测；② VoiceMeeter 双 VAIO 直通延迟实测（不达标问用户换 A+B）；③ ADB 插线耗时/带宽/重连实测；④ 端到端延迟粗测 | **生死门禁**：必保软件选不到→停下重谈；音频≤80ms、插线≤5s |
| **M1 视频通路** | 端到端虚拟摄像头；前后两设备；切镜头/分辨率帧率；USB 自动连接/重连；离线黑屏 | OBS+微信出画面，插线≤5s，拔插自动恢复 |
| **M2 音频通路** | 双通路；手机 AEC；默认设备接管/恢复；三独立开关 | 会议同开无回声；接管/恢复正常 |
| **M3 WiFi+体验** | WiFi 备用+NSD 发现；控制 UI 完善；手机轻量 UI；发热降级/保活 | WiFi 功能不缩水；1h 直播不崩 |
| **M4 集成验收** | Inno Setup 安装器；必保软件逐个实测；稳定性/同步验收 | 30min 会议无回声不断连 / 1h OBS 不掉线 / 音画漂移≤40ms / 插线≤5s |

**测量方法（定版）**：
- **视频端到端**：PC 屏显毫秒秒表 → 手机摄像头拍摄 → Host 预览窗显示虚拟摄像头画面 → 同屏截图对比秒表与预览读数差。
- **音频链路**：向麦克风缆 Input 播放咔嗒脉冲序列，从 Output 录音，互相关求偏移。
- **插线耗时**：Host 已运行前提下，脚本记录 track-devices 设备到达 → 首帧渲染，重复 10 次取最大。
- **音画漂移**：音箱模式播 30min 带闪帧标记的视频，记录缓冲水位曲线，验证有界 ≤40ms。

---

## 8. 安装与免驱动（F9）

- 视频：DirectShow 滤镜=普通 COM DLL，regsvr32 注册（x86+x64），**无需签名/测试模式**。
- 音频：安装器 bundled 引导安装 VB-Audio 官方安装包（已签名驱动）。
- USB：ADB 在 Win10/11 免额外装驱动。
- 安装器（Inno Setup）：双击 → 装 Host + 注册滤镜 + 释放 adb + 引导装声卡；**不设开机自启**（手动启动，用户确认）。自用不做签名/自动更新/多语言。
- ⚠️ Win11 若开启 **Smart App Control** 可能拦未签名 exe（自用可一次性关闭，安装器提示）；**相机隐私设置**需允许桌面应用访问相机（安装器提示检查）。

---

## 9. 依赖与工具链清单（全免费）

| 依赖 | 版本 | 用途 | 许可 |
|---|---|---|---|
| VS2022 Build Tools (MSVC) | 17.x | PC 编译 | 免费 |
| CMake / vcpkg | ≥3.28 / 最新 | 构建/依赖 | BSD / MIT |
| FFmpeg（LGPL 构建，动态库） | 7.x | 解码/swscale/swresample | LGPL-2.1+（不启用 GPL 组件） |
| libopus | 1.5.x | 音频编解码（两端） | BSD |
| wxWidgets | 3.2.x | PC UI（静态链接） | wxWindows Library Licence |
| platform-tools (adb) | 最新 | USB 隧道（随安装器分发，scrcpy 同款做法） | Android SDK License |
| Inno Setup | 6.x | 安装器 | 免费 |
| Kotlin / AGP / Gradle | 2.x / 8.5 / 8.7 | 手机构建 | Apache-2.0 |
| NDK | r27 | libopus JNI | Apache-2.0 |
| Material Components | 1.12 | 手机 UI | Apache-2.0 |
| VoiceMeeter Banana | 最新 | 双虚拟声卡（M0b 定型） | Donationware（$0 可用） |
| （兜底）WebRTC AEC3 | 按需 | 仅硬件 AEC 不可用时 | BSD |

---

## 10. Win11 兼容要点（范围已扩，M0b 一并验证）

1. DirectShow 在 Win11 完整保留，推源滤镜机制不变；Camera Frame Server 不影响 DirectShow 采集滤镜。
2. VB-Audio 现行驱动支持 Win11（含 24H2）——M0b 在新电脑实际版本验证。
3. ADB WinUSB 自动安装机制与 Win10 相同。
4. `IPolicyConfig` 设默认设备在 Win11 仍可用——M0b 验证，失败走手动兜底。
5. 相机隐私开关、Smart App Control 见 §8。

---

## 11. 决策记录（全部已拍板）

| # | 决策 | 结果 | 日期 |
|---|---|---|---|
| 1 | USB 通道 | ✅ ADB 转发 | 2026-12-11 |
| 2 | 正式名 | ✅ WBS Bridge（简称 WBS BD，`wbsbd`） | 2026-12-11 |
| 3 | 虚拟声卡 | ✅ M0b 实测后定（默认 VoiceMeeter Banana $0；不达标再问 ~$5 A+B） | 2026-12-11 |
| 4 | Windows 环境 | ✅ 用户近期购新电脑；M0b/PC 编译等到位；xiaoche 非目标机 | 2026-12-11 |
| 5 | 目标系统 | ✅ Win10 + Win11 x64 | 2026-12-12 |
| 6 | 阶段与决策方式 | ✅ 纯设计零代码；**设计方提选项+推荐，对话拍板**（用户澄清"由你来决定=你来和我对话决定"）；开工需用户明确指令 | 2026-12-12 |
| 7 | 技术定论（工程内部） | ✅ AEC 手机端 / H.264 硬编 / x86+x64 双滤镜 / 单活跃镜头流 / Kotlin 手机端 | 2026-12-12 |
| 8 | PC UI | ✅ 原生简洁面板（wxWidgets，C++ 单技术栈） | 2026-12-12 |
| 9 | 手机 UI | ✅ 极简：状态卡+三开关，无预览无设置页 | 2026-12-12 |
| 10 | 设备显示名 | ✅ 「WBS 摄像头·后置/前置」（中文）；代码标识 wbsbd | 2026-12-12 |
| 11 | 常驻方式 | ✅ 手动启动、启动后托盘常驻；「插线≤5s」以 Host 已运行为前提 | 2026-12-12 |

**遗留**：M0b 后定声卡选型；新电脑到位后确认实际系统版本与接入方式（SSH 或人工跑测试包）。

---

## 12. 参考来源

- 微信 4.0.5 官方日志出现 OBS Virtual Camera：http://mp.weixin.qq.com/s?__biz=MjM5NjYwMDkwMg==&mid=2649096219&idx=1&sn=72a8c3016c8a0ec53ad16593842a9421
- EV 虚拟摄像头 Dshow 模式（直播伴侣）：https://mydown.yesky.com/pcsoft/725855648.html
- DirectShow 虚拟摄像头兼容性：https://blog.csdn.net/peach/article/details/161503769
- OBS+微信/腾讯会议虚拟摄像头：https://www.php.cn/faq/3415497.html
- VoiceMeeter VAIO Loopback Streaming 线索：https://obsproject.com/forum/threads/no-audio-from-voicemeeter.189156/
- VB-CABLE A+B：https://shop.vb-audio.com/en/win-apps/12-vb-cable-ab.html
- VB-Audio 许可（donationware）：https://vb-audio.com/Services/licensing.htm
- AOA/libwdi 挤占 MTP 驱动踩坑：https://meta-edge.appinn.com/t/topic/97073/15
- WinUSB 自动安装：https://raw.githubusercontent.com/MicrosoftDocs/windows-driver-docs/refs/heads/staging/windows-driver-docs-pr/usbcon/automatic-installation-of-winusb.md
- scrcpy ADB 隧道：https://github.com/tango-adb/docs/blob/50203ee581f31aca77bead636a9b51c2f43d5ffe/docs/scrcpy/connect-server.mdx
- MediaCodec 低延迟：https://www.volcengine.com/article/3580670
- Camera2 物理镜头：https://developer.android.google.cn/ndk/reference/group/camera
- Hinova ALH-BD00 规格：https://item.jd.com/10040241373491.html
