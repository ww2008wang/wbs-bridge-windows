#include "shm_writer.h"

#include <cstring>
#include <cstdio>

#ifdef _WIN32
#  ifndef WIN32_LEAN_AND_MEAN
#    define WIN32_LEAN_AND_MEAN
#  endif
#  ifndef NOMINMAX
#    define NOMINMAX
#  endif
#  include <windows.h>
#else
// 非 Windows 桩：只保证源码可读，不提供实现
#endif

namespace wbsbd {
namespace video {
namespace {

constexpr uint32_t kMagic   = 0x57425356u;
constexpr uint32_t kVersion = 1u;
constexpr uint32_t kFourccNV12 = 0x3231564Eu;

} // namespace

ShmWriter::ShmWriter() = default;

ShmWriter::~ShmWriter() {
    Destroy();
}

bool ShmWriter::Create(const std::string& slot, uint32_t width,
                       uint32_t height, std::string& err) {
    Destroy();

    if (slot.empty()) { err = "slot is empty"; return false; }
    if (width == 0 || height == 0) { err = "invalid dimensions"; return false; }
    // 复查二轮 2026-12-19：越界防护——C3 槽容量按 1920×1080 NV12 上限
    // (3110400B) 冻结，超限的帧会在 PublishFrame 写穿相邻槽。
    const size_t need = static_cast<size_t>(width) * height * 3 / 2;
    if (need > kMaxFrameSize) {
        err = "frame size " + std::to_string(need) +
              " exceeds C3 slot capacity " + std::to_string(kMaxFrameSize);
        return false;
    }

#if defined(_WIN32)
    // 段名：WBSBridge.Video.{slot}.Ring
    char name_buf[256];
    std::snprintf(name_buf, sizeof(name_buf),
                  "WBSBridge.Video.%s.Ring", slot.c_str());
    shm_name_ = name_buf;

    // 事件名：WBSBridge.Video.{slot}.Frame
    std::snprintf(name_buf, sizeof(name_buf),
                  "WBSBridge.Video.%s.Frame", slot.c_str());
    evt_name_ = name_buf;

    const size_t total = kShmTotalSize;
    HANDLE hMap = CreateFileMappingW(
        INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE,
        static_cast<DWORD>(total >> 32),
        static_cast<DWORD>(total & 0xFFFFFFFF),
        std::wstring(shm_name_.begin(), shm_name_.end()).c_str());
    if (!hMap) {
        err = "CreateFileMapping failed: " + std::to_string(GetLastError());
        return false;
    }

    void* view = MapViewOfFile(hMap, FILE_MAP_ALL_ACCESS, 0, 0, total);
    if (!view) {
        CloseHandle(hMap);
        err = "MapViewOfFile failed: " + std::to_string(GetLastError());
        return false;
    }

    // 初始化头页
    ShmHeader* hdr = static_cast<ShmHeader*>(view);
    std::memset(hdr, 0, sizeof(ShmHeader));
    hdr->magic      = kMagic;
    hdr->version    = kVersion;
    hdr->connected  = 0;
    hdr->active_slot = 0;
    hdr->width      = width;
    hdr->height     = height;
    hdr->stride_y   = width;
    hdr->stride_uv  = width;
    hdr->fourcc     = kFourccNV12;

    // 创建 auto-reset 事件
    HANDLE hEvt = CreateEventW(nullptr, FALSE, FALSE,
                               std::wstring(evt_name_.begin(), evt_name_.end()).c_str());
    if (!hEvt) {
        UnmapViewOfFile(view);
        CloseHandle(hMap);
        err = "CreateEvent failed: " + std::to_string(GetLastError());
        return false;
    }

    shm_handle_  = hMap;
    mapped_view_ = view;
    frame_event_ = hEvt;
    width_       = width;
    height_      = height;
    stride_y_    = width;
    stride_uv_   = width;
    frame_seq_   = 0;
    cur_slot_    = 0;
    err.clear();
    return true;
#else
    (void)width; (void)height;
    err = "shm writer is Windows-only";
    return false;
#endif
}

void ShmWriter::Destroy() {
#if defined(_WIN32)
    if (mapped_view_) {
        UnmapViewOfFile(mapped_view_);
        mapped_view_ = nullptr;
    }
    if (shm_handle_) {
        CloseHandle(shm_handle_);
        shm_handle_ = nullptr;
    }
    if (frame_event_) {
        CloseHandle(frame_event_);
        frame_event_ = nullptr;
    }
#endif
    width_ = height_ = 0;
}

bool ShmWriter::IsOpen() const {
#if defined(_WIN32)
    return mapped_view_ != nullptr;
#else
    return false;
#endif
}

void* ShmWriter::view_or_null() const {
#if defined(_WIN32)
    return mapped_view_;
#else
    return nullptr;
#endif
}

bool ShmWriter::PublishFrame(const uint8_t* y_plane, uint32_t stride_y,
                             const uint8_t* uv_plane, uint32_t stride_uv,
                             int64_t pts_us, std::string& err) {
    if (!IsOpen() || !y_plane || !uv_plane) {
        err = "writer not open or null planes";
        return false;
    }

#if defined(_WIN32)
    ShmHeader* hdr = static_cast<ShmHeader*>(mapped_view_);
    // 选非活跃槽
    const int slot = (cur_slot_ + 1) % kSlotCount;

    // 拷贝 Y 面
    uint8_t* dst_y = static_cast<uint8_t*>(mapped_view_)
                   + sizeof(ShmHeader)
                   + static_cast<size_t>(slot) * kMaxFrameSize;
    const uint32_t y_bytes = stride_y * height_;
    for (uint32_t row = 0; row < height_; ++row) {
        std::memcpy(dst_y + row * stride_y_, y_plane + row * stride_y, stride_y_);
    }

    // 拷贝 UV 面
    uint8_t* dst_uv = dst_y + stride_y_ * height_;
    const uint32_t uv_bytes = stride_uv * (height_ / 2);
    for (uint32_t row = 0; row < height_ / 2; ++row) {
        std::memcpy(dst_uv + row * stride_uv_,
                    uv_plane + row * stride_uv, stride_uv_);
    }

    // 更新头
    hdr->frame_seq = ++frame_seq_;
    hdr->pts_us    = pts_us;
    // MemoryBarrier 后再写 active_slot，让滤镜看到完整帧
    MemoryBarrier();
    hdr->active_slot = static_cast<uint32_t>(slot);

    cur_slot_ = slot;

    // 通知滤镜
    SetEvent(frame_event_);
    (void)y_bytes; (void)uv_bytes;
    err.clear();
    return true;
#else
    (void)stride_y; (void)stride_uv; (void)pts_us;
    err = "shm writer is Windows-only";
    return false;
#endif
}

void ShmWriter::SetOffline() {
    if (!IsOpen()) return;
#if defined(_WIN32)
    ShmHeader* hdr = static_cast<ShmHeader*>(mapped_view_);
    hdr->connected = 0;
    MemoryBarrier();
#endif
}

void ShmWriter::SetOnline() {
    if (!IsOpen()) return;
#if defined(_WIN32)
    ShmHeader* hdr = static_cast<ShmHeader*>(mapped_view_);
    hdr->connected = 1;
    MemoryBarrier();
#endif
}

bool ShmWriter::Resize(uint32_t width, uint32_t height, std::string& err) {
    if (!IsOpen()) { err = "not open"; return false; }
#if defined(_WIN32)
    ShmHeader* hdr = static_cast<ShmHeader*>(mapped_view_);
    // C3 流程：先置离线，改尺寸，再恢复在线
    hdr->connected = 0;
    MemoryBarrier();

    hdr->width     = width;
    hdr->height    = height;
    hdr->stride_y  = width;
    hdr->stride_uv = width;

    MemoryBarrier();
    hdr->connected = 1;

    width_   = width;
    height_  = height;
    stride_y_ = width;
    stride_uv_ = width;

    err.clear();
    return true;
#else
    (void)width; (void)height;
    err = "shm writer is Windows-only";
    return false;
#endif
}

} // namespace video
} // namespace wbsbd