# CS Box C++ 版 —— 工具链下载与构建

目标：把 `D:\ds\CS Box\`（Python / tkinter / PyInstaller，8243 行）重写为 **原生 Win64 C++**，
单文件 exe、无 Python 运行时、无控制台窗口。

---

## 〇、本机当前状态（2026-09-26 实测通过）

| 项 | 值 |
|---|---|
| 编译器 | `C:\mingw64\bin\g++.exe` — MinGW-W64 x86_64-ucrt-posix-seh, GCC **16.2.0** |
| 用户 PATH | 已含 `C:\mingw64\bin` |
| 探针 | `build\probe.exe` → **RESULT = ALL PASS**（6/6） |
| 设备码对拍 | C++ 侧 `EA67-D504` **与 Python 版字节一致**；卡密 `5JT5KB-ABHHOR-FAOEEC-ALRS4R` 与 `keygen.py` 输出完全一致 |

**下次直接用 `build.bat` 即可，脚本会自己把 `C:\mingw64\bin` 加进 PATH。**

### ⚠ winget 在本机装不了东西（已确诊，别再试）

`winget` 本身是好的（v1.29.380），但它的下载器走 WinINet：

```
Downloading https://www.7-zip.org/a/7z2603-x64.msi
InternetOpenUrl() failed.
0x80072efd : unknown error          ← ERROR_INTERNET_CANNOT_CONNECT
```

与此同时 `curl.exe` 访问同一个域名是 200。**结论：winget 的下载通道在本机网络下不通，
和包、版本、scope 都无关。** 加 `--scope user` 还会先报 `No applicable installer found`。

### 已探明的网络可达性（2026-09-26）

| 域名 | 443 可达 |
|---|---|
| `github.com` | **不通**（TCP 握手都失败） |
| `objects.githubusercontent.com` | 通 |
| `raw.githubusercontent.com` | 通 |
| `codeload.github.com` | 通 |
| `ghproxy.net` | **通**（代理前缀可用） |
| `gh-proxy.com` | 通 |
| `kkgithub.com` | 通 |
| `hub.gitmirror.com` / `mirror.ghproxy.com` | 不通 |
| `www.7-zip.org` | 通 |
| `aka.ms` / `download.visualstudio.microsoft.com` | 通 |
| `repo.msys2.org` / 清华 / 中科大 / 阿里镜像 | 通 |

**所以下载 GitHub 上的东西一律用 `https://ghproxy.net/` 前缀拼原始直链。**

### 排除掉的另一条路：VS Community 2026

`C:\Program Files\Microsoft Visual Studio\18\Community` **装了一半被取消**
（`vswhere` 报 `state:13`、`isComplete:false`、`canceled:"1"`），`VC\` 下只有
`Auxiliary/Redist/Tools`，没有 `Tools\MSVC`，因此 **没有 cl.exe**。
真要走这条路得补装工作负载（下载 2–3 GB）：

```
"C:\Program Files (x86)\Microsoft Visual Studio\Installer\setup.exe" modify ^
  --installPath "C:\Program Files\Microsoft Visual Studio\18\Community" ^
  --add Microsoft.VisualStudio.Workload.NativeDesktop ^
  --includeRecommended --quiet --norestart
