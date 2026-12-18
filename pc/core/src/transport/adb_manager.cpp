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
#  include <windows.h>
#endif

namespace wbsbd {
namespace transport {
namespace {

#if defined(_WIN32)

/** 把 UTF-8 转成宽字符串（adb 路径可能含中文） */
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

std::string to_utf8(const std::wstring& s) {
    if (s.empty()) return std::string();
    const int need = WideCharToMultiByte(CP_UTF8, 0, s.c_str(),
                                         static_cast<int>(s.size()),
                                         nullptr, 0, nullptr, nullptr);
    if (need <= 0) return std::string();
    std::string out(static_cast<size_t>(need), '\0');
    WideCharToMultiByte(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()),
                        &out[0], need, nullptr, nullptr);
    return out;
}

/** 命令行参数转义（Windows 规则：含空格/引号时用双引号包裹） */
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

/**
 * @brief 同步执行一个进程，可选捕获 stdout
 *
 * @param capture 为 true 时把 stdout 收进 out；stderr 合并到 stdout
 */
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
    std::wstring mutable_cmd = cmdline;   // CreateProcessW 需要可写缓冲

    const BOOL ok = CreateProcessW(nullptr, &mutable_cmd[0], nullptr, nullptr,
                                   captured ? TRUE : FALSE,
                                   CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi);
    if (captured) {
        CloseHandle(out_write);           // 父进程不需要写端
    }

    if (!ok) {
        if (captured) CloseHandle(out_read);
        err = "CreateProcess failed: " + std::to_string(GetLastError());
        return false;
    }

