package com.wbsbd.bridge.settings

import android.content.Context
import android.content.SharedPreferences

/**
 * 本地配置（BLOCK-02 范围：只存三开关）
 *
 * 说明：BLOCK-02 原计划用 DataStore；本机构建环境无 AndroidX 依赖，
 * 改用平台 SharedPreferences（仅持久化三个布尔值，语义等价）。
 * 镜头/分辨率/帧率一律由 PC 下发，不落本地。
 */
class Prefs(ctx: Context) {

    private val sp: SharedPreferences =
        ctx.getSharedPreferences("wbsbd", Context.MODE_PRIVATE)

    var camOn: Boolean
        get() = sp.getBoolean(K_CAM, true)
        set(v) = sp.edit().putBoolean(K_CAM, v).apply()

    var micOn: Boolean
        get() = sp.getBoolean(K_MIC, true)
        set(v) = sp.edit().putBoolean(K_MIC, v).apply()

    var spkOn: Boolean
        get() = sp.getBoolean(K_SPK, true)
        set(v) = sp.edit().putBoolean(K_SPK, v).apply()

    /** WiFi 直连目标（手机主动连电脑） */
    var wifiHost: String
        get() = sp.getString(K_WIFI_HOST, "") ?: ""
        set(v) = sp.edit().putString(K_WIFI_HOST, v).apply()

    var wifiPort: Int
        get() = sp.getInt(K_WIFI_PORT, 27183)
        set(v) = sp.edit().putInt(K_WIFI_PORT, v).apply()

    var wifiAuto: Boolean
        get() = sp.getBoolean(K_WIFI_AUTO, false)
        set(v) = sp.edit().putBoolean(K_WIFI_AUTO, v).apply()

    fun saveAll(cam: Boolean, mic: Boolean, spk: Boolean) {
        sp.edit().putBoolean(K_CAM, cam).putBoolean(K_MIC, mic).putBoolean(K_SPK, spk).apply()
    }

    private companion object {
        const val K_CAM = "cam_on"
        const val K_MIC = "mic_on"
        const val K_SPK = "spk_on"
        const val K_WIFI_HOST = "wifi_host"
        const val K_WIFI_PORT = "wifi_port"
        const val K_WIFI_AUTO = "wifi_auto"
    }
}
