# BLOCK-03 · PC DirectShow 虚拟摄像头滤镜

> 承接对话必读：[REQUIREMENTS.md](../REQUIREMENTS.md) → [TECH_DESIGN.md](../TECH_DESIGN.md)（§3 风险1、§4.4）→ [CONTRACTS.md](../CONTRACTS.md)（C1/C3/C4/C7）→ 本包。
> 状态：待用户「开工」指令 · **代码可先写；编译与实测等新电脑** · 本块第一阶段是全项目生死门禁。

## 目标

自研 DirectShow 推源虚拟摄像头滤镜 DLL（x86+x64），免驱动签名、免测试模式，被微信/腾讯会议/钉钉/OBS/直播伴侣直接枚举选用。

## 阶段一：测试图版（M0b 生死门禁，最优先）

1. 最小滤镜：输出**彩条测试图 + 滚动毫秒时间戳**（不依赖共享内存/手机），按 C1 注册两个设备（后置/前置 CLSID 与友好名）。
2. x86 + x64 都编译注册（32 位消费进程用 x86，64 位用 x64）。
3. 在新电脑实际系统上跑**必保软件兼容矩阵**（TECH_DESIGN §3 风险1 表）：微信视频 / 腾讯会议 / 钉钉 / OBS / B站直播姬 / 抖音直播伴侣，逐个记录「枚举可见 / 可选项 / 出画面」。
4. **门禁**：任一必保软件选不到 → 立即停止后续开发，写报告回 lead 与用户重谈（兼容性风险预案），不得自行加驱动/扩范围。
5. 顺带记录：各软件进程位数、请求的媒体类型/分辨率（给正式版格式协商用）。

## 阶段二：正式版（门禁通过后）

- 按 CONTRACTS C3 读共享内存（三缓冲、active_slot、500ms 超时离线黑屏帧「WBS Bridge · 手机未连接」）。
- C4 规格：NV12 首选 + YUY2/RGB32 备选；IAMStreamConfig 能力档；消费者格式/尺寸不符时滤镜内 swscale 转换（每消费者独立）。
- 滤镜内禁止网络/adb/文件写/弹窗（C4）。
- 参考实现：OBS `win-dshow`、Windows SDK PushSource（strmbase CSource/CSourceStream）。

## 范围与工具链

- 只拥有 `pc/filter/` 与 `docs/reports/BLOCK-03*`；产物 `wbscam_x86.dll`/`wbscam_x64.dll` 发布到 `pc/out/`。
- MSVC（VS2022 Build Tools）+ CMake，独立工程（不依赖 BLOCK-04 工程）；FFmpeg swscale 可静态引入或自带最小转换（NV12→YUY2/RGB32 可手写，避免依赖）。
- 注册/反注册脚本（regsvr32 双位数）随产物交付，供 BLOCK-05 安装器调用。

## 验收

1. 阶段一矩阵报告落档（含各软件位数与格式偏好）；门禁结论明确。
2. 正式版：OBS + 微信同时打开同一设备均出画面；断开 Host 后 500ms 内转黑屏离线帧且设备仍在列表；重连自动恢复。
3. x86/x64 双 DLL 在对应位数进程均可见。
4. `docs/reports/BLOCK-03-status.md` 持续更新。

## 交接指令（复制给新对话）

> 工作区：安卓手机变电脑外设。依次读 REQUIREMENTS.md、TECH_DESIGN.md、CONTRACTS.md、blocks/BLOCK-03-dshow-filter.md，承接 BLOCK-03。只改 pc/filter/ 与 docs/reports/BLOCK-03*，产物放 pc/out/。先做阶段一测试图版；新电脑未到位时只写代码不编译。先向我复述范围与门禁规则，确认后开工。
