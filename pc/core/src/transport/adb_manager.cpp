#include "adb_manager.h"

#include <cstring>
#include <cctype>
#include <algorithm>

#if defined(_WIN32)
#  ifndef WIN32_LEAN_AND_MEAN
#    define WIN32_LEAN_AND_MEAN
#  endif
#  ifndef NOMINMAX
#    define NOMINMAX
#  endif
#  include <winsock2.h>   // 必须先于 windows.h
#  include <ws2tcpip.h>
#  include <windows.h>
#  pragma comment(lib, "ws2_32.lib")
#endif

namespace wbsbd {
namespace transport {
namespace {

#if defined(_WIN32)

/** UTF-8 → 宽字符（adb 路径可能含中文） */
std::wstring to_wide(const std::string& s) {
    if (s.empty()) return std::wstring();
    const int need = MultiByteToWideChar(CP_UTF8, 0, s.c_str(),
                                         static_cast<int>(s.size()), nullptr, 0);
    if (need <= 0) return std::wstring();
    std::wstring out(static_cast<size_t>(need), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()),
                        &out[0], need);
    return out;
}

/** Windows 命令行参数转义 */
std::wstring quote_arg(const std::wstring& arg) {
    if (arg.find_first_of(L" \t\n\v\"") == std::wstring::npos) return arg;
    std::wstring out;
    out.push_back(L'"');
    for (size_t i = 0; i < arg.size(); ++i) {
        size_t backslashes = 0;
        while (i < arg.size() && arg[i] == L'\\') { ++backslashes; ++i; }
        if (i == arg.size()) {
            out.append(backslashes * 2, L'\\');
            break;
        }
        if (arg[i] == L'"') {
            out.append(backslashes * 2 + 1, L'\\');
            out.push_back(L'"');
        } else {
            out.append(backslashes, L'\\');
            out.push_back(arg[i]);
        }
    }
    out.push_back(L'"');
    return out;
}

/** 同步执行进程并捕获 stdout（stderr 合并），带超时 */
bool exec_process(const std::wstring& cmdline,
                  std::string& out,
                  DWORD timeout_ms,
                  DWORD& exit_code,
                  std::string& err) {
    SECURITY_ATTRIBUTES sa{};
    sa.nLength        = sizeof(sa);
    sa.bInheritHandle = TRUE;

    HANDLE out_read = nullptr;
    HANDLE out_write = nullptr;
    bool captured = false;

    if (CreatePipe(&out_read, &out_write, &sa, 64 * 1024)) {
        SetHandleInformation(out_read, HANDLE_FLAG_INHERIT, 0);
        captured = true;
    }

    STARTUPINFOW si{};
    si.cb          = sizeof(si);
    si.dwFlags     = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    if (captured) {
        si.hStdOutput = out_write;
        si.hStdError  = out_write;
        si.hStdInput  = GetStdHandle(STD_INPUT_HANDLE);
    }

    PROCESS_INFORMATION pi{};
    std::wstring mutable_cmd = cmdline;

    const BOOL ok = CreateProcessW(nullptr, &mutable_cmd[0], nullptr, nullptr,
                                   captured ? TRUE : FALSE,
                                   CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi);
    if (captured) CloseHandle(out_write);

    if (!ok) {
        if (captured) CloseHandle(out_read);
        err = "CreateProcess failed: " + std::to_string(GetLastError());
        return false;
    }

    if (captured) {
        const DWORD start = GetTickCount();
        char buf[4096];
        for (;;) {
            DWORD avail = 0;
            if (PeekNamedPipe(out_read, nullptr, 0, nullptr, &avail, nullptr) && avail > 0) {
                DWORD got = 0;
                const DWORD want = (avail < sizeof(buf)) ? avail : sizeof(buf);
                if (ReadFile(out_read, buf, want, &got, nullptr) && got > 0) {
                    out.append(buf, got);
                    continue;
                }
            }
            if (WaitForSingleObject(pi.hProcess, 15) == WAIT_OBJECT_0) {
                DWORD got = 0;
                while (ReadFile(out_read, buf, sizeof(buf), &got, nullptr) && got > 0) {
                    out.append(buf, got);
                    got = 0;
                }
                break;
            }
            if (GetTickCount() - start > timeout_ms) {
                TerminateProcess(pi.hProcess, 1);
                break;
            }
        }
        CloseHandle(out_read);
    } else {
        WaitForSingleObject(pi.hProcess, timeout_ms);
    }

    DWORD code = 0;
    GetExitCodeProcess(pi.hProcess, &code);
    exit_code = code;

    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
    return true;
}

/** 阻塞收满 n 字节；对端断开返回 false */
bool recv_all(SOCKET s, char* buf, int n, int timeout_ms) {
    int got = 0;
    while (got < n) {
        fd_set fds;
        FD_ZERO(&fds);
        FD_SET(s, &fds);
        timeval tv{ timeout_ms / 1000, (timeout_ms % 1000) * 1000 };
        const int sel = select(0, &fds, nullptr, nullptr, &tv);
        if (sel <= 0) return false;   // 超时也视为断（track 流应当持续）
        const int r = ::recv(s, buf + got, n - got, 0);
        if (r <= 0) return false;
        got += r;
    }
    return true;
}

#endif // _WIN32

/** 去首尾空白 */
std::string trim(const std::string& s) {
    size_t b = 0;
    size_t e = s.size();
    while (b < e && static_cast<unsigned char>(s[b]) <= ' ') ++b;
    while (e > b && static_cast<unsigned char>(s[e - 1]) <= ' ') --e;
    return s.substr(b, e - b);
}

} // namespace

/* ================================ 构造 ================================ */

AdbManager::AdbManager() = default;

AdbManager::~AdbManager() {
    stop_tracking();
}

bool AdbManager::configure(const std::string& adb_path, uint16_t forward_port,
                           std::string& err) {
    if (forward_port == 0) {
        err = "forward port must be non-zero";
        return false;
    }
    adb_path_     = adb_path.empty() ? "adb" : adb_path;
    forward_port_ = forward_port;
    err.clear();
    return true;
}

/* ================================ 探测 ================================ */

bool AdbManager::probe(std::string& err) {
#if defined(_WIN32)
    std::string out;
    DWORD code = 1;
    const std::wstring cmd = quote_arg(to_wide(adb_path_)) + L" version";
    if (!exec_process(cmd, out, 3000, code, err)) {
        return false;
    }
    if (code != 0 || out.find("Android Debug Bridge") == std::string::npos) {
        err = "adb not usable (exit=" + std::to_string(code) + "): " + trim(out);
        return false;
    }
    return true;
#else
    err = "adb manager is Windows-only";
    return false;
#endif
}

bool AdbManager::run_capture(const std::vector<std::string>& args,
                             std::string& out, std::string& err, int timeout_ms) {
#if defined(_WIN32)
    std::wstring cmd = quote_arg(to_wide(adb_path_));
    for (const auto& a : args) {
        cmd += L" ";
        cmd += quote_arg(to_wide(a));
    }
    out.clear();
    DWORD code = 1;
    if (!exec_process(cmd, out, static_cast<DWORD>(timeout_ms), code, err)) {
        return false;
    }
    if (code != 0) {
        err = "adb " + trim(out);
        return false;
    }
    return true;
#else
    (void)args; (void)out; (void)timeout_ms;
    err = "adb manager is Windows-only";
    return false;
#endif
}

/* ============================ adb server ============================ */

bool AdbManager::restart_adb_server(uint16_t server_port, std::string& err) {
    // 复查修复 2026-12-19：旧版 `*(new std::string())` 每次泄漏两个 string，
    // 现改为栈变量。
    std::string dummy_out, dummy_err;
    run_capture({"kill-server"}, dummy_out, dummy_err, 3000);

    std::string out, e;
    const std::string port_str = std::to_string(server_port);
    if (!run_capture({"-P", port_str, "start-server"}, out, e, 8000)) {
        err = "adb start-server on port " + port_str + " failed: " + e;
        return false;
    }
    adb_server_port_ = server_port;
    return true;
}

/* ============================ 事件队列 ============================ */

void AdbManager::push_event(const AdbEvent& ev) {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        events_.push_back(ev);
        while (events_.size() > 256) events_.pop_front();
    }
    cv_.notify_all();
}

