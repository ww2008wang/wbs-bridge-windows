/**
 * @file MainPanel.cpp
 * @brief WBS Bridge 主面板实现 —— TECH_DESIGN §5.1 线框图
 *
 * 原生简洁风格；所有指令经 C5 cmd_json，所有状态来自 C5 事件 JSON。
 * 未连接时三卡置灰但开关可预置（先缓存，HELLO 后核心会下发 set_switch）。
 */

#include "MainPanel.h"
#include "App.h"

#include <wx/sizer.h>
#include <wx/statline.h>
#include <wx/tglbtn.h>

extern "C" {
#include "wbscore.h"
}

#include <cstdio>

/* ------------------------------------------------------------------ */
/* 事件表                                                              */
/* ------------------------------------------------------------------ */

enum {
    ID_CAM_SWITCH = wxID_HIGHEST + 100,
    ID_MIC_SWITCH,
    ID_SPK_SWITCH,
    ID_LENS_CHOICE,
    ID_RES_CHOICE,
    ID_FPS_CHOICE,
    ID_WIFI_SCAN,
    ID_WIFI_CONNECT,
    ID_RESTORE_DEFAULT,
    ID_OPEN_LOG,
    ID_PREVIEW_TOGGLE,
    ID_TOAST_TIMER,
    ID_PREVIEW_TIMER,
};

wxBEGIN_EVENT_TABLE(MainPanel, wxFrame)
    EVT_CLOSE(MainPanel::OnClose)
    EVT_TOGGLEBUTTON(ID_CAM_SWITCH, MainPanel::OnCamToggle)
    EVT_TOGGLEBUTTON(ID_MIC_SWITCH, MainPanel::OnMicToggle)
    EVT_TOGGLEBUTTON(ID_SPK_SWITCH, MainPanel::OnSpkToggle)
    EVT_CHOICE(ID_LENS_CHOICE, MainPanel::OnLensChoice)
    EVT_CHOICE(ID_RES_CHOICE, MainPanel::OnResChoice)
    EVT_CHOICE(ID_FPS_CHOICE, MainPanel::OnFpsChoice)
    EVT_BUTTON(ID_WIFI_SCAN, MainPanel::OnWifiScan)
    EVT_BUTTON(ID_WIFI_CONNECT, MainPanel::OnWifiConnect)
    EVT_BUTTON(ID_RESTORE_DEFAULT, MainPanel::OnRestoreDefault)
    EVT_BUTTON(ID_OPEN_LOG, MainPanel::OnOpenLog)
    EVT_BUTTON(ID_PREVIEW_TOGGLE, MainPanel::OnPreviewToggle)
    EVT_TIMER(ID_TOAST_TIMER, MainPanel::OnToastTimer)
    EVT_TIMER(ID_PREVIEW_TIMER, MainPanel::OnPreviewTimer)
wxEND_EVENT_TABLE()

/* ------------------------------------------------------------------ */
/* 构造                                                                */
/* ------------------------------------------------------------------ */

MainPanel::MainPanel(wxWindow* parent, WbsBridgeApp* app)
    : wxFrame(parent, wxID_ANY, "WBS Bridge",
              wxDefaultPosition, wxSize(560, 680),
              wxDEFAULT_FRAME_STYLE & ~wxMAXIMIZE_BOX & ~wxRESIZE_BORDER)
    , app_(app)
    , toast_timer_(this, ID_TOAST_TIMER)
    , preview_timer_(this, ID_PREVIEW_TIMER) {

    wxBoxSizer* root = new wxBoxSizer(wxVERTICAL);

    root->Add(BuildStatusBar(this), 0, wxEXPAND | wxALL, 8);
    root->Add(BuildCameraCard(this), 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, 8);
    root->Add(BuildMicCard(this), 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, 8);
    root->Add(BuildSpkCard(this), 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, 8);
    root->Add(BuildWifiRow(this), 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, 8);
    root->Add(BuildSettingsRow(this), 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, 8);

    SetSizer(root);
    Layout();
    CentreOnScreen();

    // 初始态：未连接 → 三卡置灰
    ApplyState("offline", "", 0, 0);
    SetCardsEnabled(false);
}

