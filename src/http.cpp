#include "http.h"
#include "base.h"
#include "obf.h"

#include <windows.h>
#include <winhttp.h>

#include <cstdio>
#include <cstring>

namespace csbox {

// MinGW 的部分 winhttp.h 版本缺这几个常量，补齐
#ifndef WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY
#define WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY 4
#endif
#ifndef WINHTTP_DECOMPRESSION_FLAG_GZIP
#define WINHTTP_DECOMPRESSION_FLAG_GZIP    0x00000001
#endif
#ifndef WINHTTP_DECOMPRESSION_FLAG_DEFLATE
#define WINHTTP_DECOMPRESSION_FLAG_DEFLATE 0x00000002
#endif

// ================================================================== 小工具

namespace {

std::string lower_ascii(std::string s)
{
    for (char& c : s)
        if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
    return s;
}

std::string trim_ascii(const std::string& s)
{
    size_t a = s.find_first_not_of(" \t\r\n");
    if (a == std::string::npos) return "";
    size_t b = s.find_last_not_of(" \t\r\n");
    return s.substr(a, b - a + 1);
}

// 大小写不敏感比较（MinGW 的 _wcsicmp / _stricmp 声明位置不稳定，自己写）
bool ieq(const std::string& a, const std::string& b)
{
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i)
    {
        char x = a[i], y = b[i];
        if (x >= 'A' && x <= 'Z') x = (char)(x - 'A' + 'a');
        if (y >= 'A' && y <= 'Z') y = (char)(y - 'A' + 'a');
        if (x != y) return false;
    }
    return true;
}

bool wistarts_with_i(const std::wstring& s, const wchar_t* prefix)
{
    size_t n = wcslen(prefix);
    if (s.size() < n) return false;
    for (size_t i = 0; i < n; ++i)
    {
        wchar_t x = s[i], y = prefix[i];
        if (x >= L'A' && x <= L'Z') x = (wchar_t)(x - L'A' + L'a');
        if (y >= L'A' && y <= L'Z') y = (wchar_t)(y - L'A' + L'a');
        if (x != y) return false;
    }
    return true;
}

// GBK -> UTF-8（个别老接口会回 GBK，先按 UTF-8 试，失败才转）
std::string to_utf8(const std::string& raw, const std::string& charset_hint)
{
    if (raw.empty()) return raw;

    // 已经是合法 UTF-8 就直接返回（JSON 接口基本都是）
    bool valid_utf8 = true;
    size_t i = 0;
    while (i < raw.size())
    {
        unsigned char c = (unsigned char)raw[i];
        int extra = (c < 0x80) ? 0 : (c >= 0xC0 && c < 0xE0) ? 1
                             : (c >= 0xE0 && c < 0xF0) ? 2
                             : (c >= 0xF0 && c < 0xF8) ? 3 : -1;
        if (extra < 0) { valid_utf8 = false; break; }
        if (i + (size_t)extra >= raw.size()) { valid_utf8 = false; break; }
        for (int k = 1; k <= extra; ++k)
            if (((unsigned char)raw[i + k] & 0xC0) != 0x80) { valid_utf8 = false; break; }
        if (!valid_utf8) break;
        i += (size_t)extra + 1;
    }
    if (valid_utf8) return raw;

    // 退化到 GBK
    UINT cp = CP_ACP;
    std::string hint = lower_ascii(charset_hint);
    if (hint.find("gbk") != std::string::npos || hint.find("gb2312") != std::string::npos)
        cp = 936;

    int n = MultiByteToWideChar(cp, 0, raw.c_str(), (int)raw.size(), nullptr, 0);
    if (n <= 0) return raw;
    std::wstring w(n, L'\0');
    MultiByteToWideChar(cp, 0, raw.c_str(), (int)raw.size(), &w[0], n);
    return w_to_u8(w);
}

// 从响应头里挖 charset=
std::string charset_of(const std::string& headers)
{
    std::string low = lower_ascii(headers);
    size_t p = low.find("charset=");
    if (p == std::string::npos) return "";
    p += 8;
    size_t e = p;
    while (e < low.size())
    {
        char c = low[e];
        if (c == ';' || c == '\r' || c == '\n' || c == ' ' || c == '"') break;
        ++e;
    }
    return low.substr(p, e - p);
}

} // namespace

