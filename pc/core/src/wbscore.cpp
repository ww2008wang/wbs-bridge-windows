/**
 * @file wbscore.cpp
 * @brief BLOCK-04 核心库入口 — 实现 CONTRACTS C5 全部 C ABI
 *
 * 内部持有：AdbManager → TcpLink → c2::StreamParser → Session →
 *          Decoder → ShmWriter → MicRenderer / SpkCapturer → DefaultDeviceManager
 *
 * 工作线程数：
 *   - 主事件循环（一线）：select/TCP + ADB 事件 + 分发 C2 帧
 *   - 音频采集线程（由 SpkCapturer 内部创建，一线）
 *   - TE(win) 音频渲染在调用线程完成（由主循环驱动喂 Opus 包）
 *
 * 所有 Windows API 调用都通过 #ifdef _WIN32 隔离，非 Windows 编译时可产生
 * 无实质性系统调用的桩代码。
 */

#include "../include/wbscore.h"
#include "protocol/c2_protocol.h"
#include "protocol/json_lite.h"
#include "transport/transport.h"
#include "transport/adb_manager.h"
#include "video/decoder.h"
#include "video/shm_writer.h"
#include "audio/audio_router.h"
#include "control/default_device.h"
#include "control/session.h"

#include <vector>
#include <string>
#include <memory>
#include <thread>
#include <atomic>
#include <mutex>
#include <condition_variable>
#include <deque>
#include <cstring>
#include <cstdio>

namespace wbsbd {
namespace core {
namespace {

using namespace transport;
using namespace video;
using namespace audio;
using namespace control;
using json::Builder;

/* ================================================================
   内部句柄
   ================================================================ */

struct Instance : public ISessionOutput {
    // 配置
    std::string  adb_path        = "adb";
    uint16_t     port            = 27183;
    std::string  shm_prefix      = "WBSBridge.Video";
    std::string  mic_endpoint    = "VoiceMeeter Input";
    std::string  spk_endpoint    = "VoiceMeeter Aux Input";

    // 组件
    AdbManager            adb;
    TcpLink               tcp;
    c2::StreamParser      parser;
    Decoder               decoder;
    ShmWriter             shm_writer;
    MicRenderer           mic_renderer;
    SpkCapturer           spk_capturer;
    DefaultDeviceManager  dd_manager;
    Session*              session = nullptr;   // 拥有

    // 连接种类（link 字段）
    LinkKind              link_kind = LinkKind::None;

    // 事件回调
    wbs_event_cb          cb = nullptr;
    void*                 cb_user = nullptr;
    std::mutex            cb_mutex;

    // 工作线程
    std::thread           loop_thread;
    std::atomic<bool>     running{false};
    std::atomic<bool>     stop_soon{false};

    // 待发送帧队列 + 条件变量（主循环或外部 CMD 塞入，由连接线程写出）
    std::deque<std::vector<uint8_t>> tx_queue;
    std::mutex            tx_mutex;
    std::condition_variable tx_cv;

    // 设备名 / 型号（从 HELLO 获取）
    std::string  device_model  = "ALH-BD00";
    std::string  device_name   = "Android";

    // 上一个默认设备（接管前保存）
    std::string  prev_default_device;

    // 上次上报的 link 状态，用于去重
    std::string  last_link_state;

    // 复查修复 2026-12-19：当前开关状态（get_state 用；旧版恒报 false）
    SwitchSet    cur_switch{true, true, true};

    // 复查修复 2026-12-19：wifi_connect 跨线程请求（cmd 在 UI 线程调用，
    // TCP 只能在主循环碰，旧版直接 TODO 掉；现改为请求槽由主循环消费）
    struct WifiRequest {
        std::mutex m;
        bool       pending = false;
        std::string ip;
        int        port = 27183;
    } wifi_req;

    /* ---- 辅助 ---- */

    void fire_event(const std::string& json) {
        std::lock_guard<std::mutex> lock(cb_mutex);
        if (cb) cb(cb_user, json.c_str());
    }

    void fire_link_event() {
        const char* link = link_kind_name(link_kind);
        if (link == last_link_state) return;
        last_link_state = link;

        Builder b;
        b.begin_object();
        b.key("t");      b.value("state");
        b.key("link");   b.value(link);
        b.key("device"); b.value(device_name.empty() ? device_model : device_name);
        b.key("video_ms"); b.value(0);
        b.key("audio_ms"); b.value(0);
        b.end_object();
        fire_event(b.take());
    }

