# WBS Bridge · 接口契约（CONTRACTS v1，已冻结）

> 所有功能区块（见 [BLOCKS.md](BLOCKS.md)）跨边界交互**只认本契约**。
> 修改契约必须回到 lead 对话（项目主对话）协商升版，任何区块不得私自改接口。
> 上位文档：[TECH_DESIGN.md](TECH_DESIGN.md) · [REQUIREMENTS.md](REQUIREMENTS.md)

---

## C1. 标识与命名（冻结）

| 项 | 值 |
|---|---|
| 项目代码标识 | `wbsbd` |
| 虚拟摄像头友好名 | 「WBS 摄像头·后置」「WBS 摄像头·前置」（P1 扩展镜头：「WBS 摄像头·超广角」等） |
| 滤镜 CLSID（后置） | `{75C4EB3E-7347-4AF5-A09D-CD73BE0721CD}` |
| 滤镜 CLSID（前置） | `{1A5A61DB-8BB8-4FF9-A85D-2920ED2C4F9A}` |
| 滤镜 CLSID（P1 扩展1/2 预留） | `{51E29136-A434-4DEE-903F-7A4BECA5668B}` / `{2B553569-99DD-4F6C-AE8C-11D626716D6B}` |
| 滤镜 DLL 文件名 | `wbscam_x86.dll` / `wbscam_x64.dll`（同一 DLL 内含全部设备滤镜） |
| 手机 abstract socket 名 | `wbsbd`（LocalServerSocket） |
| TCP 端口 | **27183**（USB forward 与 WiFi 监听同值；被占用时 PC 侧在 27183–27199 顺延并记录） |
| NSD/mDNS 服务类型 | `_wbsbd._tcp` |
| adb server | 默认 5037；冲突时 5038（Host 自动处理并提示） |
| 共享内存/事件名 | 见 C3 |
| 手机包名 | `com.wbsbd.bridge` |
| PC 产物名 | Host 主程序 `WbsBridge.exe`；核心库 `wbscore.lib` + `wbscore.h`；CLI 测试台 `wbscore_cli.exe` |

## C2. 线路协议（USB 与 WiFi 共用，TCP 承载）

### C2.1 帧头（20 字节，小端）

| 偏移 | 字段 | 类型 | 说明 |
|---|---|---|---|
| 0 | magic | u16 | `0x4257`（"WB"） |
| 2 | ver | u8 | `1` |
| 3 | type | u8 | 见 C2.2 |
| 4 | flags | u8 | bit0=关键帧(VIDEO)；其余保留 0 |
| 5 | seq | u16 | 每 type 独立递增，回绕 |
| 7 | pts_us | i64 | 微秒时间戳（发送端本地钟；CTRL 用 0） |
| 15 | payload_len | u32 | 载荷字节数 |
| 19 | reserved | u8 | 0 |

### C2.2 type

| type | 名称 | 载荷 |
|---|---|---|
| 0x01 | HELLO | JSON（C2.3 hello） |
| 0x02 | CTRL | JSON（C2.3） |
| 0x03 | VIDEO | H.264 Annex-B（含 SPS/PPS 于关键帧） |
| 0x04 | AUDIO_MIC | Opus 包（48kHz 单声道，10ms 帧，24kbps VOIP） |
| 0x05 | AUDIO_SPK | Opus 包（48kHz 立体声，20ms 帧，64kbps AUDIO） |
| 0x06 | PING | 8 字节发送端时钟 |
| 0x07 | PONG | 回显 PING 载荷 + 8 字节接收端时钟 |
| 0x08 | STATS | JSON（C2.3 stats） |

### C2.3 CTRL/HELLO/STATS JSON（UTF-8，字段名冻结）

手机→Host：
- `{"t":"hello","ver":1,"model":"ALH-BD00","android":30,"lenses":[{"id":"0","name":"后置主摄","facing":"back","physical":false,"caps":[{"w":1920,"h":1080,"fps":30},{"w":1280,"h":720,"fps":30}]}],"switches":{"cam":true,"mic":true,"spk":true}}`
- `{"t":"stats","enc_ms":12.3,"bitrate_kbps":4200,"fps":29.8,"thermal":34.0,"buffer_ms":41,"up_ms":96,"down_ms":42}`（500ms 周期；`up_ms/down_ms` 为手机估算的视频/音频链路延迟，可空）
- `{"t":"switch","cam":true,"mic":false,"spk":true}`（本端开关变化即发）

