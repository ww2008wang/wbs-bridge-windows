#!/usr/bin/env python3
"""
audio_latency_click.py — 音频链路延迟测量（咔嗒脉冲互相关法，目标 ≤80ms）

方法（TECH_DESIGN §7 定版）：
  1. 向「麦克风缆 Input」（VoiceMeeter Input）播放一串咔嗒脉冲（已知时刻）；
  2. 同时从「麦克风缆 Output」（VoiceMeeter Output）录音；
  3. 互相关求播放序列与录音序列的偏移 → 链路延迟。

  两条通路分别测：
    A. 虚拟声卡直通（Host→Input，录 Output）：验证 VoiceMeeter
       「Enable Loopback Streaming」直通延迟（M0b 声卡选型门禁，≤80ms）；
    B. 全链路（手机麦克风采声→Host→Input，录 Output）：验证 C2 音频通路。

依赖：pip install sounddevice numpy
运行（新电脑）：
  python audio_latency_click.py --mode cable   # A：虚拟声卡直通
  python audio_latency_click.py --mode e2e     # B：全链路（需手机在场）
  可选：--play "VoiceMeeter Input" --rec "VoiceMeeter Output" --clicks 8

输出：每次咔嗒的延迟估计 + 均值/最大 + PASS/FAIL；原始波形存 .npz。
TODO(win): M0b 实测，A 模式结果决定声卡选型（不达标 → 报告 lead）。
"""

import argparse
import sys
import time
from pathlib import Path

try:
    import numpy as np
    import sounddevice as sd
except ImportError:
    print("需要依赖: pip install sounddevice numpy")
    sys.exit(90)

SR = 48000          # C6：全链路 48kHz
CLICK_LEN_MS = 2    # 单个咔嗒 2ms（宽频、易相关）
GAP_MS = 500        # 咔嗒间隔
LATENCY_BUDGET_MS = 80


def make_click(n_samples: int) -> np.ndarray:
    """2ms 宽带咔嗒：线性 chirp 20Hz→20kHz，幅度 0.8"""
    t = np.arange(n_samples) / SR
    f0, f1 = 20.0, 20000.0
    phase = 2 * np.pi * (f0 * t + (f1 - f0) * t * t / (2 * t[-1]))
    env = np.hanning(n_samples)
    return (0.8 * np.sin(phase) * env).astype(np.float32)


def build_play_stream(n_clicks: int):
    """生成播放序列（单声道 float32），返回 (波形, 各咔嗒起始采样点)"""
    click = make_click(int(SR * CLICK_LEN_MS / 1000))
    gap = int(SR * GAP_MS / 1000)
    lead = int(SR * 0.5)  # 前置 0.5s 静音
    total = lead + n_clicks * (len(click) + gap)
    wave = np.zeros(total, dtype=np.float32)
    marks = []
    pos = lead
    for _ in range(n_clicks):
        wave[pos:pos + len(click)] = click
        marks.append(pos)
        pos += len(click) + gap
    return wave, marks


