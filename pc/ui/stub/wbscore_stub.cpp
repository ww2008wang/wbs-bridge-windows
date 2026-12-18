/**
 * @file wbscore_stub.cpp
 * @brief BLOCK-05 开发期 stub wbscore 假实现
 *
 * 模拟真实核心库的行为：
 *   - 启动后每 2s 自动发送 state / stats / switch 事件
 *   - cmd 指令触达后返回对应的事件回包
 *   - get_state 返回合成快照
 *
 * 所有 UI 读 C5 事件并更新控件，只走 C ABI，与真实核心库完全透明切换。
 */

#include "wbscore_stub.h"

#include <thread>
#include <atomic>
#include <mutex>
#include <string>
#include <cstring>
#include <cstdio>
#include <chrono>

/* ========== 内部实例 ========== */

struct StubInstance {
    wbs_event_cb cb      = nullptr;
    void*        cb_user = nullptr;
    std::mutex   cb_mutex;

    std::thread  bg_thread;
    std::atomic<bool> running{false};
    std::atomic<bool> stop_soon{false};

    // 模拟状态
    std::string link     = "offline"; // usb/wifi/offline
    bool cam_on          = true;
    bool mic_on          = true;
    bool spk_on          = true;
    int  lens_index      = 0;
    int  video_ms        = 96;
    int  audio_ms        = 42;
    int  frame_count     = 0;
    bool takeover_active = false;
};

static StubInstance g;

/* ========== 辅助 ========== */

static void fire_event(const std::string& json) {
    std::lock_guard<std::mutex> lock(g.cb_mutex);
    if (g.cb) g.cb(g.cb_user, json.c_str());
}

static std::string make_state_event(const char* link) {
    char buf[256];
    std::snprintf(buf, sizeof(buf),
        "{\"t\":\"state\",\"link\":\"%s\",\"device\":\"ALH-BD00 (stub)\","
        "\"video_ms\":%d,\"audio_ms\":%d}",
        link, g.video_ms, g.audio_ms);
    return buf;
}

static std::string make_lenses_event() {
    return "{\"t\":\"lenses\",\"list\":["
           "{\"id\":\"0\",\"name\":\"\\u540e\\u7f6e\\u4e3b\\u6444\","
           "\"facing\":\"back\",\"caps\":[{\"w\":1920,\"h\":1080,\"fps\":30}]},"
           "{\"id\":\"1\",\"name\":\"\\u524d\\u7f6e\\u4e3b\\u6444\","
           "\"facing\":\"front\",\"caps\":[{\"w\":1920,\"h\":1080,\"fps\":30}]}]}";
}

/* ========== 后台模拟线程 ========== */

static void background_loop() {
    int tick = 0;
    while (!g.stop_soon.load()) {
        std::this_thread::sleep_for(std::chrono::milliseconds(1000));
        ++tick;

        // 每 2s 发 state 事件
        if (tick % 2 == 0) {
            fire_event(make_state_event(g.link.c_str()));
        }

        // 每 4s 发 stats 事件
        if (tick % 4 == 0) {
            char buf[256];
            g.frame_count += 60;
            std::snprintf(buf, sizeof(buf),
                "{\"t\":\"stats\",\"enc_ms\":12.3,\"bitrate_kbps\":4200,"
                "\"fps\":29.8,\"thermal\":34.0,\"buffer_ms\":41,"
                "\"up_ms\":%d,\"down_ms\":%d}",
                g.video_ms, g.audio_ms);
            fire_event(buf);
        }

        // 每 6s 发 switch 事件
        if (tick % 6 == 0) {
            char buf[128];
            std::snprintf(buf, sizeof(buf),
                "{\"t\":\"switch\",\"cam\":%s,\"mic\":%s,\"spk\":%s}",
                g.cam_on ? "true" : "false",
                g.mic_on ? "true" : "false",
                g.spk_on ? "true" : "false");
            fire_event(buf);
        }

        // 10s 后模拟 USB 连接（首次）
        if (tick == 3 && g.link == "offline") {
            g.link = "usb";
            fire_event(make_state_event("usb"));
            fire_event(make_lenses_event());
        }
    }
}

/* ========== C ABI 实现 ========== */

