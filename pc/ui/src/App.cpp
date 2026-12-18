/**
 * @file App.cpp
 * @brief WbsBridge 应用入口 + 托盘图标实现
 *
 * - 单实例互斥体（TECH_DESIGN §4.3）
 * - 手动启动，无开机自启（用户确认）
 * - 核心回调（核心线程）经 wxQueueEvent marshal 到 UI 线程
 * - 关面板 ≠ 退出：Hide 后托盘常驻
 */

#include "App.h"
#include "MainPanel.h"

#include <wx/cmdline.h>
#include <wx/stdpaths.h>

// C5 接口（开发期链 stub，联调期链 wbscore）
extern "C" {
#include "wbscore.h"
}

#include <string>

/* ------------------------------------------------------------------ */
/* 自定义事件：核心线程 → UI 线程                                        */
/* ------------------------------------------------------------------ */

wxDEFINE_EVENT(wxEVT_WBS_EVENT, wxCommandEvent);

/* ------------------------------------------------------------------ */
/* 托盘                                                                */
/* ------------------------------------------------------------------ */

wxBEGIN_EVENT_TABLE(WbsBridgeTray, wxTaskBarIcon)
    EVT_TASKBAR_LEFT_DCLICK(WbsBridgeTray::OnLeftDClick)
wxEND_EVENT_TABLE()

WbsBridgeTray::WbsBridgeTray(WbsBridgeApp* app)
    : app_(app), current_link_("offline") {
    SetLinkState("offline");
}

/**
 * 生成纯色圆点图标（免外部资源文件）。
 * 四色：灰=未连接 绿=USB 蓝=WiFi 黄=降级（TECH_DESIGN §5.1）
 */
static wxIcon MakeDotIcon(const wxString& link) {
    wxColour color;
    if (link == "usb")       color = wxColour(46, 204, 113);   // 绿
    else if (link == "wifi") color = wxColour(52, 152, 219);   // 蓝
    else if (link == "degraded") color = wxColour(241, 196, 15); // 黄
    else                     color = wxColour(149, 165, 166);  // 灰

    const int size = 16;
    // 复查修复 2026-12-19：32 位位图 + 全透明背景清屏，
    // 旧版 *wxTRANSPARENT_BRUSH + Clear() 在未初始化内存上作画（花屏）
    wxBitmap bmp(size, size, 32);
    wxMemoryDC dc;
    dc.SelectObject(bmp);
    dc.SetBackground(wxBrush(wxColour(0, 0, 0, 0)));
    dc.Clear();
    dc.SetBrush(wxBrush(color));
    dc.SetPen(*wxTRANSPARENT_PEN);
    dc.DrawEllipse(1, 1, size - 2, size - 2);
    dc.SelectObject(wxNullBitmap);

    wxIcon icon;
    icon.CopyFromBitmap(bmp);
    return icon;
}

void WbsBridgeTray::SetLinkState(const wxString& link) {
    current_link_ = link;
    wxString tip = wxString("WBS Bridge · ") +
        (link == "usb" ? "USB 已连接" :
         link == "wifi" ? "WiFi 已连接" :
         link == "degraded" ? "降级运行" : "未连接");
    SetIcon(MakeDotIcon(link), tip);
}

wxMenu* WbsBridgeTray::CreatePopupMenu() {
    wxMenu* menu = new wxMenu;

    // 状态行（不可点击）
    wxString status = current_link_ == "usb" ? "USB 已连接 · ALH-BD00"
                    : current_link_ == "wifi" ? "WiFi 已连接"
                    : "未连接 · 等待设备";
    menu->Append(wxID_ANY, status)->Enable(false);
    menu->AppendSeparator();

    menu->AppendCheckItem(TRAY_CAM, "摄像头", "开关摄像头通路");
    menu->AppendCheckItem(TRAY_MIC, "麦克风", "开关麦克风通路");
    menu->AppendCheckItem(TRAY_SPK, "扬声器", "开关扬声器通路");
    menu->Check(TRAY_CAM, cam_on_);
    menu->Check(TRAY_MIC, mic_on_);
    menu->Check(TRAY_SPK, spk_on_);

    // 弹窗时绑定动作
    menu->Bind(wxEVT_MENU, [this](wxCommandEvent&) { app_->ToggleCamera(); }, TRAY_CAM);
    menu->Bind(wxEVT_MENU, [this](wxCommandEvent&) { app_->ToggleMicrophone(); }, TRAY_MIC);
    menu->Bind(wxEVT_MENU, [this](wxCommandEvent&) { app_->ToggleSpeaker(); }, TRAY_SPK);

    menu->AppendSeparator();
    menu->Append(TRAY_SHOW, "打开面板");
    menu->Bind(wxEVT_MENU, [this](wxCommandEvent&) { app_->ShowMainFrame(); }, TRAY_SHOW);
    menu->AppendSeparator();
    menu->Append(TRAY_EXIT, "退出");
    menu->Bind(wxEVT_MENU, [this](wxCommandEvent&) {
        app_->ShutdownCorePublic();
        wxTheApp->ExitMainLoop();
    }, TRAY_EXIT);

    return menu;
}

void WbsBridgeTray::OnLeftDClick(wxTaskBarIconEvent&) {
    app_->ShowMainFrame();
}

/**
 * 极简事件 JSON 分发：只找托盘关心的 "t" 字段。
 * 完整解析在 MainPanel 侧（同一事件两边都收到）。
 */