AdbEvent AdbManager::poll_event() {
    std::lock_guard<std::mutex> lock(mutex_);
    if (events_.empty()) return AdbEvent{};
    AdbEvent ev = events_.front();
    events_.pop_front();
    return ev;
}

bool AdbManager::has_device() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return !active_serial_.empty();
}

std::string AdbManager::active_serial() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return active_serial_;
}

/* ====================== track-devices（smart socket） ======================
 *
 * 复查修复 2026-12-19（设计级）：
 * 旧版 spawn `adb track-devices` 子进程解析 stdout——该 CLI 隐藏命令的
 * 输出格式非文档化，不同 platform-tools 版本行为不一致（可能一次性打印后
 * 退出，也可能带/不带 4 位十六进制长度前缀），解析器把 serial 里的十六进制
 * 字符误当长度前缀的风险高。
 *
 * 新版直连 adb server 的 smart socket 协议（adb 源码 protocol.txt /
 * SERVICES.TXT 文档化行为，scrcpy 同款做法）：
 *   1. TCP 连 127.0.0.1:5037（冲突时 5038，C1）
 *   2. 发 "0012host:track-devices"（4 位十六进制长度前缀 + 服务名）
 *   3. 读 4 字节应答："OKAY" → 进入推送流；"FAIL" → 读错误信息
 *   4. 循环：读 4 位十六进制长度 N → 读 N 字节载荷（完整设备列表快照，
 *      "serial\tstate\n" 行式；设备全拔时 N=0）
 */

