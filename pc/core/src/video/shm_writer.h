/**
 * @file shm_writer.h
 * @brief CONTRACTS C3 共享内存写入端（Host 写，BLOCK-03 滤镜读）
 *
 * 每镜头一段命名共享内存，三缓冲无锁发布。跨 32/64 位。
 *
 * 段名：WBSBridge.Video.{slot}.Ring，slot ∈ {rear,front,ext1,ext2}
 * 事件名：WBSBridge.Video.{slot}.Frame
 *
 * 头页 4096 字节 + 3 × 3110400 字节 = 9335296 字节总大小
 */

#ifndef WBSCORE_SHM_WRITER_H
#define WBSCORE_SHM_WRITER_H

#include <cstdint>
#include <cstddef>
#include <string>

#ifdef _WIN32
#include <windows.h>
#endif

namespace wbsbd {
namespace video {

/* C3 共享内存头（4096 字节，小端，定长） */
#pragma pack(push, 1)
struct ShmHeader {
    uint32_t magic;          // 0 = 0x57425356
    uint32_t version;        // 4 = 1
    uint32_t connected;      // 8 = 0 离线 / 1 在线
    uint32_t active_slot;    // 12 = 0..2
    uint32_t width;          // 16
    uint32_t height;         // 20
    uint32_t stride_y;       // 24
    uint32_t stride_uv;      // 28
    uint32_t fourcc;         // 32 = 0x3231564E (NV12)
    uint64_t frame_seq;      // 36
    int64_t  pts_us;         // 44
    uint8_t  reserved[4096 - 52]; // 52..4095
};
#pragma pack(pop)

static_assert(sizeof(ShmHeader) == 4096, "ShmHeader must be 4096 bytes");

/** 每帧缓冲最大尺寸：1920×1080 NV12 = 1920*1080*1.5 */
constexpr size_t kMaxFrameSize = 3110400;
constexpr int    kSlotCount    = 3;
constexpr size_t kShmTotalSize = sizeof(ShmHeader) + kSlotCount * kMaxFrameSize;
//  = 4096 + 9331200 = 9335296

/**
 * @brief 单镜头共享内存发布通道
 *
 * 写端调用 PublishFrame 发布新帧：
 *   1. 写入非 active_slot 的缓冲
 *   2. 更新头字段（pts、seq、尺寸）
 *   3. 更新 active_slot
 *   4. SetEvent
 */
class ShmWriter {
public:
    ShmWriter();
    ~ShmWriter();

    ShmWriter(const ShmWriter&) = delete;
    ShmWriter& operator=(const ShmWriter&) = delete;

    /**
     * @brief 创建命名共享内存与事件
     * @param slot  "rear" / "front" / "ext1" / "ext2"
     * @param width / height  帧尺寸
     * @return 成功 true
     */
    bool Create(const std::string& slot, uint32_t width, uint32_t height,
                std::string& err);

    /** 销毁共享内存与事件 */
    void Destroy();

    bool IsOpen() const;

    /**
     * @brief 发布一帧 NV12 数据
     * @param y_plane / uv_plane  零拷贝：调用方保证存活到下一帧
     * @param pts_us  时间戳（微秒）
     * @return 成功 true
     *
     * 调用频率由解码线程控制，通常 15–30 fps。
     */
    bool PublishFrame(const uint8_t* y_plane, uint32_t stride_y,
                      const uint8_t* uv_plane, uint32_t stride_uv,
                      int64_t pts_us, std::string& err);

    /** 置为离线态（connected=0），滤镜侧会产出黑屏帧 */
    void SetOffline();
    void SetOnline();

    /** 分辨率变更前先 SetOffline() → 改尺寸 → SetOnline() */
    bool Resize(uint32_t width, uint32_t height, std::string& err);

    uint32_t width()  const { return width_; }
    uint32_t height() const { return height_; }

private:
    bool ensure_view(std::string& err);
    void* view_or_null() const;

#ifdef _WIN32
    HANDLE shm_handle_  = nullptr;
    HANDLE frame_event_ = nullptr;
    void*  mapped_view_ = nullptr;
#else
    void* shm_handle_  = nullptr;
    void* frame_event_ = nullptr;
    void* mapped_view_ = nullptr;
#endif

    uint32_t width_     = 0;
    uint32_t height_    = 0;
    uint32_t stride_y_  = 0;
    uint32_t stride_uv_ = 0;
    uint64_t frame_seq_ = 0;
    int      cur_slot_  = 0;

    std::string shm_name_;
    std::string evt_name_;
};

} // namespace video
} // namespace wbsbd

#endif // WBSCORE_SHM_WRITER_H