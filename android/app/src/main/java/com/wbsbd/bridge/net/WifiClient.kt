package com.wbsbd.bridge.net

import android.util.Log
import java.io.BufferedInputStream
import java.io.BufferedOutputStream
import java.io.DataInputStream
import java.io.DataOutputStream
import java.net.InetSocketAddress
import java.net.Socket

/**
 * WiFi 客户端模式：**手机主动连电脑**（用户要求的连接方向）
 *
 * 与 USB 路径完全相同的一套 C2 协议，只是承载换成了 TCP:
 *   手机 ──connect──▶ 电脑(监听 27183)
 *
 * 失败按 0.5/1/2/5s 退避重连；stop() 立即停止。
 * 说明：契约 v1 规定「PC 找手机」，本类为 v2 变更做准备（见 BLOCK-02 状态报告）。
 */
class WifiClient(
    private val onConnection: (BridgeConnection) -> Unit,
    private val onState: (state: String, detail: String) -> Unit
) {
    private companion object {
        const val TAG = "WifiClient"
        val BACKOFF = longArrayOf(500, 1000, 2000, 5000)
    }

    @Volatile private var running = false
    @Volatile private var connecting = false
    private var thread: Thread? = null
    private var socket: Socket? = null

    @Volatile var host: String = ""
        private set
    @Volatile var port: Int = Protocol.TCP_PORT
        private set

    val isRunning: Boolean get() = running

    fun start(host: String, port: Int = Protocol.TCP_PORT) {
        stop()
        this.host = host
        this.port = port
        running = true
        thread = Thread({ loop() }, "wbsd-wifi-client").apply { isDaemon = true; start() }
        Log.i(TAG, "wifi client → $host:$port")
    }

    fun stop() {
        running = false
        try { socket?.close() } catch (_: Exception) {}
        socket = null
        try { thread?.join(600) } catch (_: Exception) {}
        thread = null
        connecting = false
        onState("idle", "")
    }

    private fun loop() {
        var attempt = 0
        while (running) {
            if (attempt > 0) {
                val wait = BACKOFF[minOf(attempt - 1, BACKOFF.size - 1)]
                onState("retry", "第 ${attempt} 次重连，${wait}ms 后…")
                try { Thread.sleep(wait) } catch (_: InterruptedException) { break }
                if (!running) break
            }
            attempt++

            onState("connecting", "$host:$port")
            try {
                val s = Socket()
                s.tcpNoDelay = true
                s.sendBufferSize = 1 shl 20
                s.receiveBufferSize = 1 shl 20
                s.connect(InetSocketAddress(host, port), 5000)
                socket = s
                Log.i(TAG, "connected to $host:$port")
                onState("connected", "$host:$port")
                attempt = 0

                val conn = BridgeConnection(
                    DataInputStream(BufferedInputStream(s.getInputStream())),
                    DataOutputStream(BufferedOutputStream(s.getOutputStream())),
                    "wifi",
                    { try { s.close() } catch (_: Exception) {} }
                )
                onConnection(conn)

                // 阻塞在此，直到连接断开
                while (running && conn.isAlive) Thread.sleep(200)
                Log.i(TAG, "wifi session ended")
            } catch (e: Exception) {
                Log.w(TAG, "connect $host:$port failed: ${e.message}")
                onState("failed", e.message ?: "connect failed")
            } finally {
                try { socket?.close() } catch (_: Exception) {}
                socket = null
            }
        }
        connecting = false
        Log.i(TAG, "wifi client stopped")
    }
}
