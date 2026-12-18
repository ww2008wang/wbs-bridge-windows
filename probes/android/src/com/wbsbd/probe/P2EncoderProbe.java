package com.wbsbd.probe;

import android.content.Context;
import android.graphics.ImageFormat;
import android.hardware.camera2.CameraCaptureSession;
import android.hardware.camera2.CameraCharacteristics;
import android.hardware.camera2.CameraDevice;
import android.hardware.camera2.CameraManager;
import android.hardware.camera2.CaptureRequest;
import android.hardware.camera2.params.StreamConfigurationMap;
import android.media.MediaCodec;
import android.media.MediaCodecInfo;
import android.media.MediaCodecList;
import android.media.MediaFormat;
import android.content.Intent;
import android.content.IntentFilter;
import android.os.BatteryManager;
import android.os.Build;
import android.os.Handler;
import android.os.HandlerThread;
import android.os.SystemClock;
import android.util.Range;
import android.util.Size;
import android.view.Surface;

import org.json.JSONArray;
import org.json.JSONObject;

import java.util.ArrayList;
import java.util.Arrays;
import java.util.Collections;
import java.util.List;
import java.util.concurrent.CountDownLatch;
import java.util.concurrent.TimeUnit;
import java.util.concurrent.atomic.AtomicBoolean;
import java.util.concurrent.atomic.AtomicLong;

/**
 * P2 MediaCodec H.264 低延迟编码探针。
 * 参数按 TECH_DESIGN §3 风险5：Baseline / CBR 6Mbps / 无B帧 / KEY_LATENCY=0 /
 * I帧间隔2s / prepend-header。1080p30 与 720p30 各 60s。
 *
 * 延迟定义：enc_ms = 输出缓冲出队时刻 − 帧 SENSOR_TIMESTAMP（即 采集ISP+编码+出队 的
 * 手机侧管线耗时，不含传输/解码/渲染）。时钟按 SENSOR_INFO_TIMESTAMP_SOURCE 选择。
 */
public final class P2EncoderProbe {

    private static final int DURATION_S = 60;
    private static final int BITRATE = 6_000_000;

    public static String run(Context ctx, ProbeLog log, ResultWriter rw) throws Exception {
        JSONArray runs = new JSONArray();
        StringBuilder summary = new StringBuilder();
        int[][] cfgs = {{1920, 1080, 30}, {1280, 720, 30}};
        for (int[] cfg : cfgs) {
            log.log("P2: 开始 " + cfg[0] + "x" + cfg[1] + "@" + cfg[2] + " 60s …");
            JSONObject r = runOne(ctx, log, cfg[0], cfg[1], cfg[2]);
            runs.put(r);
            rw.writeText("p2-" + cfg[1] + "p.json", r.toString(2));
            String line = "P2 " + cfg[1] + "p: enc p50=" + r.getJSONObject("enc_ms").getDouble("p50")
                    + " p95=" + r.getJSONObject("enc_ms").getDouble("p95")
                    + " max=" + r.getJSONObject("enc_ms").getDouble("max")
                    + "ms fps=" + r.getDouble("actual_fps")
                    + " kbps=" + r.getInt("actual_kbps");
            log.log(line);
            summary.append(line).append('\n');
        }
        JSONObject all = new JSONObject();
        all.put("runs", runs);
        rw.writeText("p2-summary.json", all.toString(2));
        return summary.toString().trim();
    }

