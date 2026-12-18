package com.wbsbd.probe;

import android.content.Context;
import android.graphics.ImageFormat;
import android.hardware.camera2.CameraCharacteristics;
import android.hardware.camera2.CameraManager;
import android.hardware.camera2.params.OutputConfiguration;
import android.hardware.camera2.params.SessionConfiguration;
import android.os.Build;
import android.util.Size;

import org.json.JSONArray;
import org.json.JSONObject;

import java.util.ArrayList;
import java.util.HashMap;
import java.util.List;
import java.util.Map;
import java.util.Set;

/**
 * P1 镜头枚举：逻辑 + 物理镜头，过滤深度/黑白，输出 CONTRACTS C2.3 hello.lenses 格式。
 * 镜头名为启发式推断（焦距→35mm 等效），最终以 lead 按 C1 定名为准。
 */
public final class P1LensProbe {

    public static String run(Context ctx, ProbeLog log, ResultWriter rw) throws Exception {
        // ---- 诊断写入（验证本方法被执行）----
        try {
            java.io.File diag = new java.io.File(ctx.getCacheDir(), "p1_diag.txt");
            java.io.FileWriter fw = new java.io.FileWriter(diag);
            fw.write("P1 entered\n");
            fw.close();
            log.log("P1: diag written to " + diag);
        } catch (Exception diagEx) {
            log.log("P1: diag write FAILED: " + diagEx);
        }
        // ---- 正式开始 ----
        CameraManager cm = (CameraManager) ctx.getSystemService(Context.CAMERA_SERVICE);
        String[] ids = cm.getCameraIdList();
        log.log("P1: getCameraIdList = " + String.join(",", ids));

        JSONArray lenses = new JSONArray();
        JSONArray extra = new JSONArray();
        List<String> backIds = new ArrayList<>();
        List<String> frontIds = new ArrayList<>();

        for (String id : ids) {
            CameraCharacteristics cc = cm.getCameraCharacteristics(id);
            Integer facing = cc.get(CameraCharacteristics.LENS_FACING);
            int[] caps = cc.get(CameraCharacteristics.REQUEST_AVAILABLE_CAPABILITIES);
            boolean logicalMulti = contains(caps, CameraCharacteristics.REQUEST_AVAILABLE_CAPABILITIES_LOGICAL_MULTI_CAMERA);
            boolean backwardCompat = contains(caps, CameraCharacteristics.REQUEST_AVAILABLE_CAPABILITIES_BACKWARD_COMPATIBLE);
            Set<String> phys = logicalMulti ? cc.getPhysicalCameraIds() : java.util.Collections.<String>emptySet();

            JSONObject ex = new JSONObject();
            ex.put("logical_id", id);
            ex.put("facing", facingName(facing));
            ex.put("hardware_level", hwLevel(cc.get(CameraCharacteristics.INFO_SUPPORTED_HARDWARE_LEVEL)));
            ex.put("capabilities", capsJson(caps));
            ex.put("logical_multi_camera", logicalMulti);
            ex.put("backward_compatible", backwardCompat);
            ex.put("physical_ids", new JSONArray(phys));
            ex.put("timestamp_source", tsSource(cc));
            JSONArray skipped = new JSONArray();

            List<String> targets = new ArrayList<>();
            if (logicalMulti && !phys.isEmpty()) targets.addAll(phys);
            else targets.add(id);

            JSONArray physInfo = new JSONArray();
            for (String tid : targets) {
                CameraCharacteristics tc;
                try {
                    tc = tid.equals(id) ? cc : cm.getCameraCharacteristics(tid);
                } catch (Exception e) {
                    // 物理镜头 ID 可能不是合法 cameraId（某些厂商序列化差异）→ 回退用逻辑相机特性
                    JSONObject pi = new JSONObject();
                    pi.put("id", tid);
                    pi.put("error", "getCameraCharacteristics 失败: " + e);
                    pi.put("skipped", "物理 ID 无法直接查询");
                    physInfo.put(pi);
                    skipped.put(pi);
                    continue;
                }
                JSONObject pi = new JSONObject();
                pi.put("id", tid);
                Size pixelArray = tc.get(CameraCharacteristics.SENSOR_INFO_PIXEL_ARRAY_SIZE);
                android.util.SizeF physSize = tc.get(CameraCharacteristics.SENSOR_INFO_PHYSICAL_SIZE);
                float[] focals = tc.get(CameraCharacteristics.LENS_INFO_AVAILABLE_FOCAL_LENGTHS);
                int cfa = orDefault(tc.get(CameraCharacteristics.SENSOR_INFO_COLOR_FILTER_ARRANGEMENT), -1);
                pi.put("pixel_array", pixelArray == null ? "?" : pixelArray.getWidth() + "x" + pixelArray.getHeight());
                pi.put("sensor_mm", physSize == null ? "?" : physSize.getWidth() + "x" + physSize.getHeight());
                pi.put("focal_mm", focals == null ? new JSONArray() : new JSONArray(focals));
                pi.put("color_filter", cfaName(cfa));
                int[] tcaps = tc.get(CameraCharacteristics.REQUEST_AVAILABLE_CAPABILITIES);
                pi.put("capabilities", capsJson(tcaps));

                // 过滤：黑白 / NIR / 纯深度
                String skipReason = null;
                if (cfa == 4 /*MONO*/ || cfa == 5 /*NIR*/) skipReason = "黑白/NIR sensor";
                else if (contains(tcaps, CameraCharacteristics.REQUEST_AVAILABLE_CAPABILITIES_DEPTH_OUTPUT)
                        && !contains(tcaps, CameraCharacteristics.REQUEST_AVAILABLE_CAPABILITIES_BACKWARD_COMPATIBLE))
                    skipReason = "纯深度输出";
                if (skipReason != null) {
                    pi.put("skipped", skipReason);
                    skipped.put(pi);
                    physInfo.put(pi);
                    continue;
                }

                android.hardware.camera2.params.StreamConfigurationMap map =
                        tc.get(CameraCharacteristics.SCALER_STREAM_CONFIGURATION_MAP);
                JSONArray capsArr = new JSONArray();
                JSONArray sizesAll = new JSONArray();
                if (map != null) {
                    for (Size s : map.getOutputSizes(ImageFormat.PRIVATE)) sizesAll.put(s.getWidth() + "x" + s.getHeight());
                    int[][] want = {{1920, 1080}, {1280, 720}, {640, 480}};
                    for (int[] wh : want) {
                        Size sz = new Size(wh[0], wh[1]);
                        boolean ok = java.util.Arrays.asList(map.getOutputSizes(ImageFormat.PRIVATE)).contains(sz);
                        if (!ok) continue;
                        long minDur = map.getOutputMinFrameDuration(ImageFormat.PRIVATE, sz);
                        int maxFps = minDur > 0 ? (int) Math.floor(1e9 / minDur) : 30;
                        JSONObject cap = new JSONObject();
                        cap.put("w", wh[0]); cap.put("h", wh[1]);
                        // 严格按 C2.3：caps 元素只含 w/h/fps 三字段（字段名冻结，不加额外键）
                        cap.put("fps", Math.min(30, maxFps));
                        capsArr.put(cap);
                        pi.put("max_fps_hw_" + wh[0] + "x" + wh[1], maxFps); // 硬件峰值只进诊断
                    }
                }
                pi.put("private_sizes", sizesAll);
                physInfo.put(pi);

                if (capsArr.length() == 0) {
                    pi.put("skipped", "无标准能力档");
                    skipped.put(pi);
                    continue;
                }

                String cf = contractFacing(facing);
                if (cf == null) {
                    // 契约值域外的 facing（external 等）不进入 hello，只在诊断里记录
                    JSONObject piSkip = new JSONObject();
                    piSkip.put("id", tid);
                    piSkip.put("facing_raw", facingName(facing));
                    piSkip.put("skipped", "facing 超出 C2.3 值域(back/front)，不暴露");
                    physInfo.put(piSkip);
                    skipped.put(piSkip);
                    continue;
                }
                JSONObject lens = new JSONObject();
                lens.put("id", tid);
                lens.put("name", inferName(facing, focals, physSize, pixelArray, lenses));
                lens.put("facing", cf);
                lens.put("physical", !tid.equals(id));
                lens.put("caps", capsArr);
                lenses.put(lens);
                log.log("P1: 镜头 " + tid + " " + lens.getString("name") + " caps=" + capsArr);
            }
            ex.put("physical_detail", physInfo);
            ex.put("skipped", skipped);
            extra.put(ex);
            // 并发判定需要的是「逻辑相机」ID：每个逻辑相机只收集一次
            if (facing != null && facing == CameraCharacteristics.LENS_FACING_BACK) backIds.add(id);
            if (facing != null && facing == CameraCharacteristics.LENS_FACING_FRONT) frontIds.add(id);
            log.log("P1: 逻辑相机 " + id + " facing=" + facingName(facing)
                    + " multi=" + logicalMulti + " phys=" + phys + " 跳过=" + skipped.length());
        }

        // 并发前后双开判定（API 30）
        JSONObject concurrency = new JSONObject();
        concurrency.put("api", Build.VERSION.SDK_INT);
        if (Build.VERSION.SDK_INT >= 30 && !backIds.isEmpty() && !frontIds.isEmpty()) {
            try {
                Map<String, SessionConfiguration> configs = new HashMap<>();
                for (String cid : new String[]{backIds.get(0), frontIds.get(0)}) {
                    OutputConfiguration oc = new OutputConfiguration(new Size(1280, 720),
                            android.view.SurfaceHolder.class);
                    List<OutputConfiguration> ocs = new ArrayList<>();
                    ocs.add(oc);
                    // 仅为构造配置对象供特性判定，不会真正打开相机会话（onConfigured 不会回调）
                    configs.put(cid, new SessionConfiguration(SessionConfiguration.SESSION_REGULAR, ocs,
                            Runnable::run,
                            new android.hardware.camera2.CameraCaptureSession.StateCallback() {
                                public void onConfigured(android.hardware.camera2.CameraCaptureSession s) {}
                                public void onConfigureFailed(android.hardware.camera2.CameraCaptureSession s) {}
                            }));
                }
                boolean supported = cm.isConcurrentSessionConfigurationSupported(configs);
                concurrency.put("front_back_concurrent", supported);
                log.log("P1: 前后并发双开 supported=" + supported);
            } catch (Exception e) {
                concurrency.put("error", e.toString());
                log.log("P1: 并发判定异常 " + e);
            }
        } else {
            concurrency.put("front_back_concurrent", "未测（缺前/后相机或 API<30）");
        }

        JSONObject hello = new JSONObject();
        hello.put("t", "hello");
        hello.put("ver", 1);
        hello.put("model", Build.MODEL);
        hello.put("android", Build.VERSION.SDK_INT);
        hello.put("lenses", lenses);
        JSONObject sw = new JSONObject();
        sw.put("cam", true); sw.put("mic", true); sw.put("spk", true);
        hello.put("switches", sw);

        JSONObject diag = new JSONObject();
        diag.put("cameras", extra);
        diag.put("concurrency", concurrency);

        rw.writeText("p1-lenses.json", hello.toString(2));
        rw.writeText("p1-diag.json", diag.toString(2));
        return "P1 镜头枚举: 可暴露 " + lenses.length() + " 个镜头（详见 p1-lenses.json）";
    }