    /* ---- ISessionOutput ---- */

    void Send(const c2::Frame& frame) override {
        auto wire = c2::pack(frame);
        if (tcp.is_open()) {
            tcp.send(wire.data(), wire.size());
        }
    }

    void OnDeviceChanged(const std::string& model,
                         const std::string& name) override {
        device_model = model;
        device_name  = name;
        fire_link_event();
    }

    void OnLenses(const json::Value& lens_array) override {
        Builder b;
        b.begin_object();
        b.key("t");    b.value("lenses");
        // 复查修复 2026-12-19：旧版写字面量 "[...]"（非法 JSON），
        // 现用 dump() 原样序列化解析出的数组
        b.key("list"); b.raw(lens_array.is_array()
                             ? json::dump(lens_array) : "[]");
        b.end_object();
        fire_event(b.take());
    }

    void OnRemoteSwitch(const SwitchSet& s) override {
        cur_switch = s;   // 复查修复：跟踪开关状态供 get_state 读取
        Builder b;
        b.begin_object();
        b.key("t");   b.value("switch");
        b.key("cam"); b.value(s.cam);
        b.key("mic"); b.value(s.mic);
        b.key("spk"); b.value(s.spk);
        b.end_object();
        fire_event(b.take());
    }

    void OnStats(const PhoneStats& st) override {
        Builder b;
        b.begin_object();
        b.key("t");       b.value("stats");
        b.key("enc_ms");  b.value(st.enc_ms);
        b.key("bitrate_kbps"); b.value(st.bitrate_kbps);
        b.key("fps");     b.value(st.fps);
        b.key("thermal"); b.value(st.thermal);
        b.key("buffer_ms"); b.value(st.buffer_ms);
        b.key("up_ms");   b.value(st.up_ms);
        b.key("down_ms"); b.value(st.down_ms);
        b.end_object();
        fire_event(b.take());
    }

