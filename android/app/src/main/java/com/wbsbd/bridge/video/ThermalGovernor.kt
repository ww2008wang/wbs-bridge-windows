package com.wbsbd.bridge.video

import android.content.BroadcastReceiver
import android.content.Context
import android.content.Intent
import android.content.IntentFilter
import android.os.BatteryManager
import android.util.Log

/**
 * 发热降级（TECH_DESIGN §4.2）：1080p30 → 720p30 → 720p15
 * 温度源：ACTION_BATTERY_CHANGED.EXTRA_TEMPERATURE（单位 0.1℃）
 * 迟滞：升级需低于降级阈值 4℃ 且停留 ≥60s，避免抖动。
 */
class ThermalGovernor(private val ctx: Context) {

    private companion object {
        const val TAG = "ThermalGovernor"
        const val T_DOWN_1 = 42.0     // ≥42℃ → 720p30
        const val T_DOWN_2 = 45.0     // ≥45℃ → 720p15
        const val T_UP_HYST = 4.0     // 降级后需低于阈值 4℃ 才回升
        const val UP_DWELL_MS = 60_000L
    }

    data class Tier(val label: String, val w: Int, val h: Int, val fps: Int, val kbps: Int)

    private val tiers = listOf(
        Tier("1080p30", 1920, 1080, 30, 6000),
        Tier("720p30", 1280, 720, 30, 3000),
        Tier("720p15", 1280, 720, 15, 1500)
    )

    private var receiver: BroadcastReceiver? = null
    @Volatile var temperatureC: Double = 0.0
        private set
    @Volatile var tierIndex: Int = 0
        private set
    private var lastChangeAt = 0L

    var onTierChanged: ((Tier) -> Unit)? = null

    val currentTier: Tier get() = tiers[tierIndex]

    fun start() {
        if (receiver != null) return
        val r = object : BroadcastReceiver() {
            override fun onReceive(c: Context?, i: Intent?) {
                val t = i?.getIntExtra(BatteryManager.EXTRA_TEMPERATURE, -1) ?: -1
                if (t > 0) {
                    temperatureC = t / 10.0
                    evaluate()
                }
            }
        }
        receiver = r
        ctx.registerReceiver(r, IntentFilter(Intent.ACTION_BATTERY_CHANGED))
        Log.i(TAG, "started, tier=${currentTier.label}")
    }

    private fun evaluate() {
        val now = System.currentTimeMillis()
        val t = temperatureC
        var next = tierIndex

        val down1 = tiers.size > 1
        val down2 = tiers.size > 2

        if (down2 && t >= T_DOWN_2) next = 2
        else if (down1 && t >= T_DOWN_1) next = 1

        // 回升（带迟滞与驻留）
        if (next == tierIndex && now - lastChangeAt > UP_DWELL_MS) {
            if (tierIndex == 2 && t < T_DOWN_1 - T_UP_HYST) next = 1
            else if (tierIndex == 1 && t < T_DOWN_1 - T_UP_HYST) next = 0
        }

        if (next != tierIndex) {
            tierIndex = next
            lastChangeAt = now
            Log.i(TAG, "thermal ${"%.1f".format(t)}℃ → tier ${currentTier.label}")
            onTierChanged?.invoke(currentTier)
        }
    }

    /** Host 下发的 set_video 可临时覆盖（受当前 tier 上限约束） */
    fun clampToTier(w: Int, h: Int, fps: Int): Tier {
        val t = currentTier
        val target = w.toLong() * h
        val tierPixels = t.w.toLong() * t.h
        if (target > tierPixels) return t.copy(fps = minOf(fps, t.fps))
        return Tier("${w}x$h", w, h, minOf(fps, t.fps), t.kbps)
    }

    fun stop() {
        receiver?.let { try { ctx.unregisterReceiver(it) } catch (_: Exception) {} }
        receiver = null
    }
}
