@echo off
rem ============================================================
rem  RT parity check -- program RT vs platform RT
rem  Compiles tools\pw_rt_verify.cpp and runs it (needs network).
rem  Pure ASCII on purpose: build.bat is GBK-encoded, this file
rem  may be invoked from any codepage.
rem ============================================================
setlocal
pushd "%~dp0.."
set "ROOT=%CD%"
set "PATH=C:\mingw64\bin;%PATH%"

set "CXXFLAGS=-std=c++20 -O2 -municode -DUNICODE -D_UNICODE -DWINVER=0x0A00 -D_WIN32_WINNT=0x0A00 -Wall -Wextra -Wno-unused-parameter -Wno-cast-function-type -Wno-comment -Wno-unknown-pragmas"
set "CONSOLE=-static -static-libgcc -static-libstdc++ -mconsole"
set "LIBS=-lwinhttp -lgdiplus -lbcrypt -lwbemuuid -lole32 -loleaut32 -lcomctl32 -luxtheme -lshlwapi -lurlmon -lgdi32 -luser32 -lkernel32 -lpsapi"

g++ %CXXFLAGS% "%ROOT%\tools\pw_rt_verify.cpp" "%ROOT%\src\base.cpp" "%ROOT%\src\json.cpp" "%ROOT%\src\http.cpp" "%ROOT%\src\crypto.cpp" "%ROOT%\src\wmcred.cpp" "%ROOT%\src\pwapi.cpp" "%ROOT%\src\sqlite_lite.cpp" "%ROOT%\src\pwsrc.cpp" -o "%ROOT%\dist\pw_rt_verify.exe" %CONSOLE% %LIBS%
if errorlevel 1 (
  echo   [X] pw_rt_verify compile failed
  popd
  exit /b 1
)
echo   [OK] dist\pw_rt_verify.exe

"%ROOT%\dist\pw_rt_verify.exe"
set "RC=%errorlevel%"
popd
exit /b %RC%
