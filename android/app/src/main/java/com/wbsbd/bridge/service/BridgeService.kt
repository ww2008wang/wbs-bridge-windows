package com.wbsbd.bridge.service

import android.app.Notification
import android.app.NotificationChannel
import android.app.NotificationManager
import android.app.PendingIntent
import android.app.Service
import android.content.Context
import android.content.Intent
import android.content.pm.ServiceInfo
import android.os.Binder
import android.os.Build
import android.os.Handler
import android.os.HandlerThread
import android.os.IBinder
import android.os.Looper
import com.wbsbd.bridge.Diag
import com.wbsbd.bridge.R
import com.wbsbd.bridge.audio.MicCapture
import com.wbsbd.bridge.audio.OpusCodec
import com.wbsbd.bridge.audio.SpeakerPlayer
import com.wbsbd.bridge.camera.CameraController
import com.wbsbd.bridge.camera.LensEnumerator
import com.wbsbd.bridge.net.BridgeConnection
import com.wbsbd.bridge.net.BridgeServer
import com.wbsbd.bridge.net.NsdAdvertiser
import com.wbsbd.bridge.net.Protocol
import com.wbsbd.bridge.net.Session
import com.wbsbd.bridge.net.WifiClient
import com.wbsbd.bridge.settings.Prefs
import com.wbsbd.bridge.video.H264Encoder
import com.wbsbd.bridge.video.ThermalGovernor
import org.json.JSONArray
import org.json.JSONObject

/**
 * 桥接前台服务：**单一状态机**编排 连接 / 视频 / 麦克风 / 扬声器。
 *
 * 设计要点（都是踩坑后定的）：
 *  1. 所有采集/编解码操作跑在 ctrl 线程，主线程只做 UI 通知
 *  2. H.264 编码器**常驻**，只在参数变化时重建（本机 codec 服务怕反复创建）
 *  3. Opus 解码器**每会话只建一次**，声道取首包 TOC
 *  4. 统计帧走 ctrl 线程（主线程写 socket 会被 NetworkOnMainThreadException 拦掉）
 */
class BridgeService : Service(), Session.Listener, Session.AudioSink {

    companion object {
        private const val TAG = "BridgeService"
        const val CHANNEL_ID = "wbsd_bridge"
        const val NOTIFICATION_ID = 0x5753

        @Volatile var instance: BridgeService? = null
            private set
    }

    inner class LocalBinder : Binder() { fun service(): BridgeService = this@BridgeService }

    private val binder = LocalBinder()
    private val main = Handler(Looper.getMainLooper())
    private var ctrlThread: HandlerThread? = null
    private var ctrl: Handler? = null

    // ---- 组件 ----
    private lateinit var prefs: Prefs
    private lateinit var server: BridgeServer
    private lateinit var nsd: NsdAdvertiser
    private lateinit var lensEnum: LensEnumerator
    private lateinit var camera: CameraController
    private lateinit var thermal: ThermalGovernor
    private var wifi: WifiClient? = null

    private var encoder: H264Encoder? = null
    private var mic: MicCapture? = null
    private var micEnc: OpusCodec.Encoder? = null
    private var spk: SpeakerPlayer? = null
    private var spkDec: OpusCodec.Decoder? = null
    private var spkChannels = 0
    @Volatile private var spkStoppedAt = 0L
    private var spkRecoveries = 0
    private var session: Session? = null
    private var sessionGen = 0L

    // ---- 对外状态 ----
    @Volatile var camOn = true; private set
    @Volatile var micOn = true; private set
    @Volatile var spkOn = true; private set
    @Volatile var link: String = "offline"; private set
    @Volatile var lastStats: JSONObject? = null; private set
    @Volatile var videoW = 1920; private set
    @Volatile var videoH = 1080; private set
    @Volatile var videoFps = 30; private set
    @Volatile var bitrateKbps = 6000; private set
    @Volatile var selectedLensId: String? = null; private set
    @Volatile var lenses: List<LensEnumerator.Lens> = emptyList(); private set
    @Volatile var opusEncAvailable = false; private set
    @Volatile var thermalTier: String = "1080p30"; private set
    @Volatile var wifiState: String = "idle"; private set
    @Volatile var wifiTarget: String = ""; private set

    var onStateChanged: ((BridgeService) -> Unit)? = null

    // ---- 统计 ----
    private var statsHandler: Handler? = null
    private var statsRunnable: Runnable? = null
    @Volatile private var totalVideoFrames = 0L
    @Volatile private var spkFeedCount = 0L
    @Volatile private var spkDecodeCount = 0L