// ================================================================== 响应头取值

std::string HttpResponse::header(const std::string& name) const
{
    if (headers.empty() || name.empty()) return "";

    std::string want = lower_ascii(trim_ascii(name));

    size_t pos = 0;
    while (pos < headers.size())
    {
        size_t eol = headers.find('\n', pos);
        std::string line = (eol == std::string::npos)
                         ? headers.substr(pos)
                         : headers.substr(pos, eol - pos);
        pos = (eol == std::string::npos) ? headers.size() : eol + 1;

        size_t colon = line.find(':');
        if (colon == std::string::npos) continue;
        if (lower_ascii(trim_ascii(line.substr(0, colon))) == want)
            return trim_ascii(line.substr(colon + 1));
    }
    return "";
}

// ================================================================== 主请求

HttpResponse http_request(const HttpRequest& req)
{
    HttpResponse res;
    if (req.url.empty())
    {
        res.error = "URL 为空";
        return res;
    }

    int64_t t0 = monotonic_ms();

    std::wstring wurl = u8_to_w(req.url);
    if (wurl.empty())
    {
        res.error = "URL 含非法字符，无法转成 UTF-16";
        return res;
    }

    // ---------------------------------------------------------- 拆 URL
    URL_COMPONENTS uc;
    memset(&uc, 0, sizeof(uc));
    uc.dwStructSize = sizeof(uc);

    wchar_t host[512] = {};
    wchar_t path[8192] = {};
    wchar_t extra[8192] = {};
    wchar_t scheme[32] = {};
    uc.lpszHostName     = host;   uc.dwHostNameLength     = 511;
    uc.lpszUrlPath      = path;   uc.dwUrlPathLength      = 8191;
    uc.lpszExtraInfo    = extra;  uc.dwExtraInfoLength    = 8191;
    uc.lpszScheme       = scheme; uc.dwSchemeLength       = 31;

    if (!WinHttpCrackUrl(wurl.c_str(), 0, 0, &uc))
    {
        res.error = format("URL 解析失败：%s", req.url.c_str());
        return res;
    }

    bool secure = wistarts_with_i(std::wstring(scheme), L"https");
    INTERNET_PORT port = uc.nPort ? uc.nPort : (secure ? 443 : 80);

    std::wstring full_path = path;
    if (extra[0]) full_path += extra;
    if (full_path.empty()) full_path = L"/";

    // ---------------------------------------------------------- 会话
    DWORD access = WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY;
    std::wstring wua = u8_to_w(req.user_agent);

    HINTERNET hs = WinHttpOpen(wua.empty() ? L"CS Box" : wua.c_str(),
                               access,
                               WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!hs)
    {
        // 老系统不支持自动代理，退回默认
        hs = WinHttpOpen(wua.empty() ? L"CS Box" : wua.c_str(),
                         WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
                         WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    }
    if (!hs)
    {
        res.error = format("WinHttpOpen 失败 %s", w_to_u8(last_error_text()).c_str());
        return res;
    }

    int t = req.timeout_ms > 0 ? req.timeout_ms : 15000;
    WinHttpSetTimeouts(hs, t, t, t, t);

    if (!req.proxy.empty())
    {
        std::wstring wp = u8_to_w(req.proxy);
        WinHttpSetOption(hs, WINHTTP_OPTION_PROXY, (LPVOID)wp.c_str(),
                         (DWORD)((wp.size() + 1) * sizeof(wchar_t)));
    }

    HINTERNET hc = WinHttpConnect(hs, host, port, 0);
    if (!hc)
    {
        res.error = format("连不上 %s:%d —— %s",
                           w_to_u8(host).c_str(), (int)port,
                           w_to_u8(last_error_text()).c_str());
        WinHttpCloseHandle(hs);
        return res;
    }

    std::wstring wmethod = u8_to_w(req.method.empty() ? "GET" : req.method);
    DWORD flags = secure ? WINHTTP_FLAG_SECURE : 0;

    HINTERNET hr = WinHttpOpenRequest(hc, wmethod.c_str(), full_path.c_str(),
                                      nullptr, WINHTTP_NO_REFERER,
                                      WINHTTP_DEFAULT_ACCEPT_TYPES, flags);
    if (!hr)
    {
        res.error = format("WinHttpOpenRequest 失败 %s",
                           w_to_u8(last_error_text()).c_str());
        WinHttpCloseHandle(hc);
        WinHttpCloseHandle(hs);
        return res;
    }

    // 自动解压（Win8.1+）
    {
        DWORD decomp = WINHTTP_DECOMPRESSION_FLAG_GZIP | WINHTTP_DECOMPRESSION_FLAG_DEFLATE;
        WinHttpSetOption(hr, WINHTTP_OPTION_DECOMPRESSION, &decomp, sizeof(decomp));
    }

    // 重定向策略
    {
        DWORD pol = req.follow_redirect
                  ? WINHTTP_OPTION_REDIRECT_POLICY_ALWAYS
                  : WINHTTP_OPTION_REDIRECT_POLICY_NEVER;
        WinHttpSetOption(hr, WINHTTP_OPTION_REDIRECT_POLICY, &pol, sizeof(pol));
    }

    if (req.insecure_tls)
    {
        DWORD sec = SECURITY_FLAG_IGNORE_UNKNOWN_CA
                  | SECURITY_FLAG_IGNORE_CERT_DATE_INVALID
                  | SECURITY_FLAG_IGNORE_CERT_CN_INVALID
                  | SECURITY_FLAG_IGNORE_CERT_WRONG_USAGE;
        WinHttpSetOption(hr, WINHTTP_OPTION_SECURITY_FLAGS, &sec, sizeof(sec));
    }

    // ---------------------------------------------------------- 请求头
    std::wstring wheaders;
    for (const auto& kv : req.headers)
    {
        if (kv.first.empty()) continue;
        wheaders += u8_to_w(kv.first + ": " + kv.second + "\r\n");
    }

    // ---------------------------------------------------------- 发送
    LPVOID body_ptr = WINHTTP_NO_REQUEST_DATA;
    DWORD  body_len = 0;
    if (!req.body.empty())
    {
        body_ptr = (LPVOID)req.body.data();
        body_len = (DWORD)req.body.size();
    }

    BOOL sent = WinHttpSendRequest(
        hr,
        wheaders.empty() ? WINHTTP_NO_ADDITIONAL_HEADERS : wheaders.c_str(),
        wheaders.empty() ? 0 : (DWORD)-1L,
        body_ptr, body_len, body_len, 0);

    if (!sent)
    {
        res.error = format("请求发送失败 %s", w_to_u8(last_error_text()).c_str());
        WinHttpCloseHandle(hr);
        WinHttpCloseHandle(hc);
        WinHttpCloseHandle(hs);
        return res;
    }

    if (!WinHttpReceiveResponse(hr, nullptr))
    {
        res.error = format("收响应失败 %s", w_to_u8(last_error_text()).c_str());
        WinHttpCloseHandle(hr);
        WinHttpCloseHandle(hc);
        WinHttpCloseHandle(hs);
        return res;
    }

    res.ok = true;

    // ---------------------------------------------------------- 状态码
    {
        DWORD code = 0, len = sizeof(code);
        if (WinHttpQueryHeaders(hr, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                                nullptr, &code, &len, nullptr))
            res.status = (int)code;
    }

    // ---------------------------------------------------------- 响应头
    {
        DWORD len = 0;
        WinHttpQueryHeaders(hr, WINHTTP_QUERY_RAW_HEADERS_CRLF,
                            nullptr, nullptr, &len, nullptr);
        if (len > 0)
        {
            std::wstring wb(len / sizeof(wchar_t), L'\0');
            if (WinHttpQueryHeaders(hr, WINHTTP_QUERY_RAW_HEADERS_CRLF,
                                    nullptr, &wb[0], &len, nullptr))
            {
                while (!wb.empty() && wb.back() == L'\0') wb.pop_back();
                res.headers = w_to_u8(wb);
            }
        }
    }

    // ---------------------------------------------------------- 正文
    std::string raw;
    {
        DWORD avail = 0;
        while (WinHttpQueryDataAvailable(hr, &avail) && avail > 0)
        {
            std::string chunk(avail, '\0');
            DWORD got = 0;
            if (!WinHttpReadData(hr, &chunk[0], avail, &got) || got == 0) break;
            chunk.resize(got);
            raw += chunk;
            if (raw.size() > 64u * 1024 * 1024)   // 防御：单次响应上限 64 MB
            {
                LOGW("HTTP 响应超过 64MB，截断：%s", req.url.c_str());
                break;
            }
        }
    }

    res.body = to_utf8(raw, charset_of(res.headers));
    res.elapsed_ms = monotonic_ms() - t0;

    WinHttpCloseHandle(hr);
    WinHttpCloseHandle(hc);
    WinHttpCloseHandle(hs);
    return res;
}

HttpResponse http_get(const std::string& url, const Headers& headers, int timeout_ms)
{
    HttpRequest r;
    r.url = url;
    r.method = "GET";
    r.headers = headers;
    r.timeout_ms = timeout_ms;
    return http_request(r);
}

HttpResponse http_post(const std::string& url, const std::string& body,
                       const Headers& headers, int timeout_ms)
{
    HttpRequest r;
    r.url = url;
    r.method = "POST";
    r.body = body;
    r.headers = headers;
    r.timeout_ms = timeout_ms;

    // 没显式给 Content-Type 就按 JSON 发（本工程几乎所有 POST 都是 JSON）
    bool has_ct = false;
    for (const auto& kv : headers)
        if (ieq(kv.first, "Content-Type")) { has_ct = true; break; }
    if (!has_ct)
        r.headers.push_back({ "Content-Type", "application/json" });

    return http_request(r);
}

// ================================================================== URL 工具

std::string url_encode(const std::string& s)
{
    static const char* HEX = "0123456789ABCDEF";
    std::string out;
    out.reserve(s.size() * 3);
    for (unsigned char c : s)
    {
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
            (c >= '0' && c <= '9') ||
            c == '-' || c == '_' || c == '.' || c == '~')
        {
            out.push_back((char)c);
        }
        else
        {
            out.push_back('%');
            out.push_back(HEX[c >> 4]);
            out.push_back(HEX[c & 0x0F]);
        }
    }
    return out;
}

