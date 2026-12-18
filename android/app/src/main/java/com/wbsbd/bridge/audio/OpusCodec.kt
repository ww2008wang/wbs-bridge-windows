package com.wbsbd.bridge.audio

import android.media.MediaCodec
import android.media.MediaCodecList
import android.media.MediaFormat
import android.util.Log
import com.wbsbd.bridge.Diag
import java.util.concurrent.LinkedBlockingQueue

/**
 * Opus 编解码（平台 MediaCodec）
 *
 * 本机实测结论（Hinova ALH-BD00 / API30）：
 *  - 编码器 c2.android.opus.encoder 可用
 *  - 解码器 **不接受 csd-0(OpusHead)**，设置后 configure/start 抛 IllegalStateException
 *  - 解码器优先用软件实现，减少与相机硬编的资源竞争
 *  - 声道按 Opus TOC 的 s 位决定，**每次会话只创建一次**（不在中途重建）
 */
object OpusCodec {

    private const val TAG = "OpusCodec"
    private const val TIMEOUT_US = 5_000L

    // ---------------------------------------------------------------- 编码
    class Encoder(
        private val sampleRate: Int,
        private val channels: Int,
        private val bitrate: Int,
        private val onPacket: (opus: ByteArray, ptsUs: Long) -> Unit
    ) {
        private var codec: MediaCodec? = null
        private var thread: Thread? = null
        @Volatile private var running = false
        @Volatile var lastError: String = ""
            private set
        private val queue = LinkedBlockingQueue<Pcm>(64)

        private class Pcm(val data: ByteArray, val ptsUs: Long)

        fun start(): Boolean = try {
            val fmt = MediaFormat.createAudioFormat(MediaFormat.MIMETYPE_AUDIO_OPUS, sampleRate, channels).apply {
                setInteger(MediaFormat.KEY_BIT_RATE, bitrate)
                setInteger(MediaFormat.KEY_MAX_INPUT_SIZE, 8192)
                runCatching { setInteger(MediaFormat.KEY_COMPLEXITY, 5) }
            }
            val c = MediaCodec.createEncoderByType(MediaFormat.MIMETYPE_AUDIO_OPUS)
            c.configure(fmt, null, null, MediaCodec.CONFIGURE_FLAG_ENCODE)
            c.start()
            codec = c
            running = true
            thread = Thread({ loop() }, "wbsd-opus-enc").apply { isDaemon = true; start() }
            Diag.i(TAG, "encoder up ${c.name}")
            true
        } catch (e: Exception) {
            lastError = e.javaClass.simpleName + ":" + (e.message ?: "")
            Diag.w(TAG, "encoder start failed $lastError")
            false
        }

        fun feed(pcm: ByteArray, ptsUs: Long) {
            if (running) queue.offer(Pcm(pcm, ptsUs))
        }

        private fun loop() {
            val info = MediaCodec.BufferInfo()
            val c = codec ?: return
            while (running) {
                val pcm = queue.poll()
                if (pcm != null) {
                    try {
                        val idx = c.dequeueInputBuffer(TIMEOUT_US)
                        if (idx >= 0) {
                            val buf = c.getInputBuffer(idx)!!
                            buf.clear(); buf.put(pcm.data)
                            c.queueInputBuffer(idx, 0, pcm.data.size, pcm.ptsUs, 0)
                        }
                    } catch (e: Exception) {
                        lastError = e.javaClass.simpleName
                    }
                }
                while (true) {
                    val outIdx = try { c.dequeueOutputBuffer(info, 0) } catch (e: Exception) { -1 }
                    if (outIdx == MediaCodec.INFO_OUTPUT_FORMAT_CHANGED) continue
                    if (outIdx < 0) break
                    try {
                        val buf = c.getOutputBuffer(outIdx)
                        if (buf != null && info.size > 0) {
                            buf.position(info.offset); buf.limit(info.offset + info.size)
                            val opus = ByteArray(info.size); buf.get(opus)
                            onPacket(opus, info.presentationTimeUs)
                        }
                    } finally {
                        try { c.releaseOutputBuffer(outIdx, false) } catch (_: Exception) {}
                    }
                }
                if (pcm == null) Thread.sleep(2)
            }
        }

        fun stop() {
            running = false
            try { thread?.join(500) } catch (_: Exception) {}
            thread = null
            try { codec?.stop() } catch (_: Exception) {}
            try { codec?.release() } catch (_: Exception) {}
            codec = null
            queue.clear()
        }
    }