    // ---------------------------------------------------------------- 生命周期

    override fun onCreate() {
        super.onCreate()
        instance = this
        Diag.init(this)
        ctrlThread = HandlerThread("wbsd-ctrl").apply { start() }
        ctrl = Handler(ctrlThread!!.looper)

        prefs = Prefs(this)
        camOn = prefs.camOn; micOn = prefs.micOn; spkOn = prefs.spkOn
        opusEncAvailable = OpusCodec.hasEncoder()

        createChannel()
        runCatching { startForegroundCompat() }
            .onFailure { Diag.e(TAG, "startForeground failed", it) }

        lensEnum = LensEnumerator(getSystemService(Context.CAMERA_SERVICE) as android.hardware.camera2.CameraManager)
        camera = CameraController(this)
        thermal = ThermalGovernor(this).apply {
            onTierChanged = { tier -> postCtrl { applyThermal(tier) } }
        }

        server = BridgeServer { conn -> handleConnection(conn) }
        nsd = NsdAdvertiser(this)
        wifi = WifiClient(
            { conn -> server.attachExternal(conn) },
            { state, detail ->
                wifiState = state
                if (state == "connected") wifiTarget = detail
                main.post { notifyState() }
            }
        )
        Diag.i(TAG, "onCreate (opusEnc=$opusEncAvailable)")
    }

    override fun onBind(intent: Intent?): IBinder = binder

    override fun onStartCommand(intent: Intent?, flags: Int, startId: Int): Int {
        startForegroundCompat()
        startBridge()
        return START_STICKY
    }

    private fun postCtrl(block: () -> Unit) {
        val h = ctrl
        val wrapped = Runnable { runCatching(block).onFailure { Diag.e(TAG, "ctrl task failed", it) } }
        if (h != null) h.post(wrapped) else main.post(wrapped)
    }

    private fun startBridge() {
        if (server.isListening) { postCtrl { applyAll() }; return }
        Diag.i(TAG, "startBridge")
        server.start()
        nsd.register()
        thermal.start()
        lenses = lensEnum.enumerate()
        selectedLensId = lenses.firstOrNull()?.id
        startStatsLoop()
        postCtrl { applyAll() }

        if (prefs.wifiAuto && prefs.wifiHost.isNotEmpty()) {
            connectWifi(prefs.wifiHost, prefs.wifiPort, remember = false)
        }
    }

    override fun onDestroy() {
        Diag.i(TAG, "onDestroy")
        stopStatsLoop()
        session?.stop(); session = null
        postCtrl { stopVideo(true); stopMic(); stopSpk() }
        wifi?.stop(); wifi = null
        server.stop()
        nsd.unregister()
        thermal.stop()
        camera.release()
        ctrlThread?.quitSafely(); ctrlThread = null; ctrl = null
        instance = null
        super.onDestroy()
    }

    // ---------------------------------------------------------------- 通知

    private fun createChannel() {
        val nm = getSystemService(Context.NOTIFICATION_SERVICE) as NotificationManager
        if (nm.getNotificationChannel(CHANNEL_ID) == null) {
            nm.createNotificationChannel(
                NotificationChannel(CHANNEL_ID, "WBS Bridge", NotificationManager.IMPORTANCE_LOW).apply {
                    setShowBadge(false)
                }
            )
        }
    }