```

既然 MinGW-w64 一条 curl 就够，这条留着当备份。

---

## 一、你要下载的东西（只有一个）

### 推荐：WinLibs GCC 16.2.0 + MinGW-w64 14.0.0 UCRT（免安装，解压即用）

来源：<https://winlibs.com/> · 发布页：<https://github.com/brechtsanders/winlibs_mingw/releases/tag/16.2.0posix-14.0.0-ucrt-r1>

**下载链接（261 MB，zip，Windows 自带解压即可）：**

```
https://github.com/brechtsanders/winlibs_mingw/releases/download/16.2.0posix-14.0.0-ucrt-r1/winlibs-x86_64-posix-seh-gcc-16.2.0-mingw-w64ucrt-14.0.0-r1.zip
```

- 大小：274,029,684 字节
- SHA-256：`c1f52294597c0b73786b2a78eb5d176d89226d2f21875eab75e783a8b1cefcc4`

**嫌大的话（105 MB，7z，需要 7-Zip）：**

```
https://github.com/brechtsanders/winlibs_mingw/releases/download/16.2.0posix-14.0.0-ucrt-r1/winlibs-x86_64-posix-seh-gcc-16.2.0-mingw-w64ucrt-14.0.0-r1.7z
```

- 大小：110,115,225 字节
- SHA-256：`9714f9e55905000ec2a066ae033abdfe8c93083a925e3fe015d3c7cc4bb1c918`

### 里面已经包含（不用另外下任何东西）

| 组件 | 版本 | 本项目用途 |
|---|---|---|
| GCC | 16.2.0 | C++20 编译器 |
| GDB | 17.2 | 调试（可选） |
| MinGW-w64 | 14.0.0 (UCRT) | Win32 头文件与导入库 |
| Binutils | 2.47 | ld / windres（做图标资源） |
| GNU Make | 4.4.1 | 构建 |
| CMake | 4.4.2 | 构建（备用） |
| ninja | 1.13.2 | 构建（备用） |
| ccache | 4.13.6 | 增量编译加速 |
| pkgconf | 3.0.5 | 依赖探测 |

**运行时要求**：UCRT 版需 **Windows 10 或更高**。

---

## 二、放置与验证

### 1. 解压

把 zip 里的 `mingw64` 整个目录解压到 **`C:\mingw64`**（路径不要带空格、不要带中文）。

正确的目录形态：

```
C:\mingw64\bin\g++.exe
C:\mingw64\bin\gcc.exe
C:\mingw64\bin\windres.exe
C:\mingw64\include\windows.h
C:\mingw64\include\gdiplus.h
C:\mingw64\include\winhttp.h
C:\mingw64\include\bcrypt.h
C:\mingw64\include\wbemidl.h
C:\mingw64\x86_64-w64-mingw32\lib\libgdiplus.a
C:\mingw64\x86_64-w64-mingw32\lib\libwinhttp.a
C:\mingw64\x86_64-w64-mingw32\lib\libwbemuuid.a
C:\mingw64\x86_64-w64-mingw32\lib\libbcrypt.a
```

### 2. 加进 PATH（当前用户级，永久）

在 PowerShell 里跑一次：

```powershell
[Environment]::SetEnvironmentVariable(
  "Path",
  [Environment]::GetEnvironmentVariable("Path","User") + ";C:\mingw64\bin",
  "User")
```

> PowerShell 5.1 里 `if` 不能当表达式用，必须写成语句；上面这行是安全的。

**注意**：本机 PowerShell 会话是受限语言模式的情况下，`[Environment]::SetEnvironmentVariable`
仍可用；若报「只能使用核心类型」，就在「此电脑 → 属性 → 高级 → 环境变量」里手动加
`C:\mingw64\bin` 到用户 PATH。

### 3. 验证（新开一个终端）

```
g++ --version
gcc --version
windres --version
make --version
```

期望看到 `g++ (MinGW-W64 x86_64-posix-seh, built by Brecht Sanders) 16.2.0`。

再看关键头文件是否齐全：

```powershell
foreach ($h in 'windows.h','gdiplus.h','winhttp.h','bcrypt.h','wbemidl.h','wincrypt.h','shlwapi.h','commctrl.h','uxtheme.h') {
  $p = "C:\mingw64\x86_64-w64-mingw32\include\$h"
  if (Test-Path $p) { "  OK  $h" } else { "  --  $h" }
}
```

九个全 `OK` 就没问题。

---

## 三、备选方案（如果你想换）

### 备选 A：LLVM-MinGW（clang，报错信息更细）

<https://github.com/mstorsjo/llvm-mingw/releases>

下载 `llvm-mingw-<日期>-ucrt-x86_64.zip`，解压到 `C:\llvm-mingw`，
把 `C:\llvm-mingw\bin` 加进 PATH。构建脚本里把 `g++` 换成 `clang++` 即可。

### 备选 B：MSYS2（要装东西，但能 `pacman` 补包）

<https://github.com/msys2/msys2-installer/releases/download/nightly-x86_64/msys2-x86_64-latest.exe>

装完在 MSYS2 MinGW64 shell 里：

```bash
pacman -Syu
pacman -S --needed mingw-w64-x86_64-gcc mingw-w64-x86_64-make mingw-w64-x86_64-cmake mingw-w64-x86_64-ninja
```

### 备选 C：Visual Studio Build Tools 2022（MSVC，最官方但最大）

<https://aka.ms/vs/17/release/vs_BuildTools.exe>

安装时勾选 **「使用 C++ 的桌面开发」**。约 3–6 GB。
选它的话构建脚本要换成 `cl.exe` + `cmake -G Ninja`，我会另配一份。

---

## 四、构建

工具链就位后（`C:\mingw64\bin` 在 PATH 上），在项目根目录执行：

```powershell
cd "D:\ds\CS Box C++"
.\build.bat
```

产物：`D:\ds\CS Box C++\dist\CSBox.exe`（单文件，静态链接 GCC/libstdc++/winpthread，
不依赖任何 DLL）。

手动等价命令（想自己看编译错误时用）：

```powershell
# 1) 先编资源（图标 + 清单 + 版本信息）
windres resources\app.rc -O coff -o build\app.res