    // ---------------------------------------------------------------- 解码
    class Decoder(
        private val sampleRate: Int,
        private val channels: Int,
        private val onPcm: (pcm: ByteArray) -> Unit
    ) {
        private var codec: MediaCodec? = null
        private var thread: Thread? = null
        @Volatile private var running = false
        private val queue = LinkedBlockingQueue<ByteArray>(64)

        @Volatile var pcmCallbacks: Long = 0; private set
        @Volatile var inQueued: Long = 0; private set
        @Volatile var inFail: Long = 0; private set
        @Volatile var outEmpty: Long = 0; private set
        @Volatile var lastError: String = ""; private set

        fun start(): Boolean = try {
            val fmt = MediaFormat.createAudioFormat(MediaFormat.MIMETYPE_AUDIO_OPUS, sampleRate, channels).apply {
                setInteger(MediaFormat.KEY_MAX_INPUT_SIZE, 8192)
                // 注意：本机解码器不接受 csd-0(OpusHead)，刻意不设置
            }
            // 优先纯软件解码器（与相机硬编并存更稳）
            val c = listOf("OMX.google.opus.decoder", "c2.android.opus.decoder")
                .firstNotNullOfOrNull { n ->
                    runCatching { MediaCodec.createByCodecName(n) }
                        .onFailure { lastError = "create $n failed" }
                        .getOrNull()
                } ?: MediaCodec.createDecoderByType(MediaFormat.MIMETYPE_AUDIO_OPUS)

            c.configure(fmt, null, null, 0)
            c.start()
            codec = c
            running = true
            thread = Thread({ loop() }, "wbsd-opus-dec").apply { isDaemon = true; start() }
            Diag.i(TAG, "decoder up ${c.name} ch=$channels")
            true
        } catch (e: Exception) {
            lastError = e.javaClass.simpleName + ":" + (e.message ?: "")
            Diag.w(TAG, "decoder start failed $lastError codecs=${codecs(MediaFormat.MIMETYPE_AUDIO_OPUS)}")
            false
        }

        fun feed(opus: ByteArray) {
            if (running) queue.offer(opus)
        }

        private fun loop() {
            val info = MediaCodec.BufferInfo()
            val c = codec ?: return
            while (running) {
                val pkt = queue.poll()
                if (pkt != null) {
                    try {
                        val idx = c.dequeueInputBuffer(TIMEOUT_US)
                        if (idx >= 0) {
                            val buf = c.getInputBuffer(idx)!!
                            buf.clear(); buf.put(pkt)
                            c.queueInputBuffer(idx, 0, pkt.size, 0, 0)
                            inQueued++
                        } else inFail++
                    } catch (e: Exception) {
                        inFail++
                        lastError = e.javaClass.simpleName + ":" + (e.message ?: "")
                    }
                }
                while (true) {
                    val outIdx = try { c.dequeueOutputBuffer(info, 0) } catch (e: Exception) { -1 }
                    if (outIdx == MediaCodec.INFO_OUTPUT_FORMAT_CHANGED) continue
                    if (outIdx < 0) { outEmpty++; break }
                    try {
                        val buf = c.getOutputBuffer(outIdx)
                        if (buf != null && info.size > 0) {
                            buf.position(info.offset); buf.limit(info.offset + info.size)
                            val pcm = ByteArray(info.size); buf.get(pcm)
                            pcmCallbacks++
                            onPcm(pcm)
                        }
                    } finally {
                        try { c.releaseOutputBuffer(outIdx, false) } catch (_: Exception) {}
                    }
                }
                if (pkt == null) Thread.sleep(2)
            }
        }

        fun stop() {
            running = false
            try { thread?.join(500) } catch (_: Exception) {}
            thread = null
            try { codec?.stop() } catch (_: Exception) {}
            try { codec?.release() } catch (_: Exception) {}
            codec = null
            queue.clear()
        }
    }

    // ---------------------------------------------------------------- 能力探测
    fun hasEncoder(): Boolean = exists(MediaFormat.MIMETYPE_AUDIO_OPUS, true)

    fun codecs(mime: String): List<String> = try {
        MediaCodecList(MediaCodecList.REGULAR_CODECS).codecInfos
            .filter { ci -> ci.supportedTypes.any { it.equals(mime, ignoreCase = true) } }
            .map { "${it.name}${if (it.isEncoder) "(enc)" else "(dec)"}" }
    } catch (e: Exception) {
        listOf("err:" + (e.message ?: "?"))
    }

    private fun exists(mime: String, encode: Boolean): Boolean = try {
        val c = if (encode) MediaCodec.createEncoderByType(mime) else MediaCodec.createDecoderByType(mime)
        c.release(); true
    } catch (e: Exception) {
        Diag.w(TAG, "probe $mime encode=$encode -> ${e.message}")
        false
    }

