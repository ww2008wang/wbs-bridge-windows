# probes/ · BLOCK-01 M0a 探针

> 探针代码，**不进正式 App**（正式包名 `com.wbsbd.bridge`；探针为 `com.wbsbd.probe`）。
> 产出报告：[docs/reports/BLOCK-01-m0a-report.md](../docs/reports/BLOCK-01-m0a-report.md)

## 目录

```
probes/
├─ build.sh                 # 构建脚本（人工执行）
├─ android/
│  ├─ AndroidManifest.xml
│  ├─ jni/opus_jni.c       # libopus JNI（P4）
│  ├─ res/values/strings.xml
│  └─ src/com/wbsbd/probe/ # P1/P2/P3/P4 + MainActivity
├─ build/opus-1.5.2/       # 第三方源码与构建产物（不属交付物）
└─ out/                    # APK 与签名密钥（构建产物）
```

## 构建 libopus（P4 依赖，若 `probes/build/opus-1.5.2/build-rel/libopus.a` 缺失）

本机是 bionic 环境，Termux 版 `make` 硬编码了 `/data/data/com.termux/files/usr/bin/sh`，
需要给 cmake 指定一个 `SHELL=/system/bin/sh` 的 make 包装器，并显式给 `CMAKE_SYSTEM_VERSION`：

```sh
cd probes/build
curl -sL -o opus.tar.gz https://downloads.xiph.org/releases/opus/opus-1.5.2.tar.gz
tar xzf opus.tar.gz && cd opus-1.5.2

# make 包装器：强制用系统 sh
printf '#!/system/bin/sh\nexec %s/extensions/autotools/bin/make SHELL=/system/bin/sh "$@"\n' "$PREFIX" > ../make-wrap.sh
chmod +x ../make-wrap.sh

cmake -S . -B build-rel \
  -DCMAKE_BUILD_TYPE=Release \
  -DOPUS_BUILD_SHARED_LIBRARY=OFF \
  -DOPUS_BUILD_PROGRAMS=OFF \
  -DOPUS_BUILD_TESTING=OFF \
  -DCMAKE_POSITION_INDEPENDENT_CODE=ON \
  -DCMAKE_SYSTEM_VERSION=30 \
  -DCMAKE_MAKE_PROGRAM="$(pwd)/../make-wrap.sh"
cmake --build build-rel -j4
# 产物：build-rel/libopus.a
```

> `CMAKE_SYSTEM_VERSION=30` 是必须的：cmake 的 Termux 补丁会去读
> `$PREFIX/include/android/api-level.h`，该文件在本机不存在；显式给版本可跳过读取。

## 构建 APK

```sh
sh probes/build.sh          # → probes/out/wbs-probe.apk
sh probes/build.sh clean    # 清理中间产物
```

## 运行

安装后打开 **WBS Probe**，授予相机与录音权限，依次点四个按钮：

| 按钮 | 耗时 | 需要配合 |
|---|---|---|
| P1 镜头枚举 | 秒级 | 无 |
| P2 编码延迟 | 约 2 分钟 | 无（手机会发热） |
| P3 AEC 可用性 | 约 5 秒 | 录音开始后对手机说话约 1 秒，随后保持安静 |
| P4 Opus 延迟 | 约 10 秒 | 无 |

结果写入 `/sdcard/Download/wbsbd-probe/`，可用 `adb pull` 取回。
