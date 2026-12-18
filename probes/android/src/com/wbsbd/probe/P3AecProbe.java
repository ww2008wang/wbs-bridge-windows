package com.wbsbd.probe;

import android.content.Context;
import android.media.AudioAttributes;
import android.media.AudioFormat;
import android.media.AudioManager;
import android.media.AudioRecord;
import android.media.AudioTrack;
import android.media.MediaRecorder;
import android.media.audiofx.AcousticEchoCanceler;
import android.media.audiofx.AutomaticGainControl;
import android.media.audiofx.NoiseSuppressor;
import android.os.Build;
import android.speech.tts.TextToSpeech;
import android.speech.tts.UtteranceProgressListener;

import org.json.JSONArray;
import org.json.JSONObject;

import java.io.File;
import java.util.Locale;
import java.util.concurrent.CountDownLatch;
import java.util.concurrent.TimeUnit;

/**
 * P3 AEC 可用性探针。
 *
 * 测量原理（视频会议场景，回声路径=手机扬声器→空气→手机麦克风）：
 *   A. 「自己说话」条件：手机不播任何声音，用户对手机说话 → 录音能量（目标信号）
 *   B. 「自己听对方」条件：手机外放 TTS 人声（=对方声音），用户不讲话 → 录音能量（=回声）
 *   C. 回声抑制量 ERLE = RMS(B) − RMS(A)，在同一录音流内取两段比较，避免不同录音流增益差异。
 * 对 AEC 开 / 关各跑一次，比较两者的 ERLE 与 B 段绝对电平。
 *
 * 录音：VOICE_COMMUNICATION 源 + AcousticEchoCanceler/NoiseSuppressor/AutomaticGainControl
 *       （开启时启用，关闭时 disable）。
 * 播放：USAGE_VOICE_COMMUNICATION + CONTENT_TYPE_SPEECH（与 TECH_DESIGN §3 风险2 一致，给 AEC 正确参考）。
 * 人声：TextToSpeech 离线合成真实人声；不可用时回退到合成类语音（标注 fallback）。
 */
public final class P3AecProbe {

    private static final int RATE = 48000;
    private static final int QUIET_MS = 1000;    // A 段：用户说话
    private static final int ECHO_MS = 1000;     // B 段：外放回声
    private static final int GAP_MS = 800;       // 切换间隔

