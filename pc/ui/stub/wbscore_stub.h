/**
 * @file wbscore_stub.h
 * @brief BLOCK-05 开发期 stub wbscore —— 完整的 C5 C ABI 假实现
 *
 * 行为：
 *   - wbs_core_create    总是成功
 *   - wbs_core_start     启动一个假事件线程（每 2s 发 state / stats / switch）
 *   - wbs_core_stop      停线程
 *   - wbs_core_cmd       解析 JSON 指令，触发对应事件回包（模拟真实核心）
 *   - wbs_core_get_state 返回合成的快照 JSON
 *
 * 注意：本文件仅供 BLOCK-05 UI 开发与调试。真实核心库到位后，
 * 把 CMake 的链接目标从 wbscore_stub 切为 wbscore 即可。
 */

#ifndef WBSCORE_STUB_H
#define WBSCORE_STUB_H

#include <cstdint>
#include <cstddef>

#ifdef __cplusplus
extern "C" {
#endif

/* ====== 导出宏（对齐 wbscore.h） ====== */

#if defined(WBSCORE_STATIC)
#  define WBSCORE_API
#elif defined(_WIN32)
#  if defined(WBSCORE_EXPORTS)
#    define WBSCORE_API __declspec(dllexport)
#  else
#    define WBSCORE_API __declspec(dllimport)
#  endif
#elif defined(__GNUC__) || defined(__clang__)
#  define WBSCORE_API __attribute__((visibility("default")))
#else
#  define WBSCORE_API
#endif

/* ====== 返回码 ====== */

#define WBS_OK              0
#define WBS_ERR_INVALID_ARG 1
#define WBS_ERR_NOT_READY   2
#define WBS_ERR_BUSY        3
#define WBS_ERR_NOT_FOUND   4
#define WBS_ERR_IO          5
#define WBS_ERR_NO_MEMORY   6
#define WBS_ERR_UNSUPPORTED 7
#define WBS_ERR_INTERNAL    9

/* ====== 事件回调 ====== */

typedef void (*wbs_event_cb)(void* user, const char* event_json);

/* ====== 生命周期 ====== */

WBSCORE_API void* wbs_core_create(const char* config_json);
WBSCORE_API int   wbs_core_start(void* h);
WBSCORE_API int   wbs_core_stop(void* h);
WBSCORE_API void  wbs_core_destroy(void* h);

/* ====== 回调与指令 ====== */

WBSCORE_API int   wbs_core_set_callback(void* h, wbs_event_cb cb, void* user);
WBSCORE_API int   wbs_core_cmd(void* h, const char* cmd_json);
WBSCORE_API int   wbs_core_get_state(void* h, char* buf, int cap);

/* ====== 版本 ====== */

WBSCORE_API const char* wbs_core_version(void);

#ifdef __cplusplus
}
#endif

#endif /* WBSCORE_STUB_H */