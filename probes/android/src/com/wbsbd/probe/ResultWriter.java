package com.wbsbd.probe;

import java.io.File;
import java.io.FileOutputStream;

/**
 * 结果写入：双写 —— 私有目录（可靠）+ 公共 /sdcard/Download/wbsbd-probe/（引擎可读）。
 */
public class ResultWriter {
    private final File privDir;
    private final File pubDir;

    public ResultWriter(File privDir) {
        this.privDir = privDir;
        this.pubDir = new File("/sdcard/Download/wbsbd-probe");
        privDir.mkdirs();
        pubDir.mkdirs();
    }

    public String write(String name, String mime, byte[] data) throws Exception {
        // 私有副本
        File pf = new File(privDir, name);
        try (FileOutputStream fos = new FileOutputStream(pf)) { fos.write(data); }
        // 公共副本（引擎可直接读取）
        File uf = new File(pubDir, name);
        try (FileOutputStream fos = new FileOutputStream(uf)) { fos.write(data); }
        return uf.getAbsolutePath();
    }

    public String writeText(String name, String text) throws Exception {
        return write(name, "text/plain", text.getBytes("UTF-8"));
    }
}