/* ------------------------------------------------------------------ */
/* UI 构建                                                             */
/* ------------------------------------------------------------------ */

wxWindow* MainPanel::BuildStatusBar(wxWindow* parent) {
    wxPanel* p = new wxPanel(parent, wxID_ANY);
    wxBoxSizer* s = new wxBoxSizer(wxHORIZONTAL);

    status_dot_  = new wxStaticText(p, wxID_ANY, "●");
    status_dot_->SetForegroundColour(wxColour(149, 165, 166)); // 灰
    status_text_ = new wxStaticText(p, wxID_ANY, "未连接 · 等待设备");
    latency_text_ = new wxStaticText(p, wxID_ANY, "视频 --ms / 音频 --ms");

    s->Add(status_dot_, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 4);
    s->Add(status_text_, 1, wxALIGN_CENTER_VERTICAL);
    s->Add(latency_text_, 0, wxALIGN_CENTER_VERTICAL);

    p->SetSizer(s);
    return p;
}

wxWindow* MainPanel::BuildCameraCard(wxWindow* parent) {
    cam_card_ = new wxPanel(parent, wxID_ANY);
    wxBoxSizer* s = new wxBoxSizer(wxVERTICAL);

    // 标题行：📷 摄像头 + 开关
    wxBoxSizer* title = new wxBoxSizer(wxHORIZONTAL);
    title->Add(new wxStaticText(cam_card_, wxID_ANY, "📷 摄像头"),
               1, wxALIGN_CENTER_VERTICAL);
    cam_switch_ = new wxToggleButton(cam_card_, ID_CAM_SWITCH, "开");
    cam_switch_->SetValue(true);
    title->Add(cam_switch_, 0);
    s->Add(title, 0, wxEXPAND | wxALL, 6);

    // 控制行：镜头 / 分辨率 / 帧率
    wxFlexGridSizer* grid = new wxFlexGridSizer(3, 2, 4, 8);
    grid->AddGrowableCol(1);

    grid->Add(new wxStaticText(cam_card_, wxID_ANY, "镜头"),
              0, wxALIGN_CENTER_VERTICAL);
    lens_choice_ = new wxChoice(cam_card_, ID_LENS_CHOICE);
    lens_choice_->Append("后置主摄");
    lens_choice_->Append("前置主摄");
    lens_choice_->SetSelection(0);
    grid->Add(lens_choice_, 1, wxEXPAND);

    grid->Add(new wxStaticText(cam_card_, wxID_ANY, "分辨率"),
              0, wxALIGN_CENTER_VERTICAL);
    res_choice_ = new wxChoice(cam_card_, ID_RES_CHOICE);
    res_choice_->Append("1080p (1920×1080)");
    res_choice_->Append("720p (1280×720)");
    res_choice_->Append("480p (640×480)");
    res_choice_->SetSelection(0);
    grid->Add(res_choice_, 1, wxEXPAND);

    grid->Add(new wxStaticText(cam_card_, wxID_ANY, "帧率"),
              0, wxALIGN_CENTER_VERTICAL);
    fps_choice_ = new wxChoice(cam_card_, ID_FPS_CHOICE);
    fps_choice_->Append("30");
    fps_choice_->Append("15");
    fps_choice_->SetSelection(0);
    grid->Add(fps_choice_, 1, wxEXPAND);

    s->Add(grid, 0, wxEXPAND | wxLEFT | wxRIGHT, 6);

    // 可折叠预览（≤15fps）
    preview_pane_ = new wxCollapsiblePane(cam_card_, ID_PREVIEW_TOGGLE,
                                          "实时预览");
    wxWindow* inner = preview_pane_->GetPane();
    wxSizer* inner_sz = new wxBoxSizer(wxVERTICAL);
    preview_area_ = new wxPanel(inner, wxID_ANY, wxDefaultPosition,
                                wxSize(-1, 120));
    preview_area_->SetBackgroundColour(wxColour(30, 30, 30));
    inner_sz->Add(preview_area_, 1, wxEXPAND | wxALL, 4);
    inner->SetSizer(inner_sz);
    s->Add(preview_pane_, 0, wxEXPAND | wxALL, 6);

    // 虚拟设备名 + 推流状态
    cam_device_text_ = new wxStaticText(cam_card_, wxID_ANY,
                                        "虚拟设备：WBS 摄像头·后置");
    cam_state_text_  = new wxStaticText(cam_card_, wxID_ANY,
                                        "状态：待机");
    s->Add(cam_device_text_, 0, wxLEFT | wxRIGHT, 10);
    s->Add(cam_state_text_, 0, wxLEFT | wxRIGHT | wxBOTTOM, 10);

    cam_card_->SetSizer(s);
    return cam_card_;
}

