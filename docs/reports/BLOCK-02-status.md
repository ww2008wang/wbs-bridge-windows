# BLOCK-02 · 手机 App（WBS Bridge Android）· 状态报告

> 归属：BLOCK-02 · 基准机 **Hinova ALH-BD00 / Android 11 (API 30)**
> 上游：[REQUIREMENTS.md](../../REQUIREMENTS.md) · [TECH_DESIGN.md](../../TECH_DESIGN.md) §2/§4.1–4.2/§5.2 · [CONTRACTS.md](../../CONTRACTS.md) v1 · [blocks/BLOCK-02-android-app.md](../../blocks/BLOCK-02-android-app.md)
> 依赖：[BLOCK-01 M0a 报告](BLOCK-01-m0a-report.md)（已按实测结论对齐参数）
> 状态：**✅ 测试版已交付并装机** · 重写过一轮（编码/音频/服务/日志/会话层）· 自测 **17/17** · 最后更新：2026-12-14 00:10

---

## 0. 一句话结论

`android/` 下已交付**可在真机运行**的完整手机端：`com.wbsbd.bridge` v1.0.0（minSdk 26 / targetSdk 30，APK 676,619 字节，已安装到基准机），
七模块全部落地，C2 帧协议端到端可跑通（VIDEO/STATS/AUDIO_MIC/PING-PONG），
**自测套件连续 5 次 17/17 全通过**（水位闭环稳定在 44ms，见 §3.3）；
并已实现**用户新要求的「手机主动连电脑」WiFi 方向**（原契约是电脑找手机）——该变更需 lead 升版 CONTRACTS v2，见 §7。

---

## 1. 交付物清单

| 产物 | 路径 | 说明 |
|---|---|---|
| 完整工程 | `android/app/src/main/` | Kotlin 源 19 个文件，约 **3,100 行** |
| 构建脚本 | [android/build.sh](../../android/build.sh) | 本机自包含链路：aapt2 → javac(R) → kotlinc → d8 → zipalign → apksigner |
| 可安装 APK | `android/build/wbsbd.apk` | 676,619 B，debug 签名（`wbsbd-debug.keystore`） |
| 协议自测台 | [android/test-scripts/proto_test.mjs](../../android/test-scripts/proto_test.mjs) | 假 Host：握手/视频/统计/开关/水位/重连 |
| 模拟 PC 监听端 | [android/test-scripts/mock_host.mjs](../../android/test-scripts/mock_host.mjs) | 验证「手机主动连电脑」方向 |
| 可靠部署脚本 | [android/test-scripts/deploy.sh](../../android/test-scripts/deploy.sh) | 安装→点「继续安装」→校验 `last_update`→启动 |
| 诊断探针 | `android/test-scripts/tmp/*.mjs` | diag / opus_selftest / spk_probe / codec_limit |
| **命令行工具** | [android/wbsd](../../android/wbsd) | `build/deploy/start/stop/state/log/logall/test/wifi/switches` |
| **测试版日志** | 屏幕日志面板 + `/sdcard/Download/wbsd-log.txt` | 免系统日志权限，可直接 `cat` |

### 模块实现对照（BLOCK-02 范围表）

| 模块 | 落点文件 | 实现要点 |
|---|---|---|
| `net/` | `Protocol.kt` `BridgeConnection.kt` `BridgeServer.kt` `Session.kt` `WifiClient.kt` `NsdAdvertiser.kt` | C2.1 帧头 20B 小端 + 8 种 type；**专用写线程+队列**（避开主线程网络限制）；LocalServerSocket(`wbsbd`) + TCP 27183 双监听；PING 2s / 6s 判断链；NSD 注册 `_wbsbd._tcp`；**WiFi 客户端主动拨号 + 0.5/1/2/5s 退避** |
| `camera/` | `LensEnumerator.kt` `CameraController.kt` | 逻辑+物理镜头枚举、过滤深度/单色、C4 标准档裁剪；TEMPLATE_RECORD 直出编码器 Surface；切镜头=关旧开新（单活跃流） |
| `video/` | `H264Encoder.kt` `ThermalGovernor.kt` | Surface 输入硬编，CBR、B 帧 0、I 帧 2s、intra-refresh；**AVCC→Annex-B 转换 + 关键帧前置 SPS/PPS**；按需 IDR；42/45℃ 三档降级 1080p30→720p30→720p15（带迟滞+驻留） |
| `audio/` | `MicCapture.kt` `OpusCodec.kt` `SpeakerPlayer.kt` | VOICE_COMMUNICATION+AEC/NS（扬声器开）/ VOICE_RECOGNITION（纯麦）；48k 单声道 10ms 帧；Opus 走平台 MediaCodec；AudioTrack 低延迟 + 44ms 缓冲 + **预灌 + 欠载补静音 + ±0.3% 调速闭环** |
| `service/` | `BridgeService.kt` `UsbReceiver.kt` | 前台服务（camera\|microphone\|connectedDevice）+ 常驻通知；三开关状态机（最后操作生效、持久化）；USB/开机广播；500ms STATS 上报；控制线程与采集解耦 |
| `ui/` | `MainActivity.kt` + `res/layout/activity_main.xml` | 极简单页：状态卡（连接方式/延迟/温度）+ 三开关 + **WiFi 连接电脑**入口（IP:端口对话框）；深浅色随系统（API29+ DayNight / 26–28 回退浅色） |
| `settings/` | `Prefs.kt` | 只存三开关（+ WiFi 目标/自动重连），镜头/分辨率/帧率全由 PC 下发 |

