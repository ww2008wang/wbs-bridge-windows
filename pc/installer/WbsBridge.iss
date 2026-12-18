; ============================================================
; WBS Bridge 安装器 — Inno Setup 6
; BLOCK-05 · CONTRACTS C1/C4 · TECH_DESIGN §8（免签名/免测试模式）
;
; 打包内容（M0b 定型后按实际路径调整 Source）：
;   - WbsBridge.exe（BLOCK-05 产物）
;   - wbscam_x86.dll / wbscam_x64.dll（BLOCK-03 产物，pc/out/）
;   - wbscore_cli.exe + wbscore 依赖 DLL（BLOCK-04 产物，可选）
;   - adb 全套 platform-tools（USB 通道）
;   - VoiceMeeterBanana 官方安装包（引导安装，已签名驱动）
;   - FFmpeg LGPL 运行库 DLL
;
; 动作：释放文件 → regsvr32 双位数注册滤镜 → 引导装声卡 →
;       创建快捷方式；不写开机自启（用户确认：手动启动）
; 卸载：反注册滤镜 → 删文件；声卡驱动留给用户自行卸载（提示）
; ============================================================

#define MyAppName "WBS Bridge"
#define MyAppVersion "0.1.0"
#define MyAppPublisher "WBS"
#define MyAppExeName "WbsBridge.exe"

; !! 构建前调整：指向实际产物目录 !!
#define BuildRoot "..\out"
#define PlatformTools "..\third_party\platform-tools"
#define VoiceMeeterSetup "..\third_party\VoiceMeeterBanana_setup.exe"

