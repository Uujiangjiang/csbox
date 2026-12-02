@echo off
setlocal EnableExtensions DisableDelayedExpansion
rem Locate the toolchain: WinLibs unpacked at C:\mingw64 first, msys64 as fallback.
rem Edit the search list below to match your installation.
set "TOOLCHAIN="
for %%D in ("C:\mingw64\bin" "C:\msys64\ucrt64\bin") do (
    if not defined TOOLCHAIN if exist "%%~D\g++.exe" set "TOOLCHAIN=%%~D"
)
if not defined TOOLCHAIN (
    echo [ERROR] No g++.exe found in C:\mingw64\bin or C:\msys64\ucrt64\bin.
    echo Edit the search list in this script to match your installation.
    exit /b 1
)
set "PATH=%TOOLCHAIN%;%PATH%"

for %%T in (g++.exe gcc.exe windres.exe ld.exe) do (
    if not exist "%TOOLCHAIN%\%%T" (
        echo [ERROR] Missing tool: "%TOOLCHAIN%\%%T"
        echo Edit TOOLCHAIN in this script to match your installation.
        exit /b 1
    )
)

pushd "%~dp0"
if errorlevel 1 exit /b 1

if not exist "build\local\" mkdir "build\local"
if not exist "build\local\" goto :failed
if not exist "dist\" mkdir "dist"
if not exist "dist\" goto :failed

rem Relative, quoted source paths also work when the project path has spaces.
> "build\local\sources.rsp" (
    for %%F in (src\*.cpp) do echo "src/%%~nxF"
)
if errorlevel 1 goto :failed

set "CXXFLAGS=-std=c++20 -O2 -municode -DUNICODE -D_UNICODE -DWINVER=0x0A00 -D_WIN32_WINNT=0x0A00 -Isrc -Wall -Wextra -Wno-unused-parameter -Wno-cast-function-type -Wno-comment -Wno-unknown-pragmas"
set "LDFLAGS=-s -static -static-libgcc -static-libstdc++ -mwindows"
set "LIBS=-lwinhttp -lgdiplus -lbcrypt -lwbemuuid -lole32 -loleaut32 -lcomctl32 -luxtheme -lshlwapi -lurlmon -lgdi32 -luser32 -lkernel32 -lpsapi -lshell32 -ladvapi32 -lcomdlg32"

echo [1/2] Compiling resources...
"%TOOLCHAIN%\windres.exe" --codepage=65001 -I "resources" "resources\app.rc" -O coff -o "build\local\app.res"
if errorlevel 1 goto :failed

echo [2/2] Compiling CS Box...
"%TOOLCHAIN%\g++.exe" %CXXFLAGS% @"build\local\sources.rsp" "build\local\app.res" -o "build\local\CSBox.exe" %LDFLAGS% %LIBS%
if errorlevel 1 goto :failed

rem Publish only after a successful build; do not run the application or tests.
copy /y "build\local\CSBox.exe" "dist\CSBox.exe" >nul
if errorlevel 1 goto :failed
echo [OK] Output: "%CD%\dist\CSBox.exe"
popd
exit /b 0

:failed
echo [ERROR] Build failed. See the error messages above.
popd
exit /b 1
