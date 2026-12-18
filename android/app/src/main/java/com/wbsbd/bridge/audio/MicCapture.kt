package com.wbsbd.bridge.audio

import android.media.AudioFormat
import android.media.AudioRecord
import android.media.MediaRecorder
import android.media.audiofx.AcousticEchoCanceler
import android.media.audiofx.AutomaticGainControl
import android.media.audiofx.NoiseSuppressor
import com.wbsbd.bridge.Diag

/**
 * 麦克风采集：48kHz 单声道 16bit，每 10ms 一帧（960B）
 *
 * AEC 策略：扬声器开（会议）→ VOICE_COMMUNICATION + AEC + NS；
 *          扬声器关（纯麦克风）→ VOICE_RECOGNITION。
 * BLOCK-01 实测：本机 AGC 不可用 → 不启用。
 */
class MicCapture {

    private companion object {
        const val TAG = "MicCapture"
        const val SAMPLE_RATE = 48_000
        const val FRAME_BYTES = SAMPLE_RATE / 100 * 2      // 10ms, 16bit mono
    }

    private var record: AudioRecord? = null
    private var thread: Thread? = null
    @Volatile private var running = false

    private var aec: AcousticEchoCanceler? = null
    private var ns: NoiseSuppressor? = null
    private var agc: AutomaticGainControl? = null

    @Volatile var aecEnabled: Boolean = false; private set
    @Volatile var nsEnabled: Boolean = false; private set
    val isRunning: Boolean get() = running && record != null

    var onFrame: ((pcm: ByteArray, ptsUs: Long) -> Unit)? = null

    fun start(withAec: Boolean): Boolean {
        stop()
        val source = if (withAec) MediaRecorder.AudioSource.VOICE_COMMUNICATION
        else MediaRecorder.AudioSource.VOICE_RECOGNITION
        return try {
            val minBuf = AudioRecord.getMinBufferSize(
                SAMPLE_RATE, AudioFormat.CHANNEL_IN_MONO, AudioFormat.ENCODING_PCM_16BIT
            )
            val r = AudioRecord(
                source, SAMPLE_RATE,
                AudioFormat.CHANNEL_IN_MONO, AudioFormat.ENCODING_PCM_16BIT,
                maxOf(minBuf, FRAME_BYTES * 10)
            )
            if (r.state != AudioRecord.STATE_INITIALIZED) {
                Diag.e(TAG, "AudioRecord init failed source=$source")
                r.release(); return false
            }
            record = r

            if (withAec) {
                val sid = r.audioSessionId
                if (AcousticEchoCanceler.isAvailable()) {
                    aec = AcousticEchoCanceler.create(sid)?.apply { enabled = true }
                    aecEnabled = aec?.enabled == true
                }
                if (NoiseSuppressor.isAvailable()) {
                    ns = NoiseSuppressor.create(sid)?.apply { enabled = true }
                    nsEnabled = ns?.enabled == true
                }
                if (AutomaticGainControl.isAvailable()) {
                    agc = AutomaticGainControl.create(sid)?.apply { enabled = true }
                }
            }

            r.startRecording()
            running = true
            thread = Thread({ loop(r) }, "wbsd-mic").apply { isDaemon = true; start() }
            Diag.i(TAG, "mic up source=$source aec=$aecEnabled ns=$nsEnabled agc=${agc != null}")
            true
        } catch (e: SecurityException) {
            Diag.e(TAG, "no RECORD_AUDIO permission", e); false
        } catch (e: Exception) {
            Diag.e(TAG, "mic start failed", e); false
        }
    }

    private fun loop(r: AudioRecord) {
        val buf = ByteArray(FRAME_BYTES)
        while (running) {
            val n = try { r.read(buf, 0, buf.size) } catch (e: Exception) { -1 }
            if (n < 0) { Diag.w(TAG, "read error $n"); break }
            if (n == 0) continue
            val frame = if (n == FRAME_BYTES) buf.copyOf() else buf.copyOf(n)
            onFrame?.invoke(frame, System.nanoTime() / 1000L)
        }
    }

    fun stop() {
        running = false
        try { thread?.join(400) } catch (_: Exception) {}
        thread = null
        try { record?.stop() } catch (_: Exception) {}
        try { record?.release() } catch (_: Exception) {}
        record = null
        try { aec?.release() } catch (_: Exception) {}
        try { ns?.release() } catch (_: Exception) {}
        try { agc?.release() } catch (_: Exception) {}
        aec = null; ns = null; agc = null
        aecEnabled = false; nsEnabled = false
    }
}