    private static JSONObject runOne(Context ctx, ProbeLog log, int w, int h, int fps) throws Exception {
        JSONObject out = new JSONObject();
        out.put("config", new JSONObject().put("w", w).put("h", h).put("fps", fps)
                .put("bitrate_kbps", BITRATE / 1000).put("duration_s", DURATION_S));

        // ---- 选编码器（硬编优先）----
        MediaCodecList mcl = new MediaCodecList(MediaCodecList.REGULAR_CODECS);
        MediaCodecInfo chosen = null;
        JSONArray encCandidates = new JSONArray();
        for (MediaCodecInfo info : mcl.getCodecInfos()) {
            if (!info.isEncoder()) continue;
            for (String type : info.getSupportedTypes()) {
                if (!type.equalsIgnoreCase("video/avc")) continue;
                MediaCodecInfo.CodecCapabilities cc = info.getCapabilitiesForType(type);
                MediaCodecInfo.VideoCapabilities vc = cc.getVideoCapabilities();
                boolean sizeOk = vc != null && vc.isSizeSupported(w, h);
                boolean hw = Build.VERSION.SDK_INT >= 29 ? info.isHardwareAccelerated()
                        : !info.getName().toLowerCase().contains("sw");
                JSONObject cand = new JSONObject().put("name", info.getName())
                        .put("hardware", hw).put("size_ok", sizeOk);
                if (Build.VERSION.SDK_INT >= 30)
                    cand.put("low_latency_feature", cc.isFeatureSupported(MediaCodecInfo.CodecCapabilities.FEATURE_LowLatency));
                encCandidates.put(cand);
                // 仅在支持目标尺寸的编码器里挑：硬编优先，其次第一个软编
                if (sizeOk && (chosen == null || (hw && !isHw(chosen)))) chosen = info;
            }
        }
        out.put("encoder_candidates", encCandidates);
        if (chosen == null) throw new IllegalStateException("无支持 " + w + "x" + h + " 的 AVC 编码器");
        String encName = chosen.getName();
        out.put("encoder", encName);
        MediaCodecInfo.CodecCapabilities cc = chosen.getCapabilitiesForType("video/avc");
        boolean lowLatencyFeature = Build.VERSION.SDK_INT >= 30
                && cc.isFeatureSupported(MediaCodecInfo.CodecCapabilities.FEATURE_LowLatency);
        out.put("low_latency_feature", lowLatencyFeature);
        log.log("P2: 编码器 " + encName + " lowLatencyFeature=" + lowLatencyFeature);

        // ---- intra-refresh 支持性（独立 configure 试探，不跑流）----
        // 注意：部分编码器 configure 成功但 start 才暴露不支持，故记录为"configure 接受"，
        // 并在主会话 output_format 中若无 intra-refresh-period 字段则视为未生效。
        boolean intraRefresh;
        MediaCodec probeCodec = null;
        try {
            probeCodec = MediaCodec.createByCodecName(encName);
            MediaFormat f = baseFormat(w, h, fps, lowLatencyFeature);
            f.setInteger("intra-refresh-period", fps); // 1s
            probeCodec.configure(f, null, null, MediaCodec.CONFIGURE_FLAG_ENCODE);
            intraRefresh = true;
        } catch (Exception e) {
            intraRefresh = false;
            out.put("intra_refresh_error", e.toString());
        } finally {
            if (probeCodec != null) {
                try { probeCodec.stop(); } catch (Exception ignored) {}
                try { probeCodec.release(); } catch (Exception ignored) {}
            }
        }
        out.put("intra_refresh_configure_accepted", intraRefresh);
        log.log("P2: intra-refresh configure 接受=" + intraRefresh);

        // ---- 主编码会话 ----
        // 设计 §3 风险5「支持则开 intra-refresh」：试探通过则主会话也真正启用，否则测不到启用后的真实表现
        MediaCodec codec = MediaCodec.createByCodecName(encName);
        MediaFormat fmt = baseFormat(w, h, fps, lowLatencyFeature);
        if (intraRefresh) fmt.setInteger("intra-refresh-period", fps); // 1s 内滚动刷新一整个 I 帧
        out.put("intra_refresh_enabled_in_session", intraRefresh);
        codec.configure(fmt, null, null, MediaCodec.CONFIGURE_FLAG_ENCODE);
        Surface inputSurface = codec.createInputSurface();
        codec.start();

        final boolean realtimeClock;
        CameraManager cm = (CameraManager) ctx.getSystemService(Context.CAMERA_SERVICE);
        String camId = pickBackCamera(cm, w, h);
        CameraCharacteristics chars = cm.getCameraCharacteristics(camId);
        Integer tsSrc = Build.VERSION.SDK_INT >= 28
                ? chars.get(CameraCharacteristics.SENSOR_INFO_TIMESTAMP_SOURCE) : null;
        realtimeClock = tsSrc != null
                && tsSrc == CameraCharacteristics.SENSOR_INFO_TIMESTAMP_SOURCE_REALTIME;
        out.put("camera_id", camId);
        out.put("timestamp_source", realtimeClock ? "REALTIME" : "MONOTONIC");

        // 帧记录
        final List<Double> encMs = Collections.synchronizedList(new ArrayList<Double>());
        final List<Integer> sizes = Collections.synchronizedList(new ArrayList<Integer>());
        final List<Boolean> keys = Collections.synchronizedList(new ArrayList<Boolean>());
        final AtomicLong totalBytes = new AtomicLong();
        final AtomicLong firstOutNanos = new AtomicLong(-1);
        final AtomicBoolean eos = new AtomicBoolean(false);
        final JSONObject[] outFormat = new JSONObject[1];
        final long[] tStart = new long[1];

        Thread drain = new Thread(() -> {
            MediaCodec.BufferInfo bi = new MediaCodec.BufferInfo();
            while (!eos.get()) {
                int idx;
                try { idx = codec.dequeueOutputBuffer(bi, 10_000); }
                catch (Exception e) { break; }
                long tOut = nowNanos(realtimeClock);
                if (idx == MediaCodec.INFO_OUTPUT_FORMAT_CHANGED) {
                    try { outFormat[0] = formatJson(codec.getOutputFormat()); } catch (Exception ignored) {}
                } else if (idx >= 0) {
                    if (firstOutNanos.get() < 0 && tStart[0] > 0) firstOutNanos.set(tOut);
                    double ms = (tOut - bi.presentationTimeUs * 1000L) / 1e6;
                    if (bi.size > 0 && (bi.flags & MediaCodec.BUFFER_FLAG_CODEC_CONFIG) == 0) {
                        encMs.add(Math.round(ms * 10.0) / 10.0);
                        sizes.add(bi.size);
                        keys.add((bi.flags & MediaCodec.BUFFER_FLAG_KEY_FRAME) != 0);
                        totalBytes.addAndGet(bi.size);
                    }
                    codec.releaseOutputBuffer(idx, false);
                    if ((bi.flags & MediaCodec.BUFFER_FLAG_END_OF_STREAM) != 0) eos.set(true);
                }
            }
        }, "p2-drain");
        drain.start();

        // ---- Camera2 ----
        HandlerThread ht = new HandlerThread("p2-cam");
        ht.start();
        Handler camHandler = new Handler(ht.getLooper());
        final CountDownLatch opened = new CountDownLatch(1);
        final CameraDevice[] dev = new CameraDevice[1];
        final String[] openErr = new String[1];
        final CameraCaptureSession[] sess = new CameraCaptureSession[1];
        final CountDownLatch sessionReady = new CountDownLatch(1);
        try {
            cm.openCamera(camId, new CameraDevice.StateCallback() {
                public void onOpened(CameraDevice camera) { dev[0] = camera; opened.countDown(); }
                public void onDisconnected(CameraDevice camera) { camera.close(); }
                public void onError(CameraDevice camera, int error) {
                    openErr[0] = "camera error " + error; camera.close(); opened.countDown();
                }
            }, camHandler);
            if (!opened.await(10, TimeUnit.SECONDS) || dev[0] == null)
                throw new IllegalStateException("打开相机失败: " + openErr[0]);

            List<Surface> surfs = new ArrayList<>();
            surfs.add(inputSurface);
            dev[0].createCaptureSession(surfs, new CameraCaptureSession.StateCallback() {
                public void onConfigured(CameraCaptureSession session) { sess[0] = session; sessionReady.countDown(); }
                public void onConfigureFailed(CameraCaptureSession session) { sessionReady.countDown(); }
            }, camHandler);
            if (!sessionReady.await(10, TimeUnit.SECONDS) || sess[0] == null)
                throw new IllegalStateException("相机会话配置失败 " + w + "x" + h);

            CaptureRequest.Builder rb = dev[0].createCaptureRequest(CameraDevice.TEMPLATE_RECORD);
            rb.addTarget(inputSurface);
            Range<Integer>[] fpsRanges = chars.get(CameraCharacteristics.CONTROL_AE_AVAILABLE_TARGET_FPS_RANGES);
            Range<Integer> pick = null;
            if (fpsRanges != null) {
                for (Range<Integer> r : fpsRanges)
                    if (r.getLower() == fps && r.getUpper() == fps) { pick = r; break; }
                if (pick == null) for (Range<Integer> r : fpsRanges)
                    if (r.getLower() <= fps && r.getUpper() >= fps) { pick = r; break; }
            }
            if (pick != null) rb.set(CaptureRequest.CONTROL_AE_TARGET_FPS_RANGE, pick);
            out.put("ae_fps_range", pick == null ? "default" : pick.toString());
            int[] afModes = chars.get(CameraCharacteristics.CONTROL_AF_AVAILABLE_MODES);
            if (afModes != null) for (int m : afModes)
                if (m == CaptureRequest.CONTROL_AF_MODE_CONTINUOUS_VIDEO) {
                    rb.set(CaptureRequest.CONTROL_AF_MODE, m); break;
                }

            float tempBefore = getBatteryTemp(ctx);

            sess[0].setRepeatingRequest(rb.build(), new CameraCaptureSession.CaptureCallback() {
                public void onCaptureStarted(CameraCaptureSession s, CaptureRequest r, long ts, long frameNumber) {
                    if (tStart[0] == 0) tStart[0] = nowNanos(realtimeClock);
                }
            }, camHandler);
            if (tStart[0] == 0) tStart[0] = nowNanos(realtimeClock);
            log.log("P2: 推流中（" + DURATION_S + "s）…");
            for (int s = 10; s <= DURATION_S; s += 10) {
                Thread.sleep(10_000);
                log.log("P2: " + s + "s 已收 " + encMs.size() + " 帧");
            }
            if (encMs.isEmpty())
                throw new IllegalStateException("60s 内未收到任何编码帧（相机未出流/编码器异常）");

            try { sess[0].stopRepeating(); } catch (Exception ignored) {}
            try { codec.signalEndOfInputStream(); } catch (Exception ignored) {}
            long waitUntil = System.currentTimeMillis() + 5000;
            while (!eos.get() && System.currentTimeMillis() < waitUntil) Thread.sleep(50);
            drain.join(3000);
            out.put("battery_temp_before", tempBefore);
            out.put("battery_temp_after", getBatteryTemp(ctx));
        } finally {
            // 无论正常结束还是异常，都必须释放：会话 → 相机 → 处理器线程 → 编码器 → Surface
            if (sess[0] != null) { try { sess[0].close(); } catch (Exception ignored) {} }
            if (dev[0] != null) { try { dev[0].close(); } catch (Exception ignored) {} }
            ht.quitSafely();
            eos.set(true); // 让 drain 线程退出
            drain.interrupt();
            try { drain.join(1000); } catch (InterruptedException ignored) {}
            try { codec.stop(); } catch (Exception ignored) {}
            try { codec.release(); } catch (Exception ignored) {}
            try { inputSurface.release(); } catch (Exception ignored) {}
        }

        // ---- 统计 ----
        List<Double> sorted = new ArrayList<>(encMs);
        Collections.sort(sorted);
        JSONObject stats = new JSONObject();
        if (!sorted.isEmpty()) {
            stats.put("p50", pct(sorted, 50)); stats.put("p95", pct(sorted, 95));
            stats.put("p99", pct(sorted, 99)); stats.put("max", sorted.get(sorted.size() - 1));
            stats.put("min", sorted.get(0));
            double mean = 0; for (double v : sorted) mean += v;
            stats.put("mean", Math.round(mean / sorted.size() * 100.0) / 100.0);
        }
        int keyCount = 0; for (boolean k : keys) if (k) keyCount++;
        JSONObject res = out;
        res.put("frames", encMs.size());
        res.put("expected_frames", fps * DURATION_S);
        res.put("actual_fps", Math.round(encMs.size() * 100.0 / DURATION_S) / 100.0);
        res.put("enc_ms", stats);
        res.put("actual_kbps", (int) (totalBytes.get() * 8 / DURATION_S / 1000));
        res.put("keyframes", keyCount);
        res.put("first_frame_ms", firstOutNanos.get() > 0 && tStart[0] > 0
                ? Math.round((firstOutNanos.get() - tStart[0]) / 1e5) / 10.0 : -1);
        if (outFormat[0] != null) res.put("output_format", outFormat[0]);
        JSONArray frames = new JSONArray();
        for (int i = 0; i < encMs.size(); i++) {
            frames.put(new JSONObject().put("ms", encMs.get(i)).put("b", sizes.get(i))
                    .put("k", keys.get(i) ? 1 : 0));
        }
        res.put("per_frame", frames);
        return res;
    }

