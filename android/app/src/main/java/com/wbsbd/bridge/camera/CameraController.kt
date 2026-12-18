package com.wbsbd.bridge.camera

import android.content.Context
import android.hardware.camera2.CameraCaptureSession
import android.hardware.camera2.CameraDevice
import android.hardware.camera2.CameraManager
import android.hardware.camera2.CaptureRequest
import android.os.Handler
import android.os.HandlerThread
import android.util.Log
import android.view.Surface
import java.util.concurrent.Semaphore
import java.util.concurrent.TimeUnit

/**
 * Camera2 控制器：按 Host 的 set_lens / set_video 开流，TEMPLATE_RECORD 输出到编码器 Surface。
 * MVP 单活跃镜头流；切镜头 = 关旧开新。
 */
class CameraController(private val ctx: Context) {

    private companion object { const val TAG = "CameraController" }

    private val manager = ctx.getSystemService(Context.CAMERA_SERVICE) as CameraManager
    private var thread: HandlerThread? = null
    private var handler: Handler? = null
    private var device: CameraDevice? = null
    private var session: CameraCaptureSession? = null
    private val openLock = Semaphore(1)

    @Volatile var activeId: String? = null
        private set
    @Volatile var activeSize: Pair<Int, Int>? = null
        private set

    private fun ensureThread() {
        if (thread == null) {
            val t = HandlerThread("wbsd-camera")
            t.start()
            thread = t
            handler = Handler(t.looper)
        }
    }

    /** 打开（或重开）指定镜头，输出到 surface */
    fun open(cameraId: String, width: Int, height: Int, surface: Surface): Boolean {
        ensureThread()
        close()

        if (!openLock.tryAcquire(2500, TimeUnit.MILLISECONDS)) {
            Log.w(TAG, "open lock timeout"); return false
        }
        var released = false
        try {
            val cb = object : CameraDevice.StateCallback() {
                override fun onOpened(d: CameraDevice) {
                    openLock.release(); released = true
                    device = d
                    startSession(d, surface, width, height)
                }
                override fun onDisconnected(d: CameraDevice) {
                    Log.w(TAG, "camera disconnected"); d.close(); device = null; activeId = null
                    if (!released) { openLock.release(); released = true }
                }
                override fun onError(d: CameraDevice, err: Int) {
                    Log.e(TAG, "camera error $err"); d.close(); device = null; activeId = null
                    if (!released) { openLock.release(); released = true }
                }
            }
            manager.openCamera(cameraId, cb, handler)
            activeId = cameraId
            activeSize = width to height
            Log.i(TAG, "opening lens=$cameraId ${width}x$height")
            return true
        } catch (e: SecurityException) {
            Log.e(TAG, "no camera permission: ${e.message}")
            if (!released) openLock.release()
            return false
        } catch (e: Exception) {
            Log.e(TAG, "open failed: ${e.message}")
            if (!released) openLock.release()
            return false
        }
    }

    private fun startSession(d: CameraDevice, surface: Surface, w: Int, h: Int) {
        try {
            @Suppress("DEPRECATION")
            d.createCaptureSession(listOf(surface), object : CameraCaptureSession.StateCallback() {
                override fun onConfigured(s: CameraCaptureSession) {
                    session = s
                    try {
                        val req = d.createCaptureRequest(CameraDevice.TEMPLATE_RECORD).apply {
                            addTarget(surface)
                            set(CaptureRequest.CONTROL_MODE, CaptureRequest.CONTROL_MODE_AUTO)
                            set(CaptureRequest.CONTROL_AF_MODE, CaptureRequest.CONTROL_AF_MODE_CONTINUOUS_VIDEO)
                            set(CaptureRequest.CONTROL_AE_MODE, CaptureRequest.CONTROL_AE_MODE_ON)
                            set(CaptureRequest.CONTROL_AWB_MODE, CaptureRequest.CONTROL_AWB_MODE_AUTO)
                        }.build()
                        s.setRepeatingRequest(req, null, handler)
                        Log.i(TAG, "capture session running (${w}x$h)")
                    } catch (e: Exception) {
                        Log.e(TAG, "setRepeatingRequest failed: ${e.message}")
                    }
                }
                override fun onConfigureFailed(s: CameraCaptureSession) {
                    Log.e(TAG, "session configure failed")
                }
            }, handler)
        } catch (e: Exception) {
            Log.e(TAG, "createCaptureSession failed: ${e.message}")
        }
    }

    fun close() {
        try { session?.close() } catch (_: Exception) {}
        session = null
        try { device?.close() } catch (_: Exception) {}
        device = null
        activeId = null
        activeSize = null
    }

    fun release() {
        close()
        thread?.quitSafely()
        try { thread?.join(800) } catch (_: Exception) {}
        thread = null
        handler = null
    }
}