# 2) 再编主程序。-Isrc 不能漏，头文件都在 src\ 下。
$env:Path = "C:\mingw64\bin;" + $env:Path
$srcs = (Get-ChildItem src\*.cpp | ForEach-Object { '"' + $_.FullName + '"' })
g++ -std=c++20 -O2 -municode -DUNICODE -D_UNICODE -DWINVER=0x0A00 -D_WIN32_WINNT=0x0A00 `
  -Wall -Wextra -Wno-unused-parameter -Wno-cast-function-type -Wno-comment -Wno-unknown-pragmas `
  -Isrc -mwindows @srcs build\app.res -o dist\CSBox.exe `
  -static -static-libgcc -static-libstdc++ `
  -lwinhttp -lgdiplus -lbcrypt -lwbemuuid -lole32 -loleaut32 -lcomctl32 -luxtheme `
  -lshlwapi -lurlmon -lgdi32 -luser32 -lkernel32 -lpsapi
```

### 路径里有空格，`build.bat` 里有两处必须自己补引号

项目目录叫 `CS Box C++`，含两个空格。cmd 的 `for %%f in ("...")` 会**把用来保护空格的
引号剥掉**，所以下面两处不能想当然：

```bat
rem 错的：%%f 出来是不带引号的路径，g++ 收到的是 "D:\ds\CS" 和 "Box" 两个参数
for %%f in ("%ROOT%\src\*.cpp") do set "SRCS=!SRCS! %%f"

rem 对的：用 %%~ff 拿绝对路径，再自己补一对引号
for %%f in ("%ROOT%\src\*.cpp") do set SRCS=!SRCS! "%%~ff"
```

`%RES%`（资源对象文件路径）同理，要存成**含引号**的字符串再展开。

### 资源里带清单时 ld 会报 `.rsrc merge failure`

```
ld.exe: .rsrc merge failure: multiple non-default manifests
```

这不是错误。MinGW-w64 自带 `C:\mingw64\x86_64-w64-mingw32\lib\default-manifest.o`，
里面已经有一个 ID=1 的清单；`resources\app.rc` 里的 `1 RT_MANIFEST` 也是 ID=1，两者撞车。

**实测结论：撞车后 ld 保留的是我们自己那份**（`permonitorv2` / `dpiAware` /
`Common-Controls` 都在 exe 里搜得到），链接照常 `exit=0`，exe 完全正常。
所以这条警告**忽略即可**，不要为了消它去掉 `RT_MANIFEST` —— 去掉就丢 DPI 感知了。

---

## 四之二、打包成安装程序

exe 编好之后：

```powershell
& "C:\Users\Uu\AppData\Local\Programs\Inno Setup 6\ISCC.exe" setup.iss
```

