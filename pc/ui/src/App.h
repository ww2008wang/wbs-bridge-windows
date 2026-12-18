/**
 * @file App.h
 * @brief WbsBridge wxWidgets 应用入口 + 托盘图标
 *
 * 单实例（互斥体），手动启动，无开机自启。
 * 托盘四色图标：灰(未连接) / 绿(USB) / 蓝(WiFi) / 黄(降级)
 * 右键菜单：状态行 | 摄像头开关 | 麦克风开关 | 扬声器开关 | 打开面板 | 退出
 *
 * 核心回调通过 wxQueueEvent 安全 marshal 到 UI 线程。
 */

#pragma once

#include <wx/wx.h>
#include <wx/taskbar.h>

// ---- 前向声明 ----
class MainPanel;
class WbsBridgeTray;   // 复查修复 2026-12-19：tray_icon_ 需用派生类型

// ---- 自定义事件（核心线程 → UI 线程） ----
wxDECLARE_EVENT(wxEVT_WBS_EVENT, wxCommandEvent);

// ---- 应用类 ----
class WbsBridgeApp : public wxApp {
public:
    bool OnInit() override;
    int  OnExit() override;

    /** 由 wxEVT_WBS_EVENT 处理（UI 线程） */
    void OnWbsEvent(wxCommandEvent& evt);

    void ShowMainFrame();
    void ToggleCamera();
    void ToggleMicrophone();
    void ToggleSpeaker();

    /** 托盘「退出」调用：停核心 */
    void ShutdownCorePublic();

    /** 面板调用：取核心句柄发 cmd */
    void* core_handle() const;

private:
    void*         core_handle_ = nullptr;
    MainPanel*    main_panel_  = nullptr;
    // 复查修复 2026-12-19：旧版声明为基类 wxTaskBarIcon*，
    // 调用 OnCoreEventJson() 编译不过；改派生类型
    WbsBridgeTray* tray_icon_  = nullptr;

    bool InitCore();
    void ShutdownCore();

    /** 核心线程回调（C5），只投递事件不碰 UI */
    static void CoreEventCallback(void* user, const char* json);
};

// ---- 托盘类 ----
class WbsBridgeTray : public wxTaskBarIcon {
public:
    explicit WbsBridgeTray(WbsBridgeApp* app);
    wxMenu* CreatePopupMenu() override;

    /** 更新图标颜色（灰/绿/蓝/黄） */
    void SetLinkState(const wxString& link);

    /** 由 App::OnWbsEvent 转发：解析事件 JSON 同步开关勾选与图标 */
    void OnCoreEventJson(const wxString& json);

    /** 面板同步过来的开关状态 */
    void SetSwitchState(bool cam, bool mic, bool spk);

private:
    WbsBridgeApp* app_;
    wxString current_link_ = "offline";
    bool cam_on_ = true;
    bool mic_on_ = true;
    bool spk_on_ = true;

    void OnLeftDClick(wxTaskBarIconEvent&);

    wxDECLARE_EVENT_TABLE();
};