    void OnFatal(const std::string& reason) override {
        link_kind = LinkKind::None;
        fire_link_event();
        Builder b;
        b.begin_object();
        b.key("t");    b.value("error");
        b.key("code"); b.value("session_fatal");
        b.key("msg");  b.value(reason);
        b.key("hint"); b.value("Check USB cable or WiFi. Restarting connection...");
        b.end_object();
        fire_event(b.take());
    }
};

/* ---- 全局实例（单例；C5 未要求多实例） ---- */

static Instance g;

/* ---- 主循环 ---- */

static void main_loop() {
    g.fire_event("{\"t\":\"state\",\"link\":\"offline\",\"device\":\"\"}");
    g.last_link_state = "offline";

    std::string err;
    uint8_t  recv_buf[65536];

    while (!g.stop_soon.load()) {
        /* ===== ADB 事件 ===== */
        AdbEvent ev = g.adb.poll_event();
        if (ev.type == AdbEventType::DeviceAdded) {
            // 拿到一台设备 → 建立转发 + TCP 连接
            if (g.adb.apply_forward(ev.serial, err)) {
                if (g.tcp.open("127.0.0.1", g.port, 2000, err)) {
                    g.tcp.set_nodelay(true);
                    g.parser.reset();
                    g.decoder.Init(err);
                    g.link_kind = LinkKind::Usb;
                    g.fire_link_event();
                } else {
                    g.fire_event("{\"t\":\"error\",\"code\":\"tcp_fail\",\"msg\":\""
                                 + err + "\",\"hint\":\"adb forward OK but TCP connect failed\"}");
                }
            } else {
                g.fire_event("{\"t\":\"error\",\"code\":\"forward_fail\",\"msg\":\""
                             + err + "\",\"hint\":\"Check adb authorization\"}");
            }
        } else if (ev.type == AdbEventType::DeviceRemoved) {
            g.tcp.close();
            g.parser.reset();
            g.shm_writer.SetOffline();
            g.link_kind = LinkKind::None;
            g.fire_link_event();
            if (g.session) { g.session->Reset(); }
        } else if (ev.type == AdbEventType::DeviceUnauthorized) {
            g.fire_event("{\"t\":\"error\",\"code\":\"adb_unauthorized\",\"msg\":\""
                         "Tap 'Allow' on your phone\",\"hint\":\"\"}");
        } else if (ev.type == AdbEventType::AdbError) {
            g.fire_event("{\"t\":\"error\",\"code\":\"adb_error\",\"msg\":\""
                         + ev.detail + "\",\"hint\":\"Check adb installation\"}");
        }

        /* ===== WiFi 连接请求（由 wbs_core_cmd 跨线程投递） ===== */
        {
            std::string ip; int wport = 0; bool pending = false;
            {
                std::lock_guard<std::mutex> lk(g.wifi_req.m);
                pending = g.wifi_req.pending;
                ip = g.wifi_req.ip; wport = g.wifi_req.port;
                g.wifi_req.pending = false;
            }
            if (pending) {
                g.tcp.close();
                g.parser.reset();
                if (g.tcp.open(ip, static_cast<uint16_t>(wport), 3000, err)) {
                    g.tcp.set_nodelay(true);
                    g.link_kind = LinkKind::Wifi;
                    g.fire_link_event();
                } else {
                    g.link_kind = LinkKind::None;
                    g.fire_link_event();
                    g.fire_event("{\"t\":\"error\",\"code\":\"wifi_fail\",\"msg\":\""
                                 + err + "\",\"hint\":\"确认手机与 PC 同局域网\"}");
                }
            }
        }

        /* ===== TCP 收包 → C2 解析 ===== */
        if (g.tcp.is_open()) {
            int got = g.tcp.recv(recv_buf, sizeof(recv_buf), 10);
            if (got > 0) {
                g.parser.feed(recv_buf, static_cast<size_t>(got));
                c2::Frame frame;
                while (g.parser.next(frame)) {
                    if (frame.type == c2::Type::Hello) {
                        if (!g.session) {
                            g.session = new Session(&g);
                        }
                        g.session->OnHello(frame);
                        // 连接成功 → 接管默认设备
                        g.dd_manager.Takeover(g.spk_endpoint,
                                              g.prev_default_device, err);
                        // 创建共享内存
                        // TODO(win): 按 hello.lenses 的 facing 映射 rear/front 槽，
                        // 当前固定 rear（单活跃镜头流，切镜头时重建）
                        if (!g.shm_writer.IsOpen()) {
                            g.shm_writer.Create("rear", 1920, 1080, err);
                            // 注意：C3 规定 connected=1 表示在线——首帧发布后才置位，
                            // 否则滤镜读到未初始化缓冲（复查修复 2026-12-19：
                            // 旧版此处立即 SetOnline）
                        }
                        // 复查修复 2026-12-19：麦克风渲染端从未 Open，
                        // FeedOpus 恒失败；连接建立即打开（48kHz 单声道 10ms 帧）
                        if (!g.mic_renderer.IsOpen()) {
                            AudioSpec spec{48000, 1, 10};
                            if (!g.mic_renderer.Open(g.mic_endpoint, spec, err)) {
                                g.fire_event(
                                    "{\"t\":\"error\",\"code\":\"endpoint_missing\","
                                    "\"msg\":\"mic endpoint open failed: " + err + "\","
                                    "\"hint\":\"检查 VoiceMeeter 是否已安装\"}");
                            }
                        }
                        // 复查修复：扬声器环回采集同样需要打开（下行通路）
                        if (!g.spk_capturer.IsOpen()) {
                            AudioSpec spec{48000, 2, 20};
                            if (!g.spk_capturer.Open(g.spk_endpoint, spec, err)) {
                                g.fire_event(
                                    "{\"t\":\"error\",\"code\":\"endpoint_missing\","
                                    "\"msg\":\"spk endpoint open failed: " + err + "\","
                                    "\"hint\":\"检查 VoiceMeeter Aux 是否存在\"}");
                            }
                        }
                    } else if (g.session && g.session->is_online()) {
                        g.session->OnFrame(frame);
                    }

                    // 视频帧 → 解码 → 共享内存
                    if (frame.type == c2::Type::Video) {
                        // 复查修复 2026-12-19：旧版每帧调用 decoder.Init()。
                        // 解码器已在 DeviceAdded 时初始化一次，这里只喂数据。
                        // TODO(win): FFmpeg 管线接通后：
                        //   g.decoder.Decode(payload, size, [&](const DecodedFrame& f) {
                        //       g.shm_writer.PublishFrame(f.planes[0], f.strides[0],
                        //                                 f.planes[1], f.strides[1],
                        //                                 f.pts_us, err);
                        //       首帧后 g.shm_writer.SetOnline();
                        //   });
                    }
                    // 音频帧（麦克风上行）→ 渲染到 mic endpoint
                    else if (frame.type == c2::Type::AudioMic) {
                        if (g.mic_renderer.IsOpen()) {
                            g.mic_renderer.FeedOpus(frame.payload.data(),
                                                    frame.payload.size(), err);
                        }
                    }
                }
            } else if (got == -1) {
                // TCP 断连
                g.tcp.close();
                g.parser.reset();
                g.shm_writer.SetOffline();
                g.mic_renderer.Close();
                g.spk_capturer.Close();
                g.dd_manager.Restore(g.prev_default_device, err);
                g.link_kind = LinkKind::None;
                g.fire_link_event();
                if (g.session) { g.session->Reset(); }
            }
        }

        /* ===== Session 心跳 ===== */
        if (g.session) g.session->Tick();

        /* ===== 写出队列 ===== */
        // 实际 Socket 写入已经在 ISessionOutput::Send 中即时完成，
        // tx_queue 仅当需要批量或反压时使用。这里留作扩展点。

        /* 轻量 Sleep 避免 CPU 空转 */
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }

    // 退出清理
    g.shm_writer.Destroy();
    g.mic_renderer.Close();
    g.spk_capturer.Close();
    g.dd_manager.Restore(g.prev_default_device, err);
    g.adb.stop_tracking();
    g.tcp.close();
}

} // namespace
} // namespace core
} // namespace wbsbd

