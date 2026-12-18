@echo off
REM register.bat — 注册 wbscam DirectShow 滤镜
REM 用法: register.bat [x86|x64]
REM 需要管理员权限（写注册表 HKCR）

setlocal

set ARCH=%1
if "%ARCH%"=="" (
    if "%PROCESSOR_ARCHITECTURE%"=="AMD64" (
        set ARCH=x64
    ) else (
        set ARCH=x86
    )
)

echo ==========================================
echo  WBS Bridge - 注册虚拟摄像头滤镜 (%ARCH%)
echo ==========================================

set DLL_DIR=%~dp0..\out
set DLL_NAME=wbscam_%ARCH%.dll

if not exist "%DLL_DIR%\%DLL_NAME%" (
    echo [错误] 找不到 %DLL_DIR%\%DLL_NAME%
    echo 请先编译 wbscam DLL。
    pause
    exit /b 1
)

echo 注册 %DLL_NAME% ...
regsvr32 /s "%DLL_DIR%\%DLL_NAME%"

if %ERRORLEVEL% NEQ 0 (
    echo [错误] regsvr32 注册失败 (error %ERRORLEVEL%)
    echo 请确保以管理员身份运行此脚本。
    pause
    exit /b 1
)

echo [成功] %DLL_NAME% 已注册到系统。
echo.
echo 虚拟摄像头设备：
echo   - WBS 摄像头·后置
echo   - WBS 摄像头·前置
echo.
echo 在微信/OBS/腾讯会议等软件的摄像头列表中选择即可。

endlocal
pause
