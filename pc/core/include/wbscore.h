/**
 * @file wbscore.h
 * @brief WBS Bridge PC 核心库 —— 公共 C ABI
 *
 * 严格实现 CONTRACTS v1 · C5。此文件是 BLOCK-04 与 BLOCK-05 之间唯一的字节级契约，
 * 任何字段/函数签名变更都必须先回 lead 升版，不得就地修改。
 *
 * 交互模型：所有配置、指令、事件、状态快照都以 UTF-8 JSON 字符串传递。
 * 回调（wbs_event_cb）来自核心库工作线程，UI 侧必须自行 marshal 到主线程。
 */

#ifndef WBSCORE_H
#define WBSCORE_H

#ifdef __cplusplus
extern "C" {
#endif

/* ------------------------------------------------------------------------- */
/* 导出宏                                                                     */
/* ------------------------------------------------------------------------- */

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

/* ------------------------------------------------------------------------- */
/* 返回码：0 = 成功，非 0 = 失败（与 C5「0=OK」一致）                          */
/* ------------------------------------------------------------------------- */

#define WBS_OK                  0
#define WBS_ERR_INVALID_ARG    1   /* 参数为空 / JSON 非法 */
#define WBS_ERR_NOT_READY      2   /* 句柄未创建或未初始化 */
#define WBS_ERR_BUSY           3   /* 重复 start / 状态冲突 */
#define WBS_ERR_NOT_FOUND      4   /* 设备/镜头/端点不存在 */
#define WBS_ERR_IO             5   /* socket / 文件 / 进程错误 */
#define WBS_ERR_NO_MEMORY      6
#define WBS_ERR_UNSUPPORTED    7   /* 本构建未编入该能力（如缺 FFmpeg/Opus） */
#define WBS_ERR_INTERNAL       9

/* ------------------------------------------------------------------------- */
/* 事件回调                                                                   */
/* ------------------------------------------------------------------------- */

/**
 * @brief 核心库事件回调
 * @param user       wbs_core_set_callback 传入的 user 指针
 * @param event_json 事件 JSON，只在该回调期间有效，需要保留请自行拷贝
 *
 * event_json 的 t 取值（冻结）：
 *   state    {"t":"state","link":"usb|wifi|offline","device":"ALH-BD00","video_ms":96,"audio_ms":42}
 *   lenses   {"t":"lenses","list":[{"id":"0","name":"后置主摄","facing":"back",...}]}
 *   stats    {"t":"stats","enc_ms":12.3,"bitrate_kbps":4200,"fps":29.8,"thermal":34.0,
 *             "buffer_ms":41,"up_ms":96,"down_ms":42}
 *   switch   {"t":"switch","cam":true,"mic":false,"spk":true}
 *   takeover {"t":"takeover","on":true,"prev":"Realtek Speakers"}
 *   error    {"t":"error","code":"adb_conflict","msg":"...","hint":"..."}
 */
typedef void (*wbs_event_cb)(void* user, const char* event_json);

/* ------------------------------------------------------------------------- */
/* 生命周期                                                                   */
/* ------------------------------------------------------------------------- */

/**
 * @brief 创建核心库实例
 * @param config_json 配置 JSON，可为 NULL（全部走默认值）：
 *   {"adb_path":"adb.exe","port":27183,"mic_endpoint":"VoiceMeeter Input",
 *    "spk_endpoint":"VoiceMeeter Aux Input","video_shm_prefix":"WBSBridge.Video"}
 * @return 非 NULL 句柄；失败返回 NULL
 */
WBSCORE_API void* wbs_core_create(const char* config_json);

/**
 * @brief 启动核心库（建链、解码、音频、共享内存写入全部转入运行态）
 * @return WBS_OK 或错误码
 */
WBSCORE_API int wbs_core_start(void* h);

/**
 * @brief 停止核心库（恢复默认音频设备，停止所有线程，保留句柄）
 * @return WBS_OK 或错误码
 */
WBSCORE_API int wbs_core_stop(void* h);

/**
 * @brief 销毁实例并释放全部资源；传入 NULL 安全
 */
WBSCORE_API void wbs_core_destroy(void* h);

/* ------------------------------------------------------------------------- */
/* 回调与指令                                                                 */
/* ------------------------------------------------------------------------- */

/**
 * @brief 注册事件回调
 * @return WBS_OK 或错误码
 */
WBSCORE_API int wbs_core_set_callback(void* h, wbs_event_cb cb, void* user);

/**
 * @brief 下发指令
 * @param cmd_json C2.3 Host→手机 指令的透传，外加 Host 本地指令：
 *   {"t":"wifi_scan"}
 *   {"t":"wifi_connect","ip":"192.168.1.2","port":27183}
 *   {"t":"set_audio_devices","mic":"...","spk":"..."}
 *   {"t":"restore_default"}
 * @return WBS_OK 或错误码
 */
WBSCORE_API int wbs_core_cmd(void* h, const char* cmd_json);

/**
 * @brief 取状态快照（JSON 写入 buf）
 * @param buf 输出缓冲；cap 为其字节数
 * @return 实际写入的字节数（不含结尾 0）；负值为错误码
 *
 * 快照结构：
 *   {"link":"usb|wifi|offline","device":"ALH-BD00","model":"ALH-BD00",
 *    "switches":{"cam":true,"mic":true,"spk":true},
 *    "video":{"w":1920,"h":1080,"fps":30,"bitrate_kbps":6000},
 *    "lenses":[{"id":"0","name":"后置主摄","facing":"back"}],
 *    "active_lens":"0",
 *    "stats":{"enc_ms":12.3,"bitrate_kbps":4200,"fps":29.8,"thermal":34.0,
 *             "buffer_ms":41,"up_ms":96,"down_ms":42},
 *    "takeover":{"on":false,"prev":""},
 *    "error":{"code":"","msg":""}}
 */
WBSCORE_API int wbs_core_get_state(void* h, char* buf, int cap);

/* ------------------------------------------------------------------------- */
/* 版本                                                                       */
/* ------------------------------------------------------------------------- */

/** @return 形如 "0.1.0" 的静态字符串 */
WBSCORE_API const char* wbs_core_version(void);

#ifdef __cplusplus
} /* extern "C" */
#endif

#endif /* WBSCORE_H */
