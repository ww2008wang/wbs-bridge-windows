/**
 * @file adb_manager.h
 * @brief ADB 设备监控与端口转发（CONTRACTS C1 / 技术方案 §4.8）
 *
 * 职责：
 *   1. 启动内附 adb.exe 的 track-devices 长连接，解析插拔事件；
 *   2. 设备到达 → forward tcp:27183 localabstract:wbsbd → 允许上层建 TCP；
 *   3. 设备消失 → forward --remove，转离线；
 *   4. adb server 端口冲突（5037 被占）→ 用 5038 重启并回报提示。
 *
 * 本类不持有 C2 协议状态，只产出「谁上线了 / 谁下线了」。
 */

#ifndef WBSCORE_ADB_MANAGER_H
#define WBSCORE_ADB_MANAGER_H

#include <cstdint>
#include <string>
#include <vector>
#include <map>
#include <mutex>
#include <thread>
#include <atomic>
#include <condition_variable>
#include <deque>

namespace wbsbd {
namespace transport {

/** 设备事件类型 */
enum class AdbEventType {
    None = 0,
    DeviceAdded,     // 一台可用设备上线（state=device）
    DeviceRemoved,   // 设备消失
    DeviceUnauthorized, // 插上了但未授权（首次需在手机上点允许）
    AdbError,        // adb 进程异常退出 / 无法启动
};

struct AdbEvent {
    AdbEventType type = AdbEventType::None;
    std::string  serial;
    std::string  detail;   // 错误或状态原文
};

class AdbManager {
public:
    AdbManager();
    ~AdbManager();

    AdbManager(const AdbManager&) = delete;
    AdbManager& operator=(const AdbManager&) = delete;

    /**
     * @brief 绑定 adb 路径与转发端口，不启动任何进程
     * @param adb_path  adb.exe 路径；为空则用 "adb"
     * @param forward_port 本机监听端口，C1 默认 27183
     */
    bool configure(const std::string& adb_path, uint16_t forward_port,
                   std::string& err);

    /** 探测 adb 是否可用（执行 adb version）；返回 false 时 err 带原因 */
    bool probe(std::string& err);

    /**
     * @brief 启动 track-devices 监控线程
     *
     * 若默认 5037 端口被占用（例如手机助手类软件），自动改用 5038 重启
     * adb server，并通过 AdbEvent{AdbError, detail="adb_conflict"} 上报。
     */
    bool start_tracking(std::string& err);

    /** 停止监控并结束子进程 */
    void stop_tracking();

    /** 是否有设备被识别为可用 */
    bool has_device() const;

    /** 当前唯一活动设备的 serial；无设备返回空串 */
    std::string active_serial() const;

    /**
     * @brief 取一个待处理事件（非阻塞）
     * @return type==None 表示当前没有事件
     */
    AdbEvent poll_event();

    /**
     * @brief 为指定设备建立 TCP 转发
     * @return 成功表示 127.0.0.1:forward_port 已可连
     */
    bool apply_forward(const std::string& serial, std::string& err);

    /** 撤销转发（设备消失时调用，失败可忽略） */
    void remove_forward(const std::string& serial);

    /** 一次性的 adb 命令，捕获 stdout */
    bool run_capture(const std::vector<std::string>& args,
                     std::string& out, std::string& err, int timeout_ms = 3000);

    uint16_t forward_port() const { return forward_port_; }
    const std::string& adb_path() const { return adb_path_; }

private:
    void track_thread_main();
    void parse_track_chunk(const std::string& chunk);
    void push_event(const AdbEvent& ev);
    bool restart_adb_server(uint16_t server_port, std::string& err);

    std::string adb_path_;
    uint16_t    forward_port_ = 27183;
    uint16_t    adb_server_port_ = 5037;

    std::thread             track_thread_;
    std::atomic<bool>       tracking_{false};
    mutable std::mutex      mutex_;
    std::condition_variable cv_;
    std::mutex              cv_mutex_;   // cv_.wait_for 用（退避睡眠可被 stop 打断）
    std::deque<AdbEvent>    events_;
    std::map<std::string, std::string> devices_;   // serial -> state
    std::string             active_serial_;
    bool                    conflict_reported_ = false;

    // track-devices 的 smart socket 连接（复查修复 2026-12-19：
    // 旧版为 adb 子进程句柄，现直连 adb server 协议，见 .cpp 顶部注释）。
    // 以 uintptr_t 存放 SOCKET，避免头文件引入 winsock2.h。
    static constexpr uintptr_t INVALID_TRACK_SOCKET = ~static_cast<uintptr_t>(0);
    uintptr_t track_socket_ = INVALID_TRACK_SOCKET;
};

} // namespace transport
} // namespace wbsbd

#endif // WBSCORE_ADB_MANAGER_H
