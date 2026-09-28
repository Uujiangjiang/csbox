; CS Box（C++ 版）—— Inno Setup 安装脚本
;
; 编译：
;   "C:\Users\Uu\AppData\Local\Programs\Inno Setup 6\ISCC.exe" setup.iss
;
; 产物：
;   D:\ds\CS Box C++\dist\CSBox安装程序1.0.10.exe
;
; 与 Python 版 setup.iss 的差异
; ----------------------------
; * AppId 完全相同 —— 两份是同一个产品，装了 C++ 版会覆盖掉 Python 版，
;   不会在"应用和功能"里并排出现两条。
; * 只装一个 exe。界面层已经编进二进制，不再有 ui\ / ui_default\ 那套
;   可改源码的目录；想改界面得改 C++ 源码重编，这是重写的取舍。
; * 无 Python 运行时、无隐藏导入、无 --onefile 解包 —— 启动是即时的。

#define AppName "CS Box"
; 发版时这三个版本号要一起改（另外别忘了 src/app.cpp 的 VERSION
; 和 resources/app.rc 的四段号）：
;   AppVersion          两位号，显示名 / AppVerName 用
;   AppVer              三位号，只进安装包文件名
;   VersionInfoVersion  四段号，安装包属性页的「文件版本」
#define AppVersion "1.10"
#define AppVer "1.0.10"
#define AppExe "CSBox.exe"
#define AppPublisher "CS Box"
; 打包取哪份产物：C++ 重写版就在本目录（旧版 Python 工程在上一级）。
#define SrcDir "D:\ds\CS Box C++\pwbox-refactor-ui"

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
VersionInfoVersion=1.0.10.0
VersionInfoDescription={#AppName} 安装程序
VersionInfoProductName={#AppName}

[Languages]
; 简体中文语言包是额外下载的（Inno Setup 自带 Languages 目录里没有中文）
Name: "cn"; MessagesFile: "compiler:Languages\ChineseSimplified.isl"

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
; 只清安装目录。%APPDATA%\pwstat 里是卡密授权、凭据和日志，
; 卸载不该动它们 —— 重装后还是已激活状态才是对的。
Type: filesandordirs; Name: "{app}"