    private static String inferName(Integer facing, float[] focals, android.util.SizeF sensorMm,
                                    Size pixelArray, JSONArray existing) throws Exception {
        boolean front = facing != null && facing == CameraCharacteristics.LENS_FACING_FRONT;
        if (front) return "前置";
        // 35mm 等效焦距
        double eq = -1;
        if (focals != null && focals.length > 0 && sensorMm != null) {
            double diag = Math.hypot(sensorMm.getWidth(), sensorMm.getHeight());
            if (diag > 0) eq = focals[0] * 43.27 / diag;
        }
        String base;
        if (eq > 0 && eq < 20) base = "后置超广角";
        else if (eq > 60) base = "后置长焦";
        else base = "后置主摄";
        // 同名去重：第二个起加序号
        int n = 0;
        for (int i = 0; i < existing.length(); i++) {
            String nm = existing.getJSONObject(i).getString("name");
            if (nm.equals(base) || nm.startsWith(base)) n++;
        }
        return n == 0 ? base : base + (n + 1);
    }

    private static boolean contains(int[] arr, int v) {
        if (arr == null) return false;
        for (int x : arr) if (x == v) return true;
        return false;
    }

    private static int orDefault(Integer v, int d) { return v == null ? d : v; }

    /** C2.3 只允许 "back"/"front"；其余（external/unknown）返回 null，由调用方排除出 hello。 */
    private static String contractFacing(Integer f) {
        if (f == null) return null;
        if (f == CameraCharacteristics.LENS_FACING_BACK) return "back";
        if (f == CameraCharacteristics.LENS_FACING_FRONT) return "front";
        return null;
    }