bool AdbManager::start_tracking(std::string& err) {
    if (tracking_.load()) return true;

#if defined(_WIN32)
    std::string net_err;
    if (!net_init(net_err)) {          // WSAStartup（transport.cpp 提供）
        err = net_err;
        return false;
    }

    // 确保 adb server 活着：先探测当前端口，被占/起不来则按 C1 落 5038
    // 复查三轮 2026-12-19：start-server 必须带 -P 当前端口——
    // 旧版不带，回退到 5038 后再次 start_tracking 会把 server 起回 5037，
    // 而跟踪线程连的是 adb_server_port_(5038)，端口错位。
    {
        std::string out, e;
        const std::string port_str = std::to_string(adb_server_port_);
        if (!run_capture({"-P", port_str, "start-server"}, out, e, 8000)) {
            // 5037 可能被手机助手类占用 → 换 5038（C1 约定，Host 自动处理并提示）
            if (adb_server_port_ == 5037) {
                if (!conflict_reported_) {
                    conflict_reported_ = true;
                    push_event(AdbEvent{AdbEventType::AdbError, "",
                                        "adb_conflict: default 5037 busy, falling back to 5038"});
                }
                if (!restart_adb_server(5038, err)) {
                    return false;
                }
            } else {
                err = "adb start-server failed on port " + port_str + ": " + e;
                return false;
            }
        }
    }

    tracking_.store(true);
    track_thread_ = std::thread(&AdbManager::track_thread_main, this);
    err.clear();
    return true;
#else
    err = "adb manager is Windows-only";
    return false;
#endif
}

void AdbManager::stop_tracking() {
    if (!tracking_.exchange(false)) return;
    cv_.notify_all();

#if defined(_WIN32)
    // 关闭跟踪 socket 使阻塞的 recv/select 立即返回
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (track_socket_ != INVALID_TRACK_SOCKET) {
            closesocket(static_cast<SOCKET>(track_socket_));
            track_socket_ = INVALID_TRACK_SOCKET;
        }
    }
#endif

    if (track_thread_.joinable()) {
        track_thread_.join();
    }

    {
        std::lock_guard<std::mutex> lock(mutex_);
        devices_.clear();
        active_serial_.clear();
    }
}

