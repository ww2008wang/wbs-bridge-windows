#!/usr/bin/env python3
"""
longrun_monitor.py — 长稳监控（成功标准 1/2/3：30min 会议 / 1h 直播 / 音画漂移）

角色：旁路观察者。启动 wbscore_cli（或直接读 C5 事件），记录：
  - state 事件：link 变化（usb/wifi/offline），断连时刻与恢复耗时
  - stats 事件：fps/bitrate/thermal/buffer_ms 时间序列（每 500ms 一条）
  - takeover 事件：接管/恢复
  - error 事件：全部记录

产出：
  monitor-<stamp>.csv   时序数据（t,link,fps,bitrate,thermal,buffer_ms,up_ms,down_ms）
  monitor-<stamp>.log   事件流水（断连/错误/接管）
  终端汇总：断连次数、最大恢复耗时、fps 低于阈值的时长、buffer_ms 超限次数
            （音画漂移有界性以 buffer_ms 曲线判定，目标长期 ≤40ms，
             越限 >120ms 或 <10ms 计一次"快进/补帧"事件）

运行（新电脑）：
  python longrun_monitor.py --minutes 60 --cli "wbscore_cli.exe"
  # 或旁路模式（Host 已由 UI 启动，仅订阅事件文件）：
  python longrun_monitor.py --minutes 60 --events-named-pipe \\.\pipe\wbscore_events

说明：wbscore_cli 的事件走 stderr "[event] {json}"，本脚本以子进程方式
启动并逐行解析；若 UI 主程序在跑，改用命名管道模式（TODO(win): 核心库
需提供事件管道输出选项，若无则此模式跳过，仅用 cli 子进程模式）。

依赖：仅标准库。
"""

import argparse
import csv
import json
import re
import subprocess
import sys
import time
from datetime import datetime
from pathlib import Path

EVENT_RE = re.compile(r"\[event\]\s*(\{.*\})\s*$")

BUFFER_TARGET_MS = 40
BUFFER_HI_MS = 120
BUFFER_LO_MS = 10


class Monitor:
    def __init__(self, outdir: Path):
        stamp = datetime.now().strftime("%Y%m%d-%H%M%S")
        outdir.mkdir(parents=True, exist_ok=True)
        self.csv_path = outdir / f"monitor-{stamp}.csv"
        self.log_path = outdir / f"monitor-{stamp}.log"
        self.csv_f = open(self.csv_path, "w", newline="", encoding="utf-8")
        self.csv_w = csv.writer(self.csv_f)
        self.csv_w.writerow(["t_rel_s", "link", "fps", "bitrate_kbps",
                             "thermal", "buffer_ms", "up_ms", "down_ms"])
        self.log_f = open(self.log_path, "a", encoding="utf-8")

        self.t0 = time.monotonic()
        self.link = "offline"
        self.link_since = self.t0
        self.disconnects = 0
        self.max_recover_s = 0.0
        self.low_fps_seconds = 0.0
        self.buffer_violations = 0
        self._last_stats_t = self.t0

    def log(self, msg: str):
        line = f"[{time.monotonic() - self.t0:8.1f}s] {msg}"
        print(line, flush=True)
        self.log_f.write(line + "\n")
        self.log_f.flush()

    def on_event(self, j: dict):
        t = j.get("t")
        now = time.monotonic()

        if t == "state":
            new_link = j.get("link", "offline")
            if new_link != self.link:
                dur = now - self.link_since
                if self.link in ("usb", "wifi") and new_link == "offline":
                    self.disconnects += 1
                    self.log(f"断连（{self.link}→offline），在线时长 {dur:.1f}s")
                elif self.link == "offline" and new_link in ("usb", "wifi"):
                    self.max_recover_s = max(self.max_recover_s, dur)
                    self.log(f"恢复（offline→{new_link}），耗时 {dur:.1f}s")
                self.link = new_link
                self.link_since = now

        elif t == "stats":
            fps = float(j.get("fps", 0) or 0)
            buf = float(j.get("buffer_ms", 0) or 0)
            row = [f"{now - self.t0:.2f}", self.link, fps,
                   j.get("bitrate_kbps", ""), j.get("thermal", ""),
                   buf, j.get("up_ms", ""), j.get("down_ms", "")]
            self.csv_w.writerow(row)

            dt = now - self._last_stats_t
            self._last_stats_t = now
            if fps and fps < 20.0:
                self.low_fps_seconds += dt
            if buf and (buf > BUFFER_HI_MS or buf < BUFFER_LO_MS):
                self.buffer_violations += 1
                self.log(f"buffer_ms 越限: {buf:.0f}ms "
                         f"(目标 {BUFFER_TARGET_MS}ms, 界 [{BUFFER_LO_MS},{BUFFER_HI_MS}])")

        elif t == "error":
            self.log(f"ERROR {j.get('code')}: {j.get('msg')} "
                     f"hint={j.get('hint', '')}")

        elif t == "takeover":
            self.log(f"takeover on={j.get('on')} prev={j.get('prev', '')}")

        elif t == "switch":
            self.log(f"switch cam={j.get('cam')} mic={j.get('mic')} "
                     f"spk={j.get('spk')}")

    def summary(self):
        total = time.monotonic() - self.t0
        self.log("=== 汇总 ===")
        self.log(f"总时长: {total/60:.1f} min")
        self.log(f"断连次数: {self.disconnects}")
        self.log(f"最大恢复耗时: {self.max_recover_s:.1f}s (目标 ≤5s)")
        self.log(f"fps<20 累计: {self.low_fps_seconds:.0f}s")
        self.log(f"buffer 越限次数: {self.buffer_violations} "
                 f"(音画漂移有界性判据)")
        verdict = (self.disconnects == 0 and self.max_recover_s <= 5.0
                   and self.buffer_violations == 0)
        self.log(f"结论: {'✅ PASS' if verdict else '❌ FAIL（见上）'}")
        self.csv_f.close()
        self.log_f.close()
        print(f"\nCSV: {self.csv_path}\nLOG: {self.log_path}")


def run_cli_mode(mon: Monitor, cli_cmd: str, minutes: float):
    # 复查修复 2026-12-19：旧版 stdin 未接管（没 pipe），CLI 收不到
    # "start" 命令 → 核心永不启动，监控空转。现 pipe stdin 并主动下发。
    proc = subprocess.Popen(cli_cmd.split(),
                            stdin=subprocess.PIPE,
                            stdout=subprocess.DEVNULL,
                            stderr=subprocess.PIPE,
                            text=True, encoding="utf-8", errors="replace")
    try:
        proc.stdin.write("start\n")
        proc.stdin.flush()
    except (OSError, ValueError) as e:
        mon.log(f"无法向 CLI 写入 start: {e}")

    deadline = time.monotonic() + minutes * 60
    mon.log(f"监控 {minutes} 分钟（cli 子进程模式）…")
    try:
        for line in proc.stderr:
            if time.monotonic() > deadline:
                break
            m = EVENT_RE.search(line)
            if m:
                try:
                    mon.on_event(json.loads(m.group(1)))
                except json.JSONDecodeError:
                    mon.log(f"坏 JSON: {line.strip()[:120]}")
    except KeyboardInterrupt:
        mon.log("手动中断")
    finally:
        try:
            proc.stdin.write("quit\n")
            proc.stdin.flush()
        except (OSError, ValueError):
            pass
        proc.terminate()
        try:
            proc.wait(timeout=5)
        except subprocess.TimeoutExpired:
            proc.kill()


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--minutes", type=float, default=60)
    ap.add_argument("--cli", default="wbscore_cli.exe",
                    help="wbscore_cli 可执行文件（子进程模式）")
    ap.add_argument("--outdir", default="../docs/test-records",
                    help="输出目录")
    args = ap.parse_args()

    mon = Monitor(Path(args.outdir))
    run_cli_mode(mon, args.cli, args.minutes)
    mon.summary()


if __name__ == "__main__":
    main()
