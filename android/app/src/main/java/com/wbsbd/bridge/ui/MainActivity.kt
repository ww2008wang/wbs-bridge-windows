package com.wbsbd.bridge.ui

import android.Manifest
import android.app.Activity
import android.content.ComponentName
import android.content.Context
import android.content.Intent
import android.content.ServiceConnection
import android.content.pm.PackageManager
import android.os.Build
import android.os.Bundle
import android.os.Handler
import android.os.IBinder
import android.os.Looper
import android.app.AlertDialog
import android.text.InputType
import android.widget.EditText
import android.view.View
import android.widget.LinearLayout
import android.widget.ScrollView
import android.widget.Toast
import android.content.ClipboardManager
import android.content.ClipData
import android.widget.Switch
import android.widget.TextView
import com.wbsbd.bridge.Diag
import com.wbsbd.bridge.R
import com.wbsbd.bridge.service.BridgeService

/**
 * 极简单页（TECH_DESIGN §5.2）：状态卡 + 三开关，无预览无设置页。
 * 深浅色随系统：使用 Theme.DeviceDefault.DayNight。
 */
class MainActivity : Activity() {

    private companion object {
        const val REQ_PERMS = 1001
        const val POLL_MS = 500L
    }

    private var svc: BridgeService? = null
    private var bound = false
    private val handler = Handler(Looper.getMainLooper())
    private var syncing = false          // 防止 setChecked 触发监听造成回环

    private lateinit var tvStatus: TextView
    private lateinit var tvDetail: TextView
    private lateinit var tvHint: TextView
    private lateinit var swCam: Switch
    private lateinit var swMic: Switch
    private lateinit var swSpk: Switch
    private lateinit var wifiRow: LinearLayout
    private lateinit var tvWifiState: TextView
    private lateinit var statusCard: LinearLayout
    private lateinit var logScroll: ScrollView
    private lateinit var tvLog: TextView
    private var logVisible = false

    private val conn = object : ServiceConnection {
        override fun onServiceConnected(name: ComponentName?, binder: IBinder?) {
            svc = (binder as? BridgeService.LocalBinder)?.service()
            bound = true
            svc?.onStateChanged = { runOnUiThread { render() } }
            render()
        }
        override fun onServiceDisconnected(name: ComponentName?) {
            bound = false; svc = null; render()
        }
    }

    private val poll = object : Runnable {
        override fun run() {
            render()
            handler.postDelayed(this, POLL_MS)
        }
    }

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        setContentView(R.layout.activity_main)

        tvStatus = findViewById(R.id.tvStatus)
        tvDetail = findViewById(R.id.tvDetail)
        tvHint = findViewById(R.id.tvHint)
        swCam = findViewById(R.id.swCam)
        swMic = findViewById(R.id.swMic)
        swSpk = findViewById(R.id.swSpk)
        statusCard = findViewById(R.id.statusCard)
        logScroll = findViewById(R.id.logScroll)
        tvLog = findViewById(R.id.tvLog)
        wifiRow = findViewById(R.id.wifiRow)

        // 点状态卡展开/收起屏幕日志；长按复制全部（便于外部读取）
        statusCard.setOnClickListener {
            logVisible = !logVisible
            logScroll.visibility = if (logVisible) View.VISIBLE else View.GONE
            renderLog()
        }
        statusCard.setOnLongClickListener {
            copyLogToClipboard(); true
        }
        tvWifiState = findViewById(R.id.tvWifiState)

        wifiRow.setOnClickListener { showWifiDialog() }

        swCam.setOnCheckedChangeListener { _, v -> onSwitch(v, swMic.isChecked, swSpk.isChecked) }
        swMic.setOnCheckedChangeListener { _, v -> onSwitch(swCam.isChecked, v, swSpk.isChecked) }
        swSpk.setOnCheckedChangeListener { _, v -> onSwitch(swCam.isChecked, swMic.isChecked, v) }