void AdbManager::parse_track_chunk(const std::string& chunk) {
    // 载荷 = 完整设备列表快照："serial\tstate\n" 行式（可为空 = 全拔）
    std::vector<std::pair<std::string, std::string>> seen;

    size_t pos = 0;
    while (pos < chunk.size()) {
        size_t nl = chunk.find('\n', pos);
        const std::string line = (nl == std::string::npos)
            ? chunk.substr(pos)
            : chunk.substr(pos, nl - pos);
        pos = (nl == std::string::npos) ? chunk.size() : nl + 1;

        const std::string t = trim(line);
        if (t.empty()) continue;

        const size_t tab = t.find('\t');
        if (tab == std::string::npos) continue;

        const std::string serial = trim(t.substr(0, tab));
        const std::string state  = trim(t.substr(tab + 1));
        if (serial.empty()) continue;
        seen.emplace_back(serial, state);
    }

    {
        std::lock_guard<std::mutex> lock(mutex_);

        // 1) 新增与状态变化
        for (const auto& kv : seen) {
            const std::string& serial = kv.first;
            const std::string& state  = kv.second;

            auto it = devices_.find(serial);
            const std::string prev_state = (it == devices_.end()) ? std::string() : it->second;
            devices_[serial] = state;

            if (state == "device") {
                if (prev_state != "device") {
                    active_serial_ = serial;
                    events_.push_back(AdbEvent{AdbEventType::DeviceAdded, serial, state});
                }
            } else if (state == "unauthorized") {
                if (prev_state != "unauthorized") {
                    events_.push_back(AdbEvent{AdbEventType::DeviceUnauthorized,
                                               serial, state});
                }
            } else if (state == "offline") {
                if (prev_state == "device" && active_serial_ == serial) {
                    active_serial_.clear();
                    events_.push_back(AdbEvent{AdbEventType::DeviceRemoved, serial, state});
                }
            }
        }

        // 2) 从列表消失的设备
        std::vector<std::string> vanished;
        for (const auto& kv : devices_) {
            bool still_there = false;
            for (const auto& s : seen) {
                if (s.first == kv.first) { still_there = true; break; }
            }
            if (!still_there) vanished.push_back(kv.first);
        }
        for (const auto& serial : vanished) {
            const bool was_active = (active_serial_ == serial);
            devices_.erase(serial);
            if (was_active) {
                active_serial_.clear();
                events_.push_back(AdbEvent{AdbEventType::DeviceRemoved, serial, "gone"});
            }
        }
    }
    cv_.notify_all();
}

