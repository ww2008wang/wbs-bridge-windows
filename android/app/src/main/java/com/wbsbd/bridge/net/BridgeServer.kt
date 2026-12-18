package com.wbsbd.bridge.net

import android.net.LocalServerSocket
import android.util.Log
import java.io.BufferedInputStream
import java.io.BufferedOutputStream
import java.io.DataInputStream
import java.io.DataOutputStream
import java.io.IOException
import java.net.InetSocketAddress
import java.net.ServerSocket

/**
 * 双监听服务端（USB 路由此进入）：
 *  - LocalServerSocket("wbsbd") → USB（adb forward tcp:27183 localabstract:wbsbd）
 *  - TCP 0.0.0.0:27183          → WiFi（兼容 v1 契约「PC 找手机」）
 *
 * 注：CONTRACTS v2 拟改为「手机主动连 PC」，届时 WiFi 侧改用 WifiClient，
 *     本类的 TCP 监听仅作兼容保留（可在设置中关闭，见 status 报告）。
 */
class BridgeServer(
    private val onConnection: (BridgeConnection) -> Unit
) {
    private companion object { const val TAG = "BridgeServer" }

    @Volatile private var running = false
    private var localServer: LocalServerSocket? = null
    private var tcpServer: ServerSocket? = null
    private var localThread: Thread? = null
    private var tcpThread: Thread? = null

    @Volatile var active: BridgeConnection? = null
        private set

    val isListening: Boolean get() = running

    fun start(enableTcp: Boolean = true) {
        if (running) return
        running = true
        localThread = Thread({ acceptLocal() }, "wbsd-local-accept").apply { isDaemon = true; start() }
        if (enableTcp) {
            tcpThread = Thread({ acceptTcp() }, "wbsd-tcp-accept").apply { isDaemon = true; start() }
        }
        Log.i(TAG, "listening local=@${Protocol.LOCAL_SOCKET_NAME} tcp=$enableTcp/${Protocol.TCP_PORT}")
    }

    private fun acceptLocal() {
        try {
            localServer = LocalServerSocket(Protocol.LOCAL_SOCKET_NAME)
            while (running) {
                val sock = try { localServer?.accept() } catch (e: IOException) {
                    if (running) Log.w(TAG, "local accept failed: ${e.message}")
                    null
                } ?: continue
                Log.i(TAG, "usb client connected")
                val conn = BridgeConnection(
                    DataInputStream(BufferedInputStream(sock.inputStream)),
                    DataOutputStream(BufferedOutputStream(sock.outputStream)),
                    "usb",
                    { sock.close() },
                    { detach(it) }
                )
                attach(conn)
            }
        } catch (e: IOException) {
            Log.e(TAG, "local server cannot start: ${e.message}")
        }
    }

    private fun acceptTcp() {
        try {
            tcpServer = ServerSocket().apply {
                reuseAddress = true
                bind(InetSocketAddress(Protocol.TCP_PORT))
            }
            while (running) {
                val sock = try { tcpServer?.accept() } catch (e: IOException) {
                    if (running) Log.w(TAG, "tcp accept failed: ${e.message}")
                    null
                } ?: continue
                sock.tcpNoDelay = true
                sock.sendBufferSize = 1 shl 20
                sock.receiveBufferSize = 1 shl 20
                Log.i(TAG, "tcp client ${sock.remoteSocketAddress}")
                val conn = BridgeConnection(
                    DataInputStream(BufferedInputStream(sock.getInputStream())),
                    DataOutputStream(BufferedOutputStream(sock.getOutputStream())),
                    "wifi",
                    { sock.close() },
                    { detach(it) }
                )
                attach(conn)
            }
        } catch (e: IOException) {
            Log.e(TAG, "tcp server cannot start: ${e.message}")
        }
    }

    /**
     * 手机主动连出（WiFi 客户端模式）：
     * **不得抢占已在线连接** —— 否则一个陈旧的自动重连目标会把 Host 的正常连接顶掉
     * （实测踩过：连上 14ms 就被自己的拨号拆掉）。
     */
    fun attachExternal(conn: BridgeConnection) {
        val cur = active
        if (cur != null && cur.isAlive) {
            Log.i(TAG, "outgoing link ignored: already connected (${cur.link})")
            conn.close()
            return
        }
        attach(conn)
    }

    @Synchronized
    private fun attach(conn: BridgeConnection) {
        active?.let {
            Log.i(TAG, "replacing previous ${it.link} connection")
            it.close()
        }
        active = conn
        Thread({ onConnection(conn) }, "wbsd-session").apply { isDaemon = true; start() }
    }

    @Synchronized
    private fun detach(conn: BridgeConnection) {
        if (active === conn) active = null
    }

    fun stop() {
        running = false
        try { localServer?.close() } catch (_: Exception) {}
        try { tcpServer?.close() } catch (_: Exception) {}
        active?.close()
        active = null
        localServer = null
        tcpServer = null
    }
}