    private static MediaFormat baseFormat(int w, int h, int fps, boolean lowLatency) {
        MediaFormat f = MediaFormat.createVideoFormat("video/avc", w, h);
        f.setInteger(MediaFormat.KEY_COLOR_FORMAT, MediaCodecInfo.CodecCapabilities.COLOR_FormatSurface);
        f.setInteger(MediaFormat.KEY_BIT_RATE, BITRATE);
        f.setInteger(MediaFormat.KEY_BITRATE_MODE, MediaCodecInfo.EncoderCapabilities.BITRATE_MODE_CBR);
        f.setInteger(MediaFormat.KEY_FRAME_RATE, fps);
        f.setInteger(MediaFormat.KEY_I_FRAME_INTERVAL, 2);
        f.setInteger(MediaFormat.KEY_PROFILE, MediaCodecInfo.CodecProfileLevel.AVCProfileBaseline);
        f.setInteger(MediaFormat.KEY_LEVEL, w >= 1920
                ? MediaCodecInfo.CodecProfileLevel.AVCLevel4 : MediaCodecInfo.CodecProfileLevel.AVCLevel31);
        f.setInteger("max-bframes", 0);
        f.setInteger("prepend-header-to-sync-frames", 1);
        if (lowLatency && Build.VERSION.SDK_INT >= 30) f.setInteger("latency", 0);
        return f;
    }

