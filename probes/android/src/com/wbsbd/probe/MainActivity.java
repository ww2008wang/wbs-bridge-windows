package com.wbsbd.probe;

import android.Manifest;
import android.app.Activity;
import android.app.Notification;
import android.app.NotificationChannel;
import android.app.NotificationManager;
import android.content.pm.PackageManager;
import android.os.Build;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.widget.TextView;
import android.widget.Toast;

import java.io.File;

/**
 * WBS Probe 主界面：启动后自动依次跑 P1→P2→P3→P4，用通知告知进度与完成。
 * 不再依赖手动按钮点击。
 */
public class MainActivity extends Activity {

    private static final String CHANNEL = "wbs_probe";
    private static final int NOTIFY_ID = 1;
    private Handler ui;
    private File outDir;
    private ResultWriter rw;
    private NotificationManager nm;
    private ProbeLog probeLog;
    private TextView tv;

    public void onCreate(Bundle b) {
        super.onCreate(b);
        ui = new Handler(Looper.getMainLooper());
        outDir = new File(getExternalFilesDir(null), "results");
        outDir.mkdirs();
        rw = new ResultWriter(outDir);
        nm = (NotificationManager) getSystemService(NOTIFICATION_SERVICE);
        probeLog = s -> { ui.post(() -> Toast.makeText(this, s, Toast.LENGTH_SHORT).show()); notify(s); };

        tv = new TextView(this);
        tv.setText("WBS Probe · 自动运行中…\n" + Build.MANUFACTURER + " " + Build.MODEL
                + " / Android " + Build.VERSION.RELEASE + "\n结果: " + outDir);
        tv.setTextSize(14);
        tv.setPadding(32, 32, 32, 32);
        setContentView(tv);

        if (Build.VERSION.SDK_INT >= 26) {
            NotificationChannel ch = new NotificationChannel(CHANNEL, "探针进度", NotificationManager.IMPORTANCE_LOW);
            nm.createNotificationChannel(ch);
        }

        if (checkSelfPermission(Manifest.permission.CAMERA) != PackageManager.PERMISSION_GRANTED
                || checkSelfPermission(Manifest.permission.RECORD_AUDIO) != PackageManager.PERMISSION_GRANTED) {
            requestPermissions(new String[]{Manifest.permission.CAMERA, Manifest.permission.RECORD_AUDIO}, 1001);
        } else {
            startProbes();
        }
    }

    public void onRequestPermissionsResult(int code, String[] p, int[] g) {
        if (code == 1001) startProbes();
    }

    private void startProbes() {
        setText("开始跑四个探针…");
        new Thread(() -> {
            runOne("P1", () -> P1LensProbe.run(MainActivity.this, probeLog, rw));
            runOne("P2", () -> P2EncoderProbe.run(MainActivity.this, probeLog, rw));
            runOne("P3", () -> P3AecProbe.run(MainActivity.this, probeLog, rw));
            runOne("P4", () -> P4OpusProbe.run(MainActivity.this, probeLog, rw));
            ui.post(() -> {
                setText("全部完成！\n结果在: " + outDir);
                notify("✓ 四个探针全部完成");
            });
        }, "probes-all").start();
    }

    private void runOne(String name, java.util.concurrent.Callable<String> probe) {
        try {
            setText("正在跑 " + name + "…");
            notify(name + " 开始");
            String result = probe.call();
            setText(name + " 完成: " + result);
            notify("✓ " + name + ": " + result);
        } catch (Throwable e) {
            String msg = name + " 异常: " + e;
            setText("✗ " + msg);
            notify("✗ " + msg);
            try {
                java.io.StringWriter sw = new java.io.StringWriter();
                e.printStackTrace(new java.io.PrintWriter(sw));
                rw.writeText(name + "-error.txt", sw.toString());
            } catch (Exception ignored) {}
        }
    }

    private void setText(String s) {
        ui.post(() -> { if (tv != null) tv.setText(tv.getText() + "\n" + s); });
    }

    private void notify(String s) {
        Notification n = Build.VERSION.SDK_INT >= 26
                ? new Notification.Builder(this, CHANNEL)
                    .setContentTitle("WBS Probe")
                    .setContentText(s)
                    .setSmallIcon(android.R.drawable.ic_dialog_info)
                    .setOngoing(true)
                    .build()
                : new Notification.Builder(this)
                    .setContentTitle("WBS Probe")
                    .setContentText(s)
                    .setSmallIcon(android.R.drawable.ic_dialog_info)
                    .setPriority(Notification.PRIORITY_LOW)
                    .setOngoing(true)
                    .build();
        nm.notify(NOTIFY_ID, n);
    }
}