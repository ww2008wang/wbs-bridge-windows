package com.wbsbd.bridge.video

import android.media.MediaCodec
import android.media.MediaCodecInfo
import android.media.MediaFormat
import android.os.Bundle
import android.view.Surface
import com.wbsbd.bridge.Diag

/**
 * H.264 硬编（Surface 输入，BLOCK-01 参数）
 *  - CBR / B帧 0 / I帧 2s / intra-refresh
 *  - **不设 KEY_LATENCY**（本机不支持 FEATURE_LowLatency）
 *  - 输出转 Annex-B，关键帧前置 SPS/PPS（C2.2）
 */
class H264Encoder {

    private companion object {
        const val TAG = "H264Encoder"
        const val MIME = MediaFormat.MIMETYPE_VIDEO_AVC
        const val TIMEOUT_US = 10_000L
    }

    interface Sink { fun onEncoded(annexb: ByteArray, ptsUs: Long, keyframe: Boolean) }

    private var codec: MediaCodec? = null
    private var surface: Surface? = null
    private var drain: Thread? = null
    @Volatile private var running = false
    private var spsPps: ByteArray? = null

    var width = 1920; private set
    var height = 1080; private set
    var fps = 30; private set
    var bitrateBps = 6_000_000; private set

    @Volatile var measuredFps: Double = 0.0; private set
    @Volatile var measuredBitrateKbps: Double = 0.0; private set
    @Volatile var lastInterOutputMs: Double = 0.0; private set

    private var framesInWindow = 0
    private var bytesInWindow = 0
    private var windowStartNs = System.nanoTime()
    private var lastOutNs = 0L

    val outputSurface: Surface? get() = surface
    val isRunning: Boolean get() = running && codec != null

    fun configure(w: Int, h: Int, fps: Int, bitrateBps: Int): Boolean {
        release()
        width = w; height = h; this.fps = fps; this.bitrateBps = bitrateBps
        return try {
            val fmt = MediaFormat.createVideoFormat(MIME, w, h).apply {
                setInteger(MediaFormat.KEY_BIT_RATE, bitrateBps)
                setInteger(MediaFormat.KEY_FRAME_RATE, fps)
                setInteger(MediaFormat.KEY_I_FRAME_INTERVAL, 2)
                setInteger(MediaFormat.KEY_COLOR_FORMAT, MediaCodecInfo.CodecCapabilities.COLOR_FormatSurface)
                setInteger(MediaFormat.KEY_BITRATE_MODE, MediaCodecInfo.EncoderCapabilities.BITRATE_MODE_CBR)
                runCatching { setInteger(MediaFormat.KEY_MAX_B_FRAMES, 0) }
                runCatching { setInteger(MediaFormat.KEY_INTRA_REFRESH_PERIOD, fps) }
            }
            val c = MediaCodec.createEncoderByType(MIME)
            c.configure(fmt, null, null, MediaCodec.CONFIGURE_FLAG_ENCODE)
            surface = c.createInputSurface()
            c.start()
            codec = c
            Diag.i(TAG, "h264 up ${c.name} ${w}x${h}@$fps ${bitrateBps / 1000}kbps")
            true
        } catch (e: Exception) {
            Diag.e(TAG, "configure failed", e)
            release()
            false
        }
    }

    fun start(sink: Sink) {
        if (running) return
        running = true
        drain = Thread({ loop(sink) }, "wbsd-enc").apply { isDaemon = true; start() }
    }

