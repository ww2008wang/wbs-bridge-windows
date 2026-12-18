@echo off
REM unregister.bat — 反注册 wbscam DirectShow 滤镜
REM 用法: unregister.bat [x86|x64]
REM 需要管理员权限

setlocal

set ARCH=%1
if "%ARCH%"=="" (
    if "%PROCESSOR_ARCHITECTURE%"=="AMD64" (
        set ARCH=x64
    ) else (
        set ARCH=x86
    )
)

echo 反注册 wbscam_%ARCH%.dll ...

set DLL_DIR=%~dp0..\out
set DLL_NAME=wbscam_%ARCH%.dll

if not exist "%DLL_DIR%\%DLL_NAME%" (
    echo [警告] 找不到 %DLL_DIR%\%DLL_NAME%，跳过。
    goto :done
)

regsvr32 /u /s "%DLL_DIR%\%DLL_NAME%"

if %ERRORLEVEL% NEQ 0 (
    echo [警告] regsvr32 反注册返回 %ERRORLEVEL%
) else (
    echo [成功] %DLL_NAME% 已从系统移除。
)

:done
endlocal
pause