    public static String run(Context ctx, ProbeLog log, ResultWriter rw) throws Exception {
        AudioManager am = (AudioManager) ctx.getSystemService(Context.AUDIO_SERVICE);
        JSONObject out = new JSONObject();

        // ---------- 1. 系统能力查询 ----------
        boolean aecAvail = AcousticEchoCanceler.isAvailable();
        boolean nsAvail = NoiseSuppressor.isAvailable();
        boolean agcAvail = AutomaticGainControl.isAvailable();
        out.put("aec_available", aecAvail);
        out.put("ns_available", nsAvail);
        out.put("agc_available", agcAvail);
        out.put("build", Build.MANUFACTURER + " " + Build.MODEL + " / API " + Build.VERSION.SDK_INT);
        log.log("P3: AEC=" + aecAvail + " NS=" + nsAvail + " AGC=" + agcAvail);

        // AudioEffect 描述符（能列出系统声效实现，进一步佐证硬件 AEC 存在）
        JSONArray fx = effectDescriptors();
        out.put("audio_effects_desc", fx);

        // 设备线路信息
        try {
            JSONObject route = new JSONObject();
            route.put("speaker_max", am.getStreamMaxVolume(AudioManager.STREAM_MUSIC));
            route.put("speaker_vol", am.getStreamVolume(AudioManager.STREAM_MUSIC));
            route.put("voice_call_stream_vol", am.getStreamVolume(AudioManager.STREAM_VOICE_CALL));
            route.put("mode", am.getMode());
            route.put("bt_sco_on", am.isBluetoothScoOn());
            route.put("a2dp_on", am.isBluetoothA2dpOn());
            route.put("wired_headset", am.isWiredHeadsetOn());
            out.put("route", route);
        } catch (Exception e) {
            out.put("route_error", e.toString());
        }

        // ---------- 2. 人声素材 ----------
        JSONObject voice = new JSONObject();
        short[] voicePcm = null;
        try {
            byte[] wav = synthVoice(ctx);
            if (wav != null) {
                Object[] parsed = Wav.parse(wav);
                int vr = (Integer) parsed[0], vc = (Integer) parsed[1];
                short[] s = (short[]) parsed[2];
                short[] mono = new short[s.length / vc];
                for (int i = 0; i < mono.length; i++) {
                    int acc = 0;
                    for (int c = 0; c < vc; c++) acc += s[i * vc + c];
                    mono[i] = (short) (acc / vc);
                }
                short[] rs = Wav.resampleMono(mono, vr, RATE);
                if (rs.length >= RATE * (ECHO_MS / 1000.0)) {
                    voicePcm = java.util.Arrays.copyOf(rs, (int) (RATE * (ECHO_MS / 1000.0 + 0.6)));
                    voice.put("source", "tts");
                }
                voice.put("tts_rate", vr);
                voice.put("tts_seconds", Math.round(mono.length * 1000.0 / vr) / 1000.0);
            }
        } catch (Exception e) {
            voice.put("tts_error", e.toString());
        }
        if (voicePcm == null) {
            voicePcm = synthFallbackVoice(RATE * (ECHO_MS / 1000 + 1));
            voice.put("source", "fallback-synthetic");
            log.log("P3: TTS 不可用，回退合成人声");
        }
        out.put("voice", voice);
        if (voicePcm.length < RATE * (ECHO_MS / 1000.0)) {
            voicePcm = java.util.Arrays.copyOf(voicePcm, RATE * (ECHO_MS / 1000));
        }

        // ---------- 3. 设置播放（VOICE_COMMUNICATION 属性）+ 中等音量 ----------
        int spkMax = am.getStreamMaxVolume(AudioManager.STREAM_MUSIC);
        int spkTarget = Math.max(1, (int) Math.round(spkMax * 0.6)); // 60% 音量，避免破音
        int spkPrev = am.getStreamVolume(AudioManager.STREAM_MUSIC);
        AudioAttributes attrs = new AudioAttributes.Builder()
                .setUsage(AudioAttributes.USAGE_VOICE_COMMUNICATION)
                .setContentType(AudioAttributes.CONTENT_TYPE_SPEECH)
                .build();

        // ---------- 4. AEC 开 / 关 各测一轮 ----------
        JSONArray trials = new JSONArray();
        Trial trialOff = null, trialOn = null;
        // 顺序：先关后开，避免残留状态
        for (boolean aecOn : new boolean[]{false, true}) {
            log.log("P3: [AEC " + (aecOn ? "开" : "关") + "] 开始录音（A 段请说话 / B 段外放）…");
            Trial trial = runTrial(ctx, am, attrs, voicePcm, aecOn, log, spkTarget, spkMax);
            trials.put(trial.json);
            if (aecOn) trialOn = trial; else trialOff = trial;
        }
        out.put("trials", trials);

        // 恢复音量
        try { am.setStreamVolume(AudioManager.STREAM_MUSIC, spkPrev, 0); } catch (Exception ignored) {}

        // ---------- 5. 判定 ----------
        // 指标定义：
        //   quiet_rms_dbfs = A 段（用户说话、无外放）电平  → 印证录音通路
        //   echo_rms_dbfs  = B 段（外放 TTS、用户不发声）电平 → 即残余回声
        //   talk_to_echo_db= A − B，仅供观察，不作 AEC 效果依据（两者声源不同）
        //   echo_drop_db   = echo(off) − echo(on)，这才是 AEC 的抑制量
        JSONObject verdict = new JSONObject();
        JSONObject off = trialOff == null ? null : trialOff.json;
        JSONObject on = trialOn == null ? null : trialOn.json;
        if (off != null && on != null) {
            double echoOff = off.optDouble("echo_rms_dbfs", -120);
            double echoOn = on.optDouble("echo_rms_dbfs", -120);
            double quietOn = on.optDouble("quiet_rms_dbfs", -120);
            double quietOff = off.optDouble("quiet_rms_dbfs", -120);
            double drop = Math.round((echoOff - echoOn) * 10) / 10.0;
            verdict.put("echo_drop_db", drop);
            verdict.put("echo_off_dbfs", echoOff);
            verdict.put("echo_on_dbfs", echoOn);
            verdict.put("quiet_on_dbfs", quietOn);
            verdict.put("quiet_off_dbfs", quietOff);
            verdict.put("talk_to_echo_off_db", off.optDouble("talk_to_echo_db", 0));

            boolean pathOk = Math.max(quietOn, quietOff) > -70; // 至少一轮 A 段录到声音
            boolean echoCaptured = echoOff > -60;               // 关 AEC 时确实录到回声（否则外放没被拾取）
            boolean echoSuppressed = echoCaptured && drop >= 6.0;
            String judgement;
            if (!aecAvail) judgement = "HW AEC 不可用 → 需 AEC3 兜底";
            else if (!pathOk) judgement = "测量无效：A 段未录到有效电平（麦克风静音或权限问题）";
            else if (!echoCaptured) judgement = "测量无效：关 AEC 时未拾取到外放回声（音量过低/手机远离/外放被静音）";
            else if (echoSuppressed) judgement = "HW AEC 可用且有效（回声抑制 " + drop + " dB）";
            else judgement = "HW AEC 声明可用但实测抑制不足（" + drop + " dB）→ 需 AEC3 兜底或叠加";
            verdict.put("path_ok", pathOk);
            verdict.put("echo_captured", echoCaptured);
            verdict.put("echo_suppressed", echoSuppressed);
            verdict.put("judgement", judgement);
            log.log("P3 结论: " + judgement);
        }
        out.put("verdict", verdict);

        rw.writeText("p3-aec.json", out.toString(2));
        // 录音留证（关/开各一份，取自 Trial.wav，不再依赖 JSON 内嵌字节）
        if (trialOff != null && trialOff.wav != null)
            rw.write("p3-aec-off.wav", "audio/wav", trialOff.wav);
        if (trialOn != null && trialOn.wav != null)
            rw.write("p3-aec-on.wav", "audio/wav", trialOn.wav);
        String ret = verdict.optString("judgement", "P3 未完成测量");
        return "P3 AEC: " + ret;
    }

