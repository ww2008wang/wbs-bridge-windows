# WBS Bridge · 功能区块总览（多对话分工索引）

> 用法：每个新对话领一个区块包（blocks/BLOCK-0X-*.md），按包内「交接指令」开工。
> 跨块接口一律以 [CONTRACTS.md](CONTRACTS.md)（v1 冻结）为准；根文档仅 lead 对话可改。
> 上位文档：[REQUIREMENTS.md](REQUIREMENTS.md) · [TECH_DESIGN.md](TECH_DESIGN.md)

## 区块清单与依赖

| 区块 | 内容 | 产物目录 | 现在能开工？ | 依赖 |
|---|---|---|---|---|
| [BLOCK-01](blocks/BLOCK-01-m0a-probes.md) | M0a 手机端风险探针（镜头枚举/编码延迟/AEC/Opus） | `probes/` | ✅ **立即**（本机即可） | 无 |
| [BLOCK-02](blocks/BLOCK-02-android-app.md) | 手机 App 完整实现（采集/编码/音频/协议/服务/极简UI） | `android/` | ✅ **立即**（本机构建 APK） | CONTRACTS；BLOCK-01 报告可后补调参 |
| [BLOCK-03](blocks/BLOCK-03-dshow-filter.md) | DirectShow 虚拟摄像头滤镜（先测试图版=M0b 生死门禁，再正式版） | `pc/filter/` | ✅ **可先写码**（手机 Termux clang 语法自检，不链接 .dll）；编译/实测等 Windows+VS2022 | CONTRACTS C3/C4 |
| [BLOCK-04](blocks/BLOCK-04-pc-core.md) | PC 核心库（adb/解码/共享内存/音频路由/默认设备接管）+ CLI 验证台 | `pc/core/` 等 | ✅ **可先写码**（同上，纯源码骨架）；编译/实测等 Windows+VS2022 | CONTRACTS C2/C3/C5/C6 |
| [BLOCK-05](blocks/BLOCK-05-pc-ui-installer.md) | PC 界面（wxWidgets 托盘+面板）+ Inno Setup 安装器 | `pc/ui/`、`pc/installer/` | ⏳ UI 可先写码；联调/打包等 03/04 产物 + VS2022 | CONTRACTS C5；BLOCK-03/04 产物 |
| [BLOCK-06](blocks/BLOCK-06-integration.md) | 集成验收（M1–M4 端到端/兼容矩阵/稳定性/延迟测量） | `tests/`、测试记录 | ⏳ 最后（各块产物齐后） | 全部 |

### 「手机端先写码、Windows 到位再验」工作流（PC 三块通用，强制）

用户当前无带 C++ 环境的 Windows 电脑。因此 BLOCK-03/04/05 分两段推进：

1. **现在（手机端 Termux 环境）**：AI 用本机 clang 把 PC 源码**完整写出来并做力所能及的语法自检**（能过编译器的部分），保证结构清晰、严格按 CONTRACTS v1 接口。**不在本机链接 .dll/.exe、不运行**。凡是只能在 Windows 上验证的点（DShow 注册枚举、WASAPI 环回、IPolicyConfig 接管、MSVC/vcpkg 构建），写成 `TODO(win)` + 说明留在 `docs/reports/BLOCK-0X*`，不要卡住进度。
2. **日后（Windows 到位）**：用户在目标电脑装 **VS2022 社区版 → 勾选「使用 C++ 的桌面开发」**（免费，自带 MSVC + DirectShow/WASAPI 头文件，零预算合规），并把代码拷过去 / 或手机经 adb·SSH 连上该电脑；此时才做真正的编译 + M0b 实测 + 生死门禁。
3. 关键认知：**Python/Java 造不出本项目 PC 端产物**（DirectShow 滤镜 .dll、WASAPI 低延迟路由只能 C/C++ + Windows SDK）。手机上的 clang 也交叉不出 Windows DLL——缺的是 Windows SDK 平台本身，不是语言。所以"先写不编译"可行，"完全不碰 Windows"不可行。

```
BLOCK-01 ──报告──▶ BLOCK-02（调参）
CONTRACTS ──▶ BLOCK-02 / BLOCK-03 / BLOCK-04（三者完全并行，互不依赖代码）
BLOCK-03 + BLOCK-04 ──产物(pc/out/)──▶ BLOCK-05 ──▶ BLOCK-06
```

**关键路径**：新电脑到位 → BLOCK-03 测试图滤镜 → M0b 必保软件兼容矩阵（生死门禁）→ 通过后 BLOCK-04/05 全速 → BLOCK-06 验收。
**门禁规则**：M0b 任一必保软件选不到 DirectShow → 全部 PC 块暂停，回 lead 与用户重谈（需求「兼容性风险预案」），不得擅自扩范围。

## 怎么扔给新对话（复制即用）

> 工作区：安卓手机变电脑外设。请依次读取 REQUIREMENTS.md、TECH_DESIGN.md、CONTRACTS.md、blocks/BLOCK-0X.md，承接 BLOCK-0X 区块。严格遵守 CONTRACTS.md C7 目录所有权：只改你拥有的目录，接口变更写进状态报告停下等 lead。开工前先向我复述你的范围、交付物和验收标准，确认后再动手。

- BLOCK-01/02：现在就能扔（手机侧，本机构建 APK 真机跑）。
- BLOCK-03/04：**现在就能扔**，按「手机端先写码、Windows 到位再验」工作流——纯源码骨架，Termux clang 语法自检，不链接 .dll/.exe。用下面【PC 版交接指令】。
- BLOCK-05：UI 可先写码（stub 核心），联调打包等 03/04 产物 + VS2022。
- BLOCK-06：各块产物齐 + Windows 到位后再扔。
- Windows 到位后：把接入方式（USB adb / SSH）与 VS2022 安装情况告知各 PC 块对话，进入编译+M0b 实测阶段。

**PC 版交接指令（把 blocks 文件里的通用指令换成这段）**：

> 工作区：安卓手机变电脑外设。依次读 REQUIREMENTS.md、TECH_DESIGN.md、CONTRACTS.md、blocks/BLOCK-0X-*.md，承接 BLOCK-0X。当前无带 C++ 环境的 Windows 电脑，按「手机端先写码、Windows 到位再验」工作流：用本机 Termux clang 把 PC 源码完整写出并做力所能及的语法自检，严格按 CONTRACTS v1 接口，**不在本机链接 .dll/.exe、不运行**；只能在 Windows 验证的点写 `TODO(win)` 留进 docs/reports/BLOCK-0X*，不要卡住。只改你拥有的目录，产物源码归位。先向我复述范围与验收标准，确认后开工。

## 并行纪律（所有区块对话必读）

1. **契约冻结**：CONTRACTS v1 是边界法律；要改 → 状态报告里提「契约变更请求」，停下等 lead，不得先斩后奏。
2. **目录所有权**：只写自己的目录（C7 表）；读别人的产物只经 `pc/out/` 与 `docs/reports/`。
3. **状态报告**：每块维护 `docs/reports/BLOCK-0X-status.md`：进度 / 已交付产物 / 遇到的问题 / 契约变更请求 / 给下游的话。
4. **阶段门禁**：当前全局阶段=实现准备；各块收到用户「开工」指令才写实现代码。PC 块编译/实测 additionally 等新电脑。
5. **零预算/免签名/免测试模式**是硬约束，任何块不得引入付费组件或要求驱动签名。
6. 跨块 bug：写进状态报告 → lead 转派，不越界修别人的代码。
