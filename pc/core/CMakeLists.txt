# CMakeLists.txt — WBS Bridge PC 核心库 (wbscore) + CLI 验证台
# BLOCK-04 独立工程 · CONTRACTS C5 · C++20 / MSVC / vcpkg
#
# 产物：
#   pc/out/wbscore.lib      静态库
#   pc/out/wbscore_cli.exe  无头 CLI 验证台
#
# vcpkg 依赖：ffmpeg[core] (LGPL 动态), opus
#
# 构建（Windows + VS2022）：
#   cmake -B build -G "Visual Studio 17 2022" -A x64 -DCMAKE_TOOLCHAIN_FILE=<vcpkg>/scripts/buildsystems/vcpkg.cmake
#   cmake --build build --config Release

cmake_minimum_required(VERSION 3.20)
project(wbscore VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# ---- vcpkg 集成 ----
# 若用户未提供 toolchain，尝试自动查找
if(NOT DEFINED CMAKE_TOOLCHAIN_FILE)
    if(DEFINED ENV{VCPKG_ROOT})
        set(CMAKE_TOOLCHAIN_FILE "$ENV{VCPKG_ROOT}/scripts/buildsystems/vcpkg.cmake"
            CACHE STRING "")
    endif()
endif()

# ---- 依赖 ----
# ffmpeg: avcodec avutil（LGPL 构建，不启用 GPL 组件）
# opus: libopus（BSD）
# winsock2 / ws2_32: 仅 Windows 需要
find_package(FFMPEG QUIET)
find_package(Opus   QUIET)

# ---- 核心库源文件 ----
set(CORE_HEADERS
    include/wbscore.h
    src/protocol/json_lite.h
    src/protocol/c2_protocol.h
    src/transport/transport.h
    src/transport/adb_manager.h
    src/video/shm_writer.h
    src/video/decoder.h
    src/audio/audio_router.h
    src/control/default_device.h
    src/control/session.h
)

set(CORE_SOURCES
    src/wbscore.cpp
    src/protocol/json_lite.cpp
    src/protocol/c2_protocol.cpp
    src/transport/transport.cpp
    src/transport/adb_manager.cpp
    src/video/shm_writer.cpp
    src/video/decoder.cpp
    src/audio/audio_router.cpp
    src/control/default_device.cpp
    src/control/session.cpp
)

# ---- 静态库 ----
add_library(wbscore STATIC ${CORE_SOURCES} ${CORE_HEADERS})
target_include_directories(wbscore PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
)
target_compile_definitions(wbscore PRIVATE WBSCORE_STATIC)

# Windows 专有链接
if(WIN32)
    target_link_libraries(wbscore PUBLIC ws2_32)
    target_compile_definitions(wbscore PRIVATE _WIN32_WINNT=0x0A00
                                               WIN32_LEAN_AND_MEAN
                                               NOMINMAX)
endif()

# 若有 FFmpeg / Opus
if(FFMPEG_FOUND AND TARGET FFmpeg::ffmpeg)
    target_link_libraries(wbscore PUBLIC FFmpeg::ffmpeg)
    target_compile_definitions(wbscore PRIVATE WBSCORE_HAS_FFMPEG)
endif()
if(Opus_FOUND)
    target_link_libraries(wbscore PUBLIC Opus::opus)
    target_compile_definitions(wbscore PRIVATE WBSCORE_HAS_OPUS)
endif()

# ---- CLI 验证台 ----
add_executable(wbscore_cli ../host_cli/src/main.cpp)
target_link_libraries(wbscore_cli PRIVATE wbscore)
target_compile_definitions(wbscore_cli PRIVATE _WIN32_WINNT=0x0A00
                                                  WIN32_LEAN_AND_MEAN
                                                  NOMINMAX)
if(WIN32)
    set_target_properties(wbscore_cli PROPERTIES
        WIN32_EXECUTABLE FALSE)  # 控制台应用
endif()

# ---- MSVC 警告 ----
if(MSVC)
    target_compile_options(wbscore PRIVATE /W4 /utf-8 /MP)
    target_compile_options(wbscore_cli PRIVATE /W4 /utf-8 /MP)
endif()

# ---- 产物复制到 pc/out/ ----
install(TARGETS wbscore wbscore_cli
    RUNTIME DESTINATION ${CMAKE_SOURCE_DIR}/../out
    ARCHIVE DESTINATION ${CMAKE_SOURCE_DIR}/../out)

# 构建后自动复制（Windows）
add_custom_command(TARGET wbscore POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        $<TARGET_FILE:wbscore>
        ${CMAKE_SOURCE_DIR}/../out/$<TARGET_FILE_NAME:wbscore>
    COMMENT "Copying wbscore to pc/out/")
add_custom_command(TARGET wbscore_cli POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        $<TARGET_FILE:wbscore_cli>
        ${CMAKE_SOURCE_DIR}/../out/$<TARGET_FILE_NAME:wbscore_cli>
    COMMENT "Copying wbscore_cli to pc/out/")