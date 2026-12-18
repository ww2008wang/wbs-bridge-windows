/**
 * @file default_device.h
 * @brief IPolicyConfig 默认音频设备接管/恢复（CONTRACTS C6）
 *
 * 连接时：将 eConsole + eCommunications 默认设备设为 spk_endpoint，
 *         保存原值以便断开后恢复。
 * 失败时通过 C5 error 事件带手动指引，不回滚。
 */

#ifndef WBSCORE_DEFAULT_DEVICE_H
#define WBSCORE_DEFAULT_DEVICE_H

#include <string>

namespace wbsbd {
namespace control {

class DefaultDeviceManager {
public:
    DefaultDeviceManager();
    ~DefaultDeviceManager();

    DefaultDeviceManager(const DefaultDeviceManager&) = delete;
    DefaultDeviceManager& operator=(const DefaultDeviceManager&) = delete;

    /**
     * @brief 接管默认播放设备
     * @param spk_endpoint  目标端点友好名（如"VoiceMeeter Aux Input"）
     *                       为空则查找第一个非实体的渲染设备
     * @param prev_device   输出：被替换的原默认设备名
     * @param err           失败原因
     * @return 成功 true
     */
    bool Takeover(const std::string& spk_endpoint,
                  std::string& prev_device, std::string& err);

    /**
     * @brief 恢复默认播放设备
     * @param prev_device   Takeover 时保存的原设备名；为空则尝试恢复最后一次接管前的值
     * @param err
     * @return 成功 true
     */
    bool Restore(const std::string& prev_device, std::string& err);

    /** 是否有未恢复的接管（Host 崩溃残留） */
    bool HasPendingRestore() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace control
} // namespace wbsbd

#endif // WBSCORE_DEFAULT_DEVICE_H