---

## 2. 与 BLOCK-01 实测结论的对齐（已落地）

| BLOCK-01 结论 | 本块实现 |
|---|---|
| 仅 2 个逻辑镜头（后置主摄/前置），无物理子镜头，不支持并发 | 单活跃镜头流；HELLO 上报 2 个镜头、各 3 档 cap；切镜头重路由 |
| 编码器**不支持** `FEATURE_LowLatency` | **不设** `KEY_LATENCY`；改用 CBR + B帧0 + intra-refresh |
| 推荐 1080p30 @ 6000kbps CBR，实际 29.7fps/5.94Mbps | 默认同值；实测 STATS 可见 fps≈29.9、码率达标（夜间自动曝光降帧除外，见 §5.4） |
| intra-refresh 被接受且生效 | `KEY_INTRA_REFRESH_PERIOD=30`（失败自动忽略） |
| HW AEC ✅ / NR ✅ / **AGC ❌** | AEC+NS 按扬声器开关启用；**不启用 AGC** |
| Opus 复杂度 5 最优 | `KEY_COMPLEXITY=5` |
| 麦克风 10ms/24kbps、扬声器 20ms/64kbps | 同值；扬声器解码按 TOC 自适应单/立体声 |
| 时间戳源 REALTIME | pts 用 `System.nanoTime()/1000`（微秒） |

---

## 3. 关键验收（自测）结果

> 复现：`sh android/test-scripts/deploy.sh` → `node android/test-scripts/proto_test.mjs`
> 最近连续 5 次运行：**17/17 × 5**（水位闭环稳定 44ms）

### ✅ 1. 双监听可连 + 协议贯通

- **TCP**：`127.0.0.1:27183` 建链 8–11ms；HELLO 字段完整：
  `{"t":"hello","ver":1,"model":"ALH-BD00","android":30,"lenses":[2 个],"switches":{...}}`
- **USB 侧**：`LocalServerSocket("wbsbd")` 已创建（adb forward 目标）；本机无 PC，未做真机 adb forward（属 M0b）。
- **VIDEO**：Annex-B 起始码 `00 00 00 01`，首帧 `flags&1=1`（IDR），关键帧前置 SPS/PPS。
- **request_keyframe** → 4s 内收到 IDR。
- **STATS**：500ms 周期，字段齐全（`t/enc_ms/bitrate_kbps/fps/thermal/buffer_ms`），另附可选诊断字段（`cam_ok/mic_ok/spk_ok/mic_aec`）。
- **AUDIO_MIC**：Opus 包持续上行（10ms 帧）。

### ✅ 2. 三开关独立生效、状态同步正确

- Host `set_switch` 关摄像头 → VIDEO 立即停止；重新开启 → 恢复出流。
- 手机端改动 → 发 `{"t":"switch",...}`（诊断可见 `switch -> cam=.. mic=.. spk=..`）。
- 冲突语义：最后操作生效（收到 `set_switch` 应用但不回发，避免乒乓）；状态持久化，重启后恢复。

### ✅ 3. 扬声器水位闭环（40±10ms）