std::string url_query(const Headers& params)
{
    std::string out;
    for (const auto& kv : params)
    {
        if (kv.first.empty()) continue;
        if (!out.empty()) out.push_back('&');
        out += url_encode(kv.first);
        out.push_back('=');
        out += url_encode(kv.second);
    }
    return out;
}

std::string url_with_query(const std::string& base, const Headers& params)
{
    std::string q = url_query(params);
    if (q.empty()) return base;
    return base + (base.find('?') == std::string::npos ? "?" : "&") + q;
}

std::string url_host(const std::string& url)
{
    size_t p = url.find("://");
    size_t start = (p == std::string::npos) ? 0 : p + 3;
    size_t e = url.find_first_of(":/?#", start);
    return url.substr(start, (e == std::string::npos) ? std::string::npos : e - start);
}

// ================================================================== 自检

bool http_selfcheck(std::string& detail)
{
    // 打一个已知可用的接口：完美 PAC 公示（零凭据、CORS 全开）
    HttpResponse r = http_get(
        CS_STR("https://pvp.wanmei.com/user-info/forbid-info?uid_list=76561198776760424"),
        {}, 10000);

    if (!r.ok)
    {
        detail = "HTTP 链不可用：" + r.error;
        return false;
    }
    if (r.status != 200)
    {
        detail = format("HTTP 状态码异常 %d", r.status);
        return false;
    }
    if (r.body.find("\"code\":0") == std::string::npos &&
        r.body.find("\"code\": 0") == std::string::npos)
    {
        detail = "响应内容不符合预期：" + r.body.substr(0, 120);
        return false;
    }

    detail = format("HTTP %d · %d 字节 · %lld ms",
                    r.status, (int)r.body.size(), (long long)r.elapsed_ms);
    return true;
}

} // namespace csbox
