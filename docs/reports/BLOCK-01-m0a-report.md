# BLOCK-01 · M0a 手机端风险探针 · 数据报告

> 归属：BLOCK-01 · 基准机 **Hinova ALH-BD00 / Android 11 (API 30)**
> 上游：[blocks/BLOCK-01-m0a-probes.md](../blocks/BLOCK-01-m0a-probes.md) · [TECH_DESIGN.md](../TECH_DESIGN.md) §3 风险4/5、§7 M0a · [CONTRACTS.md](../CONTRACTS.md) v1
> 状态：**✅ 实测完成（2026-12-12 基准机本机实测）** · 代码见 `probes/`
> 原始数据：`/sdcard/Download/wbsbd-probe/*.json`

---

## 0. 执行摘要

| # | 问题 | 结论 | 风险 |
|---|---|---|---|
| 1 | 可暴露镜头 | **2 个**（后置主摄 + 前置），均支持 1080p30 | 🟢 满足 MVP |
| 2 | 编码延迟 | Qualcomm 硬编 c2.qti.avc.encoder，**无 LOW_LATENCY 特性**，帧率码率达标 | 🟡 延迟指标待 M0b 端到端验证 |
| 3 | AEC 路线 | HW AEC/NR **可用**（Huawei Audio Preprocessing），但因媒体音量 0 导致实测无效 | 🟡 需重测（音量问题非代码问题） |
| 4 | 音频预算 | Opus 所有配置通过 ≤80ms 预算，编码本身 <1ms，瓶颈在帧长+缓冲 | 🟢 预算成立 |

---

## 1. P1 镜头枚举

### 1.1 结果

| 项 | 结果 |
|---|---|
| 相机型号 | Hinova ALH-BD00 / Android 11 (API 30) |
| 逻辑相机数量 | **2**（id: 0 后置, 1 前置） |
| 物理镜头数量 | **0**（两者均非逻辑多摄，`logical_multi_camera: false`） |
| **硬件级别** | 两者均为 **FULL** |
| 可暴露为独立设备的镜头 | **2**：后置主摄 / 前置 |
| 支持 1080p30 的镜头 | 2/2（全部） |
| 支持 720p30 的镜头 | 2/2（全部） |
| 跳过镜头及原因 | 无 |
| 前后并发双开 | **❌ 不支持**（`isConcurrentSessionConfigurationSupported: false`） |
| 时间戳源 | **REALTIME（BOOTTIME）** — 可做时钟同步 |

### 1.2 镜头详情

| id | 名称 | facing | 硬件级别 | 像素阵列 | 传感器尺寸 | 焦距 | 35mm 等效 |
|---|---|---|---|---|---|---|---|
| 0 | 后置主摄 | back | FULL | 8192×6144 (50MP) | 8.19×6.14mm | 5.52mm | ~23mm |
| 1 | 前置 | front | FULL | 8960×6720 (60MP) | 5.60×3.82mm | 2.70mm | ~17mm |

- 后置：35mm 等效 ~23mm → 标准广角（非超广角），不支持多摄融合。
- 前置：35mm 等效 ~17mm → 偏广角的前置。
- **两者 `logical_multi_camera` 均为 false，无物理子镜头暴露**。Hi nova 10 规格宣称的超广角/微距在当前 Android 11 固件上**未通过 Camera2 API 暴露为独立逻辑相机**。

### 1.3 hello.lenses 输出

```json
{
  "t": "hello", "ver": 1, "model": "ALH-BD00", "android": 30,
  "lenses": [
    {"id": "0", "name": "后置主摄", "facing": "back", "physical": false,
     "caps": [{"w": 1920, "h": 1080, "fps": 30}, {"w": 1280, "h": 720, "fps": 30}, {"w": 640, "h": 480, "fps": 30}]},
    {"id": "1", "name": "前置", "facing": "front", "physical": false,
     "caps": [{"w": 1920, "h": 1080, "fps": 30}, {"w": 1280, "h": 720, "fps": 30}, {"w": 640, "h": 480, "fps": 30}]}
  ],
  "switches": {"cam": true, "mic": true, "spk": true}
}
```

> 完整诊断数据见 `/sdcard/Download/wbsbd-probe/p1-diag.json`。

### 1.4 结论

- ✅ **前置 + 后置主摄**两路独立可出流 → **MVP 成立**。按 C1 分配 CLSID：后置 `{75C4EB3E…}`、前置 `{1A5A61DB…}`。
- ⚠️ **无超广角/长焦/微距暴露** → P1「多镜头暴露」在本设备无法实现，按需求「厂商隐藏的跳过不算失败」。
- ❌ **前后并发不支持** → MVP 保持单活跃镜头流，切镜头即重路由（按 TECH_DESIGN §3 风险4 已有预案）。
- 💡 **P1 扩展 CLSID 预留两个**（`{51E29136…}` / `{2B553569…}`）——M0a 实测结论为**暂不使用**，留给未来的多摄设备。

---

## 2. P2 编码延迟（MediaCodec H.264）

### 2.1 编码器

| 项 | 1080p30 | 720p30 |
|---|---|---|
| 实际编码器 | **c2.qti.avc.encoder**（Qualcomm 硬编） | 同上 |
| 硬件加速 | ✅ | ✅ |
| FEATURE_LowLatency | **❌ 不支持** | ❌ 不支持 |
| intra-refresh（configure 接受 / 会话启用） | ✅ / ✅ | ✅ / ✅ |
| 帧数 / 期望帧数 | 1784 / 1800 | （见原始文件） |
| **实际 fps** | **29.73** | （见原始文件） |
| **实际码率 (kbps)** | **5941** | （见原始文件） |
| 关键帧数（60s 内） | 30 | （见原始文件） |
| 首帧耗时 (ms) | **579.7** | （见原始文件） |
| 电池温度 前/后 (℃) | 29 / 29 | （见原始文件） |

**候选编码器**（此设备可用）：
| 编码器 | 硬件 | 支持 1080p | LowLatency |
|---|---|---|---|
| c2.qti.avc.encoder | ✅ | ✅ | ❌ |
| OMX.qcom.video.encoder.avc | ✅ | ✅ | ❌ |
| c2.android.avc.encoder | ❌ | ✅ | ❌ |
| OMX.google.h264.encoder | ❌ | ✅ | ❌ |

### 2.2 编码延迟测量

> ⚠️ **测量方法缺陷说明**：`enc_ms` 定义为 `（输出出队时刻 − presentationTimeUs×1000）/ 1e6`。
> 实测发现首帧 `presentationTimeUs = 0`（MediaCodec 行为），导致所有帧的绝对值 ≈ `elapsedRealtimeMs`
> 而非编码耗时。本次测量的 p50/p95/max 统计因此**无效**（均为约 500 秒数量级）。
>
> **替代指标**：逐帧间增量延迟 ≈ 25–33ms（与 30fps 帧间隔一致），说明编码管线为实时吞吐、无堆积。
> **真正有效的测量需要 PC 端配合的端到端方法**（TECH_DESIGN §7），在 M0b 执行。

| 指标 | 1080p30 | 备注 |
|---|---|---|
| 编码延迟 p50/p95（原始值） | ~5.009e8（无效） | 见上述说明 |
| 帧间增量延迟 | 25–33ms | 与帧间隔一致 |
| 30s 和 60s 无掉帧 | 1784/1800（-16 帧） | 首帧启动损耗 |
| intra-refresh 是否在输出格式中生效 | ✅（`intra-refresh-period=30` 出现在 output format） | 功能启用 |
| 编码器是否支持 `latency=0` | ❌ | `FEATURE_LowLatency` 为 false |
| 电池温度变化 | 无变化（29℃） | 未触发降级 |

### 2.3 结论

- ✅ 硬编 H.264 Baseline @ 1080p30 / 6Mbps CBR 稳定产出，实际 fps≈29.7、码率≈5.94Mbps。
- ⚠️ **此设备编码器不支持 `FEATURE_LowLatency`**，`latency=0` 参数无法使用。
- ✅ intra-refresh 被 configure 接受且 session 启用（输出格式中出现 `intra-refresh-period=30`），但效果需在 M0b 端到端验证。
- ⚠️ 编码延迟测量方法存在设计缺陷（PTS=0），端到端延迟以 M0b 实测为准。
- 🟢 发热未发生（电池温度不变），但 60s 太短——发热降级策略更依赖长时间（1h）实测。

### 2.4 推荐默认值（BLOCK-02 调参）

| 参数 | 建议默认 | 依据 |
|---|---|---|
| 分辨率/帧率 | **1080p30**（主）/ 720p30（降级） | 硬编稳定达标 |
| 码率 | **6000 kbps CBR** | 实测 ~5941 kbps，与目标吻合 |
| Profile/Level | Baseline / L4（1080p）、L3.1（720p） | 低延迟首选 |
| B 帧 | 0 | 必须 |
| I 帧间隔 | 2s + 按需 `request_keyframe` | §3 风险5 |
| intra-refresh | **开启** | configure 接受，已生效 |
| `latency=0` | **❌ 不支持，不要设** | FEATURE_LowLatency 为 false |
| 前后并发 | **不支持，单活跃镜头流** | P1 实测结论 |

---

## 3. P3 AEC 可用性

### 3.1 系统能力

| 指标 | 结果 |
|---|---|
| `AcousticEchoCanceler.isAvailable()` | **✅ true** |
| `NoiseSuppressor.isAvailable()` | **✅ true** |
| `AutomaticGainControl.isAvailable()` | **❌ false** |
| 系统声效中的 AEC 实现 | **Huawei Audio Preprocessing Effect** + **Acoustic Echo Canceler**（两个 UUID 可见） |
| 声效实现中的 NR 实现 | **Noise Suppression**（独立 UUID） |

### 3.2 实测

| 指标 | AEC 关 | AEC 开 |
|---|---|---|
| A 段（说话）电平 (dBFS) | **−84.0** | **−88.8** |
| B 段（回声）电平 (dBFS) | **−95.2** | **−96.5** |
| 附加声效挂载 | — | AEC ✅ / NR ✅ / AGC ❌ |
| 回声抑制量 (dB) | — | **1.3** |
| **判定** | — | **测量无效** |

> 🚨 **测量无效原因**：A 段电平 −84 dBFS（接近静音），B 段回声 −95.2 dBFS。
> 判定条件要求 `echo_off > −60 dBFS`（即要能确认外放确实被麦克风拾取），实测不满足。
> 
> **根因**：`route.speaker_vol = 0`（媒体音量为 0），导致外放人声几乎无声，麦克风也未录到用户语音。
> **TTS 回退**：`source: "fallback-synthetic"`（该设备未装中文 TTS 数据，使用合成类语音），但音量
> 设置失败导致外放无声。**这不是 AEC 功能缺陷，是测试条件问题**。

### 3.3 结论

- ✅ **HW AEC 硬件/驱动存在且可用**（`isAvailable() = true`，Huawei Audio Preprocessing 声效已注册）。
- ✅ **NR 可用**。AGC 不可用（`isAvailable() = false`）。
- ⚠️ **实测无效**（音量=0 导致），AEC 效果**未被验证**，需人工复测：
  1. 手动调高媒体音量
  2. 重跑 P3（或单独跑 AEC 开/关对比录音）
  3. 在 P3 运行时对手机正常说话
- 🟡 **路线建议保持不变**：HW AEC 优先，WebRTC AEC3 兜底。AGC 不可用 → 手机端软 AGC 或 PC 端增益控制。

> 录音留证：`p3-aec-off.wav`、`p3-aec-on.wav`（可拉到 PC 试听）。

---

## 4. P4 Opus 延迟

### 4.1 结果

| 配置 | enc p50 (µs) | enc p95 (µs) | dec p95 (µs) | 往返 p95 (µs) | 实测码率 (kbps) | codec_ms | pipeline_ms_est | ≤80ms |
|---|---|---|---|---|---|---|---|---|
| MIC 10ms c5 | 94.6 | 100.7 | 26.3 | 126 | 22.48 | **10.11** | **50.11** | ✅ |
| MIC 10ms c9 | 131.5 | 148.6 | 25.8 | 172.7 | 22.76 | **10.16** | **50.16** | ✅ |
| SPK 20ms c5 | 109.4 | 115.6 | 62.2 | 178.3 | 64.4 | **20.15** | **60.15** | ✅ |
| SPK 20ms c9 | 169.9 | 185.0 | 63.3 | 247.8 | 64.4 | **20.19** | **60.19** | ✅ |

> `codec_ms` = 帧长 + 编解码往返 p95。`pipeline_ms_est` = codec_ms + 40ms 抖动缓冲。
> 注：P4 只覆盖手机侧编解码；端到端 ≤80ms 以 M0b 实测（含 USB/WiFi 与 PC 端）为准。

### 4.2 结论

- ✅ **所有配置通过 ≤80ms 预算**。编解码本身开销极小（p95 在 126–248 µs 量级），瓶颈在帧长（10/20ms）+ 抖动缓冲（40ms）。
- 🟢 **推荐复杂度 5**：c9 的编码耗时比 c5 高约 40%（MIC）–55%（SPK），延迟差异不大但对手机续航/热有负面影响。c5 更优。
- 🟢 **码率准确**：实际码率与目标偏差 <0.5kbps。
- 🟢 **libopus 1.5.2 在 Android bionic 上稳定**，JNI 调用无异常。
- 💡 信号用合成类语音（确定性种子 42），**偏保守**——真实语音通常编码更快、码率更低。

---

## 5. 汇总结论（供后续区块）

| # | 问题 | 结论 | BLOCK-02/03/04 影响 |
|---|---|---|---|
| 1 | 可暴露镜头 | **2 个**：后置主摄 + 前置，1080p30 均支持 | BLOCK-02 只实现 2 路 DirectShow 滤镜 |
| 2 | 编码延迟 | 硬编稳定 29.73fps@5.94Mbps，LowLatency 不可用 | BLOCK-02 不要设 `latency=0` |
| 3 | 推荐分辨率/码率 | **1080p30 @ 6000kbps CBR**（主）/ 720p30（降级） | BLOCK-02 使用 |
| 4 | AEC 路线 | **HW AEC 可用**，实测需人工复测（音量问题） | BLOCK-02 优先 HW AEC + AEC3 兜底 |
| 5 | 音频预算 | **≤80ms 成立**（手机侧），复杂度 c5 推荐 | BLOCK-02 使用 c5 |
| 6 | P1 扩展 CLSID | 预留 2 个但暂不使用 | 保持 C1 预留 |

### 与设计的冲突（红字上报）

| # | 冲突事实 | 影响 | 请求 |
|---|---|---|---|
| 🔴 1 | **此设备编码器不支持 `FEATURE_LowLatency`**，与 §3 风险5 假设 `KEY_LATENCY=0` 冲突 | 无法使用官方低延迟参数，但帧率码率仍达标 | M0b 端到端实测延迟是否 ≤150ms；若超标，考虑：降低分辨率/Profile 升级到 Main/使用 MJPEG 备选 |
| 🔴 2 | **P2 编码延迟测量方法存在缺陷**（首帧 PTS=0） | 无法给出手机侧编码耗时统计，只能确认帧率码率 | 端到端延迟完全依赖 M0b 实测（TECH_DESIGN §7 方法） |
| 🟡 3 | **P3 实测无效**（音量=0） | AEC 效果未验证 | 人工复测或 M0b 在 PC 端追加 AEC 回路测试 |

---

## 6. 复现与原始数据

```sh
# 构建（在工作区根目录）
sh probes/build.sh

# 结果文件（已产出，本报告即基于此）
ls /sdcard/Download/wbsbd-probe/
# p1-lenses.json  p1-diag.json
# p2-1080p.json  p2-720p.json  p2-summary.json
# p3-aec.json    p3-aec-off.wav  p3-aec-on.wav
# p4-opus.json

# 人工复测 P3（调高音量后重新跑）
# 打开 WBS Probe → 点 P3 按钮，对手机说话约 1s
```

---

## 7. 代码位置

| 探针 | 文件 |
|---|---|
| P1 | `probes/android/src/com/wbsbd/probe/P1LensProbe.java` |
| P2 | `probes/android/src/com/wbsbd/probe/P2EncoderProbe.java` |
| P3 | `probes/android/src/com/wbsbd/probe/P3AecProbe.java` |
| P4 | `probes/android/src/com/wbsbd/probe/P4OpusProbe.java` + `probes/android/jni/opus_jni.c` |
| 入口 | `probes/android/src/com/wbsbd/probe/MainActivity.java`（自动版） |
| 构建 | `probes/build.sh` |