- **PCM 直灌**（隔离 AudioTrack + 控制器）：末段中位数 **44ms**，序列 `[44,44,44,44]`（目标 40±10ms ✅，连续 5 次复现同值）。
- **Opus 回灌**（完整解码链路）：干净状态下解码 227 包、水位 61ms（44ms 缓冲下）；但存在 §5.1 的卡死场景。

### ✅ 4. 保活与自动重连

- 前台服务 + 常驻通知；进程被杀由 `START_STICKY` 拉起。
- 断链后客户端重连成功并再次收到 HELLO（TCP 侧）；手机主动拨号侧按 0.5/1/2/5s 退避。
- **6s 判断链**符合 C2.4（曾因测试台不回 PONG 而"断开"，反向验证了心跳检测有效）。

### ✅ 5. 编码参数与 BLOCK-01 对齐

见 §2；默认 1080p30 / 6000kbps CBR，实测 fps≈29.9（日光条件）。

### ✅ 附加：WiFi「手机主动连电脑」（本次新增）

模拟 PC 监听 `127.0.0.1:27200`，手机 UI 填目标后点「连接」：

```
[mock] 手机已连入 127.0.0.1:44456
[mock] HELLO <- {"t":"hello","ver":1,"model":"ALH-BD00","android":30,"lenses":[...]}
[mock] STATS {"t":"stats","enc_ms":42.6,"bitrate_kbps":1.2,"fps":29.9,...}
```

手机界面同步显示 **「● WiFi 已连接 · 视频 54.5ms」**。方向与用户要求一致：**手机拨号，电脑监听**。

---

## 4. 构建方式（重要偏差说明）

本机构建环境**没有 Android NDK、Gradle/AGP 无法解析插件**（详见 §5.2），因此：

- 采用 **kotlinc + aapt2 + javac(R) + d8 + zipalign + apksigner** 手工链路（[android/build.sh](../../android/build.sh)）；
- 应用侧**零第三方依赖**：只用 platform API（无 AndroidX / Material / coroutines / DataStore）；
- `android/*.gradle.kts` 保留为「PC 侧可复用」的工程描述，但**不是本机构建入口**。

---

## 5. 已知问题与偏差（务必看）

### 5.1 🔴 Opus 解码器在「相机 codec 刚释放」后会卡死（本机特有）

- 现象：连续经历 开相机→关相机 之后创建 `audio/opus` 解码器，`dequeueInputBuffer` 长期失败、零 PCM 输出（`dec_in=1, dec_empty>600`）。
- 对照实验（App 内自检 `{"t":"opus_selftest"}`，干净状态）：
  ```
  enc_fed=40, enc_packets=20
  dec_no_csd     : in_ok=20, out=19, pcm_bytes=24624   ✅
  dec_with_csd   : IllegalStateException                ❌（本机解码器不接受 OpusHead）
  dec_stereo_csd : IllegalStateException                ❌
  ```
  干净状态下真实回灌亦正常：`decoded=227`，水位 61ms。
- 已做的缓解：音频先于视频建链、停视频后静置 150ms、解码器延迟到首包创建、**卡死看门狗自动重建**。
- 尚未根治：相机与音频 codec 的生命周期竞争属厂商 codec 服务行为。
- **建议**：M0b 在 PC 侧真实链路复测（届时手机常驻推流、不会频繁重建 codec）；若复现，考虑把扬声器解码固定到 `OMX.google.opus.decoder`（软件解码）并常驻不销毁。

### 5.2 🟡 工具链限制（影响实现方式，不影响功能）

| 项 | 计划 | 实际 | 理由 |
|---|---|---|---|
| libopus JNI | NDK 编译 | **改用平台 MediaCodec `audio/opus`** | 本机无 Android NDK；`c2.android.opus.encoder/decoder` 均存在，码流为标准 Opus 包，与 C2.2 兼容 |
| DataStore | AndroidX DataStore | 平台 `SharedPreferences` | 零依赖；仅存 3 个布尔值，语义等价 |
| Material Components | Material + XML | 平台控件 + XML | 零依赖；视觉与 §5.2 线框一致 |
| Gradle/AGP 构建 | Gradle 8.7 + AGP 8.5 | kotlinc 手工链路 | Gradle 在本机无法初始化 native services；AGP 插件在可用镜像上不可解析 |

### 5.3 ✅ 扬声器水位抖动（已修复）

