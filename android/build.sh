#!/system/bin/sh
# WBS Bridge · Android APK 构建脚本（本机自包含，无需 Gradle/AGP）
#
# 背景：本机构建环境没有 Android NDK，Gradle/AGP 无法解析依赖；
#       因此使用 aapt2 + javac(R) + kotlinc + d8 + apksigner 手工链路。
#       工具依赖（一次性下载到 $HOME/storages/wbsbd-build）：
#         kotlin-compiler.jar / kotlin-stdlib-2.0.21.jar /
#         kotlinx-coroutines-core-jvm.jar / kotlin-script-runtime.jar /
#         kotlin-reflect.jar / annotations.jar / trove4j.jar
#
# 顺序要点：aapt2 link 先产出 R.java → javac 编 R → kotlinc 带 R 编译 → d8 合并。
#
# 用法：sh android/build.sh
set -e

HERE=$(cd "$(dirname "$0")" && pwd)
BUILD="$HERE/build"
APP="$HERE/app/src/main"
CACHE="$HOME/storages/wbsbd-build"

TOOLS="$PREFIX/extensions/android-buildtools/bin"
[ -x "$TOOLS/aapt2" ] || TOOLS=$(dirname "$(command -v aapt2)")
JH="$PREFIX/extensions/android-buildtools/lib/jvm/java-21-openjdk"
JAVA="$JH/bin/java"; [ -x "$JAVA" ] || JAVA=$(command -v java)
JAVAC="$JH/bin/javac"; [ -x "$JAVAC" ] || JAVAC=$(command -v javac)
KEYTOOL="$JH/bin/keytool"; [ -x "$KEYTOOL" ] || KEYTOOL=$(command -v keytool)

ANDROID_JAR="$HOME/android.jar"
FRAMEWORK="/system/framework/framework-res.apk"
KS="$CACHE/wbsbd-debug.keystore"
KS_PASS="wbsbd123"

CCP="$CACHE/kotlin-compiler.jar:$CACHE/kotlin-stdlib-2.0.21.jar:$CACHE/kotlinx-coroutines-core-jvm.jar:$CACHE/kotlin-script-runtime.jar:$CACHE/kotlin-reflect.jar:$CACHE/annotations.jar:$CACHE/trove4j.jar"
STDLIB="$CACHE/kotlin-stdlib-2.0.21.jar"

echo "== WBS Bridge build =="
# 构建戳（用于诊断/区分版本）
STAMP=$(date +%Y%m%d-%H%M%S)
mkdir -p "$APP/java/com/wbsbd/bridge"
cat > "$APP/java/com/wbsbd/bridge/BuildStamp.kt" <<EOF
package com.wbsbd.bridge

/** 由 build.sh 每次构建写入，用于区分安装版本（诊断用） */
object BuildStamp {
    const val STAMP = "$STAMP"
}
EOF
rm -rf "$BUILD"; mkdir -p "$BUILD/classes" "$BUILD/gen" "$BUILD/dex" "$BUILD/flat"

echo "-- aapt2 compile --"
"$TOOLS/aapt2" compile --dir "$APP/res" -o "$BUILD/flat/"

echo "-- aapt2 link (+R.java) --"
"$TOOLS/aapt2" link \
    -o "$BUILD/app-unsigned.apk" \
    -I "$FRAMEWORK" \
    --manifest "$APP/AndroidManifest.xml" \
    --java "$BUILD/gen" \
    --min-sdk-version 26 --target-sdk-version 30 \
    "$BUILD"/flat/*.flat

echo "-- javac R.java --"
$JAVAC -source 17 -target 17 -nowarn -classpath "$ANDROID_JAR" -d "$BUILD/classes" \
    $(find "$BUILD/gen" -name "R.java") 2>&1 | grep -v "system modules path" || true

echo "-- kotlinc --"
"$JAVA" -cp "$CCP" org.jetbrains.kotlin.cli.jvm.K2JVMCompiler \
    -no-reflect -jvm-target 17 \
    -classpath "$ANDROID_JAR:$STDLIB:$BUILD/classes" \
    -d "$BUILD/classes" \
    "$APP/java" > "$BUILD/kotlinc.log" 2>&1 || true
grep -viE "jansi|unable to find kotlin|^\s+at " "$BUILD/kotlinc.log" | tail -20
if grep -q "error:" "$BUILD/kotlinc.log"; then echo "KOTLIN COMPILE FAILED"; exit 1; fi
[ -f "$BUILD/classes/com/wbsbd/bridge/ui/MainActivity.class" ] || { echo "KOTLIN OUTPUT MISSING"; exit 1; }

echo "-- d8 --"
"$TOOLS/d8" --lib "$ANDROID_JAR" --min-api 26 --release \
    --output "$BUILD/dex" \
    $(find "$BUILD/classes" -name "*.class") \
    "$STDLIB" 2>&1 | grep -viE "^Warning|^Info" || true
[ -f "$BUILD/dex/classes.dex" ] || { echo "D8 FAILED"; exit 1; }

echo "-- package --"
cp "$BUILD/app-unsigned.apk" "$BUILD/app-dexed.apk"
( cd "$BUILD/dex" && "$TOOLS/aapt" add "$BUILD/app-dexed.apk" classes.dex >/dev/null )
"$TOOLS/zipalign" -f 4 "$BUILD/app-dexed.apk" "$BUILD/app-aligned.apk"

echo "-- sign --"
if [ ! -f "$KS" ]; then
    "$KEYTOOL" -genkeypair -keystore "$KS" \
        -storepass "$KS_PASS" -keypass "$KS_PASS" -alias wbsbd \
        -keyalg RSA -keysize 2048 -validity 10000 \
        -dname "CN=WBS Bridge Debug,O=WBS,C=CN" >/dev/null 2>&1
fi
"$TOOLS/apksigner" sign --ks "$KS" --ks-pass "pass:$KS_PASS" --key-pass "pass:$KS_PASS" \
    --out "$BUILD/wbsbd.apk" "$BUILD/app-aligned.apk"
"$TOOLS/apksigner" verify "$BUILD/wbsbd.apk"

ls -la "$BUILD/wbsbd.apk"
echo "OK -> $BUILD/wbsbd.apk"