Host→手机：
- `{"t":"welcome","ver":1,"host":"WbsBridge/0.1","os":"win10|win11"}`
- `{"t":"set_lens","id":"0"}`
- `{"t":"set_video","w":1920,"h":1080,"fps":30,"bitrate_kbps":6000}`
- `{"t":"set_switch","cam":true,"mic":true,"spk":true}`
- `{"t":"request_keyframe"}`
- `{"t":"audio_feedback","target_buffer_ms":40}`（扬声器闭环目标水位）
- `{"t":"takeover","on":true}`（通知手机：PC 已接管/恢复默认播放）

规则：未知 `t` 忽略不报错；HELLO 后 Host 必发 welcome + set_video + set_switch；开关冲突**最后操作生效**（两端都发 `switch`/`set_switch` 同步）。

### C2.4 心跳与断线

PING 每 2s；连续 3 次无 PONG（6s）判断链。USB 侧以 adb track-devices 为准（更快）。重连指数退避 0.5/1/2/5s 封顶。

## C3. 视频共享内存（Host 写，滤镜读；跨 32/64 位）

- 段名：`WBSBridge.Video.{slot}.Ring`，`slot ∈ {rear, front, ext1, ext2}`（与 C1 CLSID 一一对应）
- 事件名：`WBSBridge.Video.{slot}.Frame`（auto-reset；写端发布后 SetEvent；读端 WaitForSingleObject 超时 **500ms** → 离线帧）
- 总大小：**4096 + 3 × 3110400 = 9335296 字节**（头页 + 三缓冲，每缓冲按 1920×1080 NV12 上限）
- 布局（小端，定长字段）：

| 偏移 | 字段 | 类型 |
|---|---|---|
| 0 | magic | u32 = `0x57425356` |
| 4 | version | u32 = 1 |
| 8 | connected | u32（0=离线黑屏，1=在线） |
| 12 | active_slot | u32（0..2，写端发布新帧时最后更新此字段再 SetEvent） |
| 16 | width | u32 |
| 20 | height | u32 |
| 24 | stride_y | u32 |
| 28 | stride_uv | u32 |
| 32 | fourcc | u32 = `0x3231564E`（NV12） |
| 36 | frame_seq | u64 |
| 44 | pts_us | i64 |
| 52 | reserved | 至 4096 |
| 4096 + i×3110400 | 帧缓冲 i（NV12：Y 面 stride_y×height，UV 面 stride_uv×height/2） | bytes |

- 单写多读、无锁：写端写非活跃缓冲 → 更新头字段 → 更新 active_slot → SetEvent；读端按 active_slot 整帧拷贝后推样本。读端慢/崩溃不影响写端。
- 分辨率变更：写端先置 connected=0 → 改尺寸字段 → 恢复 connected=1；读端每帧重读尺寸。
- 离线行为：connected=0 或等待超时 → 滤镜输出黑屏帧（GDI 绘制「WBS Bridge · 手机未连接」），按本地时钟 30fps 走。

## C4. DirectShow 滤镜对外规格

- 注册：`CLSID_VideoInputDeviceCategory`，C1 的 CLSID/友好名，Merit=MERIT_NORMAL；安装器对 x86/x64 各 regsvr32 一次。
- 媒体类型：首选 **NV12**，备选 YUY2、RGB32；`IAMStreamConfig` 能力档：1920×1080@30/15、1280×720@30、640×480@30。
- 消费者请求格式/尺寸与源不符 → 滤镜内 swscale 转换（每消费者独立）。
- 滤镜内**禁止**：网络、adb、文件写、弹窗。只做读共享内存+转换+推样本。
- 时间戳：在线用 C3 pts_us 映射参考时钟；离线用本地时钟。

## C5. PC 核心库 C ABI（BLOCK-04 实现，BLOCK-05 消费）

`wbscore.h`（UTF-8 JSON 字符串交互；回调来自核心线程，UI 需自行 marshal）：