    // ---------------------------------------------------------------- 自检
    /** 编码 → 三种解码配置，返回计数（诊断指令 opus_selftest 使用） */
    fun selfTest(): org.json.JSONObject {
        val out = org.json.JSONObject()
        val packets = ArrayList<ByteArray>()
        val info = MediaCodec.BufferInfo()
        try {
            val enc = MediaCodec.createEncoderByType(MediaFormat.MIMETYPE_AUDIO_OPUS)
            val fmt = MediaFormat.createAudioFormat(MediaFormat.MIMETYPE_AUDIO_OPUS, 48000, 1).apply {
                setInteger(MediaFormat.KEY_BIT_RATE, 24000)
                setInteger(MediaFormat.KEY_MAX_INPUT_SIZE, 8192)
            }
            enc.configure(fmt, null, null, MediaCodec.CONFIGURE_FLAG_ENCODE)
            enc.start()
            val pcm = ByteArray(960)
            var pts = 0L; var fed = 0
            for (i in 0 until 40) {
                val idx = enc.dequeueInputBuffer(20000)
                if (idx >= 0) {
                    val b = enc.getInputBuffer(idx)!!
                    b.clear(); b.put(pcm)
                    enc.queueInputBuffer(idx, 0, pcm.size, pts, 0)
                    pts += 10000; fed++
                }
                while (true) {
                    val oi = enc.dequeueOutputBuffer(info, 0)
                    if (oi < 0) break
                    if (info.size > 0) {
                        val b = enc.getOutputBuffer(oi)!!
                        b.position(info.offset); b.limit(info.offset + info.size)
                        val a = ByteArray(info.size); b.get(a); packets.add(a)
                    }
                    enc.releaseOutputBuffer(oi, false)
                }
            }
            try { enc.stop() } catch (_: Exception) {}
            enc.release()
            out.put("enc_fed", fed).put("enc_packets", packets.size)
        } catch (e: Exception) {
            out.put("enc_error", e.javaClass.simpleName + ":" + (e.message ?: ""))
            return out
        }
        out.put("dec_csd", tryDecode(packets, true, 1))
        out.put("dec_nocsd", tryDecode(packets, false, 1))
        return out
    }

    private fun tryDecode(packets: List<ByteArray>, withCsd: Boolean, ch: Int): org.json.JSONObject {
        val r = org.json.JSONObject()
        var codec: MediaCodec? = null
        val info = MediaCodec.BufferInfo()
        try {
            val fmt = MediaFormat.createAudioFormat(MediaFormat.MIMETYPE_AUDIO_OPUS, 48000, ch).apply {
                setInteger(MediaFormat.KEY_MAX_INPUT_SIZE, 8192)
                if (withCsd) runCatching { setByteBuffer("csd-0", opusHead(ch)) }
            }
            codec = MediaCodec.createDecoderByType(MediaFormat.MIMETYPE_AUDIO_OPUS)
            codec.configure(fmt, null, null, 0)
            codec.start()
            var inOk = 0; var inFail = 0; var outN = 0; var bytes = 0
            for (p in packets) {
                val ii = codec.dequeueInputBuffer(5000)
                if (ii >= 0) {
                    val b = codec.getInputBuffer(ii)!!
                    b.clear(); b.put(p); codec.queueInputBuffer(ii, 0, p.size, 0, 0); inOk++
                } else inFail++
                while (true) {
                    val oi = codec.dequeueOutputBuffer(info, 0)
                    if (oi < 0) break
                    if (info.size > 0) { outN++; bytes += info.size }
                    codec.releaseOutputBuffer(oi, false)
                }
            }
            r.put("in_ok", inOk).put("in_fail", inFail).put("out", outN).put("pcm_bytes", bytes)
        } catch (e: Exception) {
            r.put("error", e.javaClass.simpleName + ":" + (e.message ?: ""))
        } finally {
            try { codec?.stop() } catch (_: Exception) {}
            try { codec?.release() } catch (_: Exception) {}
        }
        return r
    }

    private fun opusHead(channels: Int): java.nio.ByteBuffer {
        val b = java.nio.ByteBuffer.allocate(19).order(java.nio.ByteOrder.LITTLE_ENDIAN)
        b.put("OpusHead".toByteArray(Charsets.US_ASCII))
        b.put(1); b.put(channels.toByte()); b.putShort(312); b.putInt(48000)
        b.putShort(0); b.put(0); b.rewind()
        return b
    }
}
