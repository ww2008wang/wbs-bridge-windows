#include "default_device.h"

namespace wbsbd {
namespace control {

struct DefaultDeviceManager::Impl {
    bool    takeover_active = false;
    std::string last_prev_device;
    // TODO(win): IPolicyConfig COM interface pointer, IMMDeviceEnumerator
};

DefaultDeviceManager::DefaultDeviceManager()
    : impl_(std::make_unique<Impl>()) {}

DefaultDeviceManager::~DefaultDeviceManager() {
    // 析构时不自动恢复——由上层在 stop 时显式调用 Restore
}

bool DefaultDeviceManager::Takeover(const std::string& spk_endpoint,
                                    std::string& prev_device,
                                    std::string& err) {
    (void)spk_endpoint;
    (void)prev_device;
    // TODO(win):
    //   1. CoInitializeEx / 确保 STA
    //   2. IMMDeviceEnumerator::GetDefaultAudioEndpoint(eRender, eConsole, &dev)
    //   3. 读取当前默认设备名存进 prev_device
    //   4. 枚举渲染设备找到 spk_endpoint
    //   5. IPolicyConfig::SetDefaultEndpoint(spk_dev_id, eConsole)
    //   6. IPolicyConfig::SetDefaultEndpoint(spk_dev_id, eCommunications)
    //   参考: IPolicyConfig 通过 mmdeviceapi.h 中的 __declspec(uuid(...)) 获取
    impl_->last_prev_device = "Realtek Speakers"; // 占位
    prev_device = impl_->last_prev_device;
    impl_->takeover_active = true;
    err.clear();
    return true;
}

bool DefaultDeviceManager::Restore(const std::string& prev_device,
                                   std::string& err) {
    (void)prev_device;
    // TODO(win):
    //   将 eConsole + eCommunications 设回 prev_device
    impl_->takeover_active = false;
    err.clear();
    return true;
}

bool DefaultDeviceManager::HasPendingRestore() const {
    return impl_->takeover_active;
}

} // namespace control
} // namespace wbsbd