def find_clicks(rec: np.ndarray, click: np.ndarray, threshold: float = 0.15):
    """在录音里互相关定位每个咔嗒的到达采样点"""
    corr = np.correlate(rec[:, 0] if rec.ndim > 1 else rec,
                        click, mode="full")
    corr = np.abs(corr) / (np.max(corr) + 1e-12)
    peaks = []
    min_dist = int(SR * GAP_MS / 2000)  # 半间隔内不重复计
    i = 0
    while i < len(corr):
        if corr[i] > threshold:
            # 局部极大
            j = i
            while j + 1 < len(corr) and corr[j + 1] >= corr[j]:
                j += 1
            peaks.append(j - len(click) + 1)
            i = j + min_dist
        else:
            i += 1
    return peaks


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--mode", choices=["cable", "e2e"], default="cable",
                    help="cable=虚拟声卡直通(A)；e2e=手机全链路(B)")
    ap.add_argument("--play", default="VoiceMeeter Input",
                    help="播放设备友好名")
    ap.add_argument("--rec", default="VoiceMeeter Output",
                    help="录音设备友好名")
    ap.add_argument("--clicks", type=int, default=8)
    ap.add_argument("--outdir", default="../docs/test-records")
    args = ap.parse_args()

    print("可用设备：")
    print(sd.query_devices())
    print(f"\n模式: {args.mode} | 播放: {args.play} | 录音: {args.rec}")

    wave, marks = build_play_stream(args.clicks)
    click = make_click(int(SR * CLICK_LEN_MS / 1000))
    rec_len = len(wave) + int(SR * 0.5)  # 多录 0.5s 尾巴

    print(f"播放 {args.clicks} 个咔嗒（{len(wave)/SR:.1f}s），同步录音…")
    rec = sd.playrec(wave, samplerate=SR, channels=1,
                     device=None,  # 由 --play/--rec 名字映射（见下）
                     input_mapping=[1], output_mapping=[1],
                     blocking=False)
    # sounddevice 的 playrec 单设备双工；虚拟声卡直通需要两个设备时，
    # 改用两条流 + 时钟对齐。简化：cable 模式下 VoiceMeeter 的
    # Input/Output 是同驱动双端点，用 --play 做输出设备、--rec 做输入设备：
    sd.stop()
    out_dev = sd.query_devices(kind="output")
    in_dev = sd.query_devices(kind="input")
    play_idx = rec_idx = None
    for i, d in enumerate(sd.query_devices()):
        if args.play.lower() in d["name"].lower() and d["max_output_channels"] > 0:
            play_idx = i
        if args.rec.lower() in d["name"].lower() and d["max_input_channels"] > 0:
            rec_idx = i
    if play_idx is None or rec_idx is None:
        print("找不到指定端点。请把 --play/--rec 改成上面列表里的名字。")
        sys.exit(91)
    (void_devs := (out_dev, in_dev))  # 仅为消除未用告警

    t_start = time.monotonic()
    recorded = sd.playrec(wave, samplerate=SR, channels=1,
                          device=(rec_idx, play_idx),
                          blocking=True)
    wall_s = time.monotonic() - t_start

    peaks = find_clicks(recorded, click)
    print(f"墙钟 {wall_s:.2f}s；定位到 {len(peaks)} 个咔嗒（发出 {len(marks)}）")

    if not peaks:
        print("❌ 未定位到任何咔嗒：检查 VoiceMeeter「Enable Loopback "
              "Streaming」是否开启（M0b 方案 A 前置条件）")
        sys.exit(1)

    # 逐咔嗒配对（按顺序对齐，容忍丢咔嗒）
    lats = []
    pi = 0
    for m in marks:
        best = None
        while pi < len(peaks):
            p = peaks[pi]
            if p >= m - int(SR * 0.01):  # 到达不可能早于发出（10ms 容差）
                best = p
                pi += 1
                break
            pi += 1
        if best is None:
            break
        lats.append((best - m) / SR * 1000.0)

    if not lats:
        print("❌ 无法配对任何咔嗒（时序错乱），检查设备映射")
        sys.exit(1)

    outdir = Path(args.outdir)
    outdir.mkdir(parents=True, exist_ok=True)
    stamp = time.strftime("%Y%m%d-%H%M%S")
    np.savez_compressed(outdir / f"click-{args.mode}-{stamp}.npz",
                        play=wave, rec=recorded,
                        marks=np.array(marks), peaks=np.array(peaks))

    mean = sum(lats) / len(lats)
    mx = max(lats)
    print("\n=== 逐咔嗒延迟 ===")
    for i, l in enumerate(lats):
        print(f"  #{i+1}: {l:7.1f} ms")
    verdict = "✅ PASS" if mx <= LATENCY_BUDGET_MS else "❌ FAIL"
    print(f"\n均值 {mean:.1f} ms · 最大 {mx:.1f} ms · 预算 "
          f"{LATENCY_BUDGET_MS} ms → {verdict}")
    if args.mode == "cable" and mx > LATENCY_BUDGET_MS:
        print("⚠️ 方案 A（VoiceMeeter Banana 直通）不达标 → 按门禁报告 lead，"
              "由用户定夺是否换 VB-CABLE A+B（不得自行购买/换方案）")
    sys.exit(0 if mx <= LATENCY_BUDGET_MS else 1)


if __name__ == "__main__":
    main()