wxWindow* MainPanel::BuildMicCard(wxWindow* parent) {
    mic_card_ = new wxPanel(parent, wxID_ANY);
    wxBoxSizer* s = new wxBoxSizer(wxVERTICAL);

    wxBoxSizer* title = new wxBoxSizer(wxHORIZONTAL);
    title->Add(new wxStaticText(mic_card_, wxID_ANY, "🎤 麦克风"),
               1, wxALIGN_CENTER_VERTICAL);
    mic_switch_ = new wxToggleButton(mic_card_, ID_MIC_SWITCH, "开");
    mic_switch_->SetValue(true);
    title->Add(mic_switch_, 0);
    s->Add(title, 0, wxEXPAND | wxALL, 6);

    // 电平条
    wxBoxSizer* level_row = new wxBoxSizer(wxHORIZONTAL);
    level_row->Add(new wxStaticText(mic_card_, wxID_ANY, "电平"),
                   0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 8);
    mic_level_ = new wxGauge(mic_card_, wxID_ANY, 100, wxDefaultPosition,
                             wxSize(-1, 14));
    level_row->Add(mic_level_, 1, wxALIGN_CENTER_VERTICAL);
    s->Add(level_row, 0, wxEXPAND | wxLEFT | wxRIGHT, 6);

    mic_aec_text_ = new wxStaticText(mic_card_, wxID_ANY,
                                     "AEC：已开启（手机硬件）");
    mic_device_text_ = new wxStaticText(mic_card_, wxID_ANY,
        "虚拟设备：VoiceMeeter Output（手机麦克风）");
    s->Add(mic_aec_text_, 0, wxALL, 6);
    s->Add(mic_device_text_, 0, wxLEFT | wxRIGHT | wxBOTTOM, 6);

    mic_card_->SetSizer(s);
    return mic_card_;
}

wxWindow* MainPanel::BuildSpkCard(wxWindow* parent) {
    spk_card_ = new wxPanel(parent, wxID_ANY);
    wxBoxSizer* s = new wxBoxSizer(wxVERTICAL);

    wxBoxSizer* title = new wxBoxSizer(wxHORIZONTAL);
    title->Add(new wxStaticText(spk_card_, wxID_ANY, "🔊 扬声器"),
               1, wxALIGN_CENTER_VERTICAL);
    spk_switch_ = new wxToggleButton(spk_card_, ID_SPK_SWITCH, "开");
    spk_switch_->SetValue(true);
    title->Add(spk_switch_, 0);
    s->Add(title, 0, wxEXPAND | wxALL, 6);

    spk_takeover_text_ = new wxStaticText(spk_card_, wxID_ANY,
                                          "未接管默认播放");

    wxBoxSizer* level_row = new wxBoxSizer(wxHORIZONTAL);
    level_row->Add(new wxStaticText(spk_card_, wxID_ANY, "电平"),
                   0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 8);
    spk_level_ = new wxGauge(spk_card_, wxID_ANY, 100, wxDefaultPosition,
                             wxSize(-1, 14));
    level_row->Add(spk_level_, 1, wxALIGN_CENTER_VERTICAL);

    spk_drift_text_ = new wxStaticText(spk_card_, wxID_ANY,
                                       "音画漂移 --ms");
    restore_btn_ = new wxButton(spk_card_, ID_RESTORE_DEFAULT,
                                "立即恢复系统默认设备");

    s->Add(spk_takeover_text_, 0, wxLEFT | wxRIGHT, 6);
    s->Add(level_row, 0, wxEXPAND | wxALL, 6);
    s->Add(spk_drift_text_, 0, wxLEFT | wxRIGHT, 6);
    s->Add(restore_btn_, 0, wxALL, 6);

    spk_card_->SetSizer(s);
    return spk_card_;
}

