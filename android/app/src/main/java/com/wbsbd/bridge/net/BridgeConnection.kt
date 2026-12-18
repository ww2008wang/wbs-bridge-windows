package com.wbsbd.bridge.net

import android.util.Log
import java.io.DataInputStream
import java.io.DataOutputStream
import java.io.EOFException
import java.io.IOException
import java.nio.ByteBuffer
import java.nio.ByteOrder
import java.util.concurrent.LinkedBlockingQueue
import java.util.concurrent.TimeUnit

/**
 * 一条 Host 连接（USB 经 adb forward 进来，或 WiFi 由手机主动连出）。
 * 线程安全的帧发送 + 阻塞读帧。
 */
class BridgeConnection(
    private val input: DataInputStream,
    private val output: DataOutputStream,
    /** "usb" | "wifi" */
    val link: String,
    private val closeAction: () -> Unit,
    private val onDetached: (BridgeConnection) -> Unit = {}
) {
    private companion object { const val TAG = "BridgeConnection" }

    @Volatile private var alive = true
    private val seqs = IntArray(16)

    /**
     * 专用写线程 + 队列：Android 的 StrictMode 禁止在主线程做网络写，
     * 而统计/开关帧天然从主线程触发，必须异步化，否则会被
     * NetworkOnMainThreadException 静默丢弃。
     * 队列同时起到削峰作用（视频高码率时不阻塞采集线程）。
     */
    private val outQueue = LinkedBlockingQueue<ByteArray>(256)
    private var writer: Thread? = null

    val isAlive: Boolean get() = alive

    init {
        writer = Thread({ writerLoop() }, "wbsd-writer-$link").apply {
            isDaemon = true
            start()
        }
    }

    fun send(type: Int, payload: ByteArray, flags: Int = 0, ptsUs: Long = 0L): Boolean {
        if (!alive) return false
        val seq = synchronized(seqs) {
            val s = seqs[type and 0x0F]
            seqs[type and 0x0F] = (s + 1) and 0xFFFF
            s
        }
        val bytes = Frame(type, flags, seq, ptsUs, payload).serialize()
        if (!outQueue.offer(bytes)) {
            // 队列满：丢弃最旧的一帧（媒体场景宁可丢帧也不阻塞）
            outQueue.poll()
            if (!outQueue.offer(bytes)) return false
        }
        return true
    }

    private fun writerLoop() {
        while (alive) {
            val bytes: ByteArray? = try {
                outQueue.poll(200, TimeUnit.MILLISECONDS)
            } catch (e: InterruptedException) {
                null
            }
            if (bytes == null) continue
            try {
                output.write(bytes)
                output.flush()
            } catch (e: IOException) {
                Log.w(TAG, "write failed: ${e.message}")
                alive = false
                break
            }
        }
    }

    fun sendJson(type: Int, json: String): Boolean =
        send(type, json.toByteArray(Charsets.UTF_8))

    /** 阻塞读取一帧；连接断开返回 null */
    fun read(): Frame? {
        if (!alive) return null
        return try {
            val header = ByteArray(Protocol.HEADER_SIZE)
            input.readFully(header)
            val len = ByteBuffer.wrap(header).order(ByteOrder.LITTLE_ENDIAN).getInt(15)
            if (len < 0 || len > 8 * 1024 * 1024) {
                Log.w(TAG, "bad payload len=$len, closing")
                close(); return null
            }
            val payload = ByteArray(len)
            if (len > 0) input.readFully(payload)
            Frame.parse(header, payload)
        } catch (e: EOFException) {
            Log.i(TAG, "peer closed ($link)")
            close(); null
        } catch (e: IOException) {
            Log.i(TAG, "read error: ${e.message}")
            close(); null
        }
    }

    fun close() {
        if (!alive) return
        alive = false
        outQueue.clear()
        try { writer?.interrupt() } catch (_: Exception) {}
        try { closeAction() } catch (_: Exception) {}
        try { onDetached(this) } catch (_: Exception) {}
    }
}