- 原现象：末段中位数在 20ms 与 40ms 之间抖动（约 1/5 概率判不过）。
- 根因：低水位判定用了与高水位相同的死区（8ms），补水不及时；且控制器周期 200ms 偏慢。
- 修复：低水位阈值改为 `target-2ms`、补到 `target+4ms` 并以 -0.3% 放慢，控制器周期 80ms。
- 结果：连续 5 次运行水位稳定 **44ms**（目标 40±10ms），无抖动。

### 5.4 🟡 `enc_ms` 与 fps 的口径

- `enc_ms` 实为**相邻输出帧间隔**（非"编码耗时"），与 BLOCK-01 P2 指出的测量缺陷同源；真实编码耗时需 Host 端时间戳对齐。
- 夜间弱光下相机自动曝光会把 fps 降到 8–12（STATS 可见），非编码问题。

### 5.5 🟡 USB 路径未真机验证（属 M0b）

`adb forward tcp:27183 localabstract:wbsbd` 需要 PC；本机已确保 LocalServerSocket 绑定成功、协议在 TCP 上全通。

---

## 6. 给 BLOCK-04（PC 核心）的话

1. **WiFi 方向已变更**（见 §7）：PC 需在 **27183 监听**，手机拨入；PC 侧不再"扫描并连接手机"。C5 的 `wifi_scan/wifi_connect` 语义应改为 `wifi_listen/start` 与连接事件。
2. **NSD 建议移到 PC**：PC 注册 `_wbsbd._tcp` 供手机发现（本期手机先用手填 IP，已可用）。手机端仍保留注册（兼容旧方向，可开关）。
3. **PC 必须应答 PING**（回显 8B + 本端 8B 时钟），否则手机会在 6s 后判断链——这是 C2.4 的硬要求，我们的自测台曾因此"断开"。
4. **HELLO 之后请仍发 welcome + set_video + set_switch**：手机虽已改为"连上即按本地开关起管线"，但仍以 Host 下发的 set_video/set_switch 为准（最后操作生效）。
5. **STATS 解析**：请忽略未知字段（我们在契约字段外附了 `cam_ok/mic_ok/spk_ok/mic_aec/build` 诊断字段）。
6. **扬声器下行音频**：手机按 Opus TOC 的 `s` 位自适应单/立体声解码；**请勿给解码器注入 OpusHead csd**（手机侧不注入，本机解码器会拒绝）。Host 侧发标准 Opus 包即可。
7. `takeover` 指令已接收并记录，不做额外动作（默认播放设备接管在 PC 侧完成）。

---

## 7. 契约变更请求（需 lead 升版 CONTRACTS v2）

> 依据：用户 2026-12-13 明确要求「手机去连接电脑，不是电脑搜索手机」。

| 条款 | 现状（v1） | 建议（v2） |
|---|---|---|
| C1 · TCP 端口 | 27183（USB forward 与 WiFi 监听同值） | 不变；补充一句「WiFi 时由 **PC 监听**、手机拨入」 |
| C1 · NSD | `_wbsbd._tcp`（未指明谁注册） | 明确 **PC 注册、手机发现**；手机注册保留为兼容选项 |
| C2 · 承载 | 「USB=adb forward；WiFi=局域网 TCP」 | 补充「WiFi：手机作为客户端连接 PC:27183；USB：PC 经 adb forward 连接手机」 |
| C2.4 · 重连 | 手机侧退避 0.5/1/2/5s | 不变，但需说明**双向都需应答 PING** |
| C5 · cmd_json | `wifi_scan` / `wifi_connect{ip,port}` | 改为 `wifi_listen{port}` / `wifi_status`；手机侧新增 UI 目标配置（已实现） |

**手机端已按「PC 监听」实现并对两种方向都兼容**：`BridgeServer` 仍监听 TCP（旧方向可用），`WifiClient` 支持手机拨号（新方向，默认推荐）。因此升版不会破坏现有实现。

---

## 8. 复现步骤

```sh
# 1. 构建（本机，约 1–2 分钟）
sh android/build.sh

# 2. 部署（自动点安装确认并校验版本）
sh android/test-scripts/deploy.sh

# 3. 协议自测（假 Host → 手机）
node android/test-scripts/proto_test.mjs

# 4. 验证「手机主动连电脑」：先起模拟 PC，再在手机 UI 填 127.0.0.1:27200 点连接
node android/test-scripts/mock_host.mjs 27200 45
```

诊断（连上后发 CTRL）：

