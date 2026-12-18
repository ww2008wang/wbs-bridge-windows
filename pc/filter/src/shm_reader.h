// shm_reader.h — 共享内存帧读取器（阶段二用）
//
// 按 CONTRACTS C3 规范读取命名共享内存。
// 三缓冲环形结构 + active_slot + connected 标志。
// 读端按 active_slot 整帧拷贝；超时 500ms 转离线帧。

#pragma once

#include <cstdint>
#include <string>

#ifdef _WIN32
#include <windows.h>
#else
// 非 Windows 构建用桩类型（语法检查用）
typedef void* HANDLE;
typedef unsigned long DWORD;
typedef const wchar_t* LPCWSTR;
#define INVALID_HANDLE_VALUE ((HANDLE)(intptr_t)-1)
#define WAIT_TIMEOUT  0x00000102L
#define WAIT_OBJECT_0 0x00000000L
#endif

namespace wbscam {

// CONTRACTS C3: 共享内存头布局
#pragma pack(push, 1)
struct ShmHeader {
    uint32_t magic;         // 0x57425356
    uint32_t version;       // 1
    uint32_t connected;     // 0=离线, 1=在线
    uint32_t active_slot;   // 0..2
    uint32_t width;
    uint32_t height;
    uint32_t stride_y;
    uint32_t stride_uv;
    uint32_t fourcc;        // NV12 = 0x3231564E
    uint64_t frame_seq;
    int64_t  pts_us;
    uint8_t  reserved[4096 - 52]; // pad to 4096
};
static_assert(sizeof(ShmHeader) == 4096, "ShmHeader must be exactly 4096 bytes");
#pragma pack(pop)

// 每缓冲最大尺寸: 1920x1080 NV12 = 1920*1080*1.5 = 3110400
static constexpr size_t kMaxFrameSize = 3110400;
static constexpr int    kSlotCount    = 3;
static constexpr size_t kShmTotalSize = sizeof(ShmHeader) + kSlotCount * kMaxFrameSize;

// 帧快照（从共享内存拷贝出来的）
struct FrameSnapshot {
    bool     valid;
    bool     connected;
    uint32_t width;
    uint32_t height;
    uint32_t stride_y;
    uint32_t stride_uv;
    uint32_t fourcc;
    uint64_t frame_seq;
    int64_t  pts_us;
    // 帧数据在 snapshot_buf 中，大小 = stride_y * height + stride_uv * (height/2)
};

class ShmReader {
public:
    // slot_name: 如 "rear" / "front" / "ext1" / "ext2"
    explicit ShmReader(const wchar_t* shm_name, const wchar_t* evt_name);
    ~ShmReader();

    // 不可拷贝
    ShmReader(const ShmReader&) = delete;
    ShmReader& operator=(const ShmReader&) = delete;

    // 尝试打开共享内存和事件（首次调用或断连后重连）
    bool Open();

    // 关闭映射
    void Close();

    // 读取一帧快照到 caller 提供的 buf 中
    // timeout_ms: 等待新帧的超时（CONTRACTS: 500ms）
    // 返回 true 表示拿到了有效帧（connected 或 offline）
    bool ReadFrame(uint8_t* snapshot_buf, size_t buf_cap,
                   FrameSnapshot& out, DWORD timeout_ms = 500);

    // 当前是否已连接（共享内存已打开）
    bool IsOpen() const { return mapped_view_ != nullptr; }

    // 最后读取的帧数据是否在线（connected==1）
    bool IsConnected() const { return last_connected_; }

private:
    std::wstring shm_name_;
    std::wstring evt_name_;

#ifdef _WIN32
    HANDLE shm_handle_    = nullptr;
    void*  mapped_view_   = nullptr;
    HANDLE frame_event_   = nullptr;
#else
    // 非 Windows 桩
    void* shm_handle_     = nullptr;
    void* mapped_view_    = nullptr;
    void* frame_event_    = nullptr;
#endif

    bool last_connected_  = false;
    uint64_t last_seq_    = 0;
};

} // namespace wbscam
