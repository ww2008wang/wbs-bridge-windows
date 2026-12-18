# Windows 端代码全量复查报告（lead 级）

> 日期：2026-12-19 · 复查人：lead 对话
> 范围：BLOCK-03（pc/filter/）、BLOCK-04（pc/core/ + pc/host_cli/）、BLOCK-05（pc/ui/ + pc/installer/）、BLOCK-06（tests/）
> 方式：逐文件人工审读（只写代码不编译纪律不变，未做本机编译验证）
> 结论：**三轮共发现 31 处问题（致命 7 / 高危 8 / 中低 16），全部已修复**。
> 第一轮 24 处见下表；二轮 4 处（json_lite 缺 `<cctype>`、transport.cpp
> kInvalidSocket 守卫错位、wbscam_filter.cpp MSVC C2664、shm_writer 槽容量
> 越界防护）与三轮 3 处（decoder 手写 SPS 解析器位域跳序错误→删除，尺寸
> 以 FFmpeg 上下文为唯一事实来源；adb start-server / forward 系列不带 `-P`
> 端口→5038 回退后全部错位→统一带 `-P`）已随对应提交入库。

---

## 致命（不修则 Windows 上必失败）

| # | 区块 | 文件 | 问题 | 修复 |
|---|---|---|---|---|
| F1 | 03 | `src/guid_defs.h` | DEFINE_GUID 在 `initguid.h` 之前展开 → 4 个 CLSID 只有 extern 声明无定义，**链接必失败**（LNK2001） | guid_defs.h 顶部先 `#include <initguid.h>`，selectany 保证多 TU 安全 |
| F2 | 03 | `src/dllmain.cpp` | `AMOVIESETUP_FILTER` 用 6 字段初始化，标准结构只有 5 字段 → **MSVC 编译错误** | 删掉第 6 字段（类别不经此结构传递） |
| F3 | 03 | `src/dllmain.cpp` | 手写注册表路径缺 GUID 花括号（`CLSID\860BB310-…` 应为 `CLSID\{860BB310-…}\Instance`）→ 写错键位 | 整体废弃手写注册表方案 |
| F4 | 03 | `src/dllmain.cpp` | 伪造 4 字节 FilterData（真值为序列化 FILTER_DATA blob）→ ICreateDevEnum 解析失败，**设备永远枚举不到，M0b 门禁必挂** | 改用 `IFilterMapper2::RegisterFilter`（系统组件生成合法 FilterData），反注册用 `UnregisterFilter`，含回滚与 CoInitialize 套间处理 |
| F5 | 03 | `wbscam.def` | 只导出 DllRegisterServer/Unregister，缺 `DllGetClassObject`/`DllCanUnloadNow` → **CoCreateInstance 拿不到类工厂**，滤镜无法实例化 | def 补齐 4 个导出 |
| F6 | 05 | `src/App.cpp` | `wxEVT_WBS_EVENT` 从未 Bind 到 `OnWbsEvent` → wxQueueEvent 投递的事件被静默丢弃，**UI 永不更新** | OnInit 中 `Bind(wxEVT_WBS_EVENT, …)` |
| F7 | 06 | `protocol_conformance.py` | 连接方向反了：脚本用 create_connection 当客户端，但 **Host 才是 TCP 客户端**（手机侧监听）→ 测试永远连不上 | 默认改 listen 模式（假手机端），配合 BLOCK-04 新实现的 wifi_connect 指令触发 Host 连入；P6 坏帧测试同步改为当前连接上发送 |

## 高危（功能错误/崩溃风险）

| # | 区块 | 文件 | 问题 | 修复 |
|---|---|---|---|---|
| H1 | 04 | `control/session.cpp` | 心跳丢失计数写在每 Tick（~5ms）里自增 → 超时后 **~15ms 即误判死链**（应为 3×2s=6s，C2.4） | 改为每次发 PING 时结算上一发是否被 PONG 应答，连续 3 发无应答才判死 |
| H2 | 04 | `wbscore.cpp` | `OnLenses` 事件发字面量 `"[...]"` → **非法 JSON**，UI 解析必炸 | json_lite 新增 `dump(Value)`，原样序列化 lenses 数组 |
| H3 | 04 | `wbscore.cpp` | `get_state` 的 switches 恒为 `false`（`g.session ? false : false` 笔误）| Instance 增加 `cur_switch` 跟踪，OnRemoteSwitch/set_switch 双路更新 |
| H4 | 04 | `wbscore.cpp` | `mic_renderer`/`spk_capturer` 从未 Open → FeedOpus 恒失败，**音频上行整条路不通** | Hello 建链后按 C6 端点名 Open（48kHz/单声道/10ms 与 立体声/20ms），失败发 endpoint_missing 事件；断连时 Close |
| H5 | 05 | `src/App.h/.cpp` | `tray_icon_` 声明为基类 `wxTaskBarIcon*` 却调用派生类 `OnCoreEventJson()` → **编译错误** | 前向声明 + 成员改 `WbsBridgeTray*` |
| H6 | 05 | `stub/` + `CMakeLists.txt` | UI 源码硬编码 `#include "wbscore_stub.h"` → `USE_STUB_CORE=OFF` 切真核心时**编译断裂**；且 stub 目录无条件在 include 路径，真实模式下会抢先命中 stub 头 | stub 头改名 `stub/wbscore.h`（同 guard），源码统一 `#include "wbscore.h"`；CMake 按模式二选一注入 include 目录 |
| H7 | 05 | `src/MainPanel.cpp` | `SendSwitch` 只发单键 JSON，而真实核心 `set_switch` 对缺省键按 false 处理 → **切一个开关误关另外两个**（stub 掩盖了此 bug） | 按 C2.3 全量三元组语义，发送当前完整开关状态 |
| H8 | 04 | `transport/adb_manager.cpp` | 用 spawn `adb track-devices` 子进程解析 stdout——该 CLI 输出格式非文档化且随 platform-tools 版本漂移，解析器把 serial 中十六进制字符误当长度前缀 → **插拔监听不可靠**（F5 需求核心） | 重写为直连 adb server smart socket（`0012host:track-devices` → OKAY → 4hex 长度+全量列表快照，scrcpy 同款文档化协议）；顺带修 `*(new std::string())` 泄漏、接上 5037→5038 冲突回退（C1） |

