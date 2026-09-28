# CS Box

Windows 桌面工具：检测 **完美世界竞技平台** 与 **5E对战平台** 的对局状态，开赛瞬间拉取双方数据 —— 近 N 场战绩、平均 RT、当前段位与历史最高段位，并标出**有封禁历史的选手**。

C++20 重写版，**零第三方依赖**：WinHTTP、bcrypt、GDI+、WMI、自写只读 SQLite 读取器全部走系统库。

---

## 功能

- **双平台识别** —— 完美侧读本地 IPC 缓存 + 官方 web 接口；5E 侧从客户端进程内存取 JWT
- **赛前面板** —— 己方 5 人 / 对方 5 人并列，段位、RT、近 N 场全在视野内
- **封禁历史** —— 命中完美官方封禁名单时标出封禁类型、时长与时间，含已解封/已撤销的历史记录
- **永久卡密** —— 离线校验，HMAC 绑定主板设备码，无需联网服务器
- **内核常量加密** —— 密钥与盐在编译期进密文，运行时栈上现解现用（`src/obf.h`）

## 构建

只要一个 MinGW-w64 工具链（推荐 WinLibs GCC 16.2.0 + UCRT，解压即用），详见 **[BUILD.md](BUILD.md)**。

```bat
build.bat
```

先跑环境探针，全绿才继续编主程序。产物落在 `dist\`。

手动等价命令：

```bat
windres resources\app.rc -O coff -o build\app.res

g++ -std=c++20 -O2 -municode -DUNICODE -D_UNICODE -DWINVER=0x0A00 -D_WIN32_WINNT=0x0A00 ^
    -Isrc -mwindows src\*.cpp build\app.res -o dist\CSBox.exe ^
    -s -static -static-libgcc -static-libstdc++ ^
    -lwinhttp -lgdiplus -lbcrypt -lwbemuuid -lole32 -loleaut32 -lcomctl32 ^
    -luxtheme -lshlwapi -lurlmon -lgdi32 -luser32 -lkernel32 -lpsapi
```

`-Isrc` 不能漏，头文件都在 `src\` 下。`-s` 剥符号表 —— 不加的话函数名会把内部逻辑讲出来。

## 目录

```
src\        内核 —— 授权、加密、设备指纹、平台 API、渲染
tools\      开发工具 —— 环境探针、自检、发卡器、截图、差异比对
docs\       设计文档
resources\  图标与清单
BUILD.md    工具链下载 + 构建 + 踩坑记录
setup.iss   Inno Setup 安装脚本
```

## 安装程序

需要 Inno Setup 6，自带 `ChineseSimplified.isl` 语言包：

```bat
"C:\Program Files (x86)\Inno Setup 6\ISCC.exe" setup.iss
```

输出 `dist\CSBox安装程序<版本号>.exe`（如 `dist\CSBox安装程序1.0.10.exe`）。`AppId` 与早期版本一致，覆盖安装不会在「应用和功能」里并排出现两条。

---

> ⚠ **本仓库含密钥材料，必须保持私有。**
> 卡密盐、网关签名密钥、设备指纹样例都在源码里。公开等同于作废授权体系。