wxWindow* MainPanel::BuildWifiRow(wxWindow* parent) {
    wxPanel* p = new wxPanel(parent, wxID_ANY);
    wxBoxSizer* s = new wxBoxSizer(wxHORIZONTAL);

    s->Add(new wxStaticText(p, wxID_ANY, "WiFi 备用："),
           0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 4);
    wifi_scan_btn_ = new wxButton(p, ID_WIFI_SCAN, "扫描");
    wifi_ip_text_  = new wxTextCtrl(p, wxID_ANY, "192.168.1.2 : 27183",
                                    wxDefaultPosition, wxSize(180, -1));
    wifi_connect_btn_ = new wxButton(p, ID_WIFI_CONNECT, "连接");

    s->Add(wifi_scan_btn_, 0, wxRIGHT, 4);
    s->Add(wifi_ip_text_, 1, wxRIGHT, 4);
    s->Add(wifi_connect_btn_, 0);

    p->SetSizer(s);
    return p;
}

wxWindow* MainPanel::BuildSettingsRow(wxWindow* parent) {
    wxPanel* p = new wxPanel(parent, wxID_ANY);
    wxBoxSizer* s = new wxBoxSizer(wxHORIZONTAL);

    minimize_chk_ = new wxCheckBox(p, wxID_ANY, "最小化到托盘");
    minimize_chk_->SetValue(true);
    log_btn_ = new wxButton(p, ID_OPEN_LOG, "打开日志");

    // 错误条（红字，默认隐藏）
    error_text_ = new wxStaticText(p, wxID_ANY, "");
    error_text_->SetForegroundColour(wxColour(231, 76, 60));
    error_text_->Hide();

    s->Add(minimize_chk_, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 12);
    s->Add(log_btn_, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 12);
    s->Add(error_text_, 1, wxALIGN_CENTER_VERTICAL);

    p->SetSizer(s);
    return p;
}

/* ------------------------------------------------------------------ */
/* 指令发送（C5）                                                      */
/* ------------------------------------------------------------------ */

void MainPanel::SendCmd(const wxString& json) {
    void* h = app_->core_handle();
    if (!h) return;
    wbs_core_cmd(h, json.ToUTF8().data());
}

void MainPanel::SendSwitch(const char* key, bool on) {
    // 复查修复 2026-12-19：C2.3 set_switch 是三键全量语义，
    // 旧版只发单键 → 真实核心把缺省键按 false 处理，切一个开关会误关另两个。
    // 现按当前状态合成全量三元组（key/on 已先行更新成员，直接读即可）。
    (void)key; (void)on;
    char buf[160];
    std::snprintf(buf, sizeof(buf),
                  "{\"t\":\"set_switch\",\"cam\":%s,\"mic\":%s,\"spk\":%s}",
                  cam_on_ ? "true" : "false",
                  mic_on_ ? "true" : "false",
                  spk_on_ ? "true" : "false");
    SendCmd(wxString::FromUTF8(buf));
}

void MainPanel::SendSetLens(const wxString& id) {
    SendCmd(wxString::Format("{\"t\":\"set_lens\",\"id\":\"%s\"}", id));
}

void MainPanel::SendSetVideo(int w, int h, int fps, int bitrate_kbps) {
    SendCmd(wxString::Format(
        "{\"t\":\"set_video\",\"w\":%d,\"h\":%d,\"fps\":%d,"
        "\"bitrate_kbps\":%d}", w, h, fps, bitrate_kbps));
}

/* ------------------------------------------------------------------ */
/* UI 事件                                                             */
/* ------------------------------------------------------------------ */

void MainPanel::OnClose(wxCloseEvent&) {
    // 关面板 ≠ 退出：勾选最小化到托盘则隐藏，否则真退出
    if (minimize_chk_->GetValue()) {
        Hide();
    } else {
        app_->ShutdownCorePublic();
        Destroy();
        wxTheApp->ExitMainLoop();
    }
}

