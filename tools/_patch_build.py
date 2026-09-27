import sys

sys.stdout.reconfigure(encoding="utf-8", errors="ignore")

P = r"D:\ds\CS Box C++\build.bat"
raw = open(P, "r", encoding="utf-8", newline="").read()
lines = raw.split("\r\n") if "\r\n" in raw else raw.split("\n")
eol = "\r\n" if "\r\n" in raw else "\n"

changed = []

# 1) pw_test 现在要链 sqlite_lite（pwapi.cpp 依赖它）
for i, ln in enumerate(lines):
    if "pw_test.cpp" in ln and "g++" in ln and "sqlite_lite.cpp" not in ln:
        lines[i] = ln.replace('"%ROOT%\\src\\pwapi.cpp"',
                              '"%ROOT%\\src\\pwapi.cpp" "%ROOT%\\src\\sqlite_lite.cpp"')
        changed.append("pw_test 链接 sqlite_lite (line %d)" % (i + 1))

# 2) 在 pw_test 段结束、5E 段开始之前插入 pw2_test 段
anchor = -1
for i, ln in enumerate(lines):
    if "5E 客户端内存扫描" in ln and ln.strip().startswith("rem"):
        anchor = i
        break

if anchor < 0:
    print("!! 找不到 5E 段锚点")
    sys.exit(1)

block = [
    "rem ---------------------------------------------------------- 完美接口层 · 第二批",
    "echo.",
    "echo === 编译 tools\\pw2_test.cpp ===",
    'g++ %CXXFLAGS% "%ROOT%\\tools\\pw2_test.cpp" "%ROOT%\\src\\base.cpp" "%ROOT%\\src\\json.cpp" '
    '"%ROOT%\\src\\http.cpp" "%ROOT%\\src\\crypto.cpp" "%ROOT%\\src\\wmcred.cpp" '
    '"%ROOT%\\src\\pwapi.cpp" "%ROOT%\\src\\sqlite_lite.cpp" -o "%OUT%\\pw2_test.exe" %CONSOLE% %LIBS%',
    "if errorlevel 1 (",
    "  echo   [X] pw2_test 编译失败",
    "  exit /b 1",
    ")",
    "echo   [OK] dist\\pw2_test.exe",
    "",
    "echo.",
    "echo --- 运行完美接口层第二批 ---",
    '"%OUT%\\pw2_test.exe"',
    'set "PW2=%errorlevel%"',
    "echo.",
    'if not "%PW2%"=="0" (',
    "  echo   [!] 完美接口层第二批有未通过项",
    "  exit /b %PW2%",
    ")",
    "",
]
lines[anchor:anchor] = block
changed.append("插入 pw2_test 段 (line %d)" % (anchor + 1))

out = eol.join(lines)
open(P, "w", encoding="utf-8", newline="").write(out)

d = open(P, "rb").read()
print("改动:", "; ".join(changed))
print("CRLF %d · 裸 LF %d · 字节 %d" % (d.count(b"\r\n"), d.count(b"\n") - d.count(b"\r\n"), len(d)))
