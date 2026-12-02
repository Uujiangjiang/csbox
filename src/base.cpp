// CS Box C++ 版 · 基础工具实现

#include "base.h"

#include <cstdarg>
#include <cstdio>
#include <ctime>
#include <algorithm>

namespace csbox {

// ------------------------------------------------------------------ UTF

std::wstring u8_to_w(const std::string& s)
{
    if (s.empty()) return L"";
    int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), nullptr, 0);
    if (n <= 0) return L"";
    std::wstring out((size_t)n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), &out[0], n);
    return out;
}

std::string w_to_u8(const std::wstring& s)
{
    if (s.empty()) return "";
    int n = WideCharToMultiByte(CP_UTF8, 0, s.c_str(), (int)s.size(),
                                nullptr, 0, nullptr, nullptr);
    if (n <= 0) return "";
    std::string out((size_t)n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, s.c_str(), (int)s.size(),
                        &out[0], n, nullptr, nullptr);
    return out;
}

// ------------------------------------------------------------------ 字符串

template <typename C>
static std::basic_string<C> trim_impl(const std::basic_string<C>& s)
{
    const C* ws = nullptr;
    if constexpr (sizeof(C) == 1) ws = (const C*)" \t\r\n\f\v";
    else                          ws = (const C*)L" \t\r\n\f\v";
    size_t a = s.find_first_not_of(ws);
    if (a == std::basic_string<C>::npos) return {};
    size_t b = s.find_last_not_of(ws);
    return s.substr(a, b - a + 1);
}

std::string  trim(const std::string& s)  { return trim_impl<char>(s); }
std::wstring trim(const std::wstring& s) { return trim_impl<wchar_t>(s); }

std::string lower(std::string s)
{
    std::transform(s.begin(), s.end(), s.begin(),
                   [](unsigned char c) { return (char)tolower(c); });
    return s;
}
std::wstring lower(std::wstring s)
{
    std::transform(s.begin(), s.end(), s.begin(),
                   [](wchar_t c) { return (wchar_t)towlower(c); });
    return s;
}
std::string upper(std::string s)
{
    std::transform(s.begin(), s.end(), s.begin(),
                   [](unsigned char c) { return (char)toupper(c); });
    return s;
}
std::wstring upper(std::wstring s)
{
    std::transform(s.begin(), s.end(), s.begin(),
                   [](wchar_t c) { return (wchar_t)towupper(c); });
    return s;
}

bool starts_with(const std::string& s, const std::string& p)
{
    return s.size() >= p.size() && s.compare(0, p.size(), p) == 0;
}
bool ends_with(const std::string& s, const std::string& p)
{
    return s.size() >= p.size() && s.compare(s.size() - p.size(), p.size(), p) == 0;
}

std::vector<std::string> split(const std::string& s, char delim)
{
    std::vector<std::string> out;
    std::string cur;
    for (char c : s)
    {
        if (c == delim) { out.push_back(cur); cur.clear(); }
        else cur.push_back(c);
    }
    out.push_back(cur);
    return out;
}

std::string join(const std::vector<std::string>& v, const std::string& sep)
{
    std::string out;
    for (size_t i = 0; i < v.size(); ++i)
    {
        if (i) out += sep;
        out += v[i];
    }
    return out;
}

std::string format(const char* fmt, ...)
{
    char stack_buf[1024];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(stack_buf, sizeof(stack_buf), fmt, ap);
    va_end(ap);
    if (n < 0) return {};
    if ((size_t)n < sizeof(stack_buf)) return std::string(stack_buf, (size_t)n);

    std::string big((size_t)n + 1, '\0');
    va_start(ap, fmt);
    vsnprintf(&big[0], big.size(), fmt, ap);
    va_end(ap);
    big.resize((size_t)n);
    return big;
}

// ------------------------------------------------------------------ 时间

int64_t now_unix()
{
    FILETIME ft{};
    GetSystemTimeAsFileTime(&ft);
    ULARGE_INTEGER u;
    u.LowPart = ft.dwLowDateTime;
    u.HighPart = ft.dwHighDateTime;
    // 100ns since 1601-01-01 -> seconds since 1970-01-01
    return (int64_t)((u.QuadPart - 116444736000000000ULL) / 10000000ULL);
}

int64_t now_unix_ms()
{
    FILETIME ft{};
    GetSystemTimeAsFileTime(&ft);
    ULARGE_INTEGER u;
    u.LowPart = ft.dwLowDateTime;
    u.HighPart = ft.dwHighDateTime;
    // 100ns -> ms
    return (int64_t)((u.QuadPart - 116444736000000000ULL) / 10000ULL);
}

// 单调时钟，用于测量耗时（不受系统时间调整影响）
int64_t monotonic_ms()
{
    return (int64_t)GetTickCount64();
}

static std::string fmt_time(int64_t sec, const char* pattern)
{
    time_t t = (time_t)sec;
    struct tm tmv{};
    // MinGW-w64 <time.h> 声明的是 errno_t localtime_s(struct tm*, const time_t*)，
    // 参数顺序与 MSVC 相同（反过来会被编译器直接拦下）；POSIX 的 localtime_r
    // 在 MinGW 下需要 _POSIX_C_SOURCE 才声明。故统一用 localtime_s。
    if (localtime_s(&tmv, &t) != 0) return "";
    char buf[64] = {};
    strftime(buf, sizeof(buf), pattern, &tmv);
    return buf;
}

std::string fmt_local(int64_t sec) { return fmt_time(sec, "%Y-%m-%d %H:%M:%S"); }
std::string fmt_date(int64_t sec)  { return fmt_time(sec, "%Y-%m-%d"); }

// ------------------------------------------------------------------ 路径

static bool ensure_dir(const std::wstring& d)
{
    if (d.empty()) return false;
    if (dir_exists(d)) return true;
    DWORD attr = GetFileAttributesW(d.c_str());
    if (attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_DIRECTORY)) return true;
    CreateDirectoryW(d.c_str(), nullptr);
    return dir_exists(d);
}

bool path_exists(const std::wstring& p)
{
    return GetFileAttributesW(p.c_str()) != INVALID_FILE_ATTRIBUTES;
}

bool file_exists(const std::wstring& p)
{
    DWORD a = GetFileAttributesW(p.c_str());
    return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
}

bool dir_exists(const std::wstring& p)
{
    DWORD a = GetFileAttributesW(p.c_str());
    return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY);
}

bool make_dirs(const std::wstring& p)
{
    if (p.empty()) return false;
    std::wstring cur;
    for (size_t i = 0; i < p.size(); ++i)
    {
        cur.push_back(p[i]);
        if (p[i] == L'\\' || p[i] == L'/' || i + 1 == p.size())
        {
            // "C:" / "C:\" 这种盘符前缀已经存在，不该也不能去创建它。
            // ★ 这里曾经写成 cur.size() >= 3，于是 cur[1]==':' 对**所有**以盘符
            //   开头的中间前缀都成立（C:\Users\、C:\Users\Uu\ ...），整条链全被
            //   continue 跳掉，ensure_dir 一次都没调用过。目录已存在时看不出来，
            //   一旦要新建（比如 %TEMP%\csbox_ipc_<sid>）就整体失败。
            if (cur.size() <= 3 && cur.size() >= 2 && cur[1] == L':') continue;
            if (!ensure_dir(cur)) return false;
        }
    }
    return dir_exists(p);
}

std::wstring appdata_dir()
{
    wchar_t buf[MAX_PATH] = {};
    DWORD n = GetEnvironmentVariableW(L"APPDATA", buf, MAX_PATH);
    if (n > 0 && n < MAX_PATH) return buf;
    DWORD m = GetEnvironmentVariableW(L"USERPROFILE", buf, MAX_PATH);
    if (m > 0 && m < MAX_PATH)
    {
        std::wstring s = buf;
        if (!s.empty() && s.back() == L'\\') s.pop_back();
        return s + L"\\AppData\\Roaming";
    }
    return L".";
}

std::wstring pwstat_dir()
{
    std::wstring d = appdata_dir() + L"\\pwstat";
    make_dirs(d);
    return d;
}

std::optional<std::vector<uint8_t>> read_file(const std::wstring& path)
{
    // FILE_SHARE_DELETE 一并给出：Chromium 的缓存块 / SQLite 库文件常被
    // 客户端以「允许删除」的方式持有，少这一位就会打开失败。
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ,
                           FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                           nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return std::nullopt;

    LARGE_INTEGER sz{};
    if (!GetFileSizeEx(h, &sz) || sz.QuadPart < 0)
    {
        CloseHandle(h);
        return std::nullopt;
    }
    std::vector<uint8_t> data((size_t)sz.QuadPart);
    size_t got = 0;
    while (got < data.size())
    {
        DWORD chunk = (DWORD)std::min<size_t>(data.size() - got, 1u << 24);
        DWORD rd = 0;
        if (!ReadFile(h, data.data() + got, chunk, &rd, nullptr) || rd == 0) break;
        got += rd;
    }
    CloseHandle(h);
    data.resize(got);
    return data;
}

std::optional<std::string> read_text(const std::wstring& path)
{
    auto raw = read_file(path);
    if (!raw) return std::nullopt;
    size_t off = 0;
    // 去 UTF-8 BOM（%APPDATA%\pwstat\pw_credentials.json 就带 BOM）
    if (raw->size() >= 3 &&
        (*raw)[0] == 0xEF && (*raw)[1] == 0xBB && (*raw)[2] == 0xBF)
        off = 3;
    return std::string((const char*)raw->data() + off, raw->size() - off);
}

bool write_text_atomic(const std::wstring& path, const std::string& utf8)
{
    std::wstring tmp = path + L".tmp";
    HANDLE h = CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr,
                           CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;

    size_t off = 0;
    bool ok = true;
    while (off < utf8.size())
    {
        DWORD chunk = (DWORD)std::min<size_t>(utf8.size() - off, 1u << 20);
        DWORD wr = 0;
        if (!WriteFile(h, utf8.data() + off, chunk, &wr, nullptr) || wr == 0)
        {
            ok = false;
            break;
        }
        off += wr;
    }
    FlushFileBuffers(h);
    CloseHandle(h);
    if (!ok)
    {
        DeleteFileW(tmp.c_str());
        return false;
    }
    return MoveFileExW(tmp.c_str(), path.c_str(),
                       MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0;
}

std::wstring exe_dir()
{
    wchar_t buf[MAX_PATH * 2] = {};
    DWORD n = GetModuleFileNameW(nullptr, buf, (DWORD)(sizeof(buf) / sizeof(buf[0])));
    if (n == 0) return L".";
    std::wstring p(buf, n);
    size_t pos = p.find_last_of(L"\\/");
    return pos == std::wstring::npos ? L"." : p.substr(0, pos);
}

// ------------------------------------------------------------------ 注册表

std::optional<std::wstring> reg_read_string(HKEY root, const std::wstring& subkey,
                                            const std::wstring& name)
{
    HKEY k = nullptr;
    if (RegOpenKeyExW(root, subkey.c_str(), 0, KEY_READ, &k) != ERROR_SUCCESS)
        return std::nullopt;
    DWORD type = 0, cb = 0;
    LONG r = RegQueryValueExW(k, name.c_str(), nullptr, &type, nullptr, &cb);
    if (r != ERROR_SUCCESS || (type != REG_SZ && type != REG_EXPAND_SZ) || cb == 0)
    {
        RegCloseKey(k);
        return std::nullopt;
    }
    std::wstring v(cb / sizeof(wchar_t), L'\0');
    r = RegQueryValueExW(k, name.c_str(), nullptr, &type, (LPBYTE)&v[0], &cb);
    RegCloseKey(k);
    if (r != ERROR_SUCCESS) return std::nullopt;
    while (!v.empty() && v.back() == L'\0') v.pop_back();
    return v;
}

std::optional<DWORD> reg_read_dword(HKEY root, const std::wstring& subkey,
                                    const std::wstring& name)
{
    HKEY k = nullptr;
    if (RegOpenKeyExW(root, subkey.c_str(), 0, KEY_READ, &k) != ERROR_SUCCESS)
        return std::nullopt;
    DWORD type = 0, val = 0, cb = sizeof(val);
    LONG r = RegQueryValueExW(k, name.c_str(), nullptr, &type, (LPBYTE)&val, &cb);
    RegCloseKey(k);
    if (r != ERROR_SUCCESS || type != REG_DWORD) return std::nullopt;
    return val;
}

// ------------------------------------------------------------------ 错误

std::wstring last_error_text(DWORD code)
{
    if (code == 0) code = GetLastError();
    LPWSTR buf = nullptr;
    DWORD n = FormatMessageW(FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM |
                             FORMAT_MESSAGE_IGNORE_INSERTS,
                             nullptr, code,
                             MAKELANGID(LANG_NEUTRAL, SUBLANG_DEFAULT),
                             (LPWSTR)&buf, 0, nullptr);
    std::wstring msg;
    if (n && buf)
    {
        msg.assign(buf, n);
        while (!msg.empty() && (msg.back() == L'\r' || msg.back() == L'\n' ||
                                msg.back() == L' '))
            msg.pop_back();
    }
    if (buf) LocalFree(buf);

    wchar_t head[32] = {};
    swprintf(head, 32, L"(0x%08lX) ", (unsigned long)code);
    return std::wstring(head) + msg;
}

// ------------------------------------------------------------------ 日志

namespace {

struct LogState
{
    CRITICAL_SECTION cs{};
    bool inited = false;
    bool verbose = false;
    std::wstring cur_path;
    std::string cur_day;
    HANDLE h = INVALID_HANDLE_VALUE;
    int64_t last_write = 0;
    // 限流：同一个 key 每秒最多 3 条，避免刷新循环把日志刷爆
    std::string last_key;
    int last_count = 0;
};

LogState& LS()
{
    static LogState s;
    return s;
}

void log_open_locked()
{
    LogState& s = LS();
    std::string day = fmt_date(now_unix());
    if (s.h != INVALID_HANDLE_VALUE && day == s.cur_day) return;

    if (s.h != INVALID_HANDLE_VALUE)
    {
        CloseHandle(s.h);
        s.h = INVALID_HANDLE_VALUE;
    }
    std::wstring dir = pwstat_dir() + L"\\logs";
    make_dirs(dir);
    s.cur_day = day;
    s.cur_path = dir + L"\\csbox-" + u8_to_w(day) + L".log";
    s.h = CreateFileW(s.cur_path.c_str(), FILE_APPEND_DATA,
                      FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                      OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
}

const char* level_name(LogLevel lv)
{
    switch (lv)
    {
        case LogLevel::Debug: return "DEBUG";
        case LogLevel::Info:  return "INFO ";
        case LogLevel::Warn:  return "WARN ";
        default:              return "ERROR";
    }
}

} // namespace

void log_init(bool verbose)
{
    LogState& s = LS();
    if (s.inited) return;
    InitializeCriticalSection(&s.cs);
    s.verbose = verbose;
    EnterCriticalSection(&s.cs);
    log_open_locked();
    LeaveCriticalSection(&s.cs);
    s.inited = true;
    LOGI("================ CS Box C++ 启动 ================");
}

void log_write(LogLevel lv, const std::string& msg)
{
    LogState& s = LS();
    if (!s.inited) log_init(s.verbose);
    if (lv == LogLevel::Debug && !s.verbose) return;

    EnterCriticalSection(&s.cs);
    log_open_locked();

    if (s.h != INVALID_HANDLE_VALUE)
    {
        // 简单限流：连续相同的短前缀合并
        std::string key = msg.substr(0, 48);
        if (key == s.last_key) ++s.last_count;
        else { s.last_key = key; s.last_count = 1; }
        if (s.last_count <= 3)
        {
            std::string line = format("%s [%s] %s\r\n", fmt_local(now_unix()).c_str(),
                                      level_name(lv), msg.c_str());
            DWORD wr = 0;
            WriteFile(s.h, line.data(), (DWORD)line.size(), &wr, nullptr);
        }
    }
    LeaveCriticalSection(&s.cs);
}

void log_close()
{
    LogState& s = LS();
    if (!s.inited) return;
    EnterCriticalSection(&s.cs);
    if (s.h != INVALID_HANDLE_VALUE)
    {
        CloseHandle(s.h);
        s.h = INVALID_HANDLE_VALUE;
    }
    LeaveCriticalSection(&s.cs);
    DeleteCriticalSection(&s.cs);
    s.inited = false;
}

} // namespace csbox
