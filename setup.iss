; CS Box（C++ 版）—— Inno Setup 安装脚本
;
; 编译：
;   "C:\Program Files (x86)\Inno Setup 6\ISCC.exe" setup.iss
;
; 产物：
;   dist\CSBox安装程序1.0.18.exe
;
; 说明
; ----
; * AppId 与早期版本完全相同 —— 覆盖安装不会在「应用和功能」里并排出现两条。
; * 只装一个 exe，界面层已经编进二进制。
; * 无 Python 运行时、无隐藏导入、无 --onefile 解包 —— 启动是即时的。
; * 本版已移除卡密（离线授权）系统，安装后无需激活。

#define AppName "CS Box"
; 发版时这三个版本号要一起改（另外别忘了 src/app.cpp 的 VERSION
; 和 resources/app.rc 的四段号）：
;   AppVersion          两位号，显示名 / AppVerName 用
;   AppVer              三位号，只进安装包文件名
;   VersionInfoVersion  四段号，安装包属性页的「文件版本」
#define AppVersion "1.18"
#define AppVer "1.0.18"
#define AppExe "CSBox.exe"
#define AppPublisher "CS Box"
; 打包取哪份产物：脚本自己所在目录就是工程根目录
#define SrcDir SourcePath

[Setup]
AppId={{A7F3C2E1-8D4B-4E6A-9C15-3B8F7D2A6E90}
AppName={#AppName}
AppVersion={#AppVersion}
AppVerName={#AppName} {#AppVersion}
AppPublisher={#AppPublisher}
DefaultDirName={autopf}\{#AppName}
DefaultGroupName={#AppName}
DisableProgramGroupPage=yes
AllowNoIcons=yes
OutputDir={#SrcDir}\dist
OutputBaseFilename=CSBox安装程序{#AppVer}
SetupIconFile={#SrcDir}\resources\app.ico
UninstallDisplayIcon={app}\{#AppExe}
UninstallDisplayName={#AppName}
Compression=lzma2/max
SolidCompression=yes
WizardStyle=modern
PrivilegesRequired=lowest
MinVersion=10.0
DisableDirPage=no
DisableReadyMemo=no
VersionInfoVersion=1.0.18.0
VersionInfoDescription={#AppName} 安装程序
VersionInfoProductName={#AppName}

[Languages]
; 简体中文语言包放在 resources 下，随工程一起走，不依赖编译器目录
Name: "cn"; MessagesFile: "{#SrcDir}\resources\ChineseSimplified.isl"

[Tasks]
Name: "desktopicon"; Description: "创建桌面快捷方式"; GroupDescription: "附加任务："; Flags: checkedonce

[Files]
Source: "{#SrcDir}\dist\{#AppExe}"; DestDir: "{app}"; Flags: ignoreversion

[Icons]
Name: "{group}\{#AppName}"; Filename: "{app}\{#AppExe}"
Name: "{group}\卸载 {#AppName}"; Filename: "{uninstallexe}"
Name: "{autodesktop}\{#AppName}"; Filename: "{app}\{#AppExe}"; Tasks: desktopicon

[Run]
Filename: "{app}\{#AppExe}"; Description: "立即运行 {#AppName}"; Flags: nowait postinstall skipifsilent

[UninstallDelete]
; 只清安装目录。%APPDATA%\pwstat 里是完美/5E 凭据、偏好和日志，
; 卸载不该动它们 —— 重装后不用重新登录。
Type: filesandordirs; Name: "{app}"
