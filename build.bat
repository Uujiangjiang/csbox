@echo off
rem ============================================================
rem  CS Box C++ 版 · 构建脚本
rem  需要：C:\mingw64\bin 在 PATH 上（见 BUILD.md）
rem ============================================================
setlocal enabledelayedexpansion
chcp 65001 >nul

set "ROOT=%~dp0"
set "ROOT=%ROOT:~0,-1%"
set "OUT=%ROOT%\dist"
set "OBJ=%ROOT%\build"

if not exist "%OUT%" mkdir "%OUT%"
if not exist "%OBJ%" mkdir "%OBJ%"

echo.
echo === 检查工具链 ===
rem 优先用 PATH 上的 g++；找不到就自动尝试常见解压位置，
rem 免得每次开新终端都要重新配 PATH。
where g++ >nul 2>nul
if errorlevel 1 (
  if exist "C:\mingw64\bin\g++.exe" (
    set "PATH=C:\mingw64\bin;%PATH%"
    echo   已自动加入 C:\mingw64\bin
  )
)
where g++ >nul 2>nul
if errorlevel 1 (
  echo.
  echo   [X] 找不到 g++。
  echo.
  echo   请先按 BUILD.md 下载并解压 WinLibs MinGW-w64 到 C:\mingw64，
  echo   然后把 C:\mingw64\bin 加进 PATH，再重新运行本脚本。
  echo.
  echo   GitHub 主站不可达时，用代理前缀拼直链：
  echo   curl -L -o winlibs.7z "https://ghproxy.net/https://github.com/brechtsanders/winlibs_mingw/releases/download/16.2.0posix-14.0.0-ucrt-r1/winlibs-x86_64-posix-seh-gcc-16.2.0-mingw-w64ucrt-14.0.0-r1.7z"
  echo   curl -L -o 7zr.exe "https://www.7-zip.org/a/7zr.exe"
  echo   7zr.exe x winlibs.7z -oC:\ -y
  echo.
  exit /b 1
)
for /f "tokens=*" %%v in ('g++ --version 2^>^&1 ^| findstr /r "g++"') do (
  echo   %%v
  goto :ver_done
)
:ver_done
where windres >nul 2>nul && echo   windres  OK

set "CXXFLAGS=-std=c++20 -O2 -municode -DUNICODE -D_UNICODE -DWINVER=0x0A00 -D_WIN32_WINNT=0x0A00 -Wall -Wextra -Wno-unused-parameter -Wno-cast-function-type -Wno-comment -Wno-unknown-pragmas"
set "LDFLAGS=-s -static -static-libgcc -static-libstdc++ -mwindows"
set "CONSOLE=-static -static-libgcc -static-libstdc++ -mconsole"
set "LIBS=-lwinhttp -lgdiplus -lbcrypt -lwbemuuid -lole32 -loleaut32 -lcomctl32 -luxtheme -lshlwapi -lurlmon -lgdi32 -luser32 -lkernel32 -lpsapi"

rem ---------------------------------------------------------- 探针（控制台）
echo.
echo === 编译 tools\probe.cpp ===
g++ %CXXFLAGS% "%ROOT%\tools\probe.cpp" -o "%OUT%\probe.exe" %CONSOLE% %LIBS%
if errorlevel 1 (
  echo   [X] 探针编译失败
  exit /b 1
)
echo   [OK] dist\probe.exe

echo.
echo --- 运行探针 ---
"%OUT%\probe.exe"
set "PROBE=%errorlevel%"
echo.
if not "%PROBE%"=="0" (
  echo   [!] 探针返回 %PROBE%，有项目未通过，先修好再继续
  exit /b %PROBE%
)

rem ---------------------------------------------------------- json/http/pacdb/凭据 自测
echo.
echo === 编译 tools\io_test.cpp ===
g++ %CXXFLAGS% "%ROOT%\tools\io_test.cpp" "%ROOT%\src\base.cpp" "%ROOT%\src\json.cpp" "%ROOT%\src\http.cpp" "%ROOT%\src\crypto.cpp" "%ROOT%\src\pacdb.cpp" "%ROOT%\src\wmcred.cpp" -o "%OUT%\io_test.exe" %CONSOLE% %LIBS%
if errorlevel 1 (
  echo   [X] io_test 编译失败
  exit /b 1
)
echo   [OK] dist\io_test.exe

echo.
echo --- 运行 json + http + 封禁库 + 凭据 自测 ---
"%OUT%\io_test.exe"
set "IO=%errorlevel%"
echo.
if not "%IO%"=="0" (
  echo   [!] io 自测有未通过项
  exit /b %IO%
)