    private fun startForegroundCompat() {
        val n = buildNotification()
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.Q) {
            startForeground(
                NOTIFICATION_ID, n,
                ServiceInfo.FOREGROUND_SERVICE_TYPE_CAMERA or
                        ServiceInfo.FOREGROUND_SERVICE_TYPE_MICROPHONE or
                        ServiceInfo.FOREGROUND_SERVICE_TYPE_CONNECTED_DEVICE
            )
        } else {
            startForeground(NOTIFICATION_ID, n)
        }
    }

    private fun buildNotification(): Notification {
        val text = when (link) {
            "usb" -> "USB 已连接"
            "wifi" -> "WiFi 已连接"
            else -> "等待连接…"
        }
        val b = Notification.Builder(this, CHANNEL_ID)
            .setSmallIcon(R.drawable.ic_stat)
            .setContentTitle("WBS Bridge · $text")
            .setContentText("摄像头${if (camOn) "开" else "关"} · 麦克风${if (micOn) "开" else "关"} · 扬声器${if (spkOn) "开" else "关"}")
            .setOngoing(true)
            .setShowWhen(false)
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.M) b.setColor(getColor(R.color.accent))
        val intent = Intent(this, Class.forName("com.wbsbd.bridge.ui.MainActivity"))
            .addFlags(Intent.FLAG_ACTIVITY_NEW_TASK)
        @Suppress("DEPRECATION")
        b.setContentIntent(PendingIntent.getActivity(this, 0, intent, PendingIntent.FLAG_UPDATE_CURRENT))
        return b.build()
    }

    private fun refreshNotification() {
        runCatching {
            (getSystemService(Context.NOTIFICATION_SERVICE) as NotificationManager)
                .notify(NOTIFICATION_ID, buildNotification())
        }
    }

    private fun notifyState() {
        refreshNotification()
        onStateChanged?.invoke(this)
    }

    // ---------------------------------------------------------------- 连接

    private fun handleConnection(conn: BridgeConnection) {
        Diag.i(TAG, "host connected via ${conn.link}")
        session?.stop()
        val gen = ++sessionGen
        spkRecoveries = 0
        val s = Session(conn, this, gen)
        session = s
        link = conn.link
        // 已有在线链路时不再拨号（避免自动重连把当前会话搅乱）
        if (wifi?.isRunning == true) {
            wifi?.stop()
            wifiState = "idle"
            Diag.i(TAG, "wifi dial stopped (link active)")
        }
        main.post { notifyState() }
        s.start()
        postCtrl { applyAll() }     // 连上即按开关起管线，不依赖 welcome
    }

    // ---------------------------------------------------------------- 开关

    fun setSwitches(cam: Boolean, mic: Boolean, spk: Boolean, fromHost: Boolean) {
        val changed = cam != camOn || mic != micOn || spk != spkOn
        camOn = cam; micOn = mic; spkOn = spk
        prefs.saveAll(cam, mic, spk)
        if (!changed) return
        Diag.i(TAG, "switch -> cam=$cam mic=$mic spk=$spk (fromHost=$fromHost)")
        if (!fromHost) session?.sendSwitch(cam, mic, spk)
        postCtrl { applyAll() }
        main.post { notifyState() }
    }

    /** 唯一的状态机入口：按「连接 + 三开关」把管线调整到期望状态 */
    private fun applyAll() {
        val connected = session?.isAlive() == true

        // 视频：不开就关相机会话；断开时才释放编码器
        if (connected && camOn) ensureVideo() else {
            camera.close()
            if (!connected) stopVideo(true)
        }

        // 扬声器：管线随会话常驻，开关只暂停/继续（不重建 codec）
        if (connected) {
            ensureSpkTrack()
            if (spkOn) spk?.resume() else spk?.pause()
        } else stopSpk()

        // 麦克风
        if (connected && micOn && opusEncAvailable) {
            if (mic?.isRunning != true) startMic()
        } else stopMic()

        refreshNotification()
    }

    // ---------------------------------------------------------------- 视频

    private fun ensureVideo() {
        val lensId = selectedLensId ?: lenses.firstOrNull()?.id ?: return
        val lens = lenses.firstOrNull { it.id == lensId } ?: return
        val cap = lensEnum.pickCap(lens, videoW, videoH)
        val wantKbps = effectiveKbps(cap)

        var enc = encoder
        val paramsMatch = enc != null && enc.width == cap.w && enc.height == cap.h && enc.fps == cap.fps
        if (!paramsMatch) {
            stopVideo(true)
            val fresh = H264Encoder()
            if (!fresh.configure(cap.w, cap.h, cap.fps, wantKbps * 1000)) {
                Diag.e(TAG, "encoder configure failed"); return
            }
            fresh.start(object : H264Encoder.Sink {
                override fun onEncoded(annexb: ByteArray, ptsUs: Long, keyframe: Boolean) {
                    totalVideoFrames++
                    session?.sendVideo(annexb, ptsUs, keyframe)
                }
            })
            encoder = fresh
            enc = fresh
            videoW = cap.w; videoH = cap.h; videoFps = cap.fps; bitrateKbps = wantKbps
        }

        if (camera.activeId != lensId || camera.activeSize != (cap.w to cap.h)) {
            val surface = enc?.outputSurface ?: return
            camera.open(lensId, cap.w, cap.h, surface)
        }
    }

    private fun stopVideo(releaseEncoder: Boolean) {
        camera.close()
        if (releaseEncoder && encoder != null) {
            encoder?.release(); encoder = null
            Diag.i(TAG, "video down (encoder released)")
        }
    }

    private fun effectiveKbps(cap: LensEnumerator.Cap): Int {
        val ratio = (cap.w.toDouble() * cap.h * cap.fps) / (1920.0 * 1080 * 30)
        return (6_000_000 * ratio / 1000).toInt().coerceIn(800, 8000)
    }

    private fun applyThermal(tier: ThermalGovernor.Tier) {
        thermalTier = tier.label
        Diag.i(TAG, "thermal → ${tier.label}")
        if (encoder != null) {
            videoW = tier.w; videoH = tier.h
            postCtrl { ensureVideo() }
        }
    }

    // ---------------------------------------------------------------- 麦克风

    private fun startMic() {
        stopMic()
        val capture = MicCapture()
        capture.onFrame = { pcm, pts -> micEnc?.feed(pcm, pts) }
        if (!capture.start(withAec = spkOn)) { Diag.w(TAG, "mic start failed"); return }
        val enc = OpusCodec.Encoder(
            Protocol.AUDIO_SAMPLE_RATE, Protocol.MIC_CHANNELS, Protocol.MIC_BITRATE
        ) { opus, pts -> session?.sendMic(opus, pts) }
        if (!enc.start()) { capture.stop(); return }
        mic = capture; micEnc = enc
        Diag.i(TAG, "mic up aec=${capture.aecEnabled} ns=${capture.nsEnabled}")
    }

    private fun stopMic() {
        if (mic != null || micEnc != null) Diag.i(TAG, "mic down")
        mic?.stop(); mic = null
        micEnc?.stop(); micEnc = null
    }

    // ---------------------------------------------------------------- 扬声器

    /** 只保证 AudioTrack 就绪；Opus 解码器在首包时按声道创建 */
    private fun ensureSpkTrack() {
        if (spk?.isRunning == true) return
        spk?.stop()
        val p = SpeakerPlayer()
        if (!p.start()) return
        spk = p
        spkChannels = 0
        Diag.i(TAG, "speaker track up target=${p.targetBufferMs}ms")
        // 立即创建解码器：此时相机/麦克风 codec 尚未竞争，本机实测最稳
        startSpkDecoder(Protocol.SPK_CHANNELS)
    }

    private fun startSpkDecoder(channels: Int) {
        val player = spk ?: return
        if (spkDec != null) spkStoppedAt = System.currentTimeMillis()
        // 华为 codec 服务释放是异步的：刚 stop 完立刻再建解码器会拿到坏实例
        // （表现为 dequeueInputBuffer 长期失败 + IllegalStateException）。留静置窗口。
        val since = System.currentTimeMillis() - spkStoppedAt
        if (spkStoppedAt > 0 && since < 800) {
            val wait = 800 - since
            Diag.i(TAG, "wait ${wait}ms before creating opus decoder")
            try { Thread.sleep(wait) } catch (_: InterruptedException) {}
        }
        spkDec?.stop()
        val dec = OpusCodec.Decoder(Protocol.AUDIO_SAMPLE_RATE, channels) { pcm ->
            spkDecodeCount++
            player.write(pcm, channels)
        }
        if (!dec.start()) { spkDec = null; spkChannels = 0; return }
        spkDec = dec
        spkChannels = channels
    }

    private fun stopSpk() {
        if (spk != null || spkDec != null) Diag.i(TAG, "speaker down")
        spkDec?.stop(); spkDec = null
        spk?.stop(); spk = null
        spkChannels = 0
        spkStoppedAt = System.currentTimeMillis()
    }

    override fun onSpeakerPacket(ptsUs: Long, opus: ByteArray) {
        if (!spkOn || opus.isEmpty()) return
        if (spk?.isRunning != true) postCtrl { ensureSpkTrack() }
        if (spkDec == null) {
            val ch = if ((opus[0].toInt() shr 2) and 1 == 1) 2 else 1
            startSpkDecoder(ch)
        }
        // 卡死自愈：长期喂不进且零输出 → 重建（每会话最多 3 次）
        val dec = spkDec
        if (dec != null && dec.inFail > 200 && dec.pcmCallbacks == 0L && spkRecoveries < 3) {
            spkRecoveries++
            Diag.w(TAG, "opus decoder stalled (inFail=${dec.inFail}) → recreate #$spkRecoveries")
            startSpkDecoder(if (spkChannels > 0) spkChannels else 1)
        }
        spkFeedCount++
        spkDec?.feed(opus)
    }

    // ---------------------------------------------------------------- Host 指令

    override fun onHelloRequest(): String {
        if (lenses.isEmpty()) lenses = lensEnum.enumerate()
        val arr = JSONArray()
        for (l in lenses) {
            val caps = JSONArray()
            for (c in l.caps) caps.put(JSONObject().put("w", c.w).put("h", c.h).put("fps", c.fps))
            arr.put(
                JSONObject().put("id", l.id).put("name", l.name)
                    .put("facing", l.facing).put("physical", l.physical).put("caps", caps)
            )
        }
        return JSONObject()
            .put("t", "hello").put("ver", 1)
            .put("model", Build.MODEL).put("android", Build.VERSION.SDK_INT)
            .put("lenses", arr)
            .put("switches", JSONObject().put("cam", camOn).put("mic", micOn).put("spk", spkOn))
            .toString()
    }

    override fun onCommand(cmd: JSONObject) {
        when (cmd.optString("t")) {
            "welcome" -> {
                Diag.i(TAG, "welcome host=${cmd.optString("host")} os=${cmd.optString("os")}")
                postCtrl { applyAll() }
            }
            "set_lens" -> {
                val id = cmd.optString("id")
                if (id.isNotEmpty() && lenses.any { it.id == id }) {
                    selectedLensId = id
                    Diag.i(TAG, "set_lens -> $id")
                    postCtrl { ensureVideo() }
                }
            }
            "set_video" -> {
                val w = cmd.optInt("w", videoW)
                val h = cmd.optInt("h", videoH)
                val fps = cmd.optInt("fps", videoFps)
                val kbps = cmd.optInt("bitrate_kbps", bitrateKbps)
                val lens = lenses.firstOrNull { it.id == selectedLensId } ?: return
                val cap = lensEnum.pickCap(lens, w, h)
                val useFps = if (fps <= 0) cap.fps else minOf(fps, cap.fps)
                videoW = cap.w; videoH = cap.h; videoFps = useFps
                bitrateKbps = if (kbps <= 0) bitrateKbps else kbps.coerceIn(300, 12000)
                Diag.i(TAG, "set_video ${cap.w}x${cap.h}@$useFps ${bitrateKbps}kbps")
                postCtrl { ensureVideo() }
            }
            "set_switch" -> setSwitches(
                cmd.optBoolean("cam", camOn),
                cmd.optBoolean("mic", micOn),
                cmd.optBoolean("spk", spkOn),
                fromHost = true
            )
            "request_keyframe" -> {
                val ok = encoder?.requestKeyFrame() == true
                Diag.i(TAG, "request_keyframe -> $ok")
            }
            "audio_feedback" -> {
                val target = cmd.optDouble("target_buffer_ms", 40.0)
                postCtrl { spk?.setTargetBuffer(target) }
            }
            "takeover" -> Diag.i(TAG, "takeover=${cmd.optBoolean("on")}")
            "diag" -> sendDiag()
            "opus_selftest" -> postCtrl {
                val r = OpusCodec.selfTest()
                Diag.i(TAG, "opus_selftest $r")
                session?.sendCtrlJson("{\"t\":\"opus_selftest\",\"r\":$r}")
            }
            "spk_pcm_test" -> {
                val ms = cmd.optInt("ms", 4000)
                Thread({
                    ensureSpkTrack()
                    val p = spk ?: return@Thread
                    val chunk = 48000 * 4 * 20 / 1000
                    val buf = ByteArray(chunk)
                    val end = System.currentTimeMillis() + ms
                    Diag.i(TAG, "pcm_test start ${ms}ms")
                    while (System.currentTimeMillis() < end && spkOn) {
                        p.write(buf, 2)
                        try { Thread.sleep(20) } catch (_: InterruptedException) { break }
                    }
                    Diag.i(TAG, "pcm_test done level=${"%.0f".format(p.bufferMs)}ms")
                }, "wbsd-pcm-test").start()
            }
            else -> Diag.d(TAG, "ignore ctrl: ${cmd.optString("t")}")
        }
    }

    private fun sendDiag() {
        val s = session ?: return
        val d = JSONObject()
            .put("t", "diag")
            .put("link", link)
            .put("cam", camOn).put("mic", micOn).put("spk", spkOn)
            .put("cam_ok", encoder?.isRunning == true)
            .put("mic_ok", mic?.isRunning == true)
            .put("spk_ok", spk?.isRunning == true)
            .put("mic_aec", mic?.aecEnabled == true)
            .put("lens", selectedLensId ?: "-")
            .put("video", "${videoW}x${videoH}@$videoFps")
            .put("thermal", thermalTier)
            .put("wifi", wifiState).put("wifi_target", wifiTarget)
            .put("spk_feed", spkFeedCount).put("spk_decoded", spkDecodeCount)
            .put("dec_in", spkDec?.inQueued ?: 0)
            .put("dec_infail", spkDec?.inFail ?: 0)
            .put("dec_empty", spkDec?.outEmpty ?: 0)
            .put("dec_err", spkDec?.lastError ?: "")
            .put("opus", JSONArray(OpusCodec.codecs(android.media.MediaFormat.MIMETYPE_AUDIO_OPUS)))
            .put("log", JSONArray(Diag.tail(40)))
        s.sendCtrlJson(d.toString())
    }

    override fun onLinkDown(generation: Long, link: String) {
        // 旧会话迟到的回调不能拆掉新会话的管线（重连时踩过这个坑）
        if (generation != sessionGen) {
            Diag.i(TAG, "stale link-down ignored (gen=$generation cur=$sessionGen)")
            return
        }
        Diag.i(TAG, "link down ($link)")
        this.link = "offline"
        postCtrl { stopVideo(true); stopMic(); stopSpk() }
        main.post { notifyState() }
    }

    override fun onPongRtt(rttMs: Long) { /* 预留：链路 RTT 上报 */ }

    // ---------------------------------------------------------------- WiFi

    fun connectWifi(host: String, port: Int, remember: Boolean = true) {
        val h = host.trim()
        if (h.isEmpty()) return
        if (remember) { prefs.wifiHost = h; prefs.wifiPort = port; prefs.wifiAuto = true }
        wifiTarget = "$h:$port"
        wifiState = "connecting"
        wifi?.start(h, port)
        Diag.i(TAG, "wifi connect -> $h:$port")
        main.post { notifyState() }
    }

    fun disconnectWifi() {
        wifi?.stop()
        wifiState = "idle"
        Diag.i(TAG, "wifi disconnect")
        main.post { notifyState() }
    }

    fun setWifiAuto(on: Boolean) { prefs.wifiAuto = on }

    // ---------------------------------------------------------------- 统计

    private fun startStatsLoop() {
        stopStatsLoop()
        val h = ctrl ?: main
        statsHandler = h
        val r = object : Runnable {
            override fun run() {
                try { sendStats() } catch (e: Throwable) { Diag.e(TAG, "stats failed", e) }
                finally { h.postDelayed(this, 500) }
            }
        }
        statsRunnable = r
        h.postDelayed(r, 500)
    }

    private fun stopStatsLoop() {
        val h = statsHandler; val r = statsRunnable
        if (h != null && r != null) h.removeCallbacks(r)
        statsHandler = null; statsRunnable = null
    }

    private fun sendStats() {
        val s = session ?: return
        if (!s.isAlive()) return
        val obj = JSONObject()
            .put("t", "stats")
            .put("enc_ms", round1(encoder?.lastInterOutputMs ?: 0.0))
            .put("bitrate_kbps", round1(encoder?.measuredBitrateKbps ?: 0.0))
            .put("fps", round1(encoder?.measuredFps ?: 0.0))
            .put("thermal", round1(thermal.temperatureC))
            .put("buffer_ms", (spk?.bufferMs ?: 0.0).toInt())
            .put("frames", totalVideoFrames)
            .put("cam_ok", encoder?.isRunning == true)
            .put("mic_ok", mic?.isRunning == true)
            .put("spk_ok", spk?.isRunning == true)
            .put("mic_aec", mic?.aecEnabled == true)
            .put("build", com.wbsbd.bridge.BuildStamp.STAMP)
        lastStats = obj
        s.sendStats(obj.toString())
    }

    private fun round1(v: Double): Double {
        if (v.isNaN() || v.isInfinite()) return 0.0
        return Math.round(v * 10.0) / 10.0
    }

    // ---------------------------------------------------------------- UI 文案

    fun statusLine(): String = when (link) {
        "usb" -> "● USB 已连接"
        "wifi" -> "● WiFi 已连接"
        else -> "● 未连接"
    }

    fun detailLine(): String {
        val st = lastStats
        return if (st != null) {
            "视频 ${st.optDouble("enc_ms", 0.0)}ms · 音频 ${spk?.bufferMs?.toInt() ?: 0}ms · ${thermal.temperatureC.toInt()}℃"
        } else {
            "${videoW}×${videoH}@${videoFps} · ${bitrateKbps}kbps · ${thermal.temperatureC.toInt()}℃"
        }
    }
}
