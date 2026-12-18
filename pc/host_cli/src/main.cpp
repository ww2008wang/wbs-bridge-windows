/**
 * @file main.cpp
 * @brief wbscore_cli — 无头 CLI 验证台
 *
 * 用于无 UI 阶段的端到端验证与 BLOCK-06 自动化。
 * 用法：
 *   wbscore_cli [--adb <path>] [--port <n>] [--mic <name>] [--spk <name>]
 *
 * 交互命令（stdin 逐行）：
 *   start         启动核心库
 *   stop          停止
 *   state         打印状态快照
 *   lens <id>     切换镜头
 *   video <w> <h> <fps> <kbps>    下发视频配置
 *   switch <cam|mic|spk> <on|off> 操作开关
 *   keyframe      请求关键帧
 *   takeover      接管默认音频
 *   restore       恢复默认音频
 *   quit          退出
 */

#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <string>
#include <thread>
#include <chrono>

#if defined(_WIN32)
#  define WIN32_LEAN_AND_MEAN
#  define NOMINMAX
#  include <windows.h>
#else
#  include <unistd.h>
#endif

// 复查修复 2026-12-19：旧版 include 路径写死 "pc/core/include/wbscore.h"，
// 与 CMake 的 include 目录（pc/core/include）不匹配导致编译失败。
#include "wbscore.h"

static void on_event(void* /*user*/, const char* json) {
    // 简单适配：stderr 打印事件，stdout 保留给控制台提示
    std::fprintf(stderr, "[event] %s\n", json);
    std::fflush(stderr);
}

static void print_state(void* h) {
    char buf[4096] = {};
    int n = wbs_core_get_state(h, buf, sizeof(buf));
    if (n > 0) {
        std::fprintf(stdout, "%s\n", buf);
        std::fflush(stdout);
    } else {
        std::fprintf(stdout, "{\"error\":\"get_state failed\"}\n");
    }
}

static void print_usage() {
    std::fprintf(stderr,
        "wbscore_cli — WBS Bridge PC Core CLI\n"
        "Usage: wbscore_cli [--adb <path>] [--port <n>] [--mic <name>] [--spk <name>]\n"
        "\n"
        "Interactive commands:\n"
        "  start                          Start core library\n"
        "  stop                           Stop\n"
        "  state                          Print state snapshot (JSON)\n"
        "  lens <id>                      Switch active lens\n"
        "  video <w> <h> <fps> <kbps>    Set video config\n"
        "  switch <cam|mic|spk> <on|off>  Toggle switch\n"
        "  keyframe                       Request keyframe\n"
        "  takeover                       Takeover default audio device\n"
        "  restore                        Restore default audio device\n"
        "  quit                           Exit\n");
}

int main(int argc, char** argv) {
    std::string adb_path = "adb";
    int         port     = 27183;
    std::string mic_ep   = "VoiceMeeter Input";
    std::string spk_ep   = "VoiceMeeter Aux Input";

    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--adb") == 0 && i + 1 < argc) {
            adb_path = argv[++i];
        } else if (std::strcmp(argv[i], "--port") == 0 && i + 1 < argc) {
            port = std::atoi(argv[++i]);
        } else if (std::strcmp(argv[i], "--mic") == 0 && i + 1 < argc) {
            mic_ep = argv[++i];
        } else if (std::strcmp(argv[i], "--spk") == 0 && i + 1 < argc) {
            spk_ep = argv[++i];
        } else if (std::strcmp(argv[i], "--help") == 0 ||
                   std::strcmp(argv[i], "-h") == 0) {
            print_usage();
            return 0;
        }
    }

    // 构造配置 JSON
    char cfg_buf[1024] = {};
    std::snprintf(cfg_buf, sizeof(cfg_buf),
        "{\"adb_path\":\"%s\",\"port\":%d,\"mic_endpoint\":\"%s\","
        "\"spk_endpoint\":\"%s\"}",
        adb_path.c_str(), port, mic_ep.c_str(), spk_ep.c_str());

    void* h = wbs_core_create(cfg_buf);
    if (!h) {
        std::fprintf(stderr, "ERROR: wbs_core_create failed\n");
        return 1;
    }

    wbs_core_set_callback(h, on_event, nullptr);

    std::fprintf(stderr, "wbscore_cli ready. Type 'start' to begin.\n");
    print_usage();

    char line[512];
    while (std::fgets(line, sizeof(line), stdin)) {
        // 去除末尾换行
        size_t len = std::strlen(line);
        while (len > 0 && (line[len - 1] == '\n' || line[len - 1] == '\r'))
            line[--len] = '\0';
        if (len == 0) continue;

        std::string cmd(line, len);
        std::string arg1, arg2, arg3, arg4;
        size_t p1 = cmd.find(' ');
        if (p1 != std::string::npos) {
            arg1 = cmd.substr(p1 + 1);
            cmd  = cmd.substr(0, p1);
            size_t p2 = arg1.find(' ');
            if (p2 != std::string::npos) {
                arg2 = arg1.substr(p2 + 1);
                arg1 = arg1.substr(0, p2);
                size_t p3 = arg2.find(' ');
                if (p3 != std::string::npos) {
                    arg3 = arg2.substr(p3 + 1);
                    arg2 = arg2.substr(0, p3);
                    size_t p4 = arg3.find(' ');
                    if (p4 != std::string::npos) {
                        arg4 = arg3.substr(p4 + 1);
                        arg3 = arg3.substr(0, p4);
                    }
                }
            }
        }

        if (cmd == "start") {
            int rc = wbs_core_start(h);
            std::fprintf(stderr, "start -> %d\n", rc);
        } else if (cmd == "stop") {
            int rc = wbs_core_stop(h);
            std::fprintf(stderr, "stop -> %d\n", rc);
        } else if (cmd == "state") {
            print_state(h);
        } else if (cmd == "lens") {
            if (!arg1.empty()) {
                char json[128];
                std::snprintf(json, sizeof(json),
                    "{\"t\":\"set_lens\",\"id\":\"%s\"}", arg1.c_str());
                wbs_core_cmd(h, json);
            }
        } else if (cmd == "video" && !arg1.empty() && !arg2.empty() &&
                   !arg3.empty() && !arg4.empty()) {
            char json[256];
            std::snprintf(json, sizeof(json),
                "{\"t\":\"set_video\",\"w\":%s,\"h\":%s,\"fps\":%s,"
                "\"bitrate_kbps\":%s}", arg1.c_str(), arg2.c_str(),
                arg3.c_str(), arg4.c_str());
            wbs_core_cmd(h, json);
        } else if (cmd == "switch" && !arg1.empty() && !arg2.empty()) {
            char json[128];
            std::snprintf(json, sizeof(json),
                "{\"t\":\"set_switch\",\"%s\":%s}",
                arg1.c_str(),
                (arg2 == "on" || arg2 == "true") ? "true" : "false");
            wbs_core_cmd(h, json);
        } else if (cmd == "keyframe") {
            wbs_core_cmd(h, "{\"t\":\"request_keyframe\"}");
        } else if (cmd == "takeover") {
            wbs_core_cmd(h, "{\"t\":\"takeover\",\"on\":true}");
        } else if (cmd == "restore") {
            wbs_core_cmd(h, "{\"t\":\"takeover\",\"on\":false}");
            wbs_core_cmd(h, "{\"t\":\"restore_default\"}");
        } else if (cmd == "quit" || cmd == "exit") {
            break;
        } else {
            std::fprintf(stderr, "unknown command: %s\n", cmd.c_str());
        }
    }

    wbs_core_destroy(h);
    return 0;
}