    if (captured) {
        // 边读边等，避免子进程因管道写满而阻塞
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
                // 进程已退出，把管道里剩下的读完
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

#else  // 非 Windows：仅用于宿主侧无法编译时的占位

bool exec_process(const std::string&, std::string&, unsigned, unsigned&,
                  std::string& err) {
    err = "adb manager is Windows-only";
    return false;
}

#endif

/** 去掉行尾 \r\n 与首尾空白 */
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
    (void)args; (void)out;
    err = "adb manager is Windows-only";
    return false;
#endif
}

/* ============================ adb server ============================ */

bool AdbManager::restart_adb_server(uint16_t server_port, std::string& err) {
    // 先杀掉旧 server，再用指定端口重启
    run_capture({"kill-server"}, *(new std::string()), *(new std::string()), 3000);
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
        // 事件只用于状态机驱动，堆积超过 256 条说明没人消费，丢最旧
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

/* ============================ track-devices ============================ */

bool AdbManager::start_tracking(std::string& err) {
    if (tracking_.load()) return true;

#if defined(_WIN32)
    SECURITY_ATTRIBUTES sa{};
    sa.nLength        = sizeof(sa);
    sa.bInheritHandle = TRUE;

    HANDLE out_read = nullptr;
    HANDLE out_write = nullptr;
    if (!CreatePipe(&out_read, &out_write, &sa, 64 * 1024)) {
        err = "CreatePipe failed: " + std::to_string(GetLastError());
        return false;
    }
    SetHandleInformation(out_read, HANDLE_FLAG_INHERIT, 0);

    STARTUPINFOW si{};
    si.cb          = sizeof(si);
    si.dwFlags     = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    si.hStdOutput  = out_write;
    si.hStdError   = out_write;
    si.hStdInput   = GetStdHandle(STD_INPUT_HANDLE);

    PROCESS_INFORMATION pi{};
    std::wstring cmd = quote_arg(to_wide(adb_path_))
                     + L" -P " + std::to_wstring(adb_server_port_)
                     + L" track-devices";

    const BOOL ok = CreateProcessW(nullptr, &cmd[0], nullptr, nullptr, TRUE,
                                   CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi);
    CloseHandle(out_write);

    if (!ok) {
        CloseHandle(out_read);
        err = "start adb track-devices failed: " + std::to_string(GetLastError());
        return false;
    }

    track_process_  = pi.hProcess;
    track_thread_h_ = pi.hThread;
    track_stdout_r_ = out_read;
    tracking_.store(true);

    track_thread_ = std::thread(&AdbManager::track_thread_main, this);
    return true;
#else
    err = "adb manager is Windows-only";
    return false;
#endif
}

void AdbManager::stop_tracking() {
    if (!tracking_.exchange(false)) {
        // 即便未标记运行，也顺手清理残留句柄
        return;
    }
    cv_.notify_all();

#if defined(_WIN32)
    if (track_process_) {
        TerminateProcess(static_cast<HANDLE>(track_process_), 0);
    }
#endif

    if (track_thread_.joinable()) {
        track_thread_.join();
    }

#if defined(_WIN32)
    if (track_process_)  { CloseHandle(static_cast<HANDLE>(track_process_));  track_process_  = nullptr; }
    if (track_thread_h_) { CloseHandle(static_cast<HANDLE>(track_thread_h_)); track_thread_h_ = nullptr; }
    if (track_stdout_r_) { CloseHandle(static_cast<HANDLE>(track_stdout_r_)); track_stdout_r_ = nullptr; }
#endif

    {
        std::lock_guard<std::mutex> lock(mutex_);
        devices_.clear();
        active_serial_.clear();
    }
}

void AdbManager::parse_track_chunk(const std::string& chunk) {
    // track-devices 每块内容是若干行 "serial\tstate"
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

    std::lock_guard<std::mutex> lock(mutex_);

    // 1) 处理新增与状态变化
    for (const auto& kv : seen) {
        const std::string& serial = kv.first;
        const std::string& state  = kv.second;

        auto it = devices_.find(serial);
        const bool is_new = (it == devices_.end());
        const std::string prev_state = is_new ? std::string() : it->second;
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

    // 2) 处理从列表里消失的设备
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

void AdbManager::track_thread_main() {
#if defined(_WIN32)
    // track-devices 输出格式：4 位十六进制长度 + 换行 + 载荷
    // 例："0014\nABCDEF1234 device\n"
    std::string pending;   // 累积字节
    char buf[4096];

    auto stalled_since = GetTickCount();

    while (tracking_.load()) {
        const HANDLE h = static_cast<HANDLE>(track_stdout_r_);
        if (!h) break;

        DWORD avail = 0;
        if (!PeekNamedPipe(h, nullptr, 0, nullptr, &avail, nullptr)) {
            push_event(AdbEvent{AdbEventType::AdbError, "", "track-devices pipe closed"});
            break;
        }

        if (avail == 0) {
            // 进程是否已经死了
            if (WaitForSingleObject(static_cast<HANDLE>(track_process_), 0) == WAIT_OBJECT_0) {
                push_event(AdbEvent{AdbEventType::AdbError, "",
                                    "track-devices exited"});
                break;
            }
            Sleep(20);
            continue;
        }

        DWORD got = 0;
        const DWORD want = (avail < sizeof(buf)) ? avail : sizeof(buf);
        if (!ReadFile(h, buf, want, &got, nullptr) || got == 0) {
            Sleep(20);
            continue;
        }
        pending.append(buf, got);
        stalled_since = GetTickCount();

        // 反复尝试切出「长度头 + 载荷」
        for (;;) {
            // 找 4 位十六进制长度（允许前面有换行）
            size_t i = 0;
            while (i < pending.size() &&
                   !std::isxdigit(static_cast<unsigned char>(pending[i]))) {
                ++i;
            }
            if (i + 4 > pending.size()) break;

            bool ok = true;
            uint32_t len = 0;
            for (int k = 0; k < 4; ++k) {
                const char c = pending[i + k];
                len <<= 4;
                if (c >= '0' && c <= '9')      len |= static_cast<uint32_t>(c - '0');
                else if (c >= 'a' && c <= 'f') len |= static_cast<uint32_t>(c - 'a' + 10);
                else if (c >= 'A' && c <= 'F') len |= static_cast<uint32_t>(c - 'A' + 10);
                else { ok = false; break; }
            }
            if (!ok) { pending.erase(0, i + 1); continue; }

            if (pending.size() < i + 4 + len) break;   // 载荷还没到齐

            std::string chunk = pending.substr(i + 4, len);
            pending.erase(0, i + 4 + len);
            parse_track_chunk(chunk);
            cv_.notify_all();
        }

        // 防御：长时间只涨不消化说明格式不对，清掉半包
        if (pending.size() > 256 * 1024 ||
            (GetTickCount() - stalled_since > 10000 && !pending.empty())) {
            pending.clear();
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
    const std::string local    = "localabstract:wbsbd";

    std::string out, e;
    // 先移除可能残留的同端口转发，否则 forward 会失败
    run_capture({"-s", serial, "forward", "--remove", tcp_spec}, out, e, 3000);

    out.clear();
    e.clear();
    if (!run_capture({"-s", serial, "forward", tcp_spec, local}, out, e, 5000)) {
        err = "forward " + tcp_spec + " -> " + local + " failed: " + e;
        return false;
    }
    if (trim(out).find(tcp_spec) == std::string::npos) {
        err = "forward returned unexpected output: " + trim(out);
        return false;
    }
    return true;
}

void AdbManager::remove_forward(const std::string& serial) {
    if (serial.empty()) return;
    const std::string tcp_spec = "tcp:" + std::to_string(forward_port_);
    std::string out, e;
    run_capture({"-s", serial, "forward", "--remove", tcp_spec}, out, e, 3000);
}

} // namespace transport
} // namespace wbsbd
