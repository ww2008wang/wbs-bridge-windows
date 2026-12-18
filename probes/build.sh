#!/system/bin/sh
# WBS Bridge BLOCK-01 · 探针 APK 构建脚本
#
# 用法（在工作区根目录执行）：
#   sh probes/build.sh          # 构建并签名 → probes/out/wbs-probe.apk
#   sh probes/build.sh clean    # 清理中间产物
#
# 依赖（本机已具备，见 AGENTS.md「Building Android apps on-device」）：
#   javac / aapt2 / d8 / zipalign / apksigner  ← android-buildtools 扩展
#   $HOME/android.jar                          ← 已预置的 android.jar（javac 与 d8 的 --lib）
#   clang + libopus 静态库                      ← P4 用
#
# 说明：本脚本只做「一次装配」，不做重复拷贝。流程：
#   javac → d8 → clang(JNI) → aapt2 compile → aapt2 link(base.apk) →
#   zip 追加 classes.dex 与 lib/ → zipalign → apksigner
#
# 注意：项目纪律要求 agent 不代为运行构建/测试；此脚本供人工执行。

set -e

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
SRC="$ROOT/probes/android"
OUT="$ROOT/probes/out"
B="$ROOT/probes/build/android"

ANDROID_JAR="${ANDROID_JAR:-$HOME/android.jar}"
FRAMEWORK_RES="${FRAMEWORK_RES:-/system/framework/framework-res.apk}"
OPUS_DIR="${OPUS_DIR:-$ROOT/probes/build/opus-1.5.2}"
OPUS_LIB="${OPUS_LIB:-$OPUS_DIR/build-rel/libopus.a}"
OPUS_INC="${OPUS_INC:-$OPUS_DIR/include}"
ABI="${ABI:-arm64-v8a}"
KEYSTORE="${KEYSTORE:-$OUT/wbs-probe.keystore}"
KEYPASS="${KEYPASS:-wbsbdprobe}"
KS_ALIAS="wbsprobe"

if [ "$1" = "clean" ]; then
    rm -rf "$B"
    echo "cleaned: $B"
    exit 0
fi

# ---------- 前置检查：缺什么就明确报什么 ----------
fail() { echo "错误: $*" >&2; exit 1; }
for t in javac d8 aapt2 zipalign apksigner clang keytool zip; do
    command -v "$t" >/dev/null 2>&1 || fail "缺少工具 $t（检查 android-buildtools / clang 扩展，或 zip 是否可用）"
done
[ -f "$ANDROID_JAR" ]  || fail "缺少 android.jar: $ANDROID_JAR"
[ -f "$FRAMEWORK_RES" ] || fail "缺少 framework-res.apk: $FRAMEWORK_RES"
[ -f "$OPUS_LIB" ]      || fail "缺少 libopus.a: $OPUS_LIB（见 probes/README.md 的 libopus 构建步骤）"
if [ -d "$B" ]; then rm -rf "$B"; fi
mkdir -p "$OUT" "$B/classes" "$B/dex" "$B/native/$ABI"

# ---------- 1. Java → class ----------
echo "[1/6] javac"
find "$SRC/src" -name '*.java' > "$B/sources.txt"
javac -source 8 -target 8 -nowarn -Xlint:-options \
      -cp "$ANDROID_JAR" \
      -d "$B/classes" @"$B/sources.txt"

# ---------- 2. class → dex ----------
echo "[2/6] d8"
find "$B/classes" -name '*.class' > "$B/classes.txt"
d8 --min-api 28 --release --lib "$ANDROID_JAR" \
   --output "$B/dex" @"$B/classes.txt"

# ---------- 3. JNI 原生库（P4）----------
echo "[3/6] clang: libopus_jni.so"
clang -shared -fPIC -O2 -o "$B/native/$ABI/libopus_jni.so" \
      -I"$OPUS_INC" "$SRC/jni/opus_jni.c" "$OPUS_LIB" -lm

# ---------- 4. 资源编译 ----------
echo "[4/6] aapt2 compile"
RES_ARGS=""
if [ -d "$SRC/res" ] && [ -n "$(find "$SRC/res" -type f 2>/dev/null)" ]; then
    aapt2 compile --dir "$SRC/res" -o "$B/res.zip"
    RES_ARGS="-R $B/res.zip"
else
    # 无 res 也要给一个空资源包，否则 aapt2 link 报 missing resources
    mkdir -p "$B/empty-res/values"
    printf '<resources/>\n' > "$B/empty-res/values/empty.xml"
    aapt2 compile --dir "$B/empty-res" -o "$B/res.zip"
    RES_ARGS="-R $B/res.zip"
fi

# ---------- 5. 生成 base APK（含 manifest/资源/dex/so，一次装配）----------
echo "[5/6] aapt2 link + zip 装配"
# aapt2 link 生成 manifest+resources；-A 可附带 assets
aapt2 link -o "$B/base.apk" \
      -I "$FRAMEWORK_RES" \
      --manifest "$SRC/AndroidManifest.xml" \
      $RES_ARGS \
      --min-sdk-version 28 --target-sdk-version 30

# 把 dex 与 so 追加进 base.apk
( cd "$B" && mkdir -p stage/lib/$ABI \
    && cp "$B/dex/classes.dex" stage/classes.dex \
    && cp "$B/native/$ABI/libopus_jni.so" stage/lib/$ABI/ \
    && cd stage && zip -q -X "../base.apk" classes.dex "lib/$ABI/libopus_jni.so" )

# ---------- 6. 对齐 + 签名 ----------
echo "[6/6] zipalign + apksigner"
zipalign -f 4 "$B/base.apk" "$B/aligned.apk"
if [ ! -f "$KEYSTORE" ]; then
    echo "生成签名密钥: $KEYSTORE（口令 $KEYPASS，仅探针自用）"
    keytool -genkeypair -v -keystore "$KEYSTORE" -alias "$KS_ALIAS" \
            -keyalg RSA -keysize 2048 -validity 10000 \
            -storepass "$KEYPASS" -keypass "$KEYPASS" \
            -dname "CN=WBS Probe, OU=BLOCK-01, O=WBSBD, C=CN"
fi
apksigner sign --ks "$KEYSTORE" --ks-pass "pass:$KEYPASS" \
               --out "$OUT/wbs-probe.apk" "$B/aligned.apk"

echo
echo "OK → $OUT/wbs-probe.apk"
echo "安装: adb install -r $OUT/wbs-probe.apk"
