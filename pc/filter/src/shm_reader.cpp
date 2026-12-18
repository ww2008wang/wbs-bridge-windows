// shm_reader.cpp — 共享内存帧读取器实现
//
// 按 CONTRACTS C3 读取命名共享内存三缓冲环形结构。
// 单写多读无锁：写端更新 active_slot 后 SetEvent，
// 读端 WaitForSingleObject → 按 active_slot 拷贝帧。

#include "shm_reader.h"
#include <cstring>

namespace wbscam {

ShmReader::ShmReader(const wchar_t* shm_name, const wchar_t* evt_name)
    : shm_name_(shm_name), evt_name_(evt_name) {}

ShmReader::~ShmReader() {
    Close();
}

bool ShmReader::Open() {
#ifdef _WIN32
    // 打开共享内存（只读）
    shm_handle_ = OpenFileMappingW(
        FILE_MAP_READ, FALSE, shm_name_.c_str());
    if (!shm_handle_) {
        return false;
    }

    mapped_view_ = MapViewOfFile(
        shm_handle_, FILE_MAP_READ, 0, 0, 0);
    if (!mapped_view_) {
        CloseHandle(shm_handle_);
        shm_handle_ = nullptr;
        return false;
    }

    // 验证 magic
    const auto* hdr = static_cast<const ShmHeader*>(mapped_view_);
    if (hdr->magic != 0x57425356 || hdr->version != 1) {
        UnmapViewOfFile(mapped_view_);
        CloseHandle(shm_handle_);
        mapped_view_ = nullptr;
        shm_handle_ = nullptr;
        return false;
    }

    // 打开帧事件（auto-reset）
    frame_event_ = OpenEventW(
        SYNCHRONIZE, FALSE, evt_name_.c_str());
    // 事件可能还没被创建（Host 还没写帧），不算致命错误
    // 但如果共享内存已存在，事件通常也存在

    return true;
#else
    // 非 Windows 桩实现
    return false;
#endif
}

void ShmReader::Close() {
#ifdef _WIN32
    if (frame_event_) {
        CloseHandle(frame_event_);
        frame_event_ = nullptr;
    }
    if (mapped_view_) {
        UnmapViewOfFile(mapped_view_);
        mapped_view_ = nullptr;
    }
    if (shm_handle_) {
        CloseHandle(shm_handle_);
        shm_handle_ = nullptr;
    }
#else
    mapped_view_ = nullptr;
    shm_handle_ = nullptr;
    frame_event_ = nullptr;
#endif
    last_connected_ = false;
    last_seq_ = 0;
}

bool ShmReader::ReadFrame(uint8_t* snapshot_buf, size_t buf_cap,
                          FrameSnapshot& out, DWORD timeout_ms) {
    std::memset(&out, 0, sizeof(out));
    out.valid = false;
    out.connected = false;

    if (!mapped_view_) {
        // 尝试重新打开
        if (!Open()) {
            return false; // 共享内存不可用
        }
    }

#ifdef _WIN32
    // 等待新帧通知
    DWORD wait_result = WAIT_TIMEOUT;
    if (frame_event_) {
        wait_result = WaitForSingleObject(frame_event_, timeout_ms);
    }

    // 无论等待结果如何，都读取当前状态（可能已经是离线帧）
    const auto* hdr = static_cast<const ShmHeader*>(mapped_view_);

    out.connected = (hdr->connected != 0);
    last_connected_ = out.connected;

    if (!out.connected) {
        // 手机未连接，调用方应输出离线帧
        out.valid = true;
        out.width = hdr->width;
        out.height = hdr->height;
        return true;
    }

    // 读取活跃槽的帧数据
    uint32_t slot = hdr->active_slot;
    if (slot >= kSlotCount) slot = 0; // 安全钳位

    out.width = hdr->width;
    out.height = hdr->height;
    out.stride_y = hdr->stride_y;
    out.stride_uv = hdr->stride_uv;
    out.fourcc = hdr->fourcc;
    out.frame_seq = hdr->frame_seq;
    out.pts_us = hdr->pts_us;

    // 计算帧大小
    size_t frame_size = (size_t)out.stride_y * out.height
                      + (size_t)out.stride_uv * (out.height / 2);
    if (frame_size > buf_cap) {
        frame_size = buf_cap; // 截断而非失败
    }

    // 拷贝帧数据
    const uint8_t* src = static_cast<const uint8_t*>(mapped_view_)
                       + sizeof(ShmHeader)
                       + (size_t)slot * kMaxFrameSize;
    std::memcpy(snapshot_buf, src, frame_size);

    last_seq_ = out.frame_seq;
    out.valid = true;
    return true;
#else
    // 非 Windows: 无数据可读
    (void)snapshot_buf;
    (void)buf_cap;
    (void)timeout_ms;
    return false;
#endif
}

} // namespace wbscam
