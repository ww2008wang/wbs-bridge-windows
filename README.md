# WBS Bridge

把一部 Android 手机变成电脑的**摄像头 / 麦克风 / 扬声器**外设，走 USB（ADB）或局域网直连，低延迟优先。

- 手机端：Kotlin，`com.wbsbd.bridge`，minSdk 26 / targetSdk 30，无第三方依赖
- 传输：20 字节小端帧头，H.264 Annex-B 视频 + Opus 双声道音频 + JSON 控制/统计
- 连接：USB 走 `adb forward` 到手机 `localabstract:wbsbd`；WiFi 由**手机主动连电脑**的 27183 端口

## 目录

```
android/         手机端工程（源码、构建脚本、命令行工具、自测台）
blocks/          分块任务书
docs/reports/    BLOCK-01 实测报告、BLOCK-02 状态报告、最终交付说明
probes/          基准机（Hinova ALH-BD00 / Android 11）能力探测源码
REQUIREMENTS.md  需求
TECH_DESIGN.md   技术设计
CONTRACTS.md     接口契约（v1）
BLOCKS.md        任务总表
```

## 构建与部署（本机自包含，不需要 Gradle/AGP）

```sh
sh android/build.sh          # aapt2 → javac(R) → kotlinc → d8 → zipalign → apksigner
sh android/wbsd deploy       # 安装（自动确认）→ 校验版本 → 启动
sh android/wbsd start        # 可靠启动（回桌面点图标；am start 从后台会被拦）
sh android/wbsd log 40       # 读 /sdcard/Download/wbsd-log.txt
sh android/wbsd test         # 协议自测（假 Host）
```

依赖：`$HOME/android.jar`（javac classpath）、`/system/framework/framework-res.apk`（aapt2 资源表）、
Kotlin 编译器及依赖放在 `$HOME/storages/wbsbd-build/`（详见 `android/build.sh` 顶部）。

## 状态

自测 17/17 通过；扬声器水位闭环稳定 40ms。已知问题见 `docs/reports/BLOCK-02-final/已知问题.md`，
其中唯一未闭环项是「扬声器快速关→开」后 Opus 解码器偶发卡死（真实操作序列正常）。

## 许可

私有项目，未开源。