    // ---------------------------------------------------------------- 单轮

    /** 单轮结果：JSON 指标 + 整段录音 WAV（不塞进 JSON，避免类型非法与体积膨胀）。 */
    private static final class Trial {
        final JSONObject json;
        final byte[] wav;
        Trial(JSONObject json, byte[] wav) { this.json = json; this.wav = wav; }
    }

    private static Trial runTrial(Context ctx, AudioManager am, AudioAttributes attrs,
                                  short[] voice, boolean aecOn, ProbeLog log,
                                  int spkTarget, int spkMax) throws Exception {
        JSONObject t = new JSONObject();
        t.put("aec_enabled", aecOn);
        t.put("speaker_volume", spkTarget + "/" + spkMax);

        int minBuf = AudioRecord.getMinBufferSize(RATE, AudioFormat.CHANNEL_IN_MONO, AudioFormat.ENCODING_PCM_16BIT);
        if (minBuf <= 0) throw new IllegalStateException("getMinBufferSize 失败");
        int recBuf = Math.max(minBuf, RATE * 2); // ≥ 每 0.5s 一块
        AudioRecord rec = new AudioRecord(MediaRecorder.AudioSource.VOICE_COMMUNICATION,
                RATE, AudioFormat.CHANNEL_IN_MONO, AudioFormat.ENCODING_PCM_16BIT, recBuf * 2);
        if (rec.getState() != AudioRecord.STATE_INITIALIZED) {
            t.put("record_error", "AudioRecord 初始化失败");
            try { rec.release(); } catch (Exception ignored) {}
            return new Trial(t, null);
        }

        AcousticEchoCanceler aec = null;
        NoiseSuppressor ns = null;
        AutomaticGainControl agc = null;
        try {
            if (aecOn) {
                if (AcousticEchoCanceler.isAvailable()) aec = AcousticEchoCanceler.create(rec.getAudioSessionId());
                if (NoiseSuppressor.isAvailable()) ns = NoiseSuppressor.create(rec.getAudioSessionId());
                if (AutomaticGainControl.isAvailable()) agc = AutomaticGainControl.create(rec.getAudioSessionId());
            }
            if (aec != null) aec.setEnabled(true);
            if (ns != null) ns.setEnabled(true);
            if (agc != null) agc.setEnabled(true);
            t.put("hooked", new JSONObject()
                    .put("aec", aec != null && aec.getEnabled())
                    .put("ns", ns != null && ns.getEnabled())
                    .put("agc", agc != null && agc.getEnabled()));

            final int totalSamples = (int) (RATE * (QUIET_MS + GAP_MS + ECHO_MS) / 1000.0);
            final short[] pcm = new short[totalSamples];
            final int[] written = {0};
            // 采样推进的基准时刻：startRecording() 返回后录音硬件基本从此刻开始计数
            final long tRecStartMs = System.currentTimeMillis();
            rec.startRecording();
            Thread reader = new Thread(() -> {
                int off = 0;
                while (off < totalSamples) {
                    int n = Math.min(recBuf / 2, totalSamples - off);
                    int r = rec.read(pcm, off, n);
                    if (r <= 0) break;
                    off += r;
                    written[0] = off;
                }
            }, "p3-reader");
            reader.start();

            // A 段：用户对手机说话，手机不发声（录到的是目标语音）
            Thread.sleep(QUIET_MS);
            // 间隔：留出人工停顿
            Thread.sleep(GAP_MS);

            // B 段：外放 TTS 人声（录到的是回声）。以“开始外放”的真实时刻锚定分界。
            final long tEchoStartMs = System.currentTimeMillis();
            int echoFrom = (int) ((tEchoStartMs - tRecStartMs) * RATE / 1000.0);
            echoFrom = Math.max(0, Math.min(echoFrom, totalSamples - 1));
            playPcm(attrs, voice, am, spkTarget);
            Thread.sleep(Math.max(0, ECHO_MS - (System.currentTimeMillis() - tEchoStartMs)));

            reader.join(3000);
            try { rec.stop(); } catch (Exception ignored) {}
            // 注意：不在 try 内 release —— 统一交给 finally 一次性释放，避免对已释放对象二次操作

            // A 段：外放前的整段（留 100ms 余量，避开切换瞬间）
            int quietFrom = 0;
            int quietTo = Math.max(1, echoFrom - (int) (RATE * 0.1));
            // B 段：外放开始后 200ms 起（跳过播放起振），到录音结束
            int bFrom = Math.min(totalSamples - 1, echoFrom + (int) (RATE * 0.2));
            int bTo = Math.max(bFrom + 1, Math.min(totalSamples, written[0]));
            double quietRms = Wav.rmsDbfs(pcm, quietFrom, quietTo);
            double echoRms = Wav.rmsDbfs(pcm, bFrom, bTo);
            t.put("quiet_rms_dbfs", Math.round(quietRms * 10) / 10.0);
            t.put("echo_rms_dbfs", Math.round(echoRms * 10) / 10.0);
            t.put("talk_to_echo_db", Math.round((quietRms - echoRms) * 10) / 10.0);
            t.put("read_samples", written[0]);
            t.put("echo_from_sample", echoFrom);
            t.put("segments", new JSONObject()
                    .put("quiet", quietFrom + ".." + quietTo)
                    .put("echo", bFrom + ".." + bTo));

            // 留证：整段录音（不塞进 JSON —— JSONObject 不接受 byte[]，且体积大）
            t.put("wav_len", pcm.length);
            return new Trial(t, Wav.encode(pcm, RATE, 1));
        } finally {
            if (aec != null) { aec.setEnabled(false); aec.release(); }
            if (ns != null) { ns.setEnabled(false); ns.release(); }
            if (agc != null) { agc.setEnabled(false); agc.release(); }
            if (rec.getRecordingState() == AudioRecord.RECORDSTATE_RECORDING)
                try { rec.stop(); } catch (Exception ignored) {}
            try { rec.release(); } catch (Exception ignored) {}
        }
    }