void WbsBridgeTray::OnCoreEventJson(const wxString& json) {
    if (json.Contains("\"t\":\"state\"")) {
        if (json.Contains("\"link\":\"usb\""))        SetLinkState("usb");
        else if (json.Contains("\"link\":\"wifi\""))  SetLinkState("wifi");
        else                                          SetLinkState("offline");
    } else if (json.Contains("\"t\":\"switch\"")) {
        bool cam = json.Contains("\"cam\":true");
        bool mic = json.Contains("\"mic\":true");
        bool spk = json.Contains("\"spk\":true");
        SetSwitchState(cam, mic, spk);
    } else if (json.Contains("\"t\":\"error\"")) {
        // 错误事件：降级为黄色
        SetLinkState("degraded");
    }
}

void WbsBridgeTray::SetSwitchState(bool cam, bool mic, bool spk) {
    cam_on_ = cam;
    mic_on_ = mic;
    spk_on_ = spk;
}

/* ------------------------------------------------------------------ */
/* 应用                                                                */
/* ------------------------------------------------------------------ */

wxIMPLEMENT_APP(WbsBridgeApp);

bool WbsBridgeApp::OnInit() {
    if (!wxApp::OnInit()) return false;

    SetAppName("WbsBridge");
    SetVendorName("WBS");

    // 单实例互斥体：第二个进程直接提醒并退出
    // TODO(win): CreateMutexW(L"WbsBridge.SingleInstance") 判 ERROR_ALREADY_EXISTS
    //            stub 环境下跳过

    if (!InitCore()) {
        wxMessageBox("核心库初始化失败，请检查 wbscore 依赖。",
                     "WBS Bridge", wxOK | wxICON_ERROR);
        return false;
    }

    // 主面板（初始隐藏，托盘常驻）
    MainPanel* panel = new MainPanel(nullptr, this);
    main_panel_ = panel;

    // 复查修复 2026-12-19：核心事件投递到 app 对象，但旧版从未绑定
    // wxEVT_WBS_EVENT 处理器 → 所有事件被静默丢弃，UI 永不更新。
    Bind(wxEVT_WBS_EVENT, &WbsBridgeApp::OnWbsEvent, this);

    // 托盘
    tray_icon_ = new WbsBridgeTray(this);

    panel->Show(false);
    return true;
}

int WbsBridgeApp::OnExit() {
    ShutdownCore();
    if (tray_icon_) {
        tray_icon_->RemoveIcon();
        delete tray_icon_;
        tray_icon_ = nullptr;
    }
    return wxApp::OnExit();
}

bool WbsBridgeApp::InitCore() {
    // C5 配置：端点名走 config（C6），不硬编码进核心
    const char* cfg =
        "{\"adb_path\":\"adb.exe\",\"port\":27183,"
        "\"mic_endpoint\":\"VoiceMeeter Input\","
        "\"spk_endpoint\":\"VoiceMeeter Aux Input\","
        "\"video_shm_prefix\":\"WBSBridge.Video\"}";

    core_handle_ = wbs_core_create(cfg);
    if (!core_handle_) return false;

    // 回调注册：核心线程调用，仅打包 JSON 进事件，不碰 UI
    wbs_core_set_callback(core_handle_, &WbsBridgeApp::CoreEventCallback, this);

    if (wbs_core_start(core_handle_) != WBS_OK) {
        wbs_core_destroy(core_handle_);
        core_handle_ = nullptr;
        return false;
    }
    return true;
}

void WbsBridgeApp::ShutdownCore() {
    if (core_handle_) {
        wbs_core_stop(core_handle_);
        wbs_core_destroy(core_handle_);
        core_handle_ = nullptr;
    }
}

void WbsBridgeApp::ShutdownCorePublic() {
    ShutdownCore();
}

/* 核心线程回调：只允许做「拷贝字符串 + 投递事件」 */
void WbsBridgeApp::CoreEventCallback(void* user, const char* json) {
    WbsBridgeApp* self = static_cast<WbsBridgeApp*>(user);
    if (!self || !json) return;

    wxCommandEvent* evt = new wxCommandEvent(wxEVT_WBS_EVENT);
    evt->SetString(wxString::FromUTF8(json));
    wxQueueEvent(self, evt);   // 线程安全：由主循环派发到 OnWbsEvent
}

void WbsBridgeApp::OnWbsEvent(wxCommandEvent& evt) {
    if (main_panel_) main_panel_->OnCoreEvent(evt.GetString());
    if (tray_icon_)  tray_icon_->OnCoreEventJson(evt.GetString());
}

void WbsBridgeApp::ShowMainFrame() {
    if (!main_panel_) return;
    main_panel_->Show(true);
    main_panel_->Raise();
    main_panel_->RequestUserAttention();
}

/* ---- 三开关（托盘菜单入口；面板内也走同一路径） ---- */

static void send_switch_cmd(void* h, const char* key, bool on) {
    char buf[128];
    std::snprintf(buf, sizeof(buf),
                  "{\"t\":\"set_switch\",\"%s\":%s}",
                  key, on ? "true" : "false");
    wbs_core_cmd(h, buf);
}

void WbsBridgeApp::ToggleCamera() {
    if (!core_handle_ || !main_panel_) return;
    bool next = !main_panel_->cam_on();
    send_switch_cmd(core_handle_, "cam", next);
}

void WbsBridgeApp::ToggleMicrophone() {
    if (!core_handle_ || !main_panel_) return;
    bool next = !main_panel_->mic_on();
    send_switch_cmd(core_handle_, "mic", next);
}

void WbsBridgeApp::ToggleSpeaker() {
    if (!core_handle_ || !main_panel_) return;
    bool next = !main_panel_->spk_on();
    send_switch_cmd(core_handle_, "spk", next);
}

void* WbsBridgeApp::core_handle() const { return core_handle_; }
