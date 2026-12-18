/**
 * @file session.h
 * @brief C2 协议会话 + 三开关状态机（CONTRACTS C2.3）
 *
 * 连接建立后由 HELLO 触发 Welcome，然后进入运行态。
 * 负责：
 *   1. PING/PONG 心跳（2s 间隔，3 次丢失判断）
 *   2. CTRL 指令路由（set_lens / set_video / set_switch / request_keyframe / takeover）
 *   3. STATS 汇聚（500ms 周期）
 *   4. 开关冲突"最后操作生效"语义
 *
 * 不负责底层字节流收发——只接受拆好的 Frame，产出要发送的 Frame。
 */

#ifndef WBSCORE_SESSION_H
#define WBSCORE_SESSION_H

#include "../protocol/c2_protocol.h"
#include "../protocol/json_lite.h"

#include <string>
#include <functional>
#include <chrono>

namespace wbsbd {
namespace control {

/** 三开关快照 */
struct SwitchSet {
    bool cam = false;
    bool mic = false;
    bool spk = false;
};

/** 当前镜头选择 */
struct LensSelection {
    std::string id;
    std::string name;   // 友好名，供 UI 显示
};

/** 视频下发配置 */
struct VideoConfig {
    uint32_t width  = 1920;
    uint32_t height = 1080;
    uint32_t fps    = 30;
    uint32_t bitrate_kbps = 6000;
};

/** 手机上报的统计 */
struct PhoneStats {
    double enc_ms       = 0;
    double bitrate_kbps = 0;
    double fps          = 0;
    double thermal      = 0;
    double buffer_ms    = 0;
    double up_ms        = 0;
    double down_ms      = 0;
};

/**
 * @brief 会话输出回调（Host 侧动作请求）
 *
 * 所有回调不跨线程——由 Session 自身在工作线程内驱动。
 */
class ISessionOutput {
public:
    virtual ~ISessionOutput() = default;

    /** 发送一帧（调用方负责通过 TCP/ADB 写出去） */
    virtual void Send(const c2::Frame& frame) = 0;

    /** 设备信息变更通知 */
    virtual void OnDeviceChanged(const std::string& model,
                                 const std::string& device_name) = 0;

    /** 镜头列表更新 */
    virtual void OnLenses(const json::Value& lens_array) = 0;

    /** 手机端开关变化 */
    virtual void OnRemoteSwitch(const SwitchSet& s) = 0;

    /** 手机端 STATS */
    virtual void OnStats(const PhoneStats& st) = 0;

    /** 严重错误（心跳丢失 / 协议错误） */
    virtual void OnFatal(const std::string& reason) = 0;
};

/**
 * @brief C2 协议会话
 *
 * 状态机：
 *   Offline → HelloWait → Online → Offline
 *
 * HelloWait：发送 Welcome + set_video + set_switch，收到 STATS 后转 Online
 */
class Session {
public:
    Session(ISessionOutput* output);
    ~Session();

    Session(const Session&) = delete;
    Session& operator=(const Session&) = delete;

    /** 对端发来 HELLO → 本端回 Welcome */
    void OnHello(const c2::Frame& frame);

    /** 处理对端任一帧（CTRL/STATS/PING 等） */
    void OnFrame(const c2::Frame& frame);

    /**
     * @brief 每隔 ~10ms 调用一次 Tick，驱动心跳与周期任务
     *
     * 内部会根据当前状态决定是否需要发送 PING/STATS 等。
     */
    void Tick();

    /** 强制离线 */
    void Reset();

    bool is_online() const { return online_; }

    /* ---------- Host 侧主动动作 ---------- */

    void SetLens(const std::string& id);
    void SetVideo(const VideoConfig& cfg);
    void SetSwitch(const SwitchSet& s);
    void RequestKeyframe();
    void TakeoverNotify(bool on);
    void AudioFeedback(uint32_t target_buffer_ms);

private:
    enum class State { Offline, HelloWait, Online };

    ISessionOutput* out_;
    State state_ = State::Offline;
    bool online_ = false;

    SwitchSet local_switch_;
    SwitchSet remote_switch_;
    LensSelection lens_;
    VideoConfig video_;
    std::string device_model_;
    std::string device_name_;

    // 心跳
    std::chrono::steady_clock::time_point last_ping_sent_;
    std::chrono::steady_clock::time_point last_pong_recv_;
    int  ping_missed_ = 0;
    static constexpr int kPingIntervalMs = 2000;
    static constexpr int kPingMaxMissed  = 3;

    // 序列号
    uint16_t seq_ctrl_ = 0;

    void request_stats();

    std::string build_json(const std::string& t,
                           const std::function<void(json::Builder&)>& fill);
};

} // namespace control
} // namespace wbsbd

#endif // WBSCORE_SESSION_H