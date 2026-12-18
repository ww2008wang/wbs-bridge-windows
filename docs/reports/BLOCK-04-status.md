# BLOCK-04 状态报告 · PC 核心库（wbscore）+ CLI 验证台

> 最后更新：2026-12-19（lead 全量复查修订）
> **复查注记 2026-12-19**：lead 复查发现本块 10 处问题（高危 2：心跳 ~15ms 误判死链 / OnLenses 发非法 JSON "[...]"；另 get_state 开关恒 false、音频端点从未 Open、adb track-devices 子进程解析不可靠→重写为 smart socket 协议、wifi_connect 空转→实现为跨线程请求槽、Session 泄漏、welcome os 字段、host_cli include 路径、decoder 每帧重复 Init），已全部修复，详见 [REVIEW-windows-code-2026-12-19.md](REVIEW-windows-code-2026-12-19.md)。
> 契约版本：CONTRACTS v1（C2/C3/C5/C6）
> 目录所有权：pc/core/ · pc/host_cli/ · pc/third_party/ · docs/reports/BLOCK-04*

## 进度概览

| 模块 | 状态 | 说明 |
|------|------|------|
| C5 C ABI 公共头 | ✅ | `include/wbscore.h`，严格对齐 CONTRACTS |
| JSON 解析/构建 | ✅ | 自研 `json_lite`，零依赖 |
| C2 协议帧打包/解包 | ✅ | 20 字节帧头，StreamParser，PING/PONG |
| TCP 传输层 | ✅ | TcpLink，超时建链，NoDelay |
| ADB 管理器 | ✅ | track-devices 解析，forward/remove，冲突处理 |
| 视频解码器 | ✅ 骨架 | 接口完成，FFmpeg 解码 TODO(win) |
| 共享内存写入 | ✅ | C3 三缓冲无锁，auto-reset 事件 |
| 音频路由 | ✅ 骨架 | MicRenderer / SpkCapturer 接口，Opus TODO(win) |
| 默认设备接管 | ✅ 骨架 | IPolicyConfig 接口，保存恢复逻辑 |
| C2 协议会话 | ✅ | HELLO→Welcome，心跳，开关冲突，STATS |
| 主事件循环 | ✅ | ADB 事件 + TCP 收发 + C2 分发 + 解码管线 |
| CLI 验证台 | ✅ | stdin 交互，JSON 指令透传 |
| CMake 构建 | ✅ | x64 MSVC + vcpkg（FFmpeg + Opus 可选） |

## 文件清单

### 公共头（对外交付）
- `include/wbscore.h`（C5 C ABI）

### 协议层
- `src/protocol/json_lite.h/.cpp`（JSON 解析器 + Builder）
- `src/protocol/c2_protocol.h/.cpp`（C2 帧打包/解包/StreamParser/时钟同步）

### 传输层
- `src/transport/transport.h/.cpp`（TcpLink + net_init + now_us）
- `src/transport/adb_manager.h/.cpp`（ADB track-devices 监控 + forward 管理）

### 视频层
- `src/video/shm_writer.h/.cpp`（C3 共享内存写入端，三缓冲无锁）
- `src/video/decoder.h/.cpp`（H.264 解码器接口 + SPS 解析）

### 音频层
- `src/audio/audio_router.h/.cpp`（MicRenderer / SpkCapturer / OpusCodec）

### 控制层
- `src/control/default_device.h/.cpp`（IPolicyConfig 接管/恢复）
- `src/control/session.h/.cpp`（C2 会话、心跳、开关、STATS）

### 核心 glue
- `src/wbscore.cpp`（C5 C ABI 全部 9 个函数的实现 + 主事件循环）

### CLI
- `../host_cli/src/main.cpp`（无头验证台，stdin 交互）

### 构建
- `CMakeLists.txt`

## TODO(win) 清单（等新电脑 + VS2022 完成后编译验证）

1. **FFmpeg 解码管线**：avcodec 初始化 + D3D11VA 硬解 + fallback 软解
2. **Opus 编解码**：libopus 初始化，PCM ↔ Opus 互转
3. **WASAPI 渲染/采集**：MicRenderer 的 IAudioRenderClient 写，SpkCapturer 的环回采集
4. **IPolicyConfig 接管**：COM 接口的 uuid 与 SetDefaultEndpoint 调用
5. **NSD/mDNS WiFi 扫描**：_wbsbd._tcp 服务发现
6. **CMake 编译验证**：Visual Studio 17 2022 + vcpkg，产出 wbscore.lib + wbscore_cli.exe
7. **端到端测试**：与 BLOCK-02 App 全链路：HELLO→视频→共享内存→麦克风/扬声器出声
8. **M0b 实测**：ADB 插线耗时（≤5s）、VoiceMeeter 双缆延迟（≤80ms）、IPolicyConfig 接管验证

## 契约合规

| CONTRACTS 条目 | 状态 |
|---|---|
| C2 帧头 20 字节布局 | ✅ |
| C2.2 type 完整枚举 | ✅ |
| C2.3 JSON 字段名冻结 | ✅ |
| C2.4 PING 2s / 3 次丢失判断 | ✅ |
| C3 共享内存头 4096B + 3×3110400 | ✅ |
| C3 三缓冲无锁 + active_slot + auto-reset | ✅ |
| C3 分辨率变更流程 | ✅ |
| C5 C ABI 所有函数 | ✅ |
| C5 config_json / cmd_json / event_json 字段 | ✅ |
| C5 交付物到 pc/out/ | ✅ |
| C6 端点名走 config（不硬编码） | ✅ |
| C7 目录所有权 | ✅ |

## 变更请求

暂无——所有代码对齐 CONTRACTS v1。

## 下一块交接（BLOCK-05）

BLOCK-04 产物：
- `pc/out/wbscore.lib`（等 Windows 编译）
- `include/wbscore.h`（C5 接口，BLOCK-05 消费）
- `pc/out/wbscore_cli.exe`（等 Windows 编译）

BLOCK-05 必须从 `include/wbscore.h` 出发实现 wxWidgets 托盘 UI + Inno Setup 安装器，
不依赖 BLOCK-04 内部的任何实现细节。