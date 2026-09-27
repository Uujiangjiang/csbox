// CS Box C++ 版 · 基础类型与工具
//
// 这一层不依赖任何业务概念，只处理 Windows 编程里反复出现的琐碎转换：
// UTF-8 / UTF-16 互转、时间戳格式化、路径、注册表、错误信息。
// 上层（http / crypto / license / 各 api 模块）都建立在这里。

#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <windows.h>

#include <cstdint>
#include <string>
#include <vector>
#include <optional>

namespace csbox {

// ------------------------------------------------------------------ UTF 转换

// UTF-8 -> UTF-16。失败返回空串，绝不抛异常。
std::wstring u8_to_w(const std::string& s);

// UTF-16 -> UTF-8。
std::string w_to_u8(const std::wstring& s);

// Windows API 返回的 ANSI/UTF-16 混合体统一走这里
inline std::wstring ansi_to_w(const std::string& s)
{
    if (s.empty()) return L"";
    int n = MultiByteToWideChar(CP_ACP, 0, s.c_str(), (int)s.size(), nullptr, 0);
    if (n <= 0) return L"";
    std::wstring out(n, L'\0');
    MultiByteToWideChar(CP_ACP, 0, s.c_str(), (int)s.size(), &out[0], n);
    return out;
}

// ------------------------------------------------------------------ 字符串

std::string  trim(const std::string& s);
std::wstring trim(const std::wstring& s);
std::string  lower(std::string s);
std::wstring lower(std::wstring s);
std::string  upper(std::string s);
std::wstring upper(std::wstring s);

bool starts_with(const std::string& s, const std::string& p);
bool ends_with(const std::string& s, const std::string& p);

std::vector<std::string> split(const std::string& s, char delim);
std::string join(const std::vector<std::string>& v, const std::string& sep);

// 格式化：csbox::format("uid=%s n=%d", ...)
std::string format(const char* fmt, ...);

// ------------------------------------------------------------------ 时间

// Unix 秒（本机时间）
int64_t now_unix();

// Unix 毫秒
int64_t now_unix_ms();

// 单调毫秒（GetTickCount64），测耗时用，不受系统时间调整影响
int64_t monotonic_ms();

// Unix 秒 -> "2026-08-31 12:00:00"（本机时区）
std::string fmt_local(int64_t unix_sec);

// Unix 秒 -> "2026-08-31"
std::string fmt_date(int64_t unix_sec);

// 完美 match-list 的 date 字段是毫秒级 unix，统一到这里
inline int64_t ms_to_sec(int64_t ms) { return ms / 1000; }

// ------------------------------------------------------------------ 路径

// %APPDATA%\pwstat —— 与 Python 版共用同一个配置目录
std::wstring appdata_dir();
std::wstring pwstat_dir();

bool path_exists(const std::wstring& p);
bool file_exists(const std::wstring& p);
bool dir_exists(const std::wstring& p);
bool make_dirs(const std::wstring& p);

// 读整个文件为字节；失败返回 nullopt
std::optional<std::vector<uint8_t>> read_file(const std::wstring& path);

// 读整个文件为 UTF-8 文本（自动去掉 BOM）
std::optional<std::string> read_text(const std::wstring& path);

// 原子写文本：先写 .tmp 再 MoveFileEx
bool write_text_atomic(const std::wstring& path, const std::string& utf8);

// 自己 exe 所在目录（不带尾部反斜杠）
std::wstring exe_dir();

// ------------------------------------------------------------------ 注册表

// 读 HKCU 下的字符串值
std::optional<std::wstring> reg_read_string(HKEY root, const std::wstring& subkey,
                                            const std::wstring& name);

// 读 HKCU 下的 DWORD
std::optional<DWORD> reg_read_dword(HKEY root, const std::wstring& subkey,
                                    const std::wstring& name);

// ------------------------------------------------------------------ 错误

// 把 GetLastError() 变成可读的中文+原文
std::wstring last_error_text(DWORD code = 0);

// ------------------------------------------------------------------ 日志

enum class LogLevel { Debug, Info, Warn, Error };

// 按天落盘到 %APPDATA%\pwstat\logs\csbox-YYYY-MM-DD.log，
// 与 Python 版的日志目录一致，方便用户一次性打包发给我。
void log_init(bool verbose = false);
void log_write(LogLevel lv, const std::string& msg);
void log_close();

#define LOGD(fmt, ...) ::csbox::log_write(::csbox::LogLevel::Debug, ::csbox::format(fmt, ##__VA_ARGS__))
#define LOGI(fmt, ...) ::csbox::log_write(::csbox::LogLevel::Info,  ::csbox::format(fmt, ##__VA_ARGS__))
#define LOGW(fmt, ...) ::csbox::log_write(::csbox::LogLevel::Warn,  ::csbox::format(fmt, ##__VA_ARGS__))
#define LOGE(fmt, ...) ::csbox::log_write(::csbox::LogLevel::Error, ::csbox::format(fmt, ##__VA_ARGS__))

} // namespace csbox