    // ---------------------------------------------------------------- 工具

    /** 用 AudioTrack 外放 PCM（VOICE_COMMUNICATION 属性，供 AEC 作参考）。 */
    private static void playPcm(AudioAttributes attrs, short[] pcm, AudioManager am, int vol) throws Exception {
        int min = AudioTrack.getMinBufferSize(RATE, AudioFormat.CHANNEL_OUT_MONO, AudioFormat.ENCODING_PCM_16BIT);
        AudioTrack track = new AudioTrack.Builder()
                .setAudioAttributes(attrs)
                .setAudioFormat(new AudioFormat.Builder()
                        .setEncoding(AudioFormat.ENCODING_PCM_16BIT)
                        .setSampleRate(RATE)
                        .setChannelMask(AudioFormat.CHANNEL_OUT_MONO)
                        .build())
                .setBufferSizeInBytes(Math.max(min, pcm.length * 2))
                .setTransferMode(AudioTrack.MODE_STREAM)
                .build();
        if (track.getState() != AudioTrack.STATE_INITIALIZED)
            throw new IllegalStateException("AudioTrack 初始化失败");
        try { am.setStreamVolume(AudioManager.STREAM_MUSIC, vol, 0); } catch (Exception ignored) {}
        track.play();
        int off = 0;
        while (off < pcm.length) {
            int n = Math.min(4096, pcm.length - off);
            int w = track.write(pcm, off, n);
            if (w <= 0) break;
            off += w;
        }
        // 等播放缓冲清空（最多 1s）
        long until = System.currentTimeMillis() + 1000;
        while (System.currentTimeMillis() < until) Thread.sleep(50);
        try { track.stop(); } catch (Exception ignored) {}
        track.release();
    }

