#include "session.h"

using namespace wbsbd::json;

#ifdef _WIN32
#  ifndef WIN32_LEAN_AND_MEAN
#    define WIN32_LEAN_AND_MEAN
#  endif
#  include <windows.h>
#endif

namespace wbsbd {
namespace control {
namespace {

/**
 * C2.3 welcome.os 要求 "win10|win11"（复查修复 2026-12-19：旧版恒发 "win"）。
 * GetVersionEx 被清单欺骗，用 ntdll!RtlGetVersion 拿真实 build：
 * build >= 22000 → Win11，否则 Win10。
 */
const char* detect_os_name() {
#ifdef _WIN32
    using RtlGetVersionFn = LONG (WINAPI*)(PRTL_OSVERSIONINFOW);
    HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
    if (ntdll) {
        auto fn = reinterpret_cast<RtlGetVersionFn>(
            GetProcAddress(ntdll, "RtlGetVersion"));
        if (fn) {
            RTL_OSVERSIONINFOW ovi{};
            ovi.dwOSVersionInfoSize = sizeof(ovi);
            if (fn(&ovi) == 0) {
                return ovi.dwBuildNumber >= 22000 ? "win11" : "win10";
            }
        }
    }
    return "win10";
#else
    return "other";
#endif
}

} // namespace

Session::Session(ISessionOutput* output) : out_(output) {}

Session::~Session() = default;

/* ---------- JSON 构造辅助 ---------- */

std::string Session::build_json(
    const std::string& t,
    const std::function<void(Builder&)>& fill) {
    Builder b;
    b.begin_object();
    b.key("t"); b.value(t);
    fill(b);
    b.end_object();
    return b.take();
}

/* ---------- Hello ---------- */

void Session::OnHello(const c2::Frame& frame) {
    std::string json(frame.payload.begin(), frame.payload.end());
    Value root;
    if (!parse(json, root) || !root.is_object()) return;

    const Value& model = root["model"];
    const Value& name  = root["device"];
    device_model_ = model.as_string("unknown");
    device_name_  = name.as_string("WBS Device");
    out_->OnDeviceChanged(device_model_, device_name_);

    // 解析镜头列表
    const Value& lenses = root["lenses"];
    if (lenses.is_array()) out_->OnLenses(lenses);

    // 解析对端开关
    const Value& sw = root["switches"];
    if (sw.is_object()) {
        remote_switch_.cam = sw["cam"].as_bool(false);
        remote_switch_.mic = sw["mic"].as_bool(false);
        remote_switch_.spk = sw["spk"].as_bool(false);
    }

    // 回复 Welcome
    Builder b;
    b.begin_object();
    b.key("t"); b.value("welcome");
    b.key("ver"); b.value(1);
    b.key("host"); b.value("WbsBridge/0.1");
    b.key("os"); b.value(detect_os_name());   // C2.3: "win10|win11"
    b.end_object();

    c2::Frame welcome = c2::make_ctrl(b.take(), seq_ctrl_++);
    out_->Send(welcome);

    // 下发当前视频配置与开关
    SetVideo(video_);
    SetSwitch(local_switch_);

    state_  = State::Online;
    online_ = true;
    // 复查修复 2026-12-19：心跳起点归零，首个 PING 在 2s 后发出，
    // 丢失计数从头结算（旧版 last_ping_sent_ 未初始化会立刻连发）
    last_pong_recv_ = std::chrono::steady_clock::now();
    last_ping_sent_ = last_pong_recv_;
    ping_missed_    = 0;
}

/* ---------- OnFrame ---------- */

void Session::OnFrame(const c2::Frame& frame) {
    if (!online_) return;

    switch (frame.type) {
        case c2::Type::Ping: {
            c2::Frame pong = c2::make_pong(frame,
                std::chrono::duration_cast<std::chrono::microseconds>(
                    std::chrono::steady_clock::now().time_since_epoch()).count());
            out_->Send(pong);
            break;
        }
        case c2::Type::Pong: {
            last_pong_recv_ = std::chrono::steady_clock::now();
            ping_missed_ = 0;
            break;
        }
        case c2::Type::Ctrl: {
            std::string json(frame.payload.begin(), frame.payload.end());
            Value root;
            if (!parse(json, root) || !root.is_object()) return;
            std::string t = root["t"].as_string();
            if (t == "switch") {
                SwitchSet rs;
                rs.cam = root["cam"].as_bool(remote_switch_.cam);
                rs.mic = root["mic"].as_bool(remote_switch_.mic);
                rs.spk = root["spk"].as_bool(remote_switch_.spk);
                remote_switch_ = rs;
                out_->OnRemoteSwitch(rs);
            }
            break;
        }
        case c2::Type::Stats: {
            std::string json(frame.payload.begin(), frame.payload.end());
            Value root;
            if (!parse(json, root) || !root.is_object()) return;
            PhoneStats st;
            st.enc_ms       = root["enc_ms"].as_double(0);
            st.bitrate_kbps = root["bitrate_kbps"].as_double(0);
            st.fps          = root["fps"].as_double(0);
            st.thermal      = root["thermal"].as_double(0);
            st.buffer_ms    = root["buffer_ms"].as_double(0);
            st.up_ms        = root["up_ms"].as_double(0);
            st.down_ms      = root["down_ms"].as_double(0);
            out_->OnStats(st);
            break;
        }
        default:
            break;
    }
}

/* ---------- Tick ---------- */

void Session::Tick() {
    if (!online_) return;

    auto now = std::chrono::steady_clock::now();

    // 心跳：每 kPingIntervalMs 发一次 PING。
    // 复查修复 2026-12-19：旧版丢失检测写在每个 Tick（~5ms）里自增
    // ping_missed_，超时后 3 个 Tick（~15ms）即误判死链。
    // 现改为：只在发送新 PING 时结算上一发是否被 PONG 应答，
    // 连续 kPingMaxMissed(3) 发无应答 = 6s 无 PONG → 判断链（C2.4）。
    auto since_ping = std::chrono::duration_cast<std::chrono::milliseconds>(
        now - last_ping_sent_);
    if (since_ping.count() >= kPingIntervalMs) {
        const bool had_ping = (last_ping_sent_ != std::chrono::steady_clock::time_point{});
        if (had_ping && last_pong_recv_ < last_ping_sent_) {
            ++ping_missed_;
        } else {
            ping_missed_ = 0;
        }

        if (ping_missed_ >= kPingMaxMissed) {
            online_ = false;
            state_  = State::Offline;
            out_->OnFatal("heartbeat lost (3 PING without PONG, 6s)");
            return;
        }

        int64_t us = std::chrono::duration_cast<std::chrono::microseconds>(
            now.time_since_epoch()).count();
        out_->Send(c2::make_ping(us));
        last_ping_sent_ = now;
    }
}

void Session::Reset() {
    online_ = false;
    state_  = State::Offline;
    ping_missed_ = 0;
}

/* ---------- 主动指令 ---------- */

void Session::SetLens(const std::string& id) {
    lens_.id = id;
    if (!online_) return;
    auto json = build_json("set_lens", [&](Builder& b) {
        b.key("id"); b.value(id);
    });
    out_->Send(c2::make_ctrl(json, seq_ctrl_++));
}

void Session::SetVideo(const VideoConfig& cfg) {
    video_ = cfg;
    if (!online_) return;
    auto json = build_json("set_video", [&](Builder& b) {
        b.key("w"); b.value(static_cast<int>(cfg.width));
        b.key("h"); b.value(static_cast<int>(cfg.height));
        b.key("fps"); b.value(static_cast<int>(cfg.fps));
        b.key("bitrate_kbps"); b.value(static_cast<int>(cfg.bitrate_kbps));
    });
    out_->Send(c2::make_ctrl(json, seq_ctrl_++));
}

void Session::SetSwitch(const SwitchSet& s) {
    local_switch_ = s;
    if (!online_) return;
    auto json = build_json("set_switch", [&](Builder& b) {
        b.key("cam"); b.value(s.cam);
        b.key("mic"); b.value(s.mic);
        b.key("spk"); b.value(s.spk);
    });
    out_->Send(c2::make_ctrl(json, seq_ctrl_++));
}

void Session::RequestKeyframe() {
    if (!online_) return;
    auto json = build_json("request_keyframe", [](Builder&) {});
    out_->Send(c2::make_ctrl(json, seq_ctrl_++));
}

void Session::TakeoverNotify(bool on) {
    if (!online_) return;
    auto json = build_json("takeover", [&](Builder& b) {
        b.key("on"); b.value(on);
    });
    out_->Send(c2::make_ctrl(json, seq_ctrl_++));
}

void Session::AudioFeedback(uint32_t target_buffer_ms) {
    if (!online_) return;
    auto json = build_json("audio_feedback", [&](Builder& b) {
        b.key("target_buffer_ms"); b.value(static_cast<int>(target_buffer_ms));
    });
    out_->Send(c2::make_ctrl(json, seq_ctrl_++));
}

} // namespace control
} // namespace wbsbd