void MainPanel::OnCamToggle(wxCommandEvent&) {
    cam_on_ = cam_switch_->GetValue();
    cam_switch_->SetLabel(cam_on_ ? "开" : "关");
    SendSwitch("cam", cam_on_);
}

void MainPanel::OnMicToggle(wxCommandEvent&) {
    mic_on_ = mic_switch_->GetValue();
    mic_switch_->SetLabel(mic_on_ ? "开" : "关");
    SendSwitch("mic", mic_on_);
}

void MainPanel::OnSpkToggle(wxCommandEvent&) {
    spk_on_ = spk_switch_->GetValue();
    spk_switch_->SetLabel(spk_on_ ? "开" : "关");
    SendSwitch("spk", spk_on_);
}

void MainPanel::OnLensChoice(wxCommandEvent&) {
    const int sel = lens_choice_->GetSelection();
    // C1：镜头 id 与 hello.lenses 对齐（stub 固定 "0"/"1"）
    SendSetLens(sel == 1 ? "1" : "0");
    cam_device_text_->SetLabel(
        sel == 1 ? "虚拟设备：WBS 摄像头·前置"
                 : "虚拟设备：WBS 摄像头·后置");
}

void MainPanel::OnResChoice(wxCommandEvent&) {
    ApplyVideoChoice();   // 复查修复：与 fps 下拉共用同一入口
}

void MainPanel::OnFpsChoice(wxCommandEvent&) {
    // 复查修复 2026-12-19：旧版 new wxCommandEvent() 泄漏；
    // 抽公共入口，两个下拉共用
    ApplyVideoChoice();
}

void MainPanel::ApplyVideoChoice() {
    const int sel = res_choice_->GetSelection();
    int w = 1920, h = 1080;
    if (sel == 1) { w = 1280; h = 720; }
    else if (sel == 2) { w = 640; h = 480; }
    const int fps = (fps_choice_->GetSelection() == 1) ? 15 : 30;
    // CONTRACTS C2.3 默认 6000kbps；720p 用 3000，480p 用 1500
    const int kbps = (h >= 1080) ? 6000 : (h >= 720 ? 3000 : 1500);
    SendSetVideo(w, h, fps, kbps);
}

void MainPanel::OnWifiScan(wxCommandEvent&) {
    SendCmd("{\"t\":\"wifi_scan\"}");
    ShowToast("正在扫描局域网设备…");
}

void MainPanel::OnWifiConnect(wxCommandEvent&) {
    // 解析 "IP : port"
    wxString text = wifi_ip_text_->GetValue();
    wxString ip = text.BeforeFirst(':').Trim(true).Trim(false);
    wxString port_s = text.AfterFirst(':').Trim(true).Trim(false);
    long port = 27183;
    if (!port_s.empty()) port_s.ToLong(&port);
    if (ip.empty()) {
        ShowToast("请输入 IP 地址");
        return;
    }
    SendCmd(wxString::Format(
        "{\"t\":\"wifi_connect\",\"ip\":\"%s\",\"port\":%ld}", ip, port));
    ShowToast("正在连接 " + ip + " …");
}

void MainPanel::OnRestoreDefault(wxCommandEvent&) {
    SendCmd("{\"t\":\"restore_default\"}");
    ShowToast("已请求恢复系统默认播放设备");
}

void MainPanel::OnOpenLog(wxCommandEvent&) {
    // TODO(win): 打开 %LOCALAPPDATA%\WbsBridge\logs 目录
    ShowToast("日志目录：%%LOCALAPPDATA%%\\WbsBridge\\logs");
}

void MainPanel::OnPreviewToggle(wxCommandEvent&) {
    if (preview_pane_->IsExpanded()) {
        // 展开 → 启动 ≤15fps 刷新
        preview_timer_.Start(66); // ~15fps
    } else {
        preview_timer_.Stop();
    }
}