产物：`D:\ds\CS Box C++\dist\CSBox安装程序1.0.10.exe`（约 2.4 MB，LZMA2 极限压缩）。
文件名里的版本号取自 `setup.iss` 的 `#define AppVer`（三位号），改版本号时
`AppVersion` / `AppVer` / `VersionInfoVersion` 三处一起改。

`setup.iss` 的取舍：

- **`AppId` 与 Python 版逐字相同**，装 C++ 版会覆盖掉 Python 版，不会在「应用和功能」里并排出现两条。
- **`PrivilegesRequired=lowest` + `{autopf}`**，装到 `%LOCALAPPDATA%\Programs\`，全程不弹 UAC。
  程序运行时要管理员扫 5E 内存，那是点顶栏「提权」的事，安装阶段不该再要一次。
- **只装一个 exe**。界面层已经编进二进制，没有 Python 版那套可改源码的 `ui\` / `ui_default\` 目录。
- **`[UninstallDelete]` 只清 `{app}`**，绝不碰 `%APPDATA%\pwstat`（卡密、凭据、日志都在那）。
  卸载重装后仍是已激活状态，这才是对的。

静默安装验证（装到临时目录，不污染系统）：

```powershell
Start-Process "dist\CSBox安装程序1.0.10.exe" -Wait -ArgumentList @(
  "/VERYSILENT","/SUPPRESSMSGBOXES","/NORESTART","/DIR=D:\ds\_inst_test","/NOICONS")
```

装完直接起 `D:\ds\_inst_test\CSBox.exe`，顶栏应显示授权状态（v1 老卡已于本版停用，
须用 v2 卡，例如「已激活 · 临时卡 40 分钟」）。

### 开发用的截图工具

`tools\shot.cpp` → `dist\shot.exe`，把窗口抓成 PNG，用来验证渲染（主窗是全自绘的，
被压住时屏幕 DC 上不是它的内容，所以走 `PrintWindow` 而不是 `BitBlt`）：

```powershell
.\dist\shot.exe <目标exe> <输出png> [等待毫秒] [裁剪 x,y,w,h] [放大倍数]
# 只看顶栏那 70 个像素，放大 2 倍
.\dist\shot.exe dist\CSBox.exe D:\ds\_shots\top.png 13000 "0,0,1296,70" 2
```

**坑：`Bitmap` 必须在 `GdiplusShutdown` 之前析构**，否则进程以 `0xC0000005` 崩掉。

---

## 五、为什么选 WinLibs 这一份

本机当前状态（已实测）：**没有任何 C++ 编译器** —— `cl` / `g++` / `gcc` / `clang++` /
`cmake` / `msbuild` / `ninja` / `make` / `rustc` / `zig` 全部不在 PATH；`C:\Program Files\
Microsoft Visual Studio`、`C:\msys64`、`C:\mingw64`、`C:\Program Files\LLVM`、
`Windows Kits\10` 全部不存在。有 `dotnet.exe` 但没有 .NET SDK。

选 WinLibs 的理由：

1. **一个 zip，解压完就有 `g++`**，不需要安装器、不需要联网补包、不需要管理员。
2. **自带 CMake 与 ninja**，以后想换构建系统不用再下东西。
3. **MinGW-w64 14.0.0 的 Win32 头文件覆盖本项目全部系统 API 需求**：
   - `gdiplus.h` + `libgdiplus.a` —— 窗口自绘、抗锯齿字体、PNG/JPG/GIF 解码
   - `winhttp.h` + `libwinhttp.a` —— 完美 / 5E 的 HTTPS 请求，走系统 TLS
   - `bcrypt.h` + `libbcrypt.a` —— SHA-256 / HMAC-SHA256 / AES-256-ECB（CNG，系统自带，免第三方加密库）
   - `wbemidl.h` + `libwbemuuid.a` —— WMI 查 `Win32_BaseBoard.SerialNumber`
     （**必须与 Python 版取到完全相同的字符串**，否则已发出的卡密全部作废）
   - `tlhelp32.h` / `psapi.h` —— 进程枚举 + `ReadProcessMemory` 扫 5E 客户端内存里的 JWT
   - `wincrypt.h` —— 补充哈希原语
4. **`-static` 能出真正的单文件 exe**，体积和现在的 PyInstaller 包（17.9 MB）同量级，
   但冷启动从秒级降到毫秒级。

---

## 六、硬约束（移植中不能碰的东西）

### 卡密：v1 必须字节级兼容（v2 是重写，另见第八节）

`D:\ds\CS Box\cardlic.py` 的密钥构造**不能改**，否则所有已售 v1 卡密立刻作废：

```
_SALT = b"cs-pwa-lic-v1"
_K1   = 3f7a91c4e05b28d6
_K2   = a1d38b4706fe92c5
_K3   = 5c92e6b1308af74d
_K4   = 8e04f7a2c6913b5d

