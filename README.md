# CS Box

Windows 桌面工具：检测 **完美世界竞技平台** 与 **5E对战平台** 的对局状态，开赛瞬间拉取双方数据 —— 近 N 场战绩、平均 RT、当前段位与历史最高段位（S 段细分为 **普S / 黄金S / 钻石S / 魔王S**），并标出**有封禁历史的选手**。

C++20 重写版，**零第三方依赖**：WinHTTP、bcrypt、GDI+、自写只读 SQLite 读取器全部走系统库。

当前版本：**1.18**  
作者：**h0pe**

---

## 功能

- **双平台识别** —— 完美侧自动抓客户端登录态 + 读本地 IPC 缓存 + 官方 web 接口；5E 侧从客户端进程内存取 JWT
- **赛前面板** —— 己方 5 人 / 对方 5 人并列，段位、RT、近 N 场全在视野内
- **S 段细分** —— 按星数档位细分为 普S（0–9 星）/ 黄金S（10–24 星）/ 钻石S（25–49 星）/ 魔王S（50+ 星），只显示段位名，不显示星数
- **历史最高** —— 逐赛季官方统计与逐场战绩两个来源取最大值，并做单调粘合：单赛季请求失败或战绩窗口滑动都不会让「最高」回退
- **封禁历史** —— 命中完美官方封禁名单时标出封禁类型、时长与时间，含已解封/已撤销的历史记录
- **内核常量加密** —— 网关密钥与签名常量在编译期进密文，运行时栈上现解现用（`src/obf.h`）

> 完美侧的登录态不需要手工准备：客户端（Electron 版）把 `access_token` 明文拼在
> 请求 URL 里，随 Chromium 的 HTTP 缓存落在 `%APPDATA%\perfectworldarena\Cache`。
> 程序在凭据缺失 / 过期 / 换号时会自动扫出来、用接口验一次，再写进
> `%APPDATA%\pwstat\pw_credentials.json`。**没有 Pwa-Jt 是正常形态** —— 那个 JWT
> 只活在客户端进程内存里，落盘侧拿不到，现有接口只用 `access_token` 就够。

## 构建

只要一个 MinGW-w64 工具链（推荐 WinLibs GCC 16.2.0 + UCRT，解压即用），详见 **[BUILD.md](BUILD.md)**。

```bat
build.bat
```

先跑环境探针，全绿才继续编主程序。产物落在 `dist\`。

只编译主程序、不跑联网自测：`build-local.bat`（自动在 `C:\mingw64\bin` 与 `C:\msys64\ucrt64\bin` 之间探测工具链）。

手动等价命令：

```bat
windres --codepage=65001 resources\app.rc -O coff -o build\app.res

g++ -std=c++20 -O2 -municode -DUNICODE -D_UNICODE -DWINVER=0x0A00 -D_WIN32_WINNT=0x0A00 ^
    -Isrc -mwindows src\*.cpp build\app.res -o dist\CSBox.exe ^
    -s -static -static-libgcc -static-libstdc++ ^
    -lwinhttp -lgdiplus -lbcrypt -lwbemuuid -lole32 -loleaut32 -lcomctl32 ^
    -luxtheme -lshlwapi -lurlmon -lgdi32 -luser32 -lkernel32 -lpsapi ^
    -lshell32 -ladvapi32 -lcomdlg32
```

`-Isrc` 不能漏，头文件都在 `src\` 下。`-s` 剥符号表 —— 不加的话函数名会把内部逻辑讲出来。

## 目录

```
src\        内核 —— 加密、平台数据、渲染
tools\      开发工具 —— 环境探针、接口/数据层自检、回归测试、截图、差异比对
resources\  图标、清单、安装包中文语言包
BUILD.md    工具链下载 + 构建 + 踩坑记录
setup.iss   Inno Setup 安装脚本
```

## 安装程序

需要 Inno Setup 6（按实际安装位置调用，例如 `C:\Users\Administrator\InnoSetup6\ISCC.exe`），中文语言包取 `resources\ChineseSimplified.isl`：

```bat
"C:\Users\Administrator\InnoSetup6\ISCC.exe" setup.iss
```

输出 `dist\CSBox安装程序<版本号>.exe`（当前 `dist\CSBox安装程序1.0.18.exe`，约 2.2 MB，LZMA2 极限压缩）。静默安装：

```bat
Start-Process "dist\CSBox安装程序1.0.18.exe" -Wait -ArgumentList @(
    '/VERYSILENT','/SUPPRESSMSGBOXES','/NORESTART'
)
```

`AppId` 与早期版本一致，覆盖安装不会在「应用和功能」里并排出现两条。

## 作者与许可

- **原作者**：h0pe
- **允许二次创作** —— 可以复制、修改、分发本项目及其衍生作品。
- **禁止收费** —— 不得以任何形式收费：售卖、付费下载、付费解锁、会员/订阅、赞助墙、捆绑收费等直接或间接的收费都不允许。
- **保留署名** —— 二次创作与分发时必须保留原作者 **h0pe** 的署名，并注明修改内容。

完整条款见 [LICENSE](LICENSE)。

---

> ⚠ **本仓库含网关签名密钥，建议保持私有。**
> 5E 网关的签名密钥在源码里，公开后可能被他人复用。
