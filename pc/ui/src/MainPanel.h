/**
 * @file MainPanel.h
 * @brief WBS Bridge 主面板 —— TECH_DESIGN §5.1 线框图实现
 *
 * 布局（约 560×680，原生简洁风格）：
 *   ┌ 状态栏：● 连接方式 · 设备名 · 视频/音频延迟
 *   ├ 📷 摄像头卡片：开关 / 镜头下拉 / 分辨率下拉 / 帧率下拉 /
 *   │                可折叠实时预览（≤15fps）/ 虚拟设备名 / 推流状态
 *   ├ 🎤 麦克风卡片：开关 / 电平条 / AEC 状态 / 虚拟设备映射文案
 *   ├ 🔊 扬声器卡片：开关 / 接管状态 / 电平条 / 音画漂移 /
 *   │                「立即恢复系统默认设备」按钮
 *   ├ WiFi 备用区：[扫描] [IP:端口输入] [连接]
 *   └ 设置行：☑最小化到托盘 [打开日志]
 *
 * 交互规则：
 *   - 关面板 ≠ 退出（Hide，托盘常驻）
 *   - 未连接：三卡置灰但开关可预置（C5 cmd 先行缓存，连上后下发）
 *   - 接管/恢复 toast；异常红字 + 处置建议（C5 error 事件）
 *   - 所有指令经 wbs_core_cmd（C5），所有状态来自 C5 事件 JSON
 */

#pragma once

#include <wx/wx.h>
#include <wx/gauge.h>
#include <wx/collpane.h>
#include <wx/timer.h>
#include <wx/tglbtn.h>

#include <functional>
#include <vector>

class WbsBridgeApp;

class MainPanel : public wxFrame {
public:
    MainPanel(wxWindow* parent, WbsBridgeApp* app);

    /** C5 事件入口（UI 线程，由 App::OnWbsEvent 转发） */
    void OnCoreEvent(const wxString& json);

    /** 当前三开关状态（托盘读取，用于取反） */
    bool cam_on() const { return cam_on_; }
    bool mic_on() const { return mic_on_; }
    bool spk_on() const { return spk_on_; }

private:
    /* ---- 构建 UI ---- */
    wxWindow* BuildStatusBar(wxWindow* parent);
    wxWindow* BuildCameraCard(wxWindow* parent);
    wxWindow* BuildMicCard(wxWindow* parent);
    wxWindow* BuildSpkCard(wxWindow* parent);
    wxWindow* BuildWifiRow(wxWindow* parent);
    wxWindow* BuildSettingsRow(wxWindow* parent);

    /* ---- 状态应用 ---- */
    void ApplyState(const wxString& link, const wxString& device,
                    int video_ms, int audio_ms);
    void ApplySwitch(bool cam, bool mic, bool spk);
    void ApplyStats(double enc_ms, double bitrate_kbps, double fps,
                    double thermal, double buffer_ms);
    void ApplyLenses(const wxString& json);
    void ApplyTakeover(bool on, const wxString& prev);
    void ApplyError(const wxString& code, const wxString& msg,
                    const wxString& hint);

    void SetCardsEnabled(bool enabled);
    void ShowToast(const wxString& text);

    /* ---- 指令发送（全部走 C5 cmd_json） ---- */
    void SendCmd(const wxString& json);
    void SendSwitch(const char* key, bool on);
    void SendSetLens(const wxString& id);
    void SendSetVideo(int w, int h, int fps, int bitrate_kbps);
    void ApplyVideoChoice();   // 分辨率/帧率下拉共用（复查修复 2026-12-19）

    /* ---- 事件处理 ---- */
    void OnClose(wxCloseEvent& evt);
    void OnCamToggle(wxCommandEvent&);
    void OnMicToggle(wxCommandEvent&);
    void OnSpkToggle(wxCommandEvent&);
    void OnLensChoice(wxCommandEvent&);
    void OnResChoice(wxCommandEvent&);
    void OnFpsChoice(wxCommandEvent&);
    void OnWifiScan(wxCommandEvent&);
    void OnWifiConnect(wxCommandEvent&);
    void OnRestoreDefault(wxCommandEvent&);
    void OnOpenLog(wxCommandEvent&);
    void OnPreviewToggle(wxCommandEvent&);
    void OnPreviewTimer(wxTimerEvent&);
    void OnToastTimer(wxTimerEvent&);

    WbsBridgeApp* app_;

    /* ---- 状态栏控件 ---- */
    wxStaticText* status_dot_   = nullptr;
    wxStaticText* status_text_  = nullptr;
    wxStaticText* latency_text_ = nullptr;

    /* ---- 摄像头卡片 ---- */
    wxPanel*      cam_card_     = nullptr;
    wxToggleButton* cam_switch_ = nullptr;
    wxChoice*     lens_choice_  = nullptr;
    wxChoice*     res_choice_   = nullptr;
    wxChoice*     fps_choice_   = nullptr;
    wxCollapsiblePane* preview_pane_ = nullptr;
    wxPanel*      preview_area_ = nullptr;
    wxStaticText* cam_device_text_ = nullptr;
    wxStaticText* cam_state_text_  = nullptr;

    /* ---- 麦克风卡片 ---- */
    wxPanel*      mic_card_     = nullptr;
    wxToggleButton* mic_switch_ = nullptr;
    wxGauge*      mic_level_    = nullptr;
    wxStaticText* mic_aec_text_ = nullptr;
    wxStaticText* mic_device_text_ = nullptr;

    /* ---- 扬声器卡片 ---- */
    wxPanel*      spk_card_     = nullptr;
    wxToggleButton* spk_switch_ = nullptr;
    wxStaticText* spk_takeover_text_ = nullptr;
    wxGauge*      spk_level_    = nullptr;
    wxStaticText* spk_drift_text_ = nullptr;
    wxButton*     restore_btn_  = nullptr;

    /* ---- WiFi 区 ---- */
    wxButton*     wifi_scan_btn_   = nullptr;
    wxTextCtrl*   wifi_ip_text_    = nullptr;
    wxButton*     wifi_connect_btn_ = nullptr;

    /* ---- 设置行 ---- */
    wxCheckBox*   minimize_chk_ = nullptr;
    wxButton*     log_btn_      = nullptr;

    /* ---- 错误条 ---- */
    wxStaticText* error_text_ = nullptr;

    /* ---- 状态 ---- */
    bool cam_on_ = true;
    bool mic_on_ = true;
    bool spk_on_ = true;
    bool connected_ = false;

    /* ---- toast ---- */
    wxStaticText* toast_ = nullptr;
    wxTimer toast_timer_;

    /* ---- 预览（≤15fps 占位刷新；真实帧来自 BLOCK-04 预览通道，
           M0b 联调后接共享内存 RGB 转换） ---- */
    wxTimer preview_timer_;

    wxDECLARE_EVENT_TABLE();
};
