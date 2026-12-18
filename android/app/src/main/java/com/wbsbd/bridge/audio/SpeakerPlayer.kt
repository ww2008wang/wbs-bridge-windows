package com.wbsbd.bridge.audio

import android.media.AudioAttributes
import android.media.AudioFormat
import android.media.AudioTrack
import android.media.PlaybackParams
import com.wbsbd.bridge.Diag

/**
 * 扬声器播放（C2.2 48kHz 立体声 + C6 水位闭环）
 *
 * 闭环模型（简单、可预测）：
 *   水位 = (已写入帧 - 已播放帧) / 48000 * 1000（ms）
 *   目标 = audio_feedback.target_buffer_ms（默认 40）
 *   - 低于 target-6ms：补静音到 target+4ms（防破音，保持水位）
 *   - 高于 target+25ms：1.003 倍速（消耗更快，契约 ±0.3%）
 *   - 低于 target-25ms：0.997 倍速
 *   - 死区内：1.0
 *   - 越界（>150 / <5）：flush 重置
 * 启动时预灌到目标水位，避免靠调速慢慢爬。
 */
class SpeakerPlayer {

    private companion object {
        const val TAG = "SpeakerPlayer"
        const val RATE = 48_000
        const val BYTES_PER_FRAME = 4          // 16bit × 2ch
        const val CONTROL_MS = 80L
        const val HIGH_RESET_MS = 150.0
        const val LOW_RESET_MS = 5.0
        const val DEADBAND_MS = 8.0
        const val SPEED_DELTA = 0.003f
    }

    private var track: AudioTrack? = null
    private var thread: Thread? = null
    @Volatile private var running = false

    @Volatile var targetBufferMs: Double = 40.0
    @Volatile var bufferMs: Double = 0.0; private set
    @Volatile var currentSpeed: Float = 1.0f; private set
    val isRunning: Boolean get() = running && track != null

    private var writtenFrames: Int = 0
    private var lastHead: Int = 0
    private var headAccum: Long = 0

    fun start(): Boolean {
        stop()
        return try {
            val minBuf = AudioTrack.getMinBufferSize(
                RATE, AudioFormat.CHANNEL_OUT_STEREO, AudioFormat.ENCODING_PCM_16BIT
            )
            val bufBytes = maxOf(minBuf, RATE * BYTES_PER_FRAME * 44 / 1000)   // ≥44ms
            val attrs = AudioAttributes.Builder()
                .setUsage(AudioAttributes.USAGE_VOICE_COMMUNICATION)
                .setContentType(AudioAttributes.CONTENT_TYPE_SPEECH)
                .build()
            val fmt = AudioFormat.Builder()
                .setSampleRate(RATE)
                .setEncoding(AudioFormat.ENCODING_PCM_16BIT)
                .setChannelMask(AudioFormat.CHANNEL_OUT_STEREO)
                .build()
            val b = AudioTrack.Builder()
                .setAudioAttributes(attrs)
                .setAudioFormat(fmt)
                .setBufferSizeInBytes(bufBytes)
                .setTransferMode(AudioTrack.MODE_STREAM)
            runCatching { b.setPerformanceMode(AudioTrack.PERFORMANCE_MODE_LOW_LATENCY) }
            val t = b.build()
            if (t.state != AudioTrack.STATE_INITIALIZED) {
                Diag.e(TAG, "AudioTrack init failed"); t.release(); return false
            }
            track = t
            t.play()
            writtenFrames = 0; lastHead = 0; headAccum = 0
            prime(t)
            running = true
            thread = Thread({ controlLoop(t) }, "wbsd-spk-ctl").apply { isDaemon = true; start() }
            Diag.i(TAG, "speaker up buf=${bufBytes}B target=${targetBufferMs}ms")
            true
        } catch (e: Exception) {
            Diag.e(TAG, "speaker start failed", e); false
        }
    }

    fun setTargetBuffer(ms: Double) { targetBufferMs = ms.coerceIn(10.0, 120.0) }

    /** 暂停输出但保留 codec/track（开关只暂停，不重建，避免华为 codec 释放竞态） */
    fun pause() { runCatching { track?.pause() } }

    fun resume() { runCatching { if (running) track?.play() } }

