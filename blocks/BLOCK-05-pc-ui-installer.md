# BLOCK-05 · PC 界面（wxWidgets）+ 安装器（Inno Setup）

> 承接对话必读：[REQUIREMENTS.md](../REQUIREMENTS.md) → [TECH_DESIGN.md](../TECH_DESIGN.md)（§5.1、§8）→ [CONTRACTS.md](../CONTRACTS.md)（C1/C5/C6/C7）→ 本包。
> 状态：待用户「开工」指令 · **可先用 stub 核心写 UI；真实联调/编译等新电脑与 BLOCK-03/04 产物**。

## 目标

1. `WbsBridge.exe`：wxWidgets 3.2 原生简洁面板 + 托盘（用户已确认风格），链接 BLOCK-04 的 wbscore（C5 C ABI）。
2. Inno Setup 安装器：双击装全套，免测试模式、免驱动签名。

## 范围（只拥有 `pc/ui/`、`pc/installer/`、`docs/reports/BLOCK-05*`）

### UI（严格按 TECH_DESIGN §5.1 线框图）

- 托盘四色图标：灰=未连接 / 绿=USB / 蓝=WiFi / 黄=降级；右键菜单：状态行、三开关、打开面板、退出。
- 单面板约 560×680：状态栏（连接方式/设备名/视频音频延迟）；三卡片（摄像头：镜头/分辨率/帧率下拉+可折叠实时预览≤15fps；麦克风：电平+AEC 状态+虚拟设备映射文案；扬声器：接管状态+电平+漂移+「立即恢复系统默认设备」按钮）；WiFi 备用区（扫描/手动 IP/连接）；设置行（最小化到托盘、日志打开）。**手动启动，无开机自启项**。
- 交互：关面板≠退出；未连接三卡置灰但开关可预置；接管/恢复 toast；异常红字+处置建议（adb 冲突/声卡缺失/接管失败，来自 C5 error 事件）。
- 核心回调在核心线程 → UI 必须 marshal（wxQueueEvent/CallAfter）。
- 开发期用 **stub wbscore**（自写假实现，放 `pc/ui/stub/`，按 C5 签名）先行开发，真实库到位后切换。

### 安装器（Inno Setup 6）

- 打包：WbsBridge.exe + wbscam_x86/x64.dll + adb 全套 + VoiceMeeter Banana 官方安装包（M0b 定型后按 lead 通知的版本）+ FFmpeg 等依赖 DLL。
- 动作：释放文件 → regsvr32 双位数注册滤镜 → 引导安装声卡驱动（官方安装器，已签名）→ 创建快捷方式；**不写开机自启**。
- 卸载：反注册滤镜、清理共享内存残留提示、声卡驱动留给用户自行卸载（提示文案）。
- Win11 提示：Smart App Control / 相机隐私开关检查文案（TECH_DESIGN §8）。

## 验收

1. 面板全控件经 C5 cmd/event 与真实核心联动（BLOCK-04 产物到位后联调）。
2. 安装器在干净 Win10/Win11 虚拟机或实机双击装成：设备列表出现「WBS 摄像头·后置/前置」+ 声卡端点；卸载干净。
3. 托盘/面板/预览/电平/异常提示与线框图一致。
4. `docs/reports/BLOCK-05-status.md` 持续更新。

## 交接指令（复制给新对话）

> 工作区：安卓手机变电脑外设。依次读 REQUIREMENTS.md、TECH_DESIGN.md、CONTRACTS.md、blocks/BLOCK-05-pc-ui-installer.md，承接 BLOCK-05。只改 pc/ui/、pc/installer/ 与 docs/reports/BLOCK-05*。UI 只经 C5 C ABI 与核心交互，可先写 stub。新电脑未到位时只写代码不编译。先向我复述范围与验收标准，确认后开工。
