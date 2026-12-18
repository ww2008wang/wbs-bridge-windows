# BLOCK-06 状态报告 · 集成验收（M1–M4）

> 最后更新：2026-12-19（lead 全量复查修订）
> **复查注记 2026-12-19**：lead 复查发现本块 3 处问题（致命 1：protocol_conformance.py 连接方向反了——Host 才是 TCP 客户端，脚本改为默认 listen 假手机模式；中低 2：longrun_monitor.py stdin 未接管 start 发不进 / audio_latency_click.py 死代码），已全部修复，详见 [REVIEW-windows-code-2026-12-19.md](REVIEW-windows-code-2026-12-19.md)。
> 目录所有权：tests/ · docs/test-records/ · docs/reports/BLOCK-06*
> 状态：**测试套件已就绪，实测全部待 Windows + 基准机在位**（TODO(win)）

## 进度概览

| 交付物 | 状态 | 说明 |
|------|------|------|
| tests/README.md | ✅ | 套件总览 + M1→M4 运行顺序 + 记录规范 |
| adb_replug_timing.ps1 | ✅ | 插线→首帧计时 ×10 取最大（共享内存 connected 轮询，PowerShell 零依赖） |
| protocol_conformance.py | ✅ | C2 一致性 8 项（P1–P8：帧头/HELLO 应答/PING-PONG/心跳断链/未知指令/非法帧/STATS 周期/开关终态） |
| longrun_monitor.py | ✅ | 长稳监控：断连计数/恢复耗时/fps 低谷/buffer 越限（漂移有界判据），CSV+LOG 落盘 |
| audio_latency_click.py | ✅ | 咔嗒互相关：cable 模式（声卡直通，M0b 门禁）+ e2e 模式（全链路），超 80ms 提示上报 lead |
| video_latency_stopwatch.md | ✅ | 毫秒秒表法人工步骤 + 10 轮记录表 |
| compat_matrix.md | ✅ | 三张矩阵：视频 6 软件 / 音频 4 软件 / 三功能同开 2 软件 + 门禁判定区 |
| docs/test-records/ | ⏳ | 空目录就位，实测后按 <日期>-<项目>/ 三件套（数据+截图+结论）归档 |

## 与成功标准的映射

| 需求成功标准 | 覆盖脚本/模板 | 判据 |
|---|---|---|
| 1. 30min 会议无回声不断连 | longrun_monitor.py + compat_matrix 矩阵三 | 断连=0，回声人工确认 |
| 2. 1h OBS 直播不崩 | longrun_monitor.py（--minutes 60） | 断连=0，fps<20 累计=0，thermal 记录 |
| 3. 音箱模式漂移 ≤40ms | longrun_monitor.py buffer_ms 曲线 | 越限（>120/<10ms）次数=0 |
| 4. 插线 ≤5s ×10 次 | adb_replug_timing.ps1 | 最大 FirstFrameMs ≤5000 |
| 视频 ≤150ms | video_latency_stopwatch.md | 10 轮最大 ≤150 |
| 音频 ≤80ms | audio_latency_click.py | max ≤80；cable 模式不过 → 声卡选型上报 |
| 必保软件兼容 | compat_matrix.md | 矩阵一 6/6（门禁）；矩阵二/三记录 |

## 运行前提（依赖链）

1. BLOCK-03/04/05 产物在 Windows 编译通过并放入 `pc/out/`
2. BLOCK-03 M0b 生死门禁先行通过（矩阵一）——不过则本块全部暂停
3. 基准机 Hinova ALH-BD00 + BLOCK-02 APK 在位
4. Python 3.10+（protocol/longrun）；`pip install sounddevice numpy`（audio_latency）；PowerShell 5.1+ 系统自带（replug）
5. protocol_conformance.py 需要 Host 侧把 C2 端口暴露给测试进程——USB forward 场景直接连 127.0.0.1:27183 即可（脚本扮演假手机）

## TODO(win) 清单

1. M0b 门禁：compat_matrix.md 矩阵一全量执行（BLOCK-03 阶段一测试图滤镜）
2. adb_replug_timing.ps1 实机跑通（共享内存名与 BLOCK-04 ShmWriter 对齐：WBSBridge.Video.rear.Ring）
3. protocol_conformance.py 对真 Host 执行；P7 注意 STATS 方向（手机→Host），必要时改在手机端跑
4. audio_latency_click.py cable 模式（声卡选型门禁数据，交 lead）
5. M1→M4 按 tests/README.md 顺序全量执行，记录归档 docs/test-records/
6. longrun_monitor.py 的命名管道模式：需 BLOCK-04 核心提供事件管道输出（若无，用 cli 子进程模式即可，不提契约变更）

## Bug 清单（实测后填写，交 lead 转派）

| # | 现象 | 复现步骤 | 严重级 | 归属区块 | 状态 |
|---|---|---|---|---|---|
| — | （暂无——尚未实测） | | | | |

## 契约变更请求

暂无。