```
typedef void (*wbs_event_cb)(void* user, const char* event_json);
void* wbs_core_create(const char* config_json);   // 见下
int   wbs_core_start(void* h);                    // 0=OK
int   wbs_core_stop(void* h);
void  wbs_core_destroy(void* h);
int   wbs_core_set_callback(void* h, wbs_event_cb cb, void* user);
int   wbs_core_cmd(void* h, const char* cmd_json);
int   wbs_core_get_state(void* h, char* buf, int cap); // 快照 JSON
```

- `config_json`：`{"adb_path":"...","port":27183,"mic_endpoint":"VoiceMeeter Input","spk_endpoint":"VoiceMeeter Aux Input","video_shm_prefix":"WBSBridge.Video"}`（端点名可配，M0b 定型后填默认）
- `cmd_json`：C2.3 Host→手机全部指令透传 + `{"t":"wifi_scan"}` / `{"t":"wifi_connect","ip":"...","port":27183}` / `{"t":"set_audio_devices","mic":"...","spk":"..."}` / `{"t":"restore_default"}`
- `event_json`（核心→UI）：
  - `{"t":"state","link":"usb|wifi|offline","device":"ALH-BD00","video_ms":96,"audio_ms":42}`
  - `{"t":"lenses","list":[…同 hello.lenses]}`
  - `{"t":"stats",…同 C2.3 stats}`
  - `{"t":"switch","cam":…,"mic":…,"spk":…}`
  - `{"t":"takeover","on":true,"prev":"Realtek Speakers"}`
  - `{"t":"error","code":"adb_conflict|endpoint_missing|takeover_failed|…","msg":"…","hint":"…"}`
- 核心库职责边界：transport/解码/共享内存写入/音频路由/默认设备接管/协议会话。**不含任何 UI**。
- 交付物发布到 `pc/out/`：`wbscore.lib`、`include/wbscore.h`、`wbscore_cli.exe`（无 UI 验证台）、`wbscam_*.dll` 由 BLOCK-03 发布到同目录。

## C6. 音频端点映射（暂定 VoiceMeeter Banana，M0b 实测后由 lead 升版）

| 通路 | Host 动作 | 第三方软件选择 |
|---|---|---|
| 麦克风 | WASAPI 渲染到「VoiceMeeter Input」(VAIO) | 麦克风选「VoiceMeeter Output」 |
| 扬声器 | 默认播放(eConsole+eCommunications)=「VoiceMeeter Aux Input」(AUX)；WASAPI 环回采集它 | —（系统默认即手机） |

- 全链路 48kHz；端点名走 C5 config，不硬编码。
- 接管保存原值；断开/关开关/退出恢复；Host 崩溃残留由下次启动检测恢复。
- 漂移闭环：手机按 `audio_feedback.target_buffer_ms` 用 `AudioTrack.setPlaybackParams` ±0.3% 微调。

## C7. 目录所有权（并行防冲突，强制）

| 目录 | 唯一所有者 |
|---|---|
| `probes/`、`docs/reports/BLOCK-01*` | BLOCK-01 |
| `android/` | BLOCK-02 |
| `pc/filter/`、`docs/reports/BLOCK-03*` | BLOCK-03 |
| `pc/core/`、`pc/host_cli/`、`pc/third_party/`、`docs/reports/BLOCK-04*` | BLOCK-04 |
| `pc/ui/`、`pc/installer/`、`docs/reports/BLOCK-05*` | BLOCK-05 |
| `tests/`、`docs/reports/BLOCK-06*`、`docs/test-records/` | BLOCK-06 |
| `pc/out/` | 各块只放自己的产物，只读别人的 |
| 根文档（REQUIREMENTS/TECH_DESIGN/CONTRACTS/BLOCKS） | **仅 lead 对话可改** |

规则：① 不改所有权外的文件；② 需要契约变更 → 写进自己的状态报告并停下等 lead；③ 每块维护 `docs/reports/BLOCK-0X-status.md`（进度/产物/问题/契约变更请求）；④ 跨块 bug 报告给 lead 转派，不越界修。

## C8. 版本

- CONTRACTS v1（2026-12-12 冻结）。升版流程：区块提请求 → lead 与用户确认 → lead 改本文件并升版本号 → 各块按新版对齐。
- 已知待升版点：C6 声卡端点名（M0b 后）；C1 扩展镜头友好名（P1 枚举结果后）。