/* ================================================================
   C5 C ABI 实现
   ================================================================ */

using namespace wbsbd::core;
using json::parse;
using json::Value;
using json::Builder;

extern "C" {

WBSCORE_API void* wbs_core_create(const char* config_json) {
    if (g.running.load()) return &g;   // 禁止重复 create

    // 解析配置 JSON
    if (config_json && config_json[0]) {
        Value cfg;
        if (parse(std::string(config_json), cfg) && cfg.is_object()) {
            g.adb_path     = cfg["adb_path"].as_string("adb");
            g.port         = static_cast<uint16_t>(cfg["port"].as_int(27183));
            g.mic_endpoint = cfg["mic_endpoint"].as_string("VoiceMeeter Input");
            g.spk_endpoint = cfg["spk_endpoint"].as_string("VoiceMeeter Aux Input");
            g.shm_prefix   = cfg["video_shm_prefix"].as_string("WBSBridge.Video");
        }
    }

    std::string err;
    g.adb.configure(g.adb_path, g.port, err);
    transport::net_init(err);

    return &g;
}

WBSCORE_API int wbs_core_start(void* h) {
    if (h != &g) return WBS_ERR_INVALID_ARG;
    if (g.running.load()) return WBS_ERR_BUSY;

    std::string err;
    if (!g.adb.start_tracking(err)) {
        g.fire_event("{\"t\":\"error\",\"code\":\"adb_start_failed\",\"msg\":\""
                     + err + "\",\"hint\":\"\"}");
        return WBS_ERR_IO;
    }

    g.stop_soon.store(false);
    g.running.store(true);
    g.loop_thread = std::thread(main_loop);

    return WBS_OK;
}

WBSCORE_API int wbs_core_stop(void* h) {
    if (h != &g) return WBS_ERR_INVALID_ARG;
    if (!g.running.load()) return WBS_OK;

    g.stop_soon.store(true);
    if (g.loop_thread.joinable()) g.loop_thread.join();
    g.running.store(false);

    // 复查修复 2026-12-19：Session 用 new 创建从不 delete（泄漏）
    delete g.session;
    g.session = nullptr;

    return WBS_OK;
}

WBSCORE_API void wbs_core_destroy(void* h) {
    if (h != &g) return;
    wbs_core_stop(h);
    transport::net_shutdown();
}

WBSCORE_API int wbs_core_set_callback(void* h, wbs_event_cb cb, void* user) {
    if (h != &g) return WBS_ERR_INVALID_ARG;
    std::lock_guard<std::mutex> lock(g.cb_mutex);
    g.cb      = cb;
    g.cb_user = user;
    return WBS_OK;
}

WBSCORE_API int wbs_core_cmd(void* h, const char* cmd_json) {
    if (h != &g || !cmd_json) return WBS_ERR_INVALID_ARG;

    std::string json(cmd_json);
    Value root;
    if (!parse(json, root) || !root.is_object()) return WBS_ERR_INVALID_ARG;

    std::string t = root["t"].as_string();

    if (t == "wifi_scan") {
        // TODO(win): NSD/mDNS 扫描 _wbsbd._tcp（C1 服务类型）
    } else if (t == "wifi_connect") {
        // 复查修复 2026-12-19：旧版 TODO 掉。TCP 只能在主循环碰（线程安全），
        // 这里投递请求槽，由 main_loop 消费。
        std::string ip = root["ip"].as_string();
        if (ip.empty()) return WBS_ERR_INVALID_ARG;
        std::lock_guard<std::mutex> lk(g.wifi_req.m);
        g.wifi_req.ip      = ip;
        g.wifi_req.port    = root["port"].as_int(WBS_DEFAULT_TCP_PORT);
        g.wifi_req.pending = true;
    } else if (t == "set_audio_devices") {
        g.mic_endpoint = root["mic"].as_string(g.mic_endpoint);
        g.spk_endpoint = root["spk"].as_string(g.spk_endpoint);
    } else if (t == "restore_default") {
        std::string err;
        g.dd_manager.Restore(g.prev_default_device, err);
    } else if (t == "set_lens") {
        if (g.session && g.session->is_online()) {
            g.session->SetLens(root["id"].as_string());
        }
    } else if (t == "set_video") {
        if (g.session && g.session->is_online()) {
            control::VideoConfig cfg;
            cfg.width  = static_cast<uint32_t>(root["w"].as_int(1920));
            cfg.height = static_cast<uint32_t>(root["h"].as_int(1080));
            cfg.fps    = static_cast<uint32_t>(root["fps"].as_int(30));
            cfg.bitrate_kbps = static_cast<uint32_t>(root["bitrate_kbps"].as_int(6000));
            g.session->SetVideo(cfg);
        }
    } else if (t == "set_switch") {
        // 复查修复 2026-12-19：未连接时也要记住本地开关（可预置，
        // HELLO 后 Session::SetSwitch 会下发）；并同步 cur_switch 供快照
        control::SwitchSet s;
        s.cam = root["cam"].as_bool(g.cur_switch.cam);
        s.mic = root["mic"].as_bool(g.cur_switch.mic);
        s.spk = root["spk"].as_bool(g.cur_switch.spk);
        g.cur_switch = s;
        if (g.session) {
            g.session->SetSwitch(s);   // 内部判 online，未连时仅缓存
        }
    } else if (t == "request_keyframe") {
        if (g.session && g.session->is_online()) {
            g.session->RequestKeyframe();
        }
    } else if (t == "takeover") {
        if (g.session && g.session->is_online()) {
            g.session->TakeoverNotify(root["on"].as_bool(false));
        }
    } else if (t == "audio_feedback") {
        if (g.session && g.session->is_online()) {
            g.session->AudioFeedback(
                static_cast<uint32_t>(root["target_buffer_ms"].as_int(40)));
        }
    }
    // 未知指令被忽略（C2.3 规则）

    return WBS_OK;
}

WBSCORE_API int wbs_core_get_state(void* h, char* buf, int cap) {
    if (h != &g || !buf || cap <= 0) return -WBS_ERR_INVALID_ARG;

    Builder b;
    b.begin_object();
    b.key("link");   b.value(link_kind_name(g.link_kind));
    b.key("device"); b.value(g.device_name);
    b.key("model");  b.value(g.device_model);

    b.key("switches");
    b.begin_object();
    // 复查修复 2026-12-19：旧版恒报 false（g.session ? false : false）
    b.key("cam"); b.value(g.cur_switch.cam);
    b.key("mic"); b.value(g.cur_switch.mic);
    b.key("spk"); b.value(g.cur_switch.spk);
    b.end_object();

    b.key("takeover");
    b.begin_object();
    b.key("on");   b.value(g.dd_manager.HasPendingRestore());
    b.key("prev"); b.value(g.prev_default_device);
    b.end_object();

    b.key("error");
    b.begin_object();
    b.key("code"); b.value("");
    b.key("msg");  b.value("");
    b.end_object();

    b.end_object();

    std::string s = b.take();
    int n = static_cast<int>(s.size());
    if (n >= cap) n = cap - 1;
    std::memcpy(buf, s.c_str(), static_cast<size_t>(n));
    buf[n] = '\0';
    return n;
}

WBSCORE_API const char* wbs_core_version(void) {
    return "0.1.0";
}

} // extern "C"