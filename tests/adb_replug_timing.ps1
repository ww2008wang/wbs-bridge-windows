<#
.SYNOPSIS
    插线→首帧计时（成功标准 4：稳态插线 ≤5s，重复 10 次取最大）

.DESCRIPTION
    前提：Host（WbsBridge.exe 或 wbscore_cli.exe）已运行；手机已授权 adb。
    方法：
      1. 记录基准时刻 T0（提示人工插线，或用 adb 模拟：
         `adb usb` / 禁用再启用 USB 调试可触发重新枚举）；
      2. 轮询 `adb track-devices` 输出直至设备出现（state=device）→ T1；
      3. 轮询共享内存段 WBSBridge.Video.rear.Ring 的 connected 字段
         （偏移 8，u32）由 0→1 → T2（首帧到达）；
      4. 报告 T1-T0（建链）与 T2-T0（插线→首帧）。

    共享内存读取用 .NET MemoryMappedFile，只读不写（C3 单写多读，安全）。

.USAGE
    powershell -ExecutionPolicy Bypass -File adb_replug_timing.ps1 [-Repeats 10] [-AdbPath adb]

.NOTES
    TODO(win): 实机跑通后把 10 次原始数据贴进 docs/test-records/。
    人工插线环节无法自动化——脚本用「等待任意键 → 开始计时 → 提示插线」半自动模式。
#>

param(
    [int]$Repeats = 10,
    [string]$AdbPath = "adb",
    [string]$ShmName = "WBSBridge.Video.rear.Ring"
)

$ErrorActionPreference = "Stop"

function Read-ShmConnected {
    # 读共享内存头偏移 8 的 u32 connected 字段；段不存在返回 -1
    try {
        $mmf = [System.IO.MemoryMappedFiles.MemoryMappedFile]::OpenExisting(
            $ShmName,
            [System.IO.MemoryMappedFiles.MemoryMappedFileRights]::Read)
        $acc = $mmf.CreateViewAccessor(0, 4096,
            [System.IO.MemoryMappedFiles.MemoryMappedFileAccess]::Read)
        $connected = $acc.ReadInt32(8)
        $acc.Dispose(); $mmf.Dispose()
        return $connected
    } catch {
        return -1
    }
}

function Wait-DeviceOnline {
    # 轮询 adb devices 直到出现 state=device，返回等待毫秒数
    param([datetime]$T0, [int]$TimeoutMs = 15000)
    while (((Get-Date) - $T0).TotalMilliseconds -lt $TimeoutMs) {
        $out = & $AdbPath devices 2>$null | Out-String
        if ($out -match "\tdevice") {
            return [int]((Get-Date) - $T0).TotalMilliseconds
        }
        Start-Sleep -Milliseconds 100
    }
    return -1
}

function Wait-FirstFrame {
    # 轮询共享内存 connected 0→1，返回等待毫秒数
    param([datetime]$T0, [int]$TimeoutMs = 15000)
    while (((Get-Date) - $T0).TotalMilliseconds -lt $TimeoutMs) {
        if ((Read-ShmConnected) -eq 1) {
            return [int]((Get-Date) - $T0).TotalMilliseconds
        }
        Start-Sleep -Milliseconds 50
    }
    return -1
}

# ---- 主流程 ----
$results = @()
Write-Host "=== 插线→首帧计时（$Repeats 次）===" -ForegroundColor Cyan
Write-Host "确认：Host 已运行；手机 USB 已拔。"

for ($i = 1; $i -le $Repeats; $i++) {
    Read-Host "第 $i/$Repeats 次：准备好后按回车，然后立即插线"
    $T0 = Get-Date

    $linkMs  = Wait-DeviceOnline -T0 $T0
    $frameMs = Wait-FirstFrame  -T0 $T0

    $row = [pscustomobject]@{
        Round     = $i
        LinkMs    = $linkMs
        FirstFrameMs = $frameMs
        Pass5s    = ($frameMs -ge 0 -and $frameMs -le 5000)
    }
    $results += $row
    Write-Host ("  建链 {0} ms · 首帧 {1} ms · {2}" -f `
        $linkMs, $frameMs, $(if ($row.Pass5s) {"PASS"} else {"FAIL"})) -ForegroundColor `
        $(if ($row.Pass5s) {"Green"} else {"Red"})

    # 拔线复位：等 connected 回 0（人工拔线）
    Read-Host "  请拔线，等 3 秒后按回车继续"
    Start-Sleep -Seconds 3
}

# ---- 汇总 ----
$max = ($results | Measure-Object -Property FirstFrameMs -Maximum).Maximum
$valid = $results | Where-Object { $_.FirstFrameMs -ge 0 }
Write-Host ""
Write-Host "=== 汇总 ===" -ForegroundColor Cyan
$results | Format-Table -AutoSize | Out-String | Write-Host
Write-Host ("最大首帧耗时: {0} ms  →  {1}" -f $max,
    $(if ($valid.Count -eq $Repeats -and $max -le 5000)
        {"✅ PASS (≤5000ms)"} else {"❌ FAIL"})) -ForegroundColor Yellow

# 原始数据落盘（供 test-records 引用）
$stamp = Get-Date -Format "yyyyMMdd-HHmmss"
$outFile = Join-Path $PSScriptRoot "..\docs\test-records\$stamp-replug-timing.csv"
$results | Export-Csv -Path $outFile -NoTypeInformation -Encoding UTF8
Write-Host "数据已存: $outFile"
