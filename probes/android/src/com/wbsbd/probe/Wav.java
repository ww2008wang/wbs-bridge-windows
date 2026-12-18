package com.wbsbd.probe;

import java.nio.ByteBuffer;
import java.nio.ByteOrder;

/** 极简 WAV 读写（PCM16）与线性重采样。 */
public final class Wav {
    private Wav() {}

    /** 解析 PCM16 WAV，返回 {sampleRate, channels, samples(交错)}。 */
    public static Object[] parse(byte[] b) throws Exception {
        if (b.length < 44 || b[0] != 'R' || b[1] != 'I' || b[2] != 'F' || b[3] != 'F')
            throw new IllegalArgumentException("非 RIFF WAV");
        ByteBuffer bb = ByteBuffer.wrap(b).order(ByteOrder.LITTLE_ENDIAN);
        int rate = 0, ch = 0, bits = 0;
        int dataOff = -1, dataLen = 0;
        int pos = 12;
        while (pos + 8 <= b.length) {
            String id = new String(b, pos, 4, "US-ASCII");
            int len = bb.getInt(pos + 4);
            if (id.equals("fmt ")) {
                int fmt = bb.getShort(pos + 8) & 0xFFFF;
                ch = bb.getShort(pos + 10) & 0xFFFF;
                rate = bb.getInt(pos + 12);
                bits = bb.getShort(pos + 22) & 0xFFFF;
                if (fmt != 1) throw new IllegalArgumentException("非 PCM WAV fmt=" + fmt);
            } else if (id.equals("data")) {
                dataOff = pos + 8;
                dataLen = Math.min(len, b.length - dataOff);
            }
            pos += 8 + len + (len & 1);
        }
        if (dataOff < 0 || bits != 16) throw new IllegalArgumentException("WAV 缺 data 或非 16bit");
        short[] s = new short[dataLen / 2];
        ByteBuffer.wrap(b, dataOff, dataLen).order(ByteOrder.LITTLE_ENDIAN).asShortBuffer().get(s);
        return new Object[]{rate, ch, s};
    }

    /** 线性插值重采样（单声道）。 */
    public static short[] resampleMono(short[] in, int fromRate, int toRate) {
        if (fromRate == toRate) return in;
        int n = (int) ((long) in.length * toRate / fromRate);
        short[] out = new short[n];
        double step = (double) fromRate / toRate;
        for (int i = 0; i < n; i++) {
            double p = i * step;
            int i0 = (int) p;
            int i1 = Math.min(i0 + 1, in.length - 1);
            double f = p - i0;
            out[i] = (short) (in[i0] * (1 - f) + in[i1] * f);
        }
        return out;
    }

    public static byte[] encode(short[] pcm, int rate, int ch) {
        int dataLen = pcm.length * 2;
        ByteBuffer bb = ByteBuffer.allocate(44 + dataLen).order(ByteOrder.LITTLE_ENDIAN);
        bb.put(new byte[]{'R', 'I', 'F', 'F'});
        bb.putInt(36 + dataLen);
        bb.put(new byte[]{'W', 'A', 'V', 'E'});
        bb.put(new byte[]{'f', 'm', 't', ' '});
        bb.putInt(16);
        bb.putShort((short) 1);           // PCM
        bb.putShort((short) ch);
        bb.putInt(rate);
        bb.putInt(rate * ch * 2);         // byte rate
        bb.putShort((short) (ch * 2));    // block align
        bb.putShort((short) 16);
        bb.put(new byte[]{'d', 'a', 't', 'a'});
        bb.putInt(dataLen);
        for (short v : pcm) bb.putShort(v);
        return bb.array();
    }

    public static double rmsDbfs(short[] s, int from, int to) {
        from = Math.max(0, from); to = Math.min(s.length, to);
        if (to <= from) return -120;
        double acc = 0;
        for (int i = from; i < to; i++) { double v = s[i] / 32768.0; acc += v * v; }
        double rms = Math.sqrt(acc / (to - from));
        return rms <= 1e-9 ? -120 : 20 * Math.log10(rms);
    }
}