rem ---------------------------------------------------------- 对局判定 + 段位表
echo.
echo === 编译 tools\ms_test.cpp ===
g++ %CXXFLAGS% "%ROOT%\tools\ms_test.cpp" "%ROOT%\src\base.cpp" "%ROOT%\src\json.cpp" "%ROOT%\src\matchstate.cpp" "%ROOT%\src\levels.cpp" -o "%OUT%\ms_test.exe" %CONSOLE% %LIBS%
if errorlevel 1 (
  echo   [X] ms_test 编译失败
  exit /b 1
)
echo   [OK] dist\ms_test.exe

echo.
echo --- 运行对局判定 + 段位表自测 ---
"%OUT%\ms_test.exe"
set "MS=%errorlevel%"
echo.
if not "%MS%"=="0" (
  echo   [!] 对局判定自测有未通过项
  exit /b %MS%
)

rem ---------------------------------------------------------- 完美接口层（真机对拍）
echo.
echo === 编译 tools\pw_test.cpp ===
g++ %CXXFLAGS% "%ROOT%\tools\pw_test.cpp" "%ROOT%\src\base.cpp" "%ROOT%\src\json.cpp" "%ROOT%\src\http.cpp" "%ROOT%\src\crypto.cpp" "%ROOT%\src\wmcred.cpp" "%ROOT%\src\pwapi.cpp" "%ROOT%\src\sqlite_lite.cpp" -o "%OUT%\pw_test.exe" %CONSOLE% %LIBS%
if errorlevel 1 (
  echo   [X] pw_test 编译失败
  exit /b 1
)
echo   [OK] dist\pw_test.exe

echo.
echo --- 运行完美接口层对拍 ---
"%OUT%\pw_test.exe"
set "PW=%errorlevel%"
echo.
if not "%PW%"=="0" (
  echo   [!] 完美接口层对拍有未通过项
  exit /b %PW%
)

rem ---------------------------------------------------------- 完美接口层 · 第二批
echo.
echo === 编译 tools\pw2_test.cpp ===
g++ %CXXFLAGS% "%ROOT%\tools\pw2_test.cpp" "%ROOT%\src\base.cpp" "%ROOT%\src\json.cpp" "%ROOT%\src\http.cpp" "%ROOT%\src\crypto.cpp" "%ROOT%\src\wmcred.cpp" "%ROOT%\src\pwapi.cpp" "%ROOT%\src\sqlite_lite.cpp" -o "%OUT%\pw2_test.exe" %CONSOLE% %LIBS%
if errorlevel 1 (
  echo   [X] pw2_test 编译失败
  exit /b 1
)
echo   [OK] dist\pw2_test.exe

echo.
echo --- 运行完美接口层第二批 ---
"%OUT%\pw2_test.exe"
set "PW2=%errorlevel%"
echo.
if not "%PW2%"=="0" (
  echo   [!] 完美接口层第二批有未通过项
  exit /b %PW2%
)

rem ---------------------------------------------------------- 完美数据层/渲染层
echo.
echo === 编译 tools\pwsrc_test.cpp ===
g++ %CXXFLAGS% "%ROOT%\tools\pwsrc_test.cpp" "%ROOT%\src\base.cpp" "%ROOT%\src\json.cpp" "%ROOT%\src\http.cpp" "%ROOT%\src\crypto.cpp" "%ROOT%\src\wmcred.cpp" "%ROOT%\src\pwapi.cpp" "%ROOT%\src\sqlite_lite.cpp" "%ROOT%\src\pwsrc.cpp" -o "%OUT%\pwsrc_test.exe" %CONSOLE% %LIBS%
if errorlevel 1 (
  echo   [X] pwsrc_test 编译失败
  exit /b 1
)
echo   [OK] dist\pwsrc_test.exe

echo.
echo --- 运行完美数据层 / 渲染层（含真机段，需要网络）---
"%OUT%\pwsrc_test.exe"
set "PSRC=%errorlevel%"
echo.
if not "%PSRC%"=="0" (
  echo   [!] 完美数据层有未通过项
  exit /b %PSRC%
)

rem ---------------------------------------------------------- 5E 客户端内存扫描
echo.
echo === 编译 tools\e5_test.cpp ===
g++ %CXXFLAGS% "%ROOT%\tools\e5_test.cpp" "%ROOT%\src\base.cpp" "%ROOT%\src\json.cpp" "%ROOT%\src\http.cpp" "%ROOT%\src\crypto.cpp" "%ROOT%\src\matchstate.cpp" "%ROOT%\src\pw5e.cpp" "%ROOT%\src\wmcred.cpp" -o "%OUT%\e5_test.exe" %CONSOLE% %LIBS%
if errorlevel 1 (
  echo   [X] e5_test 编译失败
  exit /b 1
)
echo   [OK] dist\e5_test.exe

