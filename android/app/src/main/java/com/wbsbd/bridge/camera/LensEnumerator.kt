package com.wbsbd.bridge.camera

import android.graphics.ImageFormat
import android.hardware.camera2.CameraCharacteristics
import android.hardware.camera2.CameraManager
import android.util.Log
import android.util.Size

/**
 * 镜头枚举（CONTRACTS C2.3 hello.lenses）
 *
 * BLOCK-01 实测（Hinova ALH-BD00 / API30）：
 *  - 逻辑相机 2 个（0 后置主摄 / 1 前置），均为 FULL
 *  - 无 LOGICAL_MULTI_CAMERA，无物理子镜头 → 不产生 physical 条目
 *  - 两者均支持 1080p30 / 720p30
 *  - 前后并发不支持 → MVP 单活跃镜头流
 */
class LensEnumerator(private val cameraManager: CameraManager) {

    private companion object { const val TAG = "LensEnumerator" }

    data class Cap(val w: Int, val h: Int, val fps: Int)

    data class Lens(
        val id: String,
        val name: String,
        val facing: String,          // "back" | "front" | "external"
        val physical: Boolean,
        val caps: List<Cap>
    )

    /** C4 能力档裁剪：只用标准档，避免上报几百个尺寸 */
    private val standardCaps = listOf(
        Cap(1920, 1080, 30),
        Cap(1280, 720, 30),
        Cap(640, 480, 30)
    )

    fun enumerate(): List<Lens> {
        val out = ArrayList<Lens>()
        val ids = try { cameraManager.cameraIdList } catch (e: Exception) {
            Log.w(TAG, "cameraIdList failed: ${e.message}"); emptyArray()
        }

        for (id in ids) {
            val ch = try { cameraManager.getCameraCharacteristics(id) } catch (e: Exception) {
                Log.w(TAG, "chars $id failed: ${e.message}"); continue
            }
            if (isUnusable(ch)) { Log.i(TAG, "skip camera $id (depth/mono)"); continue }

            val facing = when (ch.get(CameraCharacteristics.LENS_FACING)) {
                CameraCharacteristics.LENS_FACING_FRONT -> "front"
                CameraCharacteristics.LENS_FACING_BACK -> "back"
                else -> "external"
            }
            val caps = supportedCaps(ch)
            if (caps.isEmpty()) { Log.i(TAG, "skip camera $id (no standard caps)"); continue }

            val name = when (facing) {
                "front" -> "前置"
                "back" -> "后置主摄"
                else -> "外置"
            }
            out.add(Lens(id, name, facing, false, caps))
        }

        // 物理子镜头（本机没有，但保留通用能力）
        val logical = out.toList()
        for (lens in logical) {
            val ids2 = try { cameraManager.getCameraIdList() } catch (e: Exception) { emptyArray() }
            if (!ids2.contains(lens.id)) continue
            val ch = try { cameraManager.getCameraCharacteristics(lens.id) } catch (e: Exception) { continue }
            val phys = try { ch.physicalCameraIds } catch (e: Exception) { emptySet<String>() }
            for (pid in phys) {
                if (out.any { it.id == pid }) continue
                val pch = try { cameraManager.getCameraCharacteristics(pid) } catch (e: Exception) { continue }
                if (isUnusable(pch)) continue
                val caps = supportedCaps(pch)
                if (caps.isEmpty()) continue
                out.add(Lens(pid, "${lens.name}·物理$pid", lens.facing, true, caps))
            }
        }

        Log.i(TAG, "lenses=${out.size} -> " + out.joinToString { "${it.id}/${it.name}/${it.facing}" })
        return out
    }

    private fun supportedCaps(ch: CameraCharacteristics): List<Cap> {
        val map = ch.get(CameraCharacteristics.SCALER_STREAM_CONFIGURATION_MAP) ?: return emptyList()
        val sizes: Array<Size> = try {
            map.getOutputSizes(android.graphics.SurfaceTexture::class.java)
                ?: map.getOutputSizes(ImageFormat.PRIVATE)
                ?: emptyArray()
        } catch (e: Exception) { emptyArray() }

        return standardCaps.filter { cap ->
            sizes.any { it.width == cap.w && it.height == cap.h }
        }
    }

    /** 过滤深度/纯黑白 sensor（需求：厂商隐藏的不算失败） */
    private fun isUnusable(ch: CameraCharacteristics): Boolean {
        val caps = ch.get(CameraCharacteristics.REQUEST_AVAILABLE_CAPABILITIES) ?: IntArray(0)
        if (caps.contains(CameraCharacteristics.REQUEST_AVAILABLE_CAPABILITIES_DEPTH_OUTPUT)) return true
        val mono = ch.get(CameraCharacteristics.SENSOR_INFO_COLOR_FILTER_ARRANGEMENT)
        if (mono != null &&
            (mono == CameraCharacteristics.SENSOR_INFO_COLOR_FILTER_ARRANGEMENT_MONO ||
             mono == CameraCharacteristics.SENSOR_INFO_COLOR_FILTER_ARRANGEMENT_NIR)) return true
        return false
    }

    /** 选择最接近请求尺寸的档位 */
    fun pickCap(lens: Lens, w: Int, h: Int): Cap {
        val exact = lens.caps.firstOrNull { it.w == w && it.h == h }
        if (exact != null) return exact
        val target = w * h
        return lens.caps.minByOrNull { Math.abs(it.w * it.h - target) } ?: lens.caps.first()
    }
}
