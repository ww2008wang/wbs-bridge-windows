# CMakeLists.txt — WBS Bridge PC 主程序（WbsBridge.exe）
# BLOCK-05 独立工程 · wxWidgets 3.2 静态链接 · 链接 wbscore（C5）
#
# 开发期：USE_STUB_CORE=ON（默认）→ 链接 pc/ui/stub 的假核心
# 联调期：USE_STUB_CORE=OFF → 链接 BLOCK-04 产物 pc/out/wbscore.lib
#
# 构建（Windows + VS2022）：
#   cmake -B build -G "Visual Studio 17 2022" -A x64 ^
#         -DwxWidgets_ROOT_DIR=<wxWidgets-3.2> ^
#         -DCMAKE_TOOLCHAIN_FILE=<vcpkg>/scripts/buildsystems/vcpkg.cmake
#   cmake --build build --config Release

cmake_minimum_required(VERSION 3.20)
project(WbsBridge VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

option(USE_STUB_CORE "Link the development stub instead of real wbscore" ON)

# ---- wxWidgets ----
# 静态链接（零运行时依赖，TECH_DESIGN §2）
set(wxWidgets_USE_STATIC ON)
find_package(wxWidgets 3.2 REQUIRED COMPONENTS core base)
include(${wxWidgets_USE_FILE})

# ---- 源文件 ----
set(UI_SOURCES
    src/App.cpp
    src/MainPanel.cpp
)

set(UI_HEADERS
    src/App.h
    src/MainPanel.h
)

set(STUB_SOURCES
    stub/wbscore_stub_impl.cpp
    stub/wbscore.h
)

add_executable(WbsBridge WIN32 ${UI_SOURCES} ${UI_HEADERS})

# 复查修复 2026-12-19：stub include 目录按模式二选一——
# 旧版 stub/ 无条件在 include 路径里，真实模式下 stub/wbscore.h 会抢先命中，
# 链到的头与库不一致。现两种模式各自只有一个 wbscore.h 可见。
target_include_directories(WbsBridge PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src
)

target_link_libraries(WbsBridge PRIVATE ${wxWidgets_LIBRARIES})

# ---- 核心库选择 ----
if(USE_STUB_CORE)
    message(STATUS "WbsBridge: linking STUB core (development mode)")
    target_sources(WbsBridge PRIVATE ${STUB_SOURCES})
    target_include_directories(WbsBridge PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/stub)
    target_compile_definitions(WbsBridge PRIVATE WBSCORE_STATIC)
else()
    message(STATUS "WbsBridge: linking real wbscore from pc/out")
    # BLOCK-04 产物：pc/out/wbscore.lib + pc/core/include/wbscore.h
    target_include_directories(WbsBridge PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/../core/include)
    find_library(WBSCORE_LIB
        NAMES wbscore
        PATHS ${CMAKE_CURRENT_SOURCE_DIR}/../out
        NO_DEFAULT_PATH)
    if(NOT WBSCORE_LIB)
        message(FATAL_ERROR
            "wbscore.lib not found in pc/out/. "
            "Build BLOCK-04 first, or use -DUSE_STUB_CORE=ON")
    endif()
    target_link_libraries(WbsBridge PRIVATE ${WBSCORE_LIB})
    target_compile_definitions(WbsBridge PRIVATE WBSCORE_STATIC)
endif()

# ---- MSVC ----
if(MSVC)
    target_compile_options(WbsBridge PRIVATE /W4 /utf-8 /MP)
    target_compile_definitions(WbsBridge PRIVATE
        _WIN32_WINNT=0x0A00
        WIN32_LEAN_AND_MEAN
        NOMINMAX
        UNICODE
        _UNICODE)
endif()

# ---- 产物复制到 pc/out/ ----
add_custom_command(TARGET WbsBridge POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        $<TARGET_FILE:WbsBridge>
        ${CMAKE_CURRENT_SOURCE_DIR}/../out/$<TARGET_FILE_NAME:WbsBridge>
    COMMENT "Copying WbsBridge.exe to pc/out/")