    /** 写入 PCM；channels=1 时自动上混为立体声 */
    fun write(pcm: ByteArray, channels: Int = 2) {
        val t = track ?: return
        if (!running || pcm.isEmpty()) return
        val data = if (channels == 1) upmix(pcm) else pcm
        try {
            var off = 0
            while (off < data.size) {
                val n = t.write(data, off, data.size - off)
                if (n <= 0) break
                off += n
            }
            writtenFrames += data.size / BYTES_PER_FRAME
        } catch (e: Exception) {
            Diag.w(TAG, "write failed ${e.message}")
        }
    }

    private fun upmix(mono: ByteArray): ByteArray {
        val samples = mono.size / 2
        val out = ByteArray(samples * 4)
        var i = 0
        while (i < samples) {
            val lo = mono[i * 2]; val hi = mono[i * 2 + 1]
            out[i * 4] = lo; out[i * 4 + 1] = hi
            out[i * 4 + 2] = lo; out[i * 4 + 3] = hi
            i++
        }
        return out
    }

    private fun prime(t: AudioTrack) {
        val ms = targetBufferMs.toInt().coerceIn(10, 100)
        writeSilence(t, ms.toDouble())
        Diag.i(TAG, "primed ${ms}ms")
    }

    private fun writeSilence(t: AudioTrack, ms: Double) {
        val bytes = (RATE * BYTES_PER_FRAME * ms / 1000.0).toInt() and 0xFFFC
        if (bytes <= 0) return
        val buf = ByteArray(bytes)
        try {
            var off = 0
            while (off < bytes) {
                val n = t.write(buf, off, bytes - off)
                if (n <= 0) break
                off += n
            }
            writtenFrames += off / BYTES_PER_FRAME
        } catch (_: Exception) {}
    }

    private fun levelMs(): Double {
        val t = track ?: return 0.0
        val head = t.playbackHeadPosition
        val delta = head - lastHead
        headAccum += if (delta < 0) 0x1_0000_0000L + delta else delta.toLong()
        lastHead = head
        val written = writtenFrames.toLong() and 0xFFFF_FFFFL
        val played = headAccum and 0xFFFF_FFFFL
        val queued = (written - played) and 0xFFFF_FFFFL
        if (queued > 0x8000_0000L) return 0.0
        return queued.toDouble() / RATE * 1000.0
    }

    private fun controlLoop(t: AudioTrack) {
        while (running) {
            try { Thread.sleep(CONTROL_MS) } catch (_: InterruptedException) { break }
            if (!running) break
            val ms = levelMs()
            bufferMs = ms
            val target = targetBufferMs

            if (ms > HIGH_RESET_MS || ms < LOW_RESET_MS) {
                Diag.w(TAG, "level ${"%.0f".format(ms)}ms out of range → flush")
                runCatching { t.pause(); t.flush(); t.play() }
                writtenFrames = 0; lastHead = 0; headAccum = 0
                writeSilence(t, target)
                applySpeed(1.0f)
                continue
            }

            val err = ms - target
            when {
                err > DEADBAND_MS -> applySpeed(1.0f + SPEED_DELTA)
                err < -2.0 -> {
                    writeSilence(t, (-err + 4.0).coerceAtMost(44.0))
                    applySpeed(1.0f - SPEED_DELTA)
                }
                else -> applySpeed(1.0f)
            }
        }
    }

    private fun applySpeed(speed: Float) {
        if (Math.abs(speed - currentSpeed) < 1e-6f) return
        val t = track ?: return
        try {
            t.playbackParams = PlaybackParams().setSpeed(speed)
            currentSpeed = speed
        } catch (e: Exception) {
            Diag.w(TAG, "setSpeed failed ${e.message}")
        }
    }

    fun stop() {
        running = false
        try { thread?.join(300) } catch (_: Exception) {}
        thread = null
        try { track?.pause() } catch (_: Exception) {}
        try { track?.flush() } catch (_: Exception) {}
        try { track?.stop() } catch (_: Exception) {}
        try { track?.release() } catch (_: Exception) {}
        track = null
        writtenFrames = 0; lastHead = 0; headAccum = 0
        currentSpeed = 1.0f
        bufferMs = 0.0
    }
}