raw = K1+K2+K3+K4              # 32 字节
for i in 0..31: raw[i] ^= _SALT[i % 13]
secret = SHA256(raw + _SALT)   # 32 字节

device_hash = SHA256("pwa-lic|" + upper(strip(serial, [\s\-_]))) [0:4]
payload     = device_hash(4) + serial_byte(1)        # 5 字节
mac         = HMAC-SHA256(secret, payload)[0:10]     # 10 字节
key         = base32(payload + mac)                  # 24 字符，XXXXXX-XXXXXX-XXXXXX-XXXXXX
设备码       = hex(device_hash).upper()  → "A1B2-C3D4"
```

存储：`%APPDATA%\pwstat\license.json`，存**卡密原文**，每次启动重新验签。

### 主板回退链顺序不能改

`Win32_BaseBoard.SerialNumber` → `Win32_ComputerSystemProduct.UUID` →
`Win32_BIOS.SerialNumber` → `Win32_LogicalDisk C: VolumeSerialNumber`。

C++ 侧走 WMI COM 而不是 PowerShell 子进程，拿到的是同一个字符串。

实测已对拍：主板序列号 `231230705400760` → 设备码 `EA67-D504`，
C++ 与 Python 输出**字节一致**；两边生成的 24 字符卡密也完全相同。

---

## 七、MinGW-w64 编译器坑（首次编译时实际踩到的）

MSVC 与 MinGW-w64 在这几处**行为相反**，用 MSVC 的写法会直接编译失败或静默出错：

### 1. `localtime_s` 参数顺序

MinGW-w64 的 `<time.h>` 声明的是 **MSVC 顺序**，不是 C11 顺序：

```c
errno_t localtime_s(struct tm *_Tm, const time_t *_Time);   // 先 tm 后 time
```

写反会被编译器当场拦下（`cannot convert 'time_t*' to 'tm*'`）。
`localtime_r` 在 MinGW 下需要 `_POSIX_C_SOURCE` 才声明，别用。

### 2. `wprintf` 的 `%s` 收窄字符串

MinGW 默认走 C99 printf 语义：`%s` = `char*`，**`%ls` = `wchar_t*`**。
MSVCRT 恰好相反（`%s` = `wchar_t*`）。用错的表现是中文字符串只打出第一个字符
外加一堆乱码字节。**本工程一律用 `%ls` 传宽字符串。**

### 3. `EOLE_AUTHENTICATION_CAPABILITIES` 不存在

那是个枚举常量名，不是类型。`CoInitializeSecurity` / `CoSetProxyBlanket`
的 capabilities 形参是 `DWORD`，直接写 **`EOAC_NONE`**。

### 4. `WINHTTP_HEADER_NAME_BYNULL` 不存在

查响应头没有名字时用 **`WINHTTP_NO_HEADER_INDEX`**。

### 5. 输出重定向到文件时中文变乱码

`SetConsoleOutputCP(CP_UTF8)` 只在输出到**真实控制台**时管用。重定向成文件后
`wprintf` 按 CRT 的 C locale 转窄字符，中文会写成非法字节。两件事都要做：

```cpp
setlocale(LC_ALL, ".UTF8");
SetConsoleOutputCP(CP_UTF8);
```

### 6. `#pragma comment(lib, ...)` 被忽略

