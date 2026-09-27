// CS Box C++ 版 · HTTP 客户端（WinHTTP）
//
// 走系统 WinHTTP，直接吃 Windows 的 TLS 栈，不引 libcurl / OpenSSL。
// 自动跟随重定向、自动解 gzip/deflate、超时可控、可挂系统代理。
//
// 需要留意的一点：WinHTTP 默认**不**发 Cookie，也**不**共享浏览器的会话。
// 完美那边的登录态靠 Pwa-Jt / access_token 显式带请求头，正好不需要 Cookie。

#pragma once

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace csbox {

using Headers = std::vector<std::pair<std::string, std::string>>;

struct HttpResponse
{
    bool        ok         = false;   // 传输层成功（拿到响应）
    int         status     = 0;       // HTTP 状态码
    std::string body;                 // UTF-8
    std::string headers;              // 原始响应头（诊断用）
    std::string error;                // 失败原因（中文，可直接显示）
    int64_t     elapsed_ms = 0;

    bool status_ok() const { return ok && status >= 200 && status < 300; }

    // 从响应头里取一个字段（大小写不敏感）
    std::string header(const std::string& name) const;
};

struct HttpRequest
{
    std::string url;
    std::string method = "GET";
    std::string body;
    Headers     headers;
    int         timeout_ms      = 15000;
    bool        follow_redirect = true;
    std::string proxy;                        // 空 = 系统代理设置
    std::string user_agent      = "Mozilla/5.0 (Windows NT 10.0; Win64; x64) "
                                  "AppleWebKit/537.36 (KHTML, like Gecko) "
                                  "Chrome/131.0.0.0 Safari/537.36";
    bool        insecure_tls    = false;      // 只在排查证书问题时打开
};

HttpResponse http_request(const HttpRequest& req);

HttpResponse http_get(const std::string& url,
                      const Headers& headers = {},
                      int timeout_ms = 15000);

HttpResponse http_post(const std::string& url,
                       const std::string& body,
                       const Headers& headers = {},
                       int timeout_ms = 15000);

// ---------------------------------------------------------------- 工具

// 查询串编码（RFC 3986：保留 A-Za-z0-9-_.~）
std::string url_encode(const std::string& s);

// "a=1&b=2"
std::string url_query(const Headers& params);

// 把 base url 与 params 拼起来（自动判断有没有 '?'）
std::string url_with_query(const std::string& base, const Headers& params);

// 仅取主机名（git 风格调试用）
std::string url_host(const std::string& url);

// WinHTTP 是否可用的自检（探针里会调）
bool http_selfcheck(std::string& detail);

} // namespace csbox