## 中低（正确性/健壮性/清洁）

| # | 区块 | 文件 | 问题 | 修复 |
|---|---|---|---|---|
| M1 | 03 | `src/wbscam_stream.cpp` | `GetFormat` 把栈上 CMediaType 浅拷贝给调用方，析构释放 pbFormat → **悬垂指针** | 改 `CreateMediaType()` 深拷贝 |
| M2 | 03 | `src/format_conv.cpp` | NV12→NV12 不同尺寸走不进任何分支 → 1080p 源配 720p 消费者**黑屏** | Convert 增加同 fourcc 异尺寸 → ScaleNv12 分支 |
| M3 | 03 | `src/guid_defs.h` | SDK 不提供 `MEDIASUBTYPE_NV12` 定义（Win11 SDK 26100 仍无）→ stream cpp 引用**未定义符号** | 按 FOURCC→GUID 标准规则自定义，注明与未来 SDK 冲突时的处理 |
| M4 | 04 | `wbscore.cpp` | `decoder.Init()` 在每帧 Video 到达时重复调用 | Init 移到建链时一次；每帧路径留 TODO(win) FFmpeg 接线注释（含 SetOnline 时机：首帧发布后才置 connected=1，旧版建链即置位会让滤镜读未初始化缓冲） |
| M5 | 04 | `wbscore.cpp` | `wifi_connect` 指令是 TODO 空转，且直接在 UI 线程碰 tcp 会有竞态 | 实现为跨线程请求槽（cmd 投递 → main_loop 消费），无竞态 |
| M6 | 04 | `wbscore.cpp` | Session `new` 后从不 `delete`（泄漏） | wbs_core_stop 中释放 |
| M7 | 04 | `control/session.cpp` | welcome 的 os 字段恒发 `"win"`，C2.3 要求 `"win10\|win11"` | RtlGetVersion 探测 build（≥22000 → win11）；OnHello 归零心跳起点 |
| M8 | 04 | `host_cli/main.cpp` | include 路径写死 `pc/core/include/wbscore.h` 与 CMake include 目录不匹配 → 编译失败；缺 `<cstdlib>` | 改 `#include "wbscore.h"` + 补头 |
| M9 | 05 | `src/MainPanel.cpp` | ① 整卡 Enable(false) 后子开关 Enable(true) 无效（wx 父禁级联）→「开关可预置」失效；② `OnFpsChoice` 里 `new wxCommandEvent` 泄漏 | ① 改递归逐控件禁用、豁免三开关；② 抽 `ApplyVideoChoice()` 公共入口 |
| M10 | 05 | `src/App.cpp` | 托盘图标 `*wxTRANSPARENT_BRUSH + Clear()` 在未初始化内存作画（花屏） | 32 位位图 + 透明黑背景清屏 |
| M11 | 06 | `longrun_monitor.py` | CLI 子进程 stdin 未接管，`start` 永远发不进去 → 监控空转 | stdin=PIPE + 主动写 `start\n`，收尾写 `quit\n` |
| M12 | 06 | `audio_latency_click.py` | 开头一段 blocking=False 的废弃 playrec + `void_devs` walrus 杂耍（死代码） | 删除，设备解析直接进正式流程 |

---

## 复查中确认无恙的部分

- **C3 共享内存布局跨块一致**：BLOCK-03 读端与 BLOCK-04 写端的 ShmHeader 字段偏移、4096B 头、3×3110400 槽距、magic/fourcc 常量完全一致（两侧都有 static_assert）
- **C2 帧头**：`<HBBBHQIB` 打包 = 20 字节、字段偏移与契约逐位吻合；PING/PONG 载荷 8B/16B 语义正确
- **C5 ABI**：wbscore.h 与 stub/wbscore.h 函数签名逐一对齐，UI 切换真库零改动（H6 修复后）
- **C1 常量**：27183 / localabstract:wbsbd / 5037→5038 / WBSBridge.Video.{slot} 各处一致
- **安装器**：regsvr32 双位数注册路径（{sys} 64 位 / {syswow64} 32 位）正确；免签名、不自启、Win11 提示齐全
- **json_lite / c2 StreamParser**：粘包半包处理、深度上限、载荷上限防御均在

## 遗留（非本次能修，等 Windows）

1. BLOCK-03 strmbase 依赖（CSource/CSourceStream 源码编译）——CMake 已有 find 逻辑，首次 MSVC 构建时验证
2. BLOCK-04 FFmpeg/Opus/WASAPI/IPolicyConfig 四处 TODO(win) 平台实现
3. `CSource` 构造函数 4 参/3 参在不同 strmbase 版本的差异——编译时若报错删第 4 参 `pHr` 即可（已在 BLOCK-03 报告注明）
4. 电平条数据源：C5 事件流暂无音频电平字段，联调时若确认需要 → 按流程提契约变更请求（BLOCK-05 报告已挂起）

## 状态报告同步

四个区块状态报告（BLOCK-03/04/05/06-status.md）已各加一行复查注记，指向本文档。