    private fun loop(sink: Sink) {
        val info = MediaCodec.BufferInfo()
        while (running) {
            val c = codec ?: break
            val idx = try { c.dequeueOutputBuffer(info, TIMEOUT_US) } catch (e: Exception) {
                Diag.w(TAG, "dequeue failed ${e.message}"); break
            }
            when {
                idx == MediaCodec.INFO_OUTPUT_FORMAT_CHANGED -> {
                    val f = c.outputFormat
                    val bos = java.io.ByteArrayOutputStream()
                    f.getByteBuffer("csd-0")?.let { AnnexB.append(it, bos) }
                    f.getByteBuffer("csd-1")?.let { AnnexB.append(it, bos) }
                    if (bos.size() > 0) spsPps = bos.toByteArray()
                    Diag.i(TAG, "output format csd=${spsPps?.size ?: 0}B")
                }
                idx >= 0 -> {
                    val buf = c.getOutputBuffer(idx)
                    var out: ByteArray? = null
                    var key = false
                    if (buf != null && info.size > 0) {
                        val isKey = (info.flags and MediaCodec.BUFFER_FLAG_KEY_FRAME) != 0 ||
                                (info.flags and MediaCodec.BUFFER_FLAG_CODEC_CONFIG) != 0
                        buf.position(info.offset); buf.limit(info.offset + info.size)
                        val raw = ByteArray(info.size); buf.get(raw)
                        val bos = java.io.ByteArrayOutputStream(info.size + 64)
                        if (isKey) spsPps?.let { bos.write(it) }
                        AnnexB.avccToAnnexB(raw, bos)
                        if (bos.size() > 0) { out = bos.toByteArray(); key = isKey; bytesInWindow += out.size }
                    }
                    c.releaseOutputBuffer(idx, false)
                    if (out != null) {
                        framesInWindow++
                        val now = System.nanoTime()
                        if (lastOutNs > 0) lastInterOutputMs = (now - lastOutNs) / 1e6
                        lastOutNs = now
                        refresh(now)
                        sink.onEncoded(out, info.presentationTimeUs, key)
                    }
                }
            }
        }
        Diag.i(TAG, "drain exit")
    }

    private fun refresh(now: Long) {
        val dt = now - windowStartNs
        if (dt >= 1_000_000_000L) {
            measuredFps = framesInWindow * 1e9 / dt
            measuredBitrateKbps = bytesInWindow * 8.0 / 1000.0 / (dt / 1e9)
            framesInWindow = 0; bytesInWindow = 0; windowStartNs = now
        }
    }

    fun requestKeyFrame(): Boolean {
        val c = codec ?: return false
        return try {
            c.setParameters(Bundle().apply { putInt(MediaCodec.PARAMETER_KEY_REQUEST_SYNC_FRAME, 0) })
            true
        } catch (e: Exception) {
            Diag.w(TAG, "request keyframe failed ${e.message}"); false
        }
    }

    fun release() {
        running = false
        try { drain?.join(600) } catch (_: Exception) {}
        drain = null
        try { codec?.stop() } catch (_: Exception) {}
        try { codec?.release() } catch (_: Exception) {}
        codec = null
        try { surface?.release() } catch (_: Exception) {}
        surface = null
        spsPps = null
        Diag.i(TAG, "h264 released")
    }
}

/** AVCC(length-prefixed) → Annex-B */
object AnnexB {
    private val START = byteArrayOf(0, 0, 0, 1)

    fun avccToAnnexB(data: ByteArray, out: java.io.ByteArrayOutputStream) {
        var p = 0
        while (p + 4 <= data.size) {
            val len = ((data[p].toInt() and 0xFF) shl 24) or
                    ((data[p + 1].toInt() and 0xFF) shl 16) or
                    ((data[p + 2].toInt() and 0xFF) shl 8) or
                    (data[p + 3].toInt() and 0xFF)
            p += 4
            if (len <= 0 || p + len > data.size) break
            out.write(START); out.write(data, p, len)
            p += len
        }
    }

    /** csd（SPS/PPS）追加；已含起始码则原样 */
    fun append(csd: java.nio.ByteBuffer, out: java.io.ByteArrayOutputStream) {
        val d = csd.duplicate()
        val a = ByteArray(d.remaining()); d.get(a)
        if (a.isEmpty()) return
        val hasStart = a.size >= 4 && a[0].toInt() == 0 && a[1].toInt() == 0 &&
                (a[2].toInt() == 1 || (a[2].toInt() == 0 && a[3].toInt() == 1))
        if (hasStart) out.write(a) else { out.write(START); out.write(a) }
    }
}