    /** 诊断用：更细的 facing 描述（可超出契约值域）。 */
    private static String facingName(Integer f) {
        if (f == null) return "unknown";
        switch (f) {
            case CameraCharacteristics.LENS_FACING_BACK: return "back";
            case CameraCharacteristics.LENS_FACING_FRONT: return "front";
            default: return "external";
        }
    }

    private static String hwLevel(Integer l) {
        if (l == null) return "unknown";
        switch (l) {
            case CameraCharacteristics.INFO_SUPPORTED_HARDWARE_LEVEL_LEGACY: return "LEGACY";
            case CameraCharacteristics.INFO_SUPPORTED_HARDWARE_LEVEL_LIMITED: return "LIMITED";
            case CameraCharacteristics.INFO_SUPPORTED_HARDWARE_LEVEL_FULL: return "FULL";
            case CameraCharacteristics.INFO_SUPPORTED_HARDWARE_LEVEL_3: return "LEVEL_3";
            case CameraCharacteristics.INFO_SUPPORTED_HARDWARE_LEVEL_EXTERNAL: return "EXTERNAL";
            default: return String.valueOf(l);
        }
    }

    private static String tsSource(CameraCharacteristics cc) {
        if (Build.VERSION.SDK_INT < 28) return "unknown";
        Integer s = cc.get(CameraCharacteristics.SENSOR_INFO_TIMESTAMP_SOURCE);
        if (s == null) return "unknown";
        return s == CameraCharacteristics.SENSOR_INFO_TIMESTAMP_SOURCE_REALTIME ? "REALTIME(BOOTTIME)" : "MONOTONIC";
    }

    private static String cfaName(int cfa) {
        switch (cfa) {
            case 0: return "RGGB"; case 1: return "GRBG"; case 2: return "GBRG";
            case 3: return "BGGR"; case 4: return "MONO"; case 5: return "NIR";
            default: return "unknown(" + cfa + ")";
        }
    }

    private static JSONArray capsJson(int[] caps) {
        JSONArray a = new JSONArray();
        if (caps == null) return a;
        String[] names = {"BACKWARD_COMPATIBLE", "MANUAL_SENSOR", "MANUAL_POST_PROCESSING", "RAW",
                "PRIVATE_REPROCESSING", "READ_SENSOR_SETTINGS", "BURST_CAPTURE", "YUV_REPROCESSING",
                "DEPTH_OUTPUT", "CONSTRAINED_HIGH_SPEED_VIDEO", "MOTION_TRACKING", "LOGICAL_MULTI_CAMERA",
                "MONOCHROME", "SECURE_IMAGE_DATA", "SYSTEM_CAMERA", "OFFLINE_PROCESSING", "ULTRA_HIGH_RESOLUTION_SENSOR"};
        for (int c : caps) a.put(c >= 0 && c < names.length ? names[c] : String.valueOf(c));
        return a;
    }
}