echo.
echo --- 运行 5E 客户端内存扫描自测 ---
"%OUT%\e5_test.exe"
set "E5=%errorlevel%"
echo.
if not "%E5%"=="0" (
  echo   [!] 5E 内存扫描自测有未通过项
  exit /b %E5%
)

rem ---------------------------------------------------------- 5E 网关接口层
echo.
echo === 编译 tools\e5api_test.cpp ===
g++ %CXXFLAGS% "%ROOT%\tools\e5api_test.cpp" "%ROOT%\src\base.cpp" "%ROOT%\src\json.cpp" "%ROOT%\src\http.cpp" "%ROOT%\src\crypto.cpp" "%ROOT%\src\matchstate.cpp" "%ROOT%\src\pw5e.cpp" "%ROOT%\src\wmcred.cpp" "%ROOT%\src\api5e.cpp" -o "%OUT%\e5api_test.exe" %CONSOLE% %LIBS%
if errorlevel 1 (
  echo   [X] e5api_test 编译失败
  exit /b 1
)
echo   [OK] dist\e5api_test.exe

echo.
echo --- 运行 5E 网关接口层自测 ---
"%OUT%\e5api_test.exe"
set "E5A=%errorlevel%"
echo.
if not "%E5A%"=="0" (
  echo   [!] 5E 网关接口层自测有未通过项
  exit /b %E5A%
)

rem ---------------------------------------------------------- 卡密对拍 + 发卡器（控制台）
rem ---------------------------------------------------------- RT parity (network)
rem   program RT must equal platform RT; script kept ASCII-only
echo.
echo === RT parity check ===
call "%ROOT%\tools\rt_verify.bat"
set "RTV=%errorlevel%"
echo.
if not "%RTV%"=="0" (
  echo   [!] RT parity FAILED
  exit /b %RTV%
)

echo.
echo === 编译 tools\lic_test.cpp ===
g++ %CXXFLAGS% "%ROOT%\tools\lic_test.cpp" "%ROOT%\src\base.cpp" "%ROOT%\src\crypto.cpp" "%ROOT%\src\device.cpp" "%ROOT%\src\license.cpp" -o "%OUT%\lic_test.exe" %CONSOLE% %LIBS%
if errorlevel 1 (
  echo   [X] 卡密对拍测试编译失败
  exit /b 1
)
echo   [OK] dist\lic_test.exe

echo.
echo --- 运行卡密对拍 ---
"%OUT%\lic_test.exe"
set "LIC=%errorlevel%"
echo.
if not "%LIC%"=="0" (
  echo   [!] 卡密对拍有 %LIC% 项不一致，先修好再继续
  exit /b %LIC%
)

echo.
echo === 编译 tools\keygen.cpp（发卡器）===
g++ %CXXFLAGS% "%ROOT%\tools\keygen.cpp" "%ROOT%\src\base.cpp" "%ROOT%\src\crypto.cpp" "%ROOT%\src\device.cpp" "%ROOT%\src\license.cpp" -o "%OUT%\keygen.exe" %CONSOLE% %LIBS%
if errorlevel 1 (
  echo   [X] 发卡器编译失败
  exit /b 1
)
echo   [OK] dist\keygen.exe

rem ---------------------------------------------------------- 主程序（GUI）
if not exist "%ROOT%\src\main.cpp" (
  echo.
  echo === 主程序骨架尚未就绪，本次只产出探针与自测 ===
  exit /b 0
)

echo.
echo === 编译主程序 ===
rem 路径含空格（"CS Box C++"），for 会把用来保护空格的引号剥掉，
rem 所以必须用 %%~ff 拿绝对路径再自己补一对引号，否则 g++ 收到的
rem 是"D:\ds\CS"和"Box"两个参数。
set "SRCS="
for %%f in ("%ROOT%\src\*.cpp") do set SRCS=!SRCS! "%%~ff"

set "RES="
rem 同样因为路径含空格，这里存成带引号的字符串，下面直接展开
if exist "%ROOT%\resources\app.res" set RES="%ROOT%\resources\app.res"
if exist "%ROOT%\resources\app.rc" (
  echo   编译资源 resources\app.rc
  windres "%ROOT%\resources\app.rc" -O coff -o "%OBJ%\app.res"
  if errorlevel 1 ( echo   [X] 资源编译失败 & exit /b 1 )
  set RES="%OBJ%\app.res"
)

g++ %CXXFLAGS% !SRCS! !RES! -o "%OUT%\CSBox.exe" %LDFLAGS% %LIBS%
if errorlevel 1 (
  echo   [X] 主程序编译失败
  exit /b 1
)
echo   [OK] dist\CSBox.exe

for %%f in ("%OUT%\CSBox.exe") do echo   大小: %%~zf 字节
echo.
echo === 完成 ===
exit /b 0
