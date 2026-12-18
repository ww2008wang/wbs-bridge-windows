package com.wbsbd.probe;

import android.content.Context;

import org.json.JSONArray;
import org.json.JSONObject;

import java.util.ArrayList;
import java.util.Collections;
import java.util.List;
import java.util.Random;

/**
 * P4 libopus 48kHz 编解码往返延迟。
 * 配置按 CONTRACTS C2.2：AUDIO_MIC=48k单声道10ms 24kbps VOIP；AUDIO_SPK=48k立体声20ms 64kbps AUDIO。
 * 复杂度 5 与 9 各测（设计未钉死复杂度，给 BLOCK-02 选型数据）。
 * 信号：确定性合成类语音（谐波+音节包络+噪声 bursts），非真实录音——编码耗时与信号相关，
 * 真实语音通常更简单，本结果偏保守。
 */
public final class P4OpusProbe {

    private static final int WARMUP = 200;
    private static final int MEASURE = 3000;

    public static String run(Context ctx, ProbeLog log, ResultWriter rw) throws Exception {
        String ver = OpusNative.version();
        log.log("P4: " + ver);
        JSONArray runs = new JSONArray();
        StringBuilder summary = new StringBuilder("P4 " + ver + "\n");

        int[][] cfgs = {
                // rate, ch, bitrate, frameMs, complexity, signal(0=VOIP,1=AUDIO)
                {48000, 1, 24000, 10, 5, 0},
                {48000, 1, 24000, 10, 9, 0},
                {48000, 2, 64000, 20, 5, 1},
                {48000, 2, 64000, 20, 9, 1},
        };
        for (int[] c : cfgs) {
            JSONObject r = runOne(c[0], c[1], c[2], c[3], c[4], c[5] == 0 ? 2048 : 2049);
            runs.put(r);
            String line = "P4 " + (c[1] == 1 ? "MIC" : "SPK") + " c" + c[4] + " " + c[3] + "ms: enc p50="
                    + r.getJSONObject("enc_us").getDouble("p50") + "µs p95="
                    + r.getJSONObject("enc_us").getDouble("p95") + "µs | dec p95="
                    + r.getJSONObject("dec_us").getDouble("p95") + "µs | 往返p95="
                    + r.getJSONObject("roundtrip_us").getDouble("p95") + "µs";
            log.log(line);
            summary.append(line).append('\n');
        }
        JSONObject all = new JSONObject();
        all.put("opus_version", ver);
        all.put("signal", "合成类语音（谐波+包络+噪声），确定性种子");
        all.put("warmup_frames", WARMUP);
        all.put("measured_frames", MEASURE);
        all.put("runs", runs);
        rw.writeText("p4-opus.json", all.toString(2));
        return summary.toString().trim();
    }