extern "C" {

WBSCORE_API void* wbs_core_create(const char* config_json) {
    (void)config_json;
    return &g;
}

WBSCORE_API int wbs_core_start(void* h) {
    if (h != &g) return WBS_ERR_INVALID_ARG;
    if (g.running.load()) return WBS_ERR_BUSY;
    g.stop_soon.store(false);
    g.running.store(true);
    g.bg_thread = std::thread(background_loop);
    return WBS_OK;
}

WBSCORE_API int wbs_core_stop(void* h) {
    if (h != &g) return WBS_ERR_INVALID_ARG;
    if (!g.running.load()) return WBS_OK;
    g.stop_soon.store(true);
    if (g.bg_thread.joinable()) g.bg_thread.join();
    g.running.store(false);
    return WBS_OK;
}

WBSCORE_API void wbs_core_destroy(void* h) {
    if (h != &g) return;
    wbs_core_stop(h);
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

    // 简易 JSON 解析：靠字符串查找关键字
    std::string json(cmd_json);

    // set_lens
    if (json.find("\"set_lens\"") != std::string::npos) {
        fire_event("{\"t\":\"lens_changed\",\"id\":\"0\"}");
    }
    // set_video
    else if (json.find("\"set_video\"") != std::string::npos) {
        fire_event("{\"t\":\"video_config_changed\",\"w\":1920,\"h\":1080,"
                   "\"fps\":30,\"bitrate_kbps\":6000}");
    }
    // set_switch
    else if (json.find("\"set_switch\"") != std::string::npos) {
        if (json.find("\"cam\":true")  != std::string::npos) g.cam_on = true;
        if (json.find("\"cam\":false") != std::string::npos) g.cam_on = false;
        if (json.find("\"mic\":true")  != std::string::npos) g.mic_on = true;
        if (json.find("\"mic\":false") != std::string::npos) g.mic_on = false;
        if (json.find("\"spk\":true")  != std::string::npos) g.spk_on = true;
        if (json.find("\"spk\":false") != std::string::npos) g.spk_on = false;
        char buf[128];
        std::snprintf(buf, sizeof(buf),
            "{\"t\":\"switch\",\"cam\":%s,\"mic\":%s,\"spk\":%s}",
            g.cam_on ? "true" : "false",
            g.mic_on ? "true" : "false",
            g.spk_on ? "true" : "false");
        fire_event(buf);
    }
    // takeover (on/off)
    else if (json.find("\"takeover\"") != std::string::npos) {
        g.takeover_active = (json.find("\"on\":true") != std::string::npos);
        char buf[128];
        std::snprintf(buf, sizeof(buf),
            "{\"t\":\"takeover\",\"on\":%s,\"prev\":\"Realtek Speakers\"}",
            g.takeover_active ? "true" : "false");
        fire_event(buf);
    }
    // restore_default
    else if (json.find("restore_default") != std::string::npos) {
        g.takeover_active = false;
        fire_event("{\"t\":\"takeover\",\"on\":false,\"prev\":\"Realtek Speakers\"}");
    }
    // request_keyframe
    else if (json.find("request_keyframe") != std::string::npos) {
        fire_event("{\"t\":\"keyframe_requested\"}");
    }
    // wifi_scan
    else if (json.find("wifi_scan") != std::string::npos) {
        fire_event("{\"t\":\"error\",\"code\":\"stub\","
                   "\"msg\":\"WiFi scan not available in stub mode\","
                   "\"hint\":\"\"}");
    }

    return WBS_OK;
}

WBSCORE_API int wbs_core_get_state(void* h, char* buf, int cap) {
    if (h != &g || !buf || cap <= 0) return -WBS_ERR_INVALID_ARG;

    char tmp[1024];
    std::snprintf(tmp, sizeof(tmp),
        "{\"link\":\"%s\",\"device\":\"ALH-BD00\",\"model\":\"ALH-BD00\","
        "\"switches\":{\"cam\":%s,\"mic\":%s,\"spk\":%s},"
        "\"video\":{\"w\":1920,\"h\":1080,\"fps\":30,\"bitrate_kbps\":6000},"
        "\"lenses\":[{\"id\":\"0\",\"name\":\"\\u540e\\u7f6e\\u4e3b\\u6444\","
        "\"facing\":\"back\"},"
        "{\"id\":\"1\",\"name\":\"\\u524d\\u7f6e\\u4e3b\\u6444\","
        "\"facing\":\"front\"}],"
        "\"active_lens\":\"%d\","
        "\"stats\":{\"enc_ms\":12.3,\"bitrate_kbps\":4200,\"fps\":29.8,"
        "\"thermal\":34.0,\"buffer_ms\":41,\"up_ms\":%d,\"down_ms\":%d},"
        "\"takeover\":{\"on\":%s,\"prev\":\"Realtek Speakers\"},"
        "\"error\":{\"code\":\"\",\"msg\":\"\"}}",
        g.link.c_str(),
        g.cam_on ? "true" : "false",
        g.mic_on ? "true" : "false",
        g.spk_on ? "true" : "false",
        g.lens_index,
        g.video_ms, g.audio_ms,
        g.takeover_active ? "true" : "false");

    int n = static_cast<int>(std::strlen(tmp));
    if (n >= cap) n = cap - 1;
    std::memcpy(buf, tmp, static_cast<size_t>(n));
    buf[n] = '\0';
    return n;
}

WBSCORE_API const char* wbs_core_version(void) {
    return "0.1.0-stub";
}

} // extern "C"