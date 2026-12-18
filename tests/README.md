# BLOCK-06 · 集成验收测试套件

> 归属：BLOCK-06（tests/ · docs/test-records/ · docs/reports/BLOCK-06*）
> 前提：**Windows 新电脑 + Hinova ALH-BD00 同时在位**，BLOCK-02/03/04/05 产物已装。
> 本套件只写不跑（手机端写码阶段）；每项脚本头部注明运行环境与用法。

## 脚本清单

| 脚本 | 用途 | 运行环境 | 对应验收项 |
|---|---|---|---|
| `adb_replug_timing.ps1` | 插线→首帧计时，重复 10 次取最大 | Windows PowerShell 5.1+（系统自带） | 成功标准 4（≤5s） |
| `protocol_conformance.py` | C2 协议一致性：假手机端连 Host，校验帧头/JSON 字段 | Windows + Python 3.10+（或本机模拟） | M1/M2 协议层 |
| `longrun_monitor.py` | 长稳监控：订阅 C5 事件流 1h，记录断连/降级/漂移 | Windows + Python 3.10+ | 成功标准 1/2/3 |
| `audio_latency_click.py` | 咔嗒脉冲互相关测音频链路延迟（≤80ms） | Windows + Python 3.10+（需 sounddevice） | M2 音频延迟 |
| `video_latency_stopwatch.md` | 视频端到端延迟测量步骤（人工，毫秒秒表法） | 人工 + 截图 | M1 视频延迟（≤150ms） |
| `compat_matrix.md` | 必保软件兼容矩阵记录模板（五软件×三功能） | 人工 | M0b 门禁复测 + M4 |

## 运行顺序（M1→M4）

1. **M1 视频**：`adb_replug_timing.ps1` → `video_latency_stopwatch.md` → OBS/微信出画面人工确认
2. **M2 音频**：`audio_latency_click.py` → 会议实弹（30min，`longrun_monitor.py` 全程挂后台）
3. **M3 WiFi**：拔 USB → `longrun_monitor.py`（WiFi 模式 1h）
4. **M4 总验收**：干净虚拟机装 Inno Setup 包 → `compat_matrix.md` 全组合 → 四条成功标准逐条出记录

## 记录规范

- 每项测试的原始输出存 `docs/test-records/<日期>-<项目名>/`（数据 + 截图 + 结论三件套）
- 发现 bug **不修**，写进 `docs/reports/BLOCK-06-status.md` bug 清单（归属区块/复现步骤/严重级），交 lead 转派
- 结论只用 ✅ / ❌ / ⚠️（部分通过），不写模糊措辞
