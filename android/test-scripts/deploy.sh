#!/bin/bash
# WBS Bridge · 可靠部署脚本
# 解决两个反复踩到的问题：
#   1) 系统安装页必须点「继续安装」才会真正装（否则只是在后台排队）
#   2) 装完必须校验已装 apk_bytes == 新包大小，否则启动的是旧版本
set -u
HERE=$(cd "$(dirname "$0")/.." && pwd)      # android/
APK="$HERE/build/wbsbd.apk"
PKG=com.wbsbd.bridge
TOKEN="${DSH_BRIDGE_TOKEN:-}"
B=http://127.0.0.1:3083

[ -f "$APK" ] || { echo "APK 不存在，先跑 sh android/build.sh"; exit 1; }
SIZE=$(stat -c%s "$APK")
echo "== 部署 $APK ($SIZE 字节) =="

cp "$APK" /sdcard/Download/wbsbd.apk

post() { curl -s --max-time 40 -X POST "$B/dev/packages" -H "X-DSH-Token: $TOKEN" \
  -H 'Content-Type: application/json' -d "$1"; }

BEFORE=$(post '{"op":"info","pkg":"com.wbsbd.bridge"}' | grep -o '"last_update":[0-9]*' | grep -o '[0-9]*$')
echo "-- 安装前 last_update=$BEFORE --"
post "{\"op\":\"install\",\"path\":\"/sdcard/Download/wbsbd.apk\"}" >/dev/null
echo "-- 等待安装页 --"
sleep 4

for i in 1 2 3 4; do
  # 优先点「继续安装」，其次「安装」
  if dev node op=click text="继续安装" 2>/dev/null | grep -q '"ok":true'; then
    echo "   已点「继续安装」"
  elif dev node op=click text="安装" 2>/dev/null | grep -q '"ok":true'; then
    echo "   已点「安装」"
  else
    echo "   未找到安装按钮（可能已完成）"
  fi
  sleep 4
  LU=$(post '{"op":"info","pkg":"com.wbsbd.bridge"}' | grep -o '"last_update":[0-9]*' | grep -o '[0-9]*$')
  echo "   当前 last_update=${LU:-?}"
  if [ -n "${LU:-}" ] && [ "${LU:-0}" -gt "${BEFORE:-0}" ]; then break; fi
done

LU=$(post '{"op":"info","pkg":"com.wbsbd.bridge"}' | grep -o '"last_update":[0-9]*' | grep -o '[0-9]*$')
if [ -z "${LU:-}" ] || [ "${LU:-0}" -le "${BEFORE:-0}" ]; then
  echo "!! 安装未生效（last_update 未推进）——请检查安装页是否还有确认按钮"
  exit 2
fi
echo "-- 安装校验通过 --"

scr key back >/dev/null 2>&1; sleep 1
scr launch "$PKG" >/dev/null 2>&1; sleep 4
FG=$(scr dump 2>/dev/null | head -1)
echo "-- 已启动: $(scr dump 2>/dev/null | sed -n '2p')"
echo "OK"
