package com.wbsbd.bridge

import android.content.ContentValues
import android.content.Context
import android.net.Uri
import android.os.Build
import android.provider.MediaStore
import android.util.Log
import java.text.SimpleDateFormat
import java.util.Date
import java.util.Locale

/**
 * 轻量诊断日志：
 *  - logcat
 *  - 环形内存缓冲（屏幕日志/协议 diag 用）
 *  - 「下载/wbsd-log.txt」（MediaStore，免存储权限，外部可直接读）
 */
object Diag {
    private val fmt = SimpleDateFormat("HH:mm:ss.SSS", Locale.US)
    @Volatile private var publicStream: java.io.OutputStream? = null
    @Volatile private var started = false
    private val ring = ArrayDeque<String>()
    private const val RING_MAX = 300
    private var pending = 0

    fun init(ctx: Context) {
        if (started) return
        started = true
        openPublicLog(ctx)
    }

    fun i(tag: String, msg: String) { Log.i(tag, msg); write("I", tag, msg) }
    fun w(tag: String, msg: String) { Log.w(tag, msg); write("W", tag, msg) }
    fun d(tag: String, msg: String) { Log.d(tag, msg); write("D", tag, msg) }

    fun e(tag: String, msg: String, t: Throwable? = null) {
        Log.e(tag, msg, t)
        write("E", tag, msg + (t?.let { " :: ${it.javaClass.simpleName}: ${it.message}" } ?: ""))
    }

    private fun write(level: String, tag: String, msg: String) {
        val line = "${fmt.format(Date())} $level/$tag: $msg"
        synchronized(ring) {
            ring.addLast(line)
            while (ring.size > RING_MAX) ring.removeFirst()
        }
        try {
            publicStream?.let { os ->
                os.write((line + "\n").toByteArray())
                if (++pending >= 5) { os.flush(); pending = 0 }
            }
        } catch (_: Exception) {}
    }

    fun tail(n: Int = 50): List<String> = synchronized(ring) { ring.toList().takeLast(n) }
    fun all(): List<String> = synchronized(ring) { ring.toList() }
    fun tailCompact(n: Int = 30): String = tail(n).joinToString("\n")

    /** 追加写入「下载/wbsd-log.txt」，每次启动插一条分隔线 */
    private fun openPublicLog(ctx: Context) {
        if (Build.VERSION.SDK_INT < Build.VERSION_CODES.Q) return
        try {
            val resolver = ctx.contentResolver
            val name = "wbsd-log.txt"
            val collection = MediaStore.Downloads.EXTERNAL_CONTENT_URI

            val existingId: Long? = resolver.query(
                collection, arrayOf(MediaStore.Downloads._ID),
                "${MediaStore.Downloads.DISPLAY_NAME}=?", arrayOf(name), null
            )?.use { c -> if (c.moveToFirst()) c.getLong(0) else null }

            val uri: Uri? = if (existingId != null) {
                android.content.ContentUris.withAppendedId(collection, existingId)
            } else {
                val values = ContentValues().apply {
                    put(MediaStore.Downloads.DISPLAY_NAME, name)
                    put(MediaStore.Downloads.MIME_TYPE, "text/plain")
                    put(MediaStore.Downloads.RELATIVE_PATH, "Download/")
                    put(MediaStore.Downloads.IS_PENDING, 0)
                }
                resolver.insert(collection, values)
            }
            val target = uri ?: return
            publicStream = resolver.openOutputStream(target, "wa")
            publicStream?.write("\n===== app start =====\n".toByteArray())
            publicStream?.flush()
        } catch (_: Exception) {
            publicStream = null
        }
    }
}