void MainPanel::OnPreviewTimer(wxTimerEvent&) {
    // 开发期占位：真实帧来自 BLOCK-04 共享内存（联调后接入）
    // TODO(win): 读 WBSBridge.Video.{slot}.Ring → swscale 转 RGB → Blit
    if (!preview_area_) return;
    preview_area_->Refresh(false);
}

void MainPanel::OnToastTimer(wxTimerEvent&) {
    if (toast_) {
        toast_->Destroy();
        toast_ = nullptr;
    }
}

/* ------------------------------------------------------------------ */
/* 状态应用（来自 C5 事件 JSON）                                        */
/* ------------------------------------------------------------------ */

void MainPanel::OnCoreEvent(const wxString& json) {
    if (json.Contains("\"t\":\"state\"")) {
        // 提取字段（stub 事件字段顺序固定，联调时换真 JSON 解析）
        wxString link = "offline";
        if (json.Contains("\"link\":\"usb\"")) link = "usb";
        else if (json.Contains("\"link\":\"wifi\"")) link = "wifi";

        int vms = 0, ams = 0;
        long v = 0;
        wxString tmp;
        if (json.Contains("\"video_ms\":")) {
            tmp = json.AfterFirst('\"');
            size_t pos = json.Find("\"video_ms\":") + 11;
            wxString num = json.Mid(pos).BeforeFirst(',').BeforeFirst('}');
            if (num.ToLong(&v)) vms = static_cast<int>(v);
        }
        if (json.Contains("\"audio_ms\":")) {
            size_t pos = json.Find("\"audio_ms\":") + 11;
            wxString num = json.Mid(pos).BeforeFirst(',').BeforeFirst('}');
            if (num.ToLong(&v)) ams = static_cast<int>(v);
        }

        wxString device;
        if (json.Contains("\"device\":\"")) {
            size_t pos = json.Find("\"device\":\"") + 10;
            device = json.Mid(pos).BeforeFirst('\"');
        }
        ApplyState(link, device, vms, ams);
    }
    else if (json.Contains("\"t\":\"switch\"")) {
        ApplySwitch(json.Contains("\"cam\":true"),
                    json.Contains("\"mic\":true"),
                    json.Contains("\"spk\":true"));
    }
    else if (json.Contains("\"t\":\"stats\"")) {
        double enc = 0, kbps = 0, fps = 0, thermal = 0, buffer_ms = 0;
        // 开发期简化：只更新推流状态文案
        cam_state_text_->SetLabel("状态：推流中");
        (void)enc; (void)kbps; (void)fps; (void)thermal; (void)buffer_ms;
    }
    else if (json.Contains("\"t\":\"takeover\"")) {
        bool on = json.Contains("\"on\":true");
        wxString prev;
        if (json.Contains("\"prev\":\"")) {
            size_t pos = json.Find("\"prev\":\"") + 8;
            prev = json.Mid(pos).BeforeFirst('\"');
        }
        ApplyTakeover(on, prev);
    }
    else if (json.Contains("\"t\":\"error\"")) {
        wxString code, msg, hint;
        if (json.Contains("\"code\":\"")) {
            size_t pos = json.Find("\"code\":\"") + 8;
            code = json.Mid(pos).BeforeFirst('\"');
        }
        if (json.Contains("\"msg\":\"")) {
            size_t pos = json.Find("\"msg\":\"") + 7;
            msg = json.Mid(pos).BeforeFirst('\"');
        }
        if (json.Contains("\"hint\":\"")) {
            size_t pos = json.Find("\"hint\":\"") + 8;
            hint = json.Mid(pos).BeforeFirst('\"');
        }
        ApplyError(code, msg, hint);
    }
    else if (json.Contains("\"t\":\"lenses\"")) {
        ApplyLenses(json);
    }
}