        ensurePermissions()
        startBridgeService()
    }

    override fun onStart() {
        super.onStart()
        if (!bound) {
            bindService(Intent(this, BridgeService::class.java), conn, Context.BIND_AUTO_CREATE)
        }
        handler.post(poll)
    }

    override fun onStop() {
        super.onStop()
        handler.removeCallbacks(poll)
        if (bound) {
            svc?.onStateChanged = null
            unbindService(conn); bound = false; svc = null
        }
    }

    // ---------------------------------------------------------------- 权限

    private fun ensurePermissions() {
        val need = ArrayList<String>()
        if (checkSelfPermission(Manifest.permission.CAMERA) != PackageManager.PERMISSION_GRANTED)
            need.add(Manifest.permission.CAMERA)
        if (checkSelfPermission(Manifest.permission.RECORD_AUDIO) != PackageManager.PERMISSION_GRANTED)
            need.add(Manifest.permission.RECORD_AUDIO)
        if (Build.VERSION.SDK_INT >= 33 &&
            checkSelfPermission("android.permission.POST_NOTIFICATIONS") != PackageManager.PERMISSION_GRANTED)
            need.add("android.permission.POST_NOTIFICATIONS")
        if (need.isNotEmpty()) requestPermissions(need.toTypedArray(), REQ_PERMS)
    }

    override fun onRequestPermissionsResult(requestCode: Int, permissions: Array<out String>, grantResults: IntArray) {
        super.onRequestPermissionsResult(requestCode, permissions, grantResults)
        if (requestCode == REQ_PERMS) render()
    }

    // ---------------------------------------------------------------- 服务

    private fun startBridgeService() {
        val i = Intent(this, BridgeService::class.java)
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.O) startForegroundService(i) else startService(i)
    }

    private fun onSwitch(cam: Boolean, mic: Boolean, spk: Boolean) {
        if (syncing) return
        svc?.setSwitches(cam, mic, spk, fromHost = false)
        render()
    }

    // ---------------------------------------------------------------- 渲染

    private fun render() {
        val s = svc
        if (s == null) {
            tvStatus.text = getString(R.string.status_offline)
            tvDetail.text = getString(R.string.detail_waiting)
            tvHint.text = getString(R.string.hint_connect)
            tvHint.visibility = TextView.VISIBLE
            return
        }

        tvStatus.text = s.statusLine()
        tvDetail.text = s.detailLine()

        syncing = true
        swCam.isChecked = s.camOn
        swMic.isChecked = s.micOn
        swSpk.isChecked = s.spkOn
        syncing = false

        val connected = s.link != "offline"
        tvHint.text = if (connected) {
            val audio = if (s.opusEncAvailable) "" else " · Opus编码不可用"
            "镜头 ${s.selectedLensId ?: "-"} · 档位 ${s.thermalTier}$audio"
        } else {
            getString(R.string.hint_connect)
        }
        tvHint.visibility = TextView.VISIBLE

        renderLog()

        tvWifiState.text = when (s.wifiState) {
            "connected" -> "已连接 ${s.wifiTarget}"
            "connecting" -> "连接中…"
            "retry" -> "重连中…"
            "failed" -> "连接失败"
            else -> if (s.wifiTarget.isNotEmpty()) s.wifiTarget else getString(R.string.wifi_unset)
        }
    }

    // ---------------------------------------------------------------- 屏幕日志（测试版）

    private fun renderLog() {
        if (!logVisible) return
        val sb = StringBuilder()
        val s = svc
        sb.append("build=").append(com.wbsbd.bridge.BuildStamp.STAMP)
        sb.append("  link=").append(s?.link ?: "-")
        sb.append("  cam=").append(s?.camOn ?: false)
        sb.append("  mic=").append(s?.micOn ?: false)
        sb.append("  spk=").append(s?.spkOn ?: false).append("\n")
        sb.append(Diag.tailCompact(30))
        tvLog.text = sb.toString()
        logScroll.post { logScroll.fullScroll(View.FOCUS_DOWN) }
    }

    private fun copyLogToClipboard() {
        try {
            val cm = getSystemService(CLIPBOARD_SERVICE) as ClipboardManager
            val text = "build=" + com.wbsbd.bridge.BuildStamp.STAMP + "\n" + Diag.all().joinToString("\n")
            cm.setPrimaryClip(ClipData.newPlainText("wbsd-log", text))
            Toast.makeText(this, "日志已复制（${Diag.all().size} 行）", Toast.LENGTH_SHORT).show()
        } catch (e: Exception) {
            Diag.e("MainActivity", "copy log failed", e)
        }
    }

    // ---------------------------------------------------------------- WiFi 连接对话框

    private fun showWifiDialog() {
        val svcRef = svc
        val edit = EditText(this).apply {
            inputType = InputType.TYPE_CLASS_TEXT or InputType.TYPE_TEXT_VARIATION_URI
            hint = getString(R.string.wifi_dialog_hint)
            setSingleLine(true)
            setText(svcRef?.wifiTarget?.takeIf { it.isNotEmpty() } ?: "192.168.1.10:27183")
            setSelection(text.length)
        }
        val pad = (16 * resources.displayMetrics.density).toInt()
        val box = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            setPadding(pad, pad / 2, pad, 0)
            addView(edit)
        }
        val dlg = AlertDialog.Builder(this)
            .setTitle(R.string.wifi_dialog_title)
            .setView(box)
            .setPositiveButton(R.string.wifi_btn_connect) { _, _ ->
                val raw = edit.text.toString().trim()
                if (raw.isNotEmpty()) {
                    val (h, p) = parseHostPort(raw)
                    svcRef?.connectWifi(h, p)
                    render()
                }
            }
            .setNeutralButton(R.string.wifi_btn_disconnect) { _, _ ->
                svcRef?.disconnectWifi(); render()
            }
            .setNegativeButton(android.R.string.cancel, null)
            .create()
        dlg.show()
    }

    private fun parseHostPort(raw: String): Pair<String, Int> {
        val s = raw.removePrefix("tcp://").removePrefix("http://")
        val idx = s.lastIndexOf(':')
        return if (idx > 0 && idx < s.length - 1) {
            val port = s.substring(idx + 1).toIntOrNull() ?: 27183
            s.substring(0, idx) to port
        } else {
            s to 27183
        }
    }
}
