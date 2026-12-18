package com.wbsbd.probe;

/** libopus JNI（仅 P4 探针）。 */
public final class OpusNative {
    static { System.loadLibrary("opus_jni"); }

    public static native String version();
    /** signal: 2048=VOICE, 2049=MUSIC；返回句柄，0=失败 */
    public static native long encCreate(int rate, int ch, int bitrate, int frameMs, int complexity, int signal);
    public static native byte[] encode(long h, short[] pcm, int ch);
    public static native long decCreate(int rate, int ch);
    public static native short[] decode(long h, byte[] data, int ch);
    public static native void encDestroy(long h);
    public static native void decDestroy(long h);
}