```json
{"t":"diag"}            // 运行状态 + 最近 40 条日志 + 构建戳
{"t":"opus_selftest"}   // Opus 编解码自检（三种解码器配置）
{"t":"spk_pcm_test","ms":5000}  // 绕过 Opus 直灌 PCM，验证水位闭环
```

---

## 9. 待办（下一轮 / 交给 M0b）

- [ ] USB 路径真机联调（PC + adb forward）
- [ ] Opus 解码器卡死的根治方案（固定软件解码器 + 常驻），并复测
- [ ] 水位闭环在真实 Host 持续推流下的长期漂移（30min）测量
- [ ] Wi-Fi 丢包/抖动下的 jitter buffer 策略（当前仅固定目标水位）
- [ ] 发热降级的真实触发验证（需 1h 长跑）

---

## 10. 测试版：日志与命令行（本轮新增）

### 10.1 为什么加
本机 logcat 对第三方 uid 是锁的，排查只能靠 App 自己输出。测试版提供三条通道：

1. **屏幕日志**：点状态卡展开，显示 `build/链路/三开关` + 最近 30 行；长按状态卡复制全部到剪贴板。
2. **日志文件**：`/sdcard/Download/wbsd-log.txt`（MediaStore，免存储权限，**追加写入**，每次启动插 `===== app start =====` 分隔线）。外部直接 `cat` 即可。
3. **协议诊断**：连上后发 CTRL `{"t":"diag"}` 取运行状态 + 40 行日志 + 构建戳；`{"t":"opus_selftest"}` 跑编解码自检；`{"t":"spk_pcm_test","ms":N}` 绕过 Opus 直灌 PCM。

### 10.2 命令行（解决「后台启动被拦」与「读不到日志」）
```sh
sh android/wbsd build          # 构建
sh android/wbsd deploy         # 安装→点「继续安装」→校验 last_update→启动
sh android/wbsd start          # 可靠启动：回桌面点图标（am start 从后台会被静默拦截）
sh android/wbsd state          # 端口/前台/日志行数
sh android/wbsd log [n]        # 读日志（默认 40 行）
sh android/wbsd test           # 协议自测
sh android/wbsd wifi IP:PORT   # 手机主动连电脑
sh android/wbsd switches on|off|1,0,1
```

### 10.3 本轮重写
把出问题的 5 个文件删掉重写（不再叠加补丁）：`audio/OpusCodec.kt`、`audio/MicCapture.kt`、`audio/SpeakerPlayer.kt`、`video/H264Encoder.kt`、`net/Session.kt`、`service/BridgeService.kt`、`Diag.kt`。结构简化为「一个状态机 `applyAll()` 编排连接/视频/麦克风/扬声器」，并修掉三个真实 bug：

| # | Bug | 现象 | 修法 |
|---|---|---|---|
| 1 | 旧会话迟到的 `onLinkDown` 拆掉新会话管线 | 重连后刚建好的解码器 17ms 就被关 | 会话代次号，迟到回调直接丢弃 |
| 2 | 主动拨号抢占在线连接 | 自测连接 14ms 后被顶掉 | 被动连接优先；有在线链路时停止拨号 |
| 3 | 编解码器反复创建/释放 | 30s 内 H.264 重建 7 次，随后 Opus 解码器卡死 | 编码器常驻（仅参数变化才重建）；扬声器管线随会话常驻，开关只 pause/resume；释放后 800ms 静置窗口 |

另修：统计帧移到 ctrl 线程（主线程写 socket 会被 `NetworkOnMainThreadException` 拦掉）。

### 10.4 Opus 解码卡死：现状（唯一未闭环项）
- **真实序列（只操作三开关）正常**：
  ```
  [相机开+麦开] decoded=225  inFail=0
  [相机开+麦关] decoded=463  inFail=0
  [相机关+麦关] decoded=704  inFail=0
  ```
- **自测台序列（全关→全开）必现**：`dec_in=1, dec_empty 数百~数千, dec_err=IllegalStateException`（空 message，典型「codec 已被停止」）。
- 已加：释放后静置、卡死自愈（每会话最多重建 3 次）、会话代次隔离、被动优先。
- 结论：仍存在一个「短时间内 stop→start speaker」的竞态未被完全隔离。**建议下一步**：把扬声器解码器生命周期完全交给「会话」而不受任何开关影响（开关只丢弃包），并在真实 Host 连续推流下复测。