    // ---------------------------------------------------------------- TTS

    private static byte[] synthVoice(Context ctx) throws Exception {
        final String TEXT = "这是一段用于回声消除测试的中文语音，请保持安静，不要说话。" +
                "这是一段用于回声消除测试的中文语音，请保持安静，不要说话。" +
                "这是第三句，用于延长播放时长。";
        final File outFile = new File(ctx.getCacheDir(), "p3_tts.wav");
        if (outFile.exists() && !outFile.delete()) { /* 尽力 */ }
        final CountDownLatch done = new CountDownLatch(1);
        final boolean[] ok = {false};
        final boolean[] initOk = {false};
        final CountDownLatch init = new CountDownLatch(1);

        // 构造回调只负责“初始化完成”，不在这里合成——否则回调可能早于实例可用
        TextToSpeech tts = new TextToSpeech(ctx, status -> {
            initOk[0] = (status == TextToSpeech.SUCCESS);
            init.countDown();
        });

        if (!init.await(10, TimeUnit.SECONDS) || !initOk[0]) {
            try { tts.shutdown(); } catch (Exception ignored) {}
            return null;
        }
        try {
            // 中文不可用（未装 TTS 引擎数据）时不阻塞，直接回退
            int lang = tts.setLanguage(Locale.CHINA);
            if (lang == TextToSpeech.LANG_MISSING_DATA || lang == TextToSpeech.LANG_NOT_SUPPORTED) {
                try { tts.shutdown(); } catch (Exception ignored) {}
                return null;
            }
            tts.setOnUtteranceProgressListener(new UtteranceProgressListener() {
                public void onStart(String id) {}
                public void onDone(String id) {
                    if ("p3".equals(id)) { ok[0] = true; done.countDown(); }
                }
                public void onError(String id) { done.countDown(); }
            });
            int r = tts.synthesizeToFile(TEXT, null, outFile, "p3");
            if (r != TextToSpeech.SUCCESS) return null;
            if (!done.await(30, TimeUnit.SECONDS)) return null;
        } finally {
            try { tts.shutdown(); } catch (Exception ignored) {}
        }
        if (!ok[0] || !outFile.exists() || outFile.length() < 1000) return null;
        byte[] b = new byte[(int) outFile.length()];
        java.io.FileInputStream fis = new java.io.FileInputStream(outFile);
        int off = 0;
        while (off < b.length) { int r = fis.read(b, off, b.length - off); if (r <= 0) break; off += r; }
        fis.close();
        return b;
    }

    /** 回退人声：调频+谐波的类语音（TTS 不可用时）。 */
    private static short[] synthFallbackVoice(int n) {
        short[] s = new short[n];
        java.util.Random rnd = new java.util.Random(7);
        for (int i = 0; i < n; i++) {
            double t = (double) i / RATE;
            double f0 = 140 + 40 * Math.sin(2 * Math.PI * 1.7 * t);
            double env = 0.4 + 0.6 * Math.max(0, Math.sin(2 * Math.PI * 3 * t));
            double v = 0;
            for (int h = 1; h <= 6; h++) v += Math.sin(2 * Math.PI * f0 * h * t) / (h * h);
            v *= 0.55 * env;
            s[i] = (short) Math.max(-32767, Math.min(32767, v * 32767));
        }
        return s;
    }

    // ---------------------------------------------------------------- 工具

    private static JSONArray effectDescriptors() {
        JSONArray a = new JSONArray();
        try {
            Class<?> c = Class.forName("android.media.audiofx.AudioEffect");
            java.lang.reflect.Method d = c.getMethod("queryEffects");
            Object[] descs = (Object[]) d.invoke(null);
            if (descs == null) return a;
            for (Object o : descs) {
                try {
                    Class<?> dc = o.getClass();
                    java.lang.reflect.Field uuidF = dc.getField("uuid");
                    java.lang.reflect.Field typeF = dc.getField("type");
                    java.lang.reflect.Field nameF = dc.getField("name");
                    Object uuid = uuidF.get(o);
                    Object type = typeF.get(o);
                    Object name = nameF.get(o);
                    JSONObject j = new JSONObject();
                    j.put("uuid", String.valueOf(uuid));
                    j.put("type", String.valueOf(type));
                    j.put("name", String.valueOf(name));
                    a.put(j);
                } catch (Exception ignored) {}
            }
        } catch (Exception ignored) {}
        return a;
    }
}