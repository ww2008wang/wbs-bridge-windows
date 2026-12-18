# BLOCK-01 · M0a 手机端风险探针

> 承接对话必读：[REQUIREMENTS.md](../REQUIREMENTS.md) → [TECH_DESIGN.md](../TECH_DESIGN.md)（§3 风险4/5、§7 M0a）→ [CONTRACTS.md](../CONTRACTS.md)（C7 所有权）→ 本包。
> 状态：待用户「开工」指令 · **无需电脑，本机可全程完成** · 预计工作量最小，最先交付。

## 目标

用四个独立小探针 APK（或一个探针 App 四个页签）在基准机上实测，把设计里的假设变成数据，产出报告供 BLOCK-02/03/04 调参。**探针代码不进正式 App。**

## 范围（只拥有 `probes/` 与 `docs/reports/BLOCK-01*`）

| 探针 | 内容 | 输出指标 |
|---|---|---|
| P1 镜头枚举 | Camera2 `getCameraIdList` + `LOGICAL_MULTI_CAMERA`/`getPhysicalCameraIds`；每镜头 facing/能力档/是否彩色可用 | 镜头清单 JSON（直接按 CONTRACTS C2.3 hello.lenses 格式）+ 哪些可暴露为独立设备 |
| P2 编码延迟 | MediaCodec H.264，参数按 TECH_DESIGN §3 风险5（Baseline/CBR/无B帧/KEY_LATENCY=0）；1080p30 与 720p30 各跑 60s | 逐帧编码耗时分布（p50/p95/max）、实际码率、首帧耗时、是否支持 intra-refresh |
| P3 AEC 可用性 | `AcousticEchoCanceler.isAvailable()`；VOICE_COMMUNICATION 录音 + USAGE_VOICE_COMMUNICATION 播放回环；扬声器外放一段人声再录，对比开关 AEC 的录音 | HW AEC 有无/效果主观+能量对比结论；不可用则标记「需 AEC3 兜底」 |
| P4 Opus 延迟 | libopus 48kHz 编解码往返（10ms/20ms 帧） | 单帧编/解码耗时，验证 ≤80ms 音频预算 |

## 环境

- 基准机 Hinova ALH-BD00 / Android 11。**若本对话所在手机非基准机**：构建 APK 后交用户在基准机安装跑，回收报告。
- 本机构建：Termux 工具链 + gradle（AGENTS.md 有 android.jar 与 d8 路径）；minSdk 28 / target 30。
- 权限：相机/录音运行时授权；探针不做前台服务（短时运行即可）。

## 交付物与验收

1. `probes/` 源码 + 可安装 APK。
2. `docs/reports/BLOCK-01-m0a-report.md`：四探针数据表 + 结论：
   - 可暴露镜头清单（前后保底，其余尽力，隐藏镜头跳过不算失败）；
   - 编码延迟是否支撑视频 ≤150ms 预算，给出推荐分辨率/码率默认值；
   - AEC 路线判定（HW 可用 / 需 AEC3）；
   - 音频预算判定。
3. `docs/reports/BLOCK-01-status.md`（进度/问题/契约变更请求）。

**验收**：报告四项齐全、数据可复现（附测量方法）；若发现与设计冲突的事实（如编码延迟超标），在报告中标红并提契约/方案变更请求，不擅自改设计。

## 交接指令（复制给新对话）

> 工作区：安卓手机变电脑外设。依次读 REQUIREMENTS.md、TECH_DESIGN.md、CONTRACTS.md、blocks/BLOCK-01-m0a-probes.md，承接 BLOCK-01。只改 probes/ 与 docs/reports/BLOCK-01*。先向我复述范围与验收标准，确认后开工。
