# CMakeLists.txt — WBS Bridge DirectShow 虚拟摄像头滤镜
#
# 构建 wbscam_x86.dll 和 wbscam_x64.dll
# 使用 MSVC (VS2022 Build Tools) 编译
# 同一源码编 x86 + x64 双版本
#
# 用法:
#   # x64 构建
#   cmake -B build-x64 -G "Visual Studio 17 2022" -A x64
#   cmake --build build-x64 --config Release
#
#   # x86 构建
#   cmake -B build-x86 -G "Visual Studio 17 2022" -A Win32
#   cmake --build build-x86 --config Release

cmake_minimum_required(VERSION 3.20)
project(wbscam VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# ── 源文件 ──
set(FILTER_SOURCES
    src/dllmain.cpp
    src/wbscam_filter.cpp
    src/wbscam_stream.cpp
    src/test_pattern.cpp
    src/shm_reader.cpp
    src/format_conv.cpp
)

set(FILTER_HEADERS
    src/guid_defs.h
    src/wbscam_filter.h
    src/wbscam_stream.h
    src/test_pattern.h
    src/shm_reader.h
    src/format_conv.h
)

# ── strmbase 依赖 ──
# Windows SDK 7.1A 包含 strmbase 源码，新版 SDK 需自行编译。
# 这里查找 Windows SDK 中的 strmbase.lib 或从源码编译。
#
# 方案: 使用 Windows SDK samples 中的 DirectShow baseclasses
# 路径: C:\Program Files (x86)\Microsoft SDKs\Windows\v7.1A\Samples\multimedia\directshow\baseclasses
# 或者通过 vcpkg 安装: vcpkg install directshowbaseclasses

find_path(DSHOW_BASECLASS_DIR
    NAMES streams.h
    PATHS
        "$ENV{WindowsSdkDir}/Samples/multimedia/directshow/baseclasses"
        "${CMAKE_CURRENT_SOURCE_DIR}/third_party/baseclasses"
    DOC "DirectShow base classes (streams.h) location"
)

# ── 目标 DLL ──
add_library(wbscam SHARED ${FILTER_SOURCES} ${FILTER_HEADERS})

# 输出文件名: wbscam_x86.dll 或 wbscam_x64.dll
if(CMAKE_SIZEOF_VOID_P EQUAL 8)
    set_target_properties(wbscam PROPERTIES OUTPUT_NAME "wbscam_x64")
else()
    set_target_properties(wbscam PROPERTIES OUTPUT_NAME "wbscam_x86")
endif()

# Windows 链接库
target_link_libraries(wbscam PRIVATE
    strmiids        # DirectShow IID 定义
    ole32           # COM
    oleaut32        # COM 自动化
    uuid            # UUID 定义
    winmm           # 多媒体定时器
    advapi32        # 注册表操作
)

# 包含路径
target_include_directories(wbscam PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src
)

if(DSHOW_BASECLASS_DIR)
    target_include_directories(wbscam PRIVATE ${DSHOW_BASECLASS_DIR})

    # 如果 strmbase 以源码形式提供，编译它
    if(EXISTS "${DSHOW_BASECLASS_DIR}/strmbase.vcxproj" OR
       EXISTS "${DSHOW_BASECLASS_DIR}/CMakeLists.txt")
        add_subdirectory(${DSHOW_BASECLASS_DIR} strmbase_build)
        target_link_libraries(wbscam PRIVATE strmbase)
    else()
        # 尝试找到预编译的 strmbase.lib
        find_library(STRMBASE_LIB
            NAMES strmbase strmbasd
            PATHS
                "${DSHOW_BASECLASS_DIR}/lib"
                "${DSHOW_BASECLASS_DIR}/Output/x64"
                "${DSHOW_BASECLASS_DIR}/Output/Win32"
            NO_DEFAULT_PATH
        )
        if(STRMBASE_LIB)
            target_link_libraries(wbscam PRIVATE ${STRMBASE_LIB})
        else()
            message(WARNING
                "strmbase.lib not found. "
                "You may need to compile DirectShow base classes first. "
                "See: Windows SDK Samples/multimedia/directshow/baseclasses")
        endif()
    endif()
else()
    message(WARNING
        "DirectShow base classes (streams.h) not found.\n"
        "Set DSHOW_BASECLASS_DIR to the path containing streams.h.\n"
        "Typical locations:\n"
        "  - Windows SDK 7.1A: Samples/multimedia/directshow/baseclasses\n"
        "  - vcpkg: installed/<triplet>/include")
endif()

# MSVC 编译选项
if(MSVC)
    target_compile_options(wbscam PRIVATE
        /W4                 # 警告级别 4
        /WX-                # 不将警告视为错误（开发期）
        /Zc:__cplusplus     # 正确的 __cplusplus 值
        /utf-8              # UTF-8 源码 + 执行字符集
        /MP                 # 多核并行编译
    )
    target_compile_definitions(wbscam PRIVATE
        _WIN32_WINNT=0x0A00     # Windows 10+
        WIN32_LEAN_AND_MEAN
        NOMINMAX
        UNICODE
        _UNICODE
    )
endif()

# ── DEF 文件（COM DLL 导出） ──
# strmbase 提供 DllGetClassObject / DllCanUnloadNow
# 我们只需要导出 DllRegisterServer / DllUnregisterServer
set(DEF_FILE "${CMAKE_CURRENT_SOURCE_DIR}/wbscam.def")
if(EXISTS ${DEF_FILE})
    target_sources(wbscam PRIVATE ${DEF_FILE})
endif()

# ── 安装 ──
install(TARGETS wbscam
    RUNTIME DESTINATION bin
    LIBRARY DESTINATION lib
)

# ── 产物复制到 pc/out/ ──
add_custom_command(TARGET wbscam POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy
        $<TARGET_FILE:wbscam>
        ${CMAKE_SOURCE_DIR}/../out/$<TARGET_FILE_NAME:wbscam>
    COMMENT "Copying wbscam DLL to pc/out/"
)