    private static JSONObject runOne(int rate, int ch, int bitrate, int frameMs, int complexity, int signal)
            throws Exception {
        int frameSamples = rate / 1000 * frameMs; // 每声道
        long enc = OpusNative.encCreate(rate, ch, bitrate, frameMs, complexity, signal);
        long dec = OpusNative.decCreate(rate, ch);
        if (enc == 0 || dec == 0) {
            if (enc != 0) OpusNative.encDestroy(enc);
            if (dec != 0) OpusNative.decDestroy(dec);
            throw new IllegalStateException("opus 创建失败");
        }

        short[][] pcm = new short[MEASURE + WARMUP][];
        Random rnd = new Random(42);
        for (int i = 0; i < pcm.length; i++) pcm[i] = genFrame(rate, ch, frameSamples, i, rnd);

        List<Double> encUs = new ArrayList<>(), decUs = new ArrayList<>(), rtUs = new ArrayList<>();
        long bytes = 0;
        try {
            for (int i = 0; i < pcm.length; i++) {
                long t0 = System.nanoTime();
                byte[] pkt = OpusNative.encode(enc, pcm[i], ch);
                long t1 = System.nanoTime();
                if (pkt == null) throw new IllegalStateException("encode 失败 @" + i);
                short[] back = OpusNative.decode(dec, pkt, ch);
                long t2 = System.nanoTime();
                if (back == null || back.length != frameSamples * ch)
                    throw new IllegalStateException("decode 长度异常 @" + i);
                if (i >= WARMUP) {
                    encUs.add((t1 - t0) / 1000.0);
                    decUs.add((t2 - t1) / 1000.0);
                    rtUs.add((t2 - t0) / 1000.0);
                    bytes += pkt.length;
                }
            }
        } finally {
            // 无论成功/异常都释放原生编码器与解码器
            OpusNative.encDestroy(enc);
            OpusNative.decDestroy(dec);
        }

        JSONObject r = new JSONObject();
        r.put("role", ch == 1 ? "AUDIO_MIC" : "AUDIO_SPK");
        r.put("rate", rate); r.put("channels", ch);
        r.put("bitrate_kbps", bitrate); r.put("frame_ms", frameMs);
        r.put("complexity", complexity);
        r.put("signal", signal == 2048 ? "VOIP" : "AUDIO");
        r.put("enc_us", stats(encUs));
        r.put("dec_us", stats(decUs));
        r.put("roundtrip_us", stats(rtUs));
        // 实测码率 = (测量期总字节 × 8) / 测量时长(秒) / 1000
        double seconds = MEASURE * (frameMs / 1000.0);
        r.put("actual_kbps", Math.round(bytes * 8.0 / seconds / 1000.0 * 100.0) / 100.0);
        // ---- 预算判定（拆成两项，避免把 40ms 抖动缓冲算成“剩余”造成误读）----
        // (a) 编解码本身：帧长 + 编解码耗时 p95（不含缓冲/网络）
        double codecMs = frameMs + pct(rtUs, 95) / 1000.0;
        // (b) 手机侧音频管线估算：帧长 + 编解码 p95 + 抖动缓冲 40ms（CONTRACTS C6 漂移闭环目标）
        //     这是“手机侧可达”的估算，不含 USB 传输与 PC 端处理；最终是否满足 ≤80ms 以 M0b 端到端实测为准。
        double pipelineMs = codecMs + 40;
        r.put("codec_ms_frame_plus_p95", Math.round(codecMs * 100.0) / 100.0);
        r.put("pipeline_ms_est_with_jitter40", Math.round(pipelineMs * 100.0) / 100.0);
        r.put("within_80ms_budget", pipelineMs <= 80);
        r.put("budget_note", "pipeline 估算仅覆盖手机侧；端到端以 M0b 实测为准");
        return r;
    }

    /** 合成类语音帧：浊音谐波 + 4Hz 音节包络 + 周期性噪声 burst。 */
    private static short[] genFrame(int rate, int ch, int n, int frameIdx, Random rnd) {
        short[] s = new short[n * ch];
        double t0 = (double) frameIdx * n / rate;
        double f0 = 120 + 30 * Math.sin(2 * Math.PI * 0.7 * t0); // 基频微变
        boolean unvoiced = (frameIdx % 25) >= 20;                  // 每 25 帧一段清音
        for (int i = 0; i < n; i++) {
            double t = t0 + (double) i / rate;
            double env = 0.35 + 0.65 * Math.max(0, Math.sin(2 * Math.PI * 4 * t)); // 音节
            double v;
            if (unvoiced) {
                v = (rnd.nextDouble() * 2 - 1) * 0.25 * env;
            } else {
                v = 0;
                for (int h = 1; h <= 8; h++)
                    v += Math.sin(2 * Math.PI * f0 * h * t) / (h * h);
                v *= 0.5 * env;
                v += (rnd.nextDouble() * 2 - 1) * 0.01; // 气息噪声
            }
            short x = (short) Math.max(-32767, Math.min(32767, v * 32767 * 0.6));
            for (int c = 0; c < ch; c++)
                s[i * ch + c] = c == 0 ? x : (short) (x * 0.9);
        }
        return s;
    }

    private static JSONObject stats(List<Double> v) throws Exception {
        List<Double> s = new ArrayList<>(v);
        Collections.sort(s);
        JSONObject j = new JSONObject();
        j.put("p50", round1(pct(s, 50)));
        j.put("p95", round1(pct(s, 95)));
        j.put("p99", round1(pct(s, 99)));
        j.put("max", round1(s.get(s.size() - 1)));
        double mean = 0; for (double x : s) mean += x;
        j.put("mean", round1(mean / s.size()));
        return j;
    }

    private static double pct(List<Double> sorted, int p) {
        int idx = (int) Math.ceil(p / 100.0 * sorted.size()) - 1;
        return sorted.get(Math.max(0, Math.min(idx, sorted.size() - 1)));
    }

    private static double round1(double v) { return Math.round(v * 10.0) / 10.0; }
}