    /** 电池温度（℃），通过标准广播获取；不可用时返回 NaN。 */
    private static float getBatteryTemp(Context ctx) {
        try {
            Intent intent = ctx.registerReceiver(null, new IntentFilter(Intent.ACTION_BATTERY_CHANGED));
            if (intent == null) return Float.NaN;
            int temp = intent.getIntExtra(BatteryManager.EXTRA_TEMPERATURE, Integer.MIN_VALUE);
            if (temp == Integer.MIN_VALUE) return Float.NaN;
            return temp / 10f;
        } catch (Exception e) {
            return Float.NaN;
        }
    }

    private static boolean isHw(MediaCodecInfo info) {
        return Build.VERSION.SDK_INT >= 29 ? info.isHardwareAccelerated()
                : !info.getName().toLowerCase().contains("sw");
    }

    private static String pickBackCamera(CameraManager cm, int w, int h) throws Exception {
        String fallback = null;
        for (String id : cm.getCameraIdList()) {
            CameraCharacteristics c = cm.getCameraCharacteristics(id);
            Integer facing = c.get(CameraCharacteristics.LENS_FACING);
            if (facing == null || facing != CameraCharacteristics.LENS_FACING_BACK) continue;
            int[] caps = c.get(CameraCharacteristics.REQUEST_AVAILABLE_CAPABILITIES);
            boolean bc = false;
            if (caps != null) for (int x : caps)
                if (x == CameraCharacteristics.REQUEST_AVAILABLE_CAPABILITIES_BACKWARD_COMPATIBLE) bc = true;
            if (!bc) continue;
            if (fallback == null) fallback = id;
            StreamConfigurationMap map = c.get(CameraCharacteristics.SCALER_STREAM_CONFIGURATION_MAP);
            if (map != null && Arrays.asList(map.getOutputSizes(ImageFormat.PRIVATE)).contains(new Size(w, h)))
                return id;
        }
        if (fallback != null) return fallback;
        throw new IllegalStateException("无可用后置相机");
    }

    private static long nowNanos(boolean realtime) {
        return realtime ? SystemClock.elapsedRealtimeNanos() : System.nanoTime();
    }

    private static double pct(List<Double> sorted, int p) {
        int idx = (int) Math.ceil(p / 100.0 * sorted.size()) - 1;
        return sorted.get(Math.max(0, Math.min(idx, sorted.size() - 1)));
    }

    private static JSONObject formatJson(MediaFormat f) throws Exception {
        JSONObject j = new JSONObject();
        for (String k : new String[]{"mime", "width", "height", "frame-rate", "bitrate",
                "profile", "level", "max-bframes", "latency", "intra-refresh-period",
                "prepend-header-to-sync-frames", "bitrate-mode", "i-frame-interval", "color-format"}) {
            if (f.containsKey(k)) {
                try { j.put(k, f.getInteger(k)); }
                catch (Exception e) { j.put(k, f.getString(k)); }
            }
        }
        return j;
    }
}