void AdbManager::track_thread_main() {
#if defined(_WIN32)
    while (tracking_.load()) {
        // ---- 连接 adb server ----
        SOCKET s = ::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        if (s == INVALID_SOCKET) {
            push_event(AdbEvent{AdbEventType::AdbError, "", "socket() failed"});
            break;
        }
        {
            std::lock_guard<std::mutex> lock(mutex_);
            track_socket_ = static_cast<uintptr_t>(s);
        }

        sockaddr_in addr{};
        addr.sin_family = AF_INET;
        addr.sin_port   = htons(adb_server_port_);
        addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);

        if (::connect(s, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) != 0) {
            closesocket(s);
            {
                std::lock_guard<std::mutex> lock(mutex_);
                track_socket_ = INVALID_TRACK_SOCKET;
            }
            if (tracking_.load()) {
                // server 掉线：退避后重连（0.5/1/2/5s 封顶，C2.4 同款节奏）
                for (int wait_ms : {500, 1000, 2000, 5000}) {
                    if (!tracking_.load()) break;
                    std::unique_lock<std::mutex> lk(cv_mutex_);
                    cv_.wait_for(lk, std::chrono::milliseconds(wait_ms));
                }
            }
            continue;
        }

        // ---- 发送服务请求："0012host:track-devices" ----
        // "host:track-devices" = 18 字符 = 0x12
        const char* req = "0012host:track-devices";
        if (::send(s, req, 22, 0) != 22) {
            closesocket(s);
            continue;
        }

        // ---- 读 4 字节应答 ----
        char status[4];
        if (!recv_all(s, status, 4, 5000) || std::memcmp(status, "OKAY", 4) != 0) {
            if (std::memcmp(status, "FAIL", 4) == 0) {
                char lenbuf[4] = {0};
                std::string detail = "track-devices rejected";
                if (recv_all(s, lenbuf, 4, 2000)) {
                    int n = 0;
                    for (char c : lenbuf) {
                        n <<= 4;
                        if (c >= '0' && c <= '9') n |= c - '0';
                        else if (c >= 'a' && c <= 'f') n |= c - 'a' + 10;
                    }
                    if (n > 0 && n < 512) {
                        std::string msg(static_cast<size_t>(n), '\0');
                        if (recv_all(s, &msg[0], n, 2000)) detail += ": " + msg;
                    }
                }
                push_event(AdbEvent{AdbEventType::AdbError, "", detail});
            }
            closesocket(s);
            continue;
        }

        // ---- 推送流：4 位十六进制长度 + 载荷（完整设备列表快照） ----
        while (tracking_.load()) {
            char lenbuf[4];
            if (!recv_all(s, lenbuf, 4, 30000)) break;  // 30s 无更新属正常，继续等

            uint32_t len = 0;
            bool ok = true;
            for (char c : lenbuf) {
                len <<= 4;
                if (c >= '0' && c <= '9')      len |= static_cast<uint32_t>(c - '0');
                else if (c >= 'a' && c <= 'f') len |= static_cast<uint32_t>(c - 'a' + 10);
                else if (c >= 'A' && c <= 'F') len |= static_cast<uint32_t>(c - 'A' + 10);
                else { ok = false; break; }
            }
            if (!ok || len > 65536) {
                push_event(AdbEvent{AdbEventType::AdbError, "",
                                    "bad track-devices chunk header"});
                break;
            }

            std::string chunk(len, '\0');
            if (len > 0 && !recv_all(s, &chunk[0], static_cast<int>(len), 5000)) break;

            parse_track_chunk(chunk);
        }

        closesocket(s);
        {
            std::lock_guard<std::mutex> lock(mutex_);
            track_socket_ = INVALID_TRACK_SOCKET;
        }
    }

    // 跟踪线程退出 = 全部设备视为消失
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (!devices_.empty()) {
            for (const auto& kv : devices_) {
                if (active_serial_ == kv.first) {
                    events_.push_back(AdbEvent{AdbEventType::DeviceRemoved,
                                               kv.first, "tracker stopped"});
                }
            }
            devices_.clear();
            active_serial_.clear();
        }
    }
#else
    while (tracking_.load()) {
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
#endif
}

/* ============================ forward ============================ */

bool AdbManager::apply_forward(const std::string& serial, std::string& err) {
    if (serial.empty()) {
        err = "no device serial";
        return false;
    }

    const std::string tcp_spec = "tcp:" + std::to_string(forward_port_);
    const std::string local    = "localabstract:wbsbd";   // C1 socket 名
    // 复查三轮 2026-12-19：所有 adb 调用统一带 -P 当前 server 端口，
    // 否则 5038 回退后 forward 会打到默认 5037（可能是别家 server）
    const std::string port_arg = std::to_string(adb_server_port_);

    // 先移除可能残留的同端口转发（幂等）
    std::string out, e;
    run_capture({"-P", port_arg, "-s", serial, "forward", "--remove", tcp_spec},
                out, e, 3000);

    out.clear();
    e.clear();
    if (!run_capture({"-P", port_arg, "-s", serial, "forward", tcp_spec, local},
                     out, e, 5000)) {
        err = "forward " + tcp_spec + " -> " + local + " failed: " + e;
        return false;
    }
    return true;
}

void AdbManager::remove_forward(const std::string& serial) {
    if (serial.empty()) return;
    const std::string tcp_spec = "tcp:" + std::to_string(forward_port_);
    const std::string port_arg = std::to_string(adb_server_port_);
    std::string out, e;
    run_capture({"-P", port_arg, "-s", serial, "forward", "--remove", tcp_spec},
                out, e, 3000);
}

} // namespace transport
} // namespace wbsbd
