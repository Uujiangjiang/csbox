# 往 build.bat 里插入 pwsrc_test 段（放在 pw2_test 之后、5E 之前）。
# build.bat 必须是 CRLF 行尾，否则 cmd.exe 逐行乱解析。
import sys

P = r"D:\ds\CS Box C++\build.bat"

raw = open(P, "rb").read()
text = raw.decode("utf-8")

ANCHOR = (
    'if not "%PW2%"=="0" (\r\n'
    '  echo   [!] 完美接口层第二批有未通过项\r\n'
    '  exit /b %PW2%\r\n'
    ')\r\n'
)

if "pwsrc_test" in text:
    print("已经存在 pwsrc_test 段，跳过")
    sys.exit(0)

if ANCHOR not in text:
    print("找不到锚点（pw2_test 段尾）")
    sys.exit(1)

NEW = (
    '\r\n'
    'rem ---------------------------------------------------------- 完美数据层/渲染层\r\n'
    'echo.\r\n'
    'echo === 编译 tools\\pwsrc_test.cpp ===\r\n'
    'g++ %CXXFLAGS% "%ROOT%\\tools\\pwsrc_test.cpp" "%ROOT%\\src\\base.cpp" '
    '"%ROOT%\\src\\json.cpp" "%ROOT%\\src\\http.cpp" "%ROOT%\\src\\crypto.cpp" '
    '"%ROOT%\\src\\wmcred.cpp" "%ROOT%\\src\\pwapi.cpp" "%ROOT%\\src\\sqlite_lite.cpp" '
    '"%ROOT%\\src\\pwsrc.cpp" -o "%OUT%\\pwsrc_test.exe" %CONSOLE% %LIBS%\r\n'
    'if errorlevel 1 (\r\n'
    '  echo   [X] pwsrc_test 编译失败\r\n'
    '  exit /b 1\r\n'
    ')\r\n'
    'echo   [OK] dist\\pwsrc_test.exe\r\n'
    '\r\n'
    'echo.\r\n'
    'echo --- 运行完美数据层 / 渲染层（含真机段，需要网络）---\r\n'
    '"%OUT%\\pwsrc_test.exe"\r\n'
    'set "PSRC=%errorlevel%"\r\n'
    'echo.\r\n'
    'if not "%PSRC%"=="0" (\r\n'
    '  echo   [!] 完美数据层有未通过项\r\n'
    '  exit /b %PSRC%\r\n'
    ')\r\n'
)

text = text.replace(ANCHOR, ANCHOR + NEW, 1)

data = text.encode("utf-8")
open(P, "wb").write(data)

# 自检：不能有裸 LF
crlf = data.count(b"\r\n")
bare = data.count(b"\n") - crlf
lines = text.split("\r\n")
idx = next((i for i, l in enumerate(lines) if "pwsrc_test" in l), -1)
print("插入完成：pwsrc_test 首个出现在第 %d 行" % (idx + 1))
print("CRLF %d · 裸 LF %d · 字节 %d" % (crlf, bare, len(data)))