MinGW 不支持这个 pragma（会有 `-Wunknown-pragmas` 警告），库必须写在命令行上。
本工程用 `-Wno-comment -Wno-unknown-pragmas` 压掉无意义的噪声。

### 7. `.bat` 文件必须是 CRLF 行尾

用现代编辑器/工具生成的 LF-only 批处理，`cmd.exe` 会**逐行乱解析**：
括号块结构崩坏、`set` 不生效、`for` 循环里报 `FINDSTR: Cannot open do`，
变量展开成空串。症状看起来像脚本写错了，其实是行尾问题。

**改完 `build.bat` 后必须确认行尾是 CRLF**，否则整段逻辑都会失效：

```python
b = open(p, "rb").read().replace(b"\r\n", b"\n").replace(b"\n", b"\r\n")
open(p, "wb").write(b)
```

---

## 八、卡密系统（v1 兼容 + v2 新版）

### 为什么重写

v1 有四个问题：设备哈希只有 4 字节（2^32 碰撞空间偏小）、RFC 4648 Base32
含 `I`/`O`/`B`（客户手抄必错）、没有版本位（将来想换格式只能全量作废）、
没有授权类型概念（只有"永久"）。

v2 把 20 字节编成 32 字符 **Crockford Base32**，一次解决全部四条。

### v2 结构

```
偏移  长度  字段      说明
 0     1    ver       格式版本 = 0x02
 1     6    dev       SHA256("csbox-lic|" + norm(serial))[:6]     48 bit
 7     2    serial    小端序，同一台设备最多 65536 张
 9     1    flags     高 4 位 = 授权类型；低 4 位 = 类型参数
10    10    mac       HMAC-SHA256(secret, payload[0..9])[:10]    80 bit
```

设备绑定 32 → **48 bit**；防伪 80 bit 不变（离线暴力仍不可行）。
显示格式按 8 字符一组：`XXXXXXXX-XXXXXXXX-XXXXXXXX-XXXXXXXX`。

Crockford 字母表 `0123456789ABCDEFGHJKMNPQRSTVWXYZ`（去掉 `I` `L` `O` `U`），
解码时 `I`/`L` → `1`、`O` → `0`，其余非字母数字直接丢弃 —— 客户怎么抄都能认。

### 授权类型（flags 高 4 位）

| 值 | 类型 | 低 4 位含义 | 时长 |
|---|---|---|---|
| 0 | **已停用**（旧"永久"） | — | 遇到即拒 |
| 1 | 临时卡 | 保留（当前忽略） | 固定 **40 分钟** |
| 2 | 月卡 | 月数 1..15 | N × 30 天 |
| 3 | 年卡 | 年数 1..15 | N × 365 天 |
| 4–15 | 保留 | — | 遇到即拒 |

时长常量三处（`license.h` / `lic_ref.py` / `keygen.html`）必须逐字对齐：

```
TEMP_MINUTES  = 40
DAY_MINUTES   = 1440
MONTH_MINUTES = 30 * DAY_MINUTES      # 43200，月按 30 天算，避免大小月歧义
YEAR_MINUTES  = 365 * DAY_MINUTES     # 525600
```

`0` 曾是 v2 首发时"永久卡"用掉的编号。**不复用它、改成停用**，历史上发出去的
v2 永久卡便自动失效，不需要逐个吊销。`kind=0` 或月/年卡参数为 0 时，`parse`
直接返回「此卡密类型已停用（kind=N）」。

v1 老卡（24 字符）一律映射为 `LicKind::Legacy`「旧版永久卡」，`minutes = 0`
表示不过期 —— 保住"老卡不作废"的承诺。v2 卡不再有"永久"这个形态。

`flags` 里**不含时间戳**，过期判断靠本地 `license.json` 里的 `activated_at`
加上 `minutes` —— 这是离线授权的固有弱点（删配置文件即可重置），
真要堵住得让主程序把首次激活时间也写进注册表。

### v2 密钥（⚠ 定稿后不可再动）

