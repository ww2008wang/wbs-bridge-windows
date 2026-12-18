package com.wbsbd.bridge.service

import android.content.BroadcastReceiver
import android.content.Context
import android.content.Intent
import android.os.Build
import android.util.Log

/**
 * USB 插入 / 开机广播 → 拉起前台服务（TECH_DESIGN §4.2）
 * 注意：Android 11 起后台启动含 camera/microphone 类型的 FGS 可能被限制，
 * 这里只负责“拉起”，实际采集在 UI 可见后由服务按开关启用；失败不崩溃。
 */
class UsbReceiver : BroadcastReceiver() {
    override fun onReceive(ctx: Context, intent: Intent) {
        val action = intent.action ?: return
        if (action == "android.hardware.usb.action.USB_STATE" &&
            !intent.getBooleanExtra("connected", false)) return

        try {
            val i = Intent(ctx, BridgeService::class.java)
            if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.O) ctx.startForegroundService(i)
            else ctx.startService(i)
            Log.i("UsbReceiver", "service started by $action")
        } catch (e: Exception) {
            Log.w("UsbReceiver", "cannot start service: ${e.message}")
        }
    }
}