[Setup]
AppId={{8F1E4C2A-5B7D-4E9F-A3C6-D2B8E1F04A57}
AppName={#MyAppName}
AppVersion={#MyAppVersion}
AppPublisher={#MyAppPublisher}
DefaultDirName={autopf}\WbsBridge
DefaultGroupName={#MyAppName}
; 64 位安装模式：注册表走 64 位视图（滤镜注册双位数都需要）
ArchitecturesInstallIn64BitMode=x64
ArchitecturesAllowed=x64
OutputDir=Output
OutputBaseFilename=WbsBridge-Setup-{#MyAppVersion}
Compression=lzma2/max
SolidCompression=yes
WizardStyle=modern
; 需要管理员权限：regsvr32 写 HKCR + 声卡驱动安装
PrivilegesRequired=admin
PrivilegesRequiredOverridesAllowed=dialog
; 免签名路线：不设置 SignTool（零预算硬约束）
; Win11 Smart App Control 可能拦截未签名 exe → 安装页提示（见下方 CustomMessages）

[Languages]
Name: "chinesesimplified"; MessagesFile: "compiler:Languages\ChineseSimplified.isl"

[Messages]
chinesesimplified.WelcomeLabel2=即将安装 [name/ver] 到您的电脑。%n%n手机变电脑外设：USB 一插，手机就是电脑的摄像头 / 麦克风 / 扬声器。%n%n· 免驱动签名 · 免测试模式 · 双击安装%n%n提示（Win11）：若系统开启 Smart App Control，可能拦截未签名程序，安装完成页会给出检查指引。

[CustomMessages]
VoiceMeeterTask=安装虚拟声卡驱动（VoiceMeeter Banana，已签名，必需）
DesktopIconTask=创建桌面快捷方式

[Tasks]
Name: "voicemeeter"; Description: "{cm:VoiceMeeterTask}"; Flags: checkedonce
Name: "desktopicon"; Description: "{cm:DesktopIconTask}"; Flags: unchecked

[Files]
; 主程序
Source: "{#BuildRoot}\WbsBridge.exe"; DestDir: "{app}"; Flags: ignoreversion
; DirectShow 滤镜（双位数，同一目录）
Source: "{#BuildRoot}\wbscam_x64.dll"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#BuildRoot}\wbscam_x86.dll"; DestDir: "{app}"; Flags: ignoreversion onlyifdoesntexist
; x86 滤镜放到 32 位视图目录（SysWOW64），供 32 位消费进程加载
Source: "{#BuildRoot}\wbscam_x86.dll"; DestDir: "{syswow64}"; Flags: ignoreversion
; x64 滤镜放到 System32
Source: "{#BuildRoot}\wbscam_x64.dll"; DestDir: "{sys}"; Flags: ignoreversion
; 核心 CLI 验证台（可选组件）
Source: "{#BuildRoot}\wbscore_cli.exe"; DestDir: "{app}"; Flags: ignoreversion skipifsourcedoesntexist
; ADB platform-tools 全套（USB 通道，TECH_DESIGN §2）
Source: "{#PlatformTools}\*"; DestDir: "{app}\platform-tools"; Flags: ignoreversion recursesubdirs skipifsourcedoesntexist
; FFmpeg LGPL 运行库（BLOCK-04 依赖；LGPL 动态链接合规）
Source: "{#BuildRoot}\avcodec-*.dll"; DestDir: "{app}"; Flags: ignoreversion skipifsourcedoesntexist
Source: "{#BuildRoot}\avutil-*.dll"; DestDir: "{app}"; Flags: ignoreversion skipifsourcedoesntexist
Source: "{#BuildRoot}\swscale-*.dll"; DestDir: "{app}"; Flags: ignoreversion skipifsourcedoesntexist
Source: "{#BuildRoot}\swresample-*.dll"; DestDir: "{app}"; Flags: ignoreversion skipifsourcedoesntexist
; VoiceMeeter 官方安装包（引导安装，已签名驱动，$0 donationware）
Source: "{#VoiceMeeterSetup}"; DestDir: "{tmp}"; Flags: deleteafterinstall skipifsourcedoesntexist

[Dirs]
Name: "{app}\logs"; Permissions: users-modify

[Icons]
Name: "{group}\{#MyAppName}"; Filename: "{app}\{#MyAppExeName}"
Name: "{group}\卸载 {#MyAppName}"; Filename: "{uninstallexe}"
Name: "{autodesktop}\{#MyAppName}"; Filename: "{app}\{#MyAppExeName}"; Tasks: desktopicon
; 注意：不创建启动文件夹项（用户确认：手动启动，无开机自启）

[Run]
; 1) 注册 DirectShow 滤镜 —— 双位数各一次（C4）
; x64：64 位 regsvr32 注册 System32 副本
Filename: "{sys}\regsvr32.exe"; \
    Parameters: "/s ""{sys}\wbscam_x64.dll"""; \
    StatusMsg: "正在注册 64 位虚拟摄像头滤镜…"; \
    Flags: runhidden waituntilterminated
; x86：32 位 regsvr32 注册 SysWOW64 副本
Filename: "{syswow64}\regsvr32.exe"; \
    Parameters: "/s ""{syswow64}\wbscam_x86.dll"""; \
    StatusMsg: "正在注册 32 位虚拟摄像头滤镜…"; \
    Flags: runhidden waituntilterminated skipifsourcedoesntexist
; 2) 引导安装虚拟声卡（官方安装器，已签名；用户点下一步即可）
Filename: "{tmp}\VoiceMeeterBanana_setup.exe"; \
    StatusMsg: "正在启动 VoiceMeeter 声卡安装器（请按提示完成）…"; \
    Tasks: voicemeeter; \
    Flags: waituntilterminated skipifsourcedoesntexist
; 3) 启动主程序（安装完成页可选）
Filename: "{app}\{#MyAppExeName}"; \
    Description: "立即启动 {#MyAppName}"; \
    Flags: nowait postinstall skipifsilent

[UninstallRun]
; 反注册滤镜（先反注册再删文件）
Filename: "{sys}\regsvr32.exe"; \
    Parameters: "/u /s ""{sys}\wbscam_x64.dll"""; \
    Flags: runhidden waituntilterminated
Filename: "{syswow64}\regsvr32.exe"; \
    Parameters: "/u /s ""{syswow64}\wbscam_x86.dll"""; \
    Flags: runhidden waituntilterminated skipifdoesntexist

[UninstallDelete]
Type: filesandordirs; Name: "{app}\logs"

[Code]
// Win11 检查提示：Smart App Control + 相机隐私开关（TECH_DESIGN §8）
procedure CurPageChanged(CurPageID: Integer);
begin
  if CurPageID = wpFinished then
  begin
    WizardForm.FinishedLabel.Caption :=
      WizardForm.FinishedLabel.Caption + #13#10#13#10 +
      '安装后请检查（Win11）：' + #13#10 +
      '1. 设置 → 隐私和安全性 → Windows 安全中心 → 应用和浏览器控制：' + #13#10 +
      '   若 Smart App Control 为开启状态，可能拦截未签名程序，请酌情关闭。' + #13#10 +
      '2. 设置 → 隐私和安全性 → 相机：允许桌面应用访问相机。' + #13#10 +
      '3. 虚拟声卡（VoiceMeeter）如需卸载，请到其官方安装目录自行卸载。';
  end;
end;

// 卸载完成提示：共享内存残留 + 声卡驱动
procedure CurUninstallStepChanged(CurUninstallStep: TUninstallStep);
begin
  if CurUninstallStep = usPostUninstall then
  begin
    MsgBox('卸载完成。' + #13#10#13#10 +
           '· 虚拟摄像头滤镜已反注册。' + #13#10 +
           '· 若曾运行过主程序，重启后共享内存段自动清理，无需手动处理。' + #13#10 +
           '· 虚拟声卡驱动（VoiceMeeter）未随本程序卸载，如需移除请到其官方目录运行卸载器。',
           mbInformation, MB_OK);
  end;
end;