```python
_SALT = b"csbox-lic-v2"
_K1 = 1a3ed0edcf9fa9d1
_K2 = 7e2272a6b622956e
_K3 = 93af08ba9ccd55ba
_K4 = 60fa58d4fc4f8b22
secret = SHA256( xor(K1+K2+K3+K4, _SALT) + _SALT )
```

v1 与 v2 用两套独立密钥、两套独立设备哈希盐（`"pwa-lic|"` vs `"csbox-lic|"`）。
同一块主板在两版下会算出**不同**的设备码，这是刻意设计，防止跨版本混用。

### 双版本分派

验证时按归一化后的字符数自动选路径：**32 字符走 v2，24 字符走 v1**。
老卡继续可用，不需要做任何迁移。

### 文件

| 文件 | 职责 |
|---|---|
| `src/device.h` / `src/device.cpp` | WMI 设备探测 + 回退链 + 序列号归一化 |
| `src/license.h` / `src/license.cpp` | v1/v2 双版本：设备码、生成、解析、校验 |
| `tools/lic_ref.py` | **权威参照实现**（Python），C++ 结果与它不一致就是 C++ 错了 |
| `tools/lic_test.cpp` | C++ 对拍测试，40 项；`build.bat` 里跑不过就不继续 |
| `tools/keygen.cpp` | 发卡器（卖家专用，**不要打进发布包**） |
| `docs/license-v2.md` | 完整设计文档 |

### 发卡器用法

```bat
keygen.exe                              显示本机设备码（v1 / v2 都打）
keygen.exe <设备码>                     发 1 张临时卡（40 分钟，默认类型）
keygen.exe <设备码> -n 5                连发 5 张
keygen.exe <设备码> --serial 100        起始序号 100
keygen.exe <设备码> --temp              临时卡 40 分钟
keygen.exe <设备码> --month 3           3 个月月卡
keygen.exe <设备码> --annual 1          1 年年卡
keygen.exe <设备码> --v1                发旧版 24 字符格式（永久）
keygen.exe --decode <卡密>              查看卡密内容（含 minutes）
keygen.exe --check  <卡密> <设备码>      校验卡密归谁
```

设备码取自主程序「设置」页显示的那一串。卡密的 payload 里存的是**设备哈希**
而不是原始序列号，所以发卡器只需要客户报上来的设备码，不必知道主板序列号。

### 实测对拍结果

`build.bat` 全流程 exit=0，两套测试都 `ALL PASS`：

```
探针       [6] WMI 设备码        EA67-D504 ✓（与 Python 版一致）
卡密对拍   v1 设备码 EA67-D504-1A2B   → D622-4B10
          v2 设备码 EA67-D504-1A2B   → 3A00BD-857A3C
          两版卡密逐字符吻合 lic_ref.py
类型对拍   flags=0x10 临时卡 40 分钟 / 0x21 月卡 1 个月 / 0x31 年卡 1 年
          0x2F 月卡 15 个月 / 0x00 永久卡编号被拒 / 月卡参数为 0 被拒
本机真机   主板 231230705400760 → v1 码 EA67-D504 / v2 码 837E7D-8B79E5
          本机 v1 卡密 5JT5KB-ABHHOR-FAOEEC-ALRS4R（与 keygen.py 一致）
          v2 临时卡 0A1QWZCB-F7JG200G-R6TPXFFA-0P82QQNQ
          v2 月卡   0A1QWZCB-F7JG2011-ZHGTBX7S-Y2BKYH20
          v2 年卡   0A1QWZCB-F7JG201H-F1Q0F3EJ-8TP32K54
```

APK 发卡器（`keygen.html`）侧另有一个静态材料校验脚本
`D:\ds\CS Box\android\verify_html.py` —— 本机没有 JS 引擎可以跑 WebView 里的脚本，
它就负责把 HTML 里内嵌的密钥材料、盐值、时长常量、类型编号、自检向量
逐项从 `lic_ref.py` 取权威值对拍，并检查括号配对与函数/导出的完整性。
**改完 `keygen.html` 必须先跑它，再跑 `build_apk.py`。**