void MainPanel::ApplyState(const wxString& link, const wxString& device,
                           int video_ms, int audio_ms) {
    connected_ = (link == "usb" || link == "wifi");

    wxColour dot = connected_
        ? (link == "usb" ? wxColour(46, 204, 113) : wxColour(52, 152, 219))
        : wxColour(149, 165, 166);
    status_dot_->SetForegroundColour(dot);

    if (connected_) {
        status_text_->SetLabel(wxString::Format(
            "%s 已连接%s", link == "usb" ? "USB" : "WiFi",
            device.empty() ? "" : (" · " + device)));
        latency_text_->SetLabel(
            wxString::Format("视频 %dms / 音频 %dms", video_ms, audio_ms));
    } else {
        status_text_->SetLabel("未连接 · 等待设备");
        latency_text_->SetLabel("视频 --ms / 音频 --ms");
    }

    SetCardsEnabled(connected_);
}

void MainPanel::ApplySwitch(bool cam, bool mic, bool spk) {
    cam_on_ = cam;
    mic_on_ = mic;
    spk_on_ = spk;
    cam_switch_->SetValue(cam);
    cam_switch_->SetLabel(cam ? "开" : "关");
    mic_switch_->SetValue(mic);
    mic_switch_->SetLabel(mic ? "开" : "关");
    spk_switch_->SetValue(spk);
    spk_switch_->SetLabel(spk ? "开" : "关");
}

void MainPanel::ApplyStats(double, double, double, double, double) {
    // 由事件分支直接处理（开发期简化）
}

void MainPanel::ApplyLenses(const wxString& json) {
    // 解析 "name":"..." 序列填镜头下拉；stub 阶段保持默认两项
    (void)json;
    // TODO: 真 JSON 解析后 lens_choice_->Clear() + Append 每项
}

void MainPanel::ApplyTakeover(bool on, const wxString& prev) {
    spk_takeover_text_->SetLabel(
        on ? wxString::Format("已接管默认播放 → 手机扬声器（原：%s）", prev)
           : wxString("未接管默认播放"));
    if (on) ShowToast("已接管系统默认播放设备");
    else    ShowToast("已恢复系统默认播放设备");
}

void MainPanel::ApplyError(const wxString& code, const wxString& msg,
                           const wxString& hint) {
    wxString text = wxString::Format("[%s] %s", code, msg);
    if (!hint.empty()) text += " · " + hint;
    error_text_->SetLabel(text);
    error_text_->Show();
    Layout();
}

void MainPanel::SetCardsEnabled(bool enabled) {
    // 未连接：三卡置灰但开关可预置（需求 F8 + §5.1 交互规则）
    // 复查修复 2026-12-19：旧版整卡 Enable(false) 后再对开关 Enable(true)——
    // wxWidgets 中父容器禁用会级联禁死全部子控件，子控件单独 Enable
    // 无法越过父级，导致"开关可预置"失效。改为逐控件禁用、跳过三个开关。
    auto toggle_tree = [enabled](wxWindow* root,
                                 const std::vector<wxWindow*>& keep) {
        // 递归遍历子窗口，除 keep 列表外全部置灰
        std::function<void(wxWindow*)> walk = [&](wxWindow* w) {
            for (wxWindow* child = w->GetFirstChild(); child;
                 child = child->GetNextSibling()) {
                bool exempt = false;
                for (auto* k : keep) {
                    if (child == k) { exempt = true; break; }
                }
                if (!exempt) child->Enable(enabled);
                walk(child);
            }
        };
        walk(root);
    };

    const std::vector<wxWindow*> keep = { cam_switch_, mic_switch_, spk_switch_ };
    toggle_tree(cam_card_, keep);
    toggle_tree(mic_card_, keep);
    toggle_tree(spk_card_, keep);

    // 开关本身恒可用，且视觉上不置灰
    cam_switch_->Enable(true);
    mic_switch_->Enable(true);
    spk_switch_->Enable(true);
}

void MainPanel::ShowToast(const wxString& text) {
    if (toast_) {
        toast_->Destroy();
        toast_ = nullptr;
    }
    // 简化 toast：面板底部临时提示条
    toast_ = new wxStaticText(this, wxID_ANY, text);
    toast_->SetBackgroundColour(wxColour(52, 73, 94));
    toast_->SetForegroundColour(*wxWHITE);
    toast_->SetPosition(wxPoint(20, GetClientSize().GetHeight() - 36));
    toast_->Raise();
    toast_timer_.StartOnce(2500);
}
