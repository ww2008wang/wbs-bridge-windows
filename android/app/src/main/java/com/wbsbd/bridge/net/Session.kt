package com.wbsbd.bridge.net

import android.util.Log
import com.wbsbd.bridge.Diag
import org.json.JSONObject
import java.nio.ByteBuffer
import java.nio.ByteOrder

/**
 * 协议会话（CONTRACTS C2.3/C2.4）
 *  - 连上发 HELLO
 *  - 收 CTRL/VIDEO/AUDIO_SPK/PING；PING 回 PONG
 *  - 2000ms PING、6000ms 无 PONG 判断链
 *  - 回调异常一律兜住，绝不让它打死读循环
 */
class Session(
    private val conn: BridgeConnection,
    private val listener: Listener,
    /** 会话代次：服务端用它丢弃「旧会话迟到的 onLinkDown」 */
    val generation: Long = 0
) {
    private companion object { const val TAG = "Session" }

    interface Listener {
        fun onHelloRequest(): String
        fun onCommand(cmd: JSONObject)
        fun onLinkDown(generation: Long, link: String)
        fun onPongRtt(rttMs: Long)
    }

    interface AudioSink { fun onSpeakerPacket(ptsUs: Long, opus: ByteArray) }

    val link: String get() = conn.link

    @Volatile private var running = false
    @Volatile private var lastPongAt = 0L
    @Volatile private var lastPingSentAt = 0L
    @Volatile var rttMs: Long = 0; private set

    fun start() {
        if (running) return
        running = true
        runCatching { conn.sendJson(Protocol.Type.HELLO, listener.onHelloRequest()) }
            .onFailure { Diag.w(TAG, "hello failed ${it.message}") }
        lastPongAt = System.currentTimeMillis()
        Thread({ heartbeat() }, "wbsd-hb").apply { isDaemon = true; start() }
        Thread({ readLoop() }, "wbsd-read").apply { isDaemon = true; start() }
    }

    private fun readLoop() {
        try {
            while (running) {
                val f = conn.read() ?: break
                when (f.type) {
                    Protocol.Type.PING -> {
                        val echo = ByteArray(f.payload.size + 8)
                        System.arraycopy(f.payload, 0, echo, 0, f.payload.size)
                        ByteBuffer.wrap(echo, f.payload.size, 8).order(ByteOrder.LITTLE_ENDIAN)
                            .putLong(System.currentTimeMillis() * 1000L)
                        conn.send(Protocol.Type.PONG, echo)
                    }
                    Protocol.Type.PONG -> {
                        lastPongAt = System.currentTimeMillis()
                        if (lastPingSentAt > 0) {
                            rttMs = lastPongAt - lastPingSentAt
                            runCatching { listener.onPongRtt(rttMs) }
                        }
                    }
                    Protocol.Type.CTRL -> {
                        val txt = String(f.payload, Charsets.UTF_8)
                        try {
                            val obj = JSONObject(txt)
                            runCatching { listener.onCommand(obj) }
                                .onFailure { Diag.e(TAG, "command handler error", it) }
                        } catch (e: Exception) {
                            Diag.w(TAG, "bad ctrl json ${e.message}")
                        }
                    }
                    Protocol.Type.AUDIO_SPK -> {
                        try {
                            (listener as? AudioSink)?.onSpeakerPacket(f.ptsUs, f.payload)
                        } catch (e: Throwable) {
                            Diag.e(TAG, "audio sink error", e)
                        }
                    }
                    else -> { /* 其它类型忽略 */ }
                }
            }
        } catch (e: Throwable) {
            Diag.e(TAG, "readLoop crashed", e)
        }
        shutdown()
    }

    private fun heartbeat() {
        while (running) {
            try { Thread.sleep(Protocol.PING_INTERVAL_MS) } catch (_: InterruptedException) { break }
            if (!running) break
            val payload = ByteBuffer.allocate(8).order(ByteOrder.LITTLE_ENDIAN)
                .putLong(System.currentTimeMillis() * 1000L).array()
            lastPingSentAt = System.currentTimeMillis()
            if (!conn.send(Protocol.Type.PING, payload)) break
            if (System.currentTimeMillis() - lastPongAt > Protocol.PONG_TIMEOUT_MS) {
                Diag.w(TAG, "heartbeat timeout ${System.currentTimeMillis() - lastPongAt}ms")
                break
            }
        }
        shutdown()
    }

    @Synchronized
    private fun shutdown() {
        if (!running) return
        running = false
        conn.close()
        runCatching { listener.onLinkDown(generation, conn.link) }
        Diag.i(TAG, "session down (${conn.link})")
    }

    fun stop() = shutdown()

    fun isAlive(): Boolean = running && conn.isAlive

    // ---- 上行 ----
    fun sendVideo(annexb: ByteArray, ptsUs: Long, keyframe: Boolean): Boolean =
        conn.send(Protocol.Type.VIDEO, annexb,
            if (keyframe) Protocol.FLAG_KEYFRAME else 0, ptsUs)

    fun sendMic(opus: ByteArray, ptsUs: Long): Boolean =
        conn.send(Protocol.Type.AUDIO_MIC, opus, 0, ptsUs)

    fun sendStats(json: String): Boolean = conn.sendJson(Protocol.Type.STATS, json)

    fun sendSwitch(cam: Boolean, mic: Boolean, spk: Boolean): Boolean =
        conn.sendJson(Protocol.Type.CTRL, """{"t":"switch","cam":$cam,"mic":$mic,"spk":$spk}""")

    fun sendCtrlJson(json: String): Boolean = conn.sendJson(Protocol.Type.CTRL, json)
}