---

## 九、内核常量加密（`src\obf.h`）

### 为什么

编译出来的 exe 默认把字符串字面量明文塞在 `.rdata` 里，一条
`strings CSBox.exe | findstr lic` 就能把盐值、网关密钥、签名密钥全捞出来。
卡密算法再严谨，密钥摆在明面上也等于没有。

### 做法

编译期就把材料异或成密文写进 `.rdata`，运行时在栈上现解现用：

```cpp
#include "obf.h"

CS_STR("cs-pwa-lic-v1")            // -> std::string，明文只在栈上活一瞬
CS_CSTR("https://...")             // -> const char*，static 保证生命周期
CS_KEY({0x3f,0x7a, ... })          // -> std::array<uint8_t, N>，给密钥材料用
```

异或键是位置相关的（`mix(seed, i) = seed + i*31 + (i>>1)`），单一常数异或
会被频率分析一眼看穿。`seed` 由 `__COUNTER__` 生成，同一文件里每次展开都不同。

**只用在低频路径**（授权校验、请求签名、启动装配）。每帧渲染的热点绝不能放 ——
每次求值都是一次逐字节异或。

### ⚠ 踩过的坑：`sizeof` 含结尾 NUL

```cpp
#define CS_STR(s) (... constexpr size_t cs_n = sizeof(s) - 1; ...)
//                                    ^^^^^^^^^^^^^^^ 这个 -1 不能省
```

第一版写成 `sizeof(s)`，于是 `"cs-pwa-lic-v1"` 解出 14 字节、末尾多一个 `0x00`，
而旧代码用的是 `std::strlen`（13 字节）。多出来的那个 NUL 混进了异或盐和
SHA256 输入，**所有设备码和卡密全变**，`lic_test` 38 项断言集体失败。
判定方法是：如果全部设备码一起变，问题一定在 secret 的输入，不在 HMAC 本身。

### 已覆盖的常量

| 类别 | 位置 |
|---|---|
| v1/v2 盐、设备盐 | `src\license.cpp` |
| V1_K / V2_K（各 32 字节） | `src\license.cpp` |
| 完美 API 基址、Referer | `src\pwapi.cpp` |
| PAC 封禁端点 | `src\pacdb.cpp` |
| 5E 网关、HMAC 密钥、CA key、赛季号 | `src\api5e.cpp` |
| 5E 签名路径前缀 `/cranenew` | `src\api5e.cpp` |
| 5E 玩家档案基址 | `src\pw5e.cpp` |
| HTTP 自检 URL | `src\http.cpp` |

### 别忘了 `-s`

`build.bat` 的 `LDFLAGS` 带 `-s`（剥符号表）。不加的话函数名会留在 exe 里，
`match_uses_topcrane` 这种名字直接暴露网关路由逻辑。实测体积同时从
2127526 掉到 1389056。

`probe.exe` 和各类 `*_test.exe` 走 `CONSOLE` 标志，**不剥符号** —— 那些是
排查工具，留符号方便看崩溃栈。

### 验证方法

```powershell
foreach ($t in @("cs-pwa-lic-v1","csbox-lic-v2","pwa-lic|","csbox-lic|",
                 "pwaweblogin.wmpvp.com","pvp.wanmei.com","gate.5eplay.com",
                 "28137ed61f21705e2cddf498e22fae8f","cranenew","topcrane")) {
  $r = findstr /C:"$t" /M dist\CSBox.exe 2>$null
  if ($r) { "FOUND  $t" } else { "clean  $t" }
}
```

全部 `clean` 才算过。

### 残留（已知、可接受）

异常处理表里会留下 `ZN5csbox...` 形式的类型名（`pw5e_scan_pid`、
`season_stats_all`、`sqlite_selfcheck` 等），这是静态链接 libstdc++ 的
`.eh_frame` 内容，`-s` 剥不掉。它们只暴露命名空间和函数名，不含任何密钥、
URL 或算法常量。要彻底清掉得上 `-fno-exceptions` 或自己处理 `.eh_frame`，
代价大于收益。
