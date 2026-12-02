#include "wmcred.h"
#include "base.h"
#include "http.h"
#include "json.h"
#include "obf.h"

#include <windows.h>

#include <algorithm>
#include <atomic>
#include <cstring>
#include <map>
#include <mutex>
#include <utility>

namespace csbox {

// ------------------------------------------------------------------ JWT

namespace {

// base64url 解码（JWT 用的 url-safe 变体，可能不带 padding）
bool b64url_decode(const std::string& in, std::string& out)
{
    auto val = [](char c) -> int {
        if (c >= 'A' && c <= 'Z') return c - 'A';
        if (c >= 'a' && c <= 'z') return c - 'a' + 26;
        if (c >= '0' && c <= '9') return c - '0' + 52;
        if (c == '-') return 62;
        if (c == '_') return 63;
        return -1;
    };

    out.clear();
    out.reserve(in.size() * 3 / 4 + 3);
    int buf = 0, bits = 0;
    for (char c : in)
    {
        if (c == '=' || c == '\r' || c == '\n') continue;
        int v = val(c);
        if (v < 0) return false;
        buf = (buf << 6) | v;
        bits += 6;
        if (bits >= 8)
        {
            bits -= 8;
            out.push_back(static_cast<char>((buf >> bits) & 0xFF));
        }
    }
    return true;
}

// 从文件读文本，并吃掉 UTF-8 BOM（PowerShell 写出来的 json 常带）
std::string read_text_nobom(const std::wstring& path)
{
    auto r = read_text(path);
    if (!r) return "";
    std::string s = std::move(*r);
    if (s.size() >= 3 && static_cast<unsigned char>(s[0]) == 0xEF
                       && static_cast<unsigned char>(s[1]) == 0xBB
                       && static_cast<unsigned char>(s[2]) == 0xBF)
        s.erase(0, 3);
    return s;
}

std::wstring temp_dir()
{
    wchar_t buf[MAX_PATH * 2] = {0};
    DWORD n = GetTempPathW(MAX_PATH * 2, buf);
    if (n == 0 || n >= MAX_PATH * 2) return L"";
    std::wstring s(buf, n);
    while (!s.empty() && (s.back() == L'\\' || s.back() == L'/')) s.pop_back();
    return s;
}

} // namespace

int64_t Credentials::jwt_exp() const
{
    if (jt.empty()) return 0;

    size_t p1 = jt.find('.');
    if (p1 == std::string::npos) return 0;
    size_t p2 = jt.find('.', p1 + 1);
    std::string payload = (p2 == std::string::npos) ? jt.substr(p1 + 1)
                                                    : jt.substr(p1 + 1, p2 - p1 - 1);

    std::string raw;
    if (!b64url_decode(payload, raw)) return 0;

    Json j = Json::parse(raw);
    if (!j.is_object()) return 0;

    const Json& exp = j["exp"];
    if (exp.is_null()) return 0;
    return exp.as_int(0);
}

bool Credentials::jwt_expired() const
{
    int64_t e = jwt_exp();
    if (e <= 0) return false;   // 解不出来就别急着判它过期
    return e <= now_unix() + 60;
}

// ------------------------------------------------------------------ 路径

std::wstring wmpvp_root()
{
    std::wstring app = appdata_dir();
    if (app.empty()) return L"";
    if (app.back() != L'\\') app.push_back(L'\\');
    return app + L"Wmpvp";
}

std::wstring credentials_path()
{
    std::wstring d = pwstat_dir();
    if (d.empty()) return L"";
    if (d.back() != L'\\') d.push_back(L'\\');
    return d + L"pw_credentials.json";
}

// ------------------------------------------------------------------ 凭据

Credentials load_credentials()
{
    Credentials c;
    std::wstring p = credentials_path();
    if (p.empty()) return c;

    std::string text = read_text_nobom(p);
    if (text.empty()) return c;

    Json j = Json::parse(text);
    if (!j.is_object()) return c;

    c.access_token = j["access_token"].as_str();
    c.jt           = j["jt"].as_str();
    if (c.jt.empty()) c.jt = j["pwa_jt"].as_str();
    c.steamid      = j["steamid"].as_str();
    c.saved_at     = j["saved_at"].as_int(0);

    return c;
}

bool save_credentials(const Credentials& c)
{
    std::wstring p = credentials_path();
    if (p.empty()) return false;

    Json j = Json::object();
    j["access_token"] = Json(c.access_token);
    j["jt"]           = Json(c.jt);
    j["steamid"]      = Json(c.steamid);
    j["saved_at"]     = Json(static_cast<int64_t>(now_unix()));

    return write_text_atomic(p, j.dump(2));
}

// ------------------------------------------------------------------ 账号

bool is_steamid64(const std::string& s)
{
    // 与 pwapi.py 的 _STEAMID_RE = ^7656119\d{10}$ 完全一致：17 位、前缀 7656119
    if (s.size() != 17) return false;
    if (s.compare(0, 7, "7656119") != 0) return false;
    for (size_t i = 7; i < 17; ++i)
        if (s[i] < '0' || s[i] > '9') return false;
    return true;
}

std::string account_from_cdn_probe()
{
    std::wstring root = wmpvp_root();
    if (root.empty()) return "";

    std::string text = read_text_nobom(root + L"\\cdn-probe.json");
    if (text.empty()) return "";

    Json j = Json::parse(text);
    if (!j.is_object()) return "";

    std::string sid = j["reportedSteamId"].as_str();
    if (sid.empty()) sid = j["steamId"].as_str();
    if (sid.empty()) sid = j["steamid"].as_str();

    return is_steamid64(sid) ? sid : std::string();
}

std::string account_from_ipc_db()
{
    std::wstring root = wmpvp_root();
    if (root.empty()) return "";

    std::wstring dir = root + L"\\db";
    WIN32_FIND_DATAW fd{};
    HANDLE h = FindFirstFileW((dir + L"\\*.IPC.db").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return "";

    std::string best;
    ULONGLONG best_time = 0;
    do
    {
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;

        // 文件名形如 76561199246919683.IPC.db
        std::wstring stem = fd.cFileName;
        size_t dot = stem.rfind(L'.');
        if (dot != std::wstring::npos) stem = stem.substr(0, dot);
        dot = stem.rfind(L'.');
        if (dot != std::wstring::npos) stem = stem.substr(0, dot);

        std::string sid = w_to_u8(stem);
        if (!is_steamid64(sid)) continue;

        ULONGLONG t = (static_cast<ULONGLONG>(fd.ftLastWriteTime.dwHighDateTime) << 32)
                    | fd.ftLastWriteTime.dwLowDateTime;
        if (t > best_time)
        {
            best_time = t;
            best = sid;
        }
    } while (FindNextFileW(h, &fd));
    FindClose(h);

    return best;
}

std::string account_from_game_json()
{
    std::wstring root = wmpvp_root();
    if (root.empty()) return "";

    std::string text = read_text_nobom(root + L"\\setting\\game.json");
    if (text.empty()) return "";

    Json j = Json::parse(text);
    if (!j.is_object()) return "";

    // pwaDotSprayEnsuredIds 是历史登录过的账号列表，末位最新
    const Json& arr = j["pwaDotSprayEnsuredIds"];
    if (arr.is_array() && arr.size() > 0)
    {
        std::string sid = arr.at(arr.size() - 1).as_str();
        if (is_steamid64(sid)) return sid;
    }

    // 退一步：整个对象里找任意一个像 steamid 的字符串值
    for (const auto& kv : j.items())
    {
        std::string v = kv.second.as_str();
        if (is_steamid64(v)) return v;
    }
    return "";
}

std::string detect_active_account()
{
    std::string sid = account_from_cdn_probe();
    if (!sid.empty()) return sid;

    sid = account_from_ipc_db();
    if (!sid.empty()) return sid;

    return account_from_game_json();
}

// ------------------------------------------------------------------ IPC

std::wstring ipc_db_copy_dir(const std::string& steamid)
{
    if (!is_steamid64(steamid)) return L"";

    std::wstring root = wmpvp_root();
    if (root.empty()) return L"";

    std::wstring base = root + L"\\db\\" + u8_to_w(steamid) + L".IPC.db";
    if (GetFileAttributesW(base.c_str()) == INVALID_FILE_ATTRIBUTES) return L"";

    // SQLite 开了 WAL 的话主库文件本身可能没有最新数据 —— 主库 + -wal + -shm
    // 三个一起复制到临时目录再读，才能拿到 WAL 里的行。
    std::wstring tmp = temp_dir();
    if (tmp.empty()) return L"";
    tmp += L"\\csbox_ipc_" + u8_to_w(steamid);
    make_dirs(tmp);

    const wchar_t* suffix[3] = { L"", L"-wal", L"-shm" };
    for (int i = 0; i < 3; ++i)
    {
        std::wstring src = base + suffix[i];
        if (GetFileAttributesW(src.c_str()) == INVALID_FILE_ATTRIBUTES) continue;

        std::wstring dst = tmp + L"\\db" + suffix[i];
        CopyFileW(src.c_str(), dst.c_str(), FALSE);
    }

    std::wstring out = tmp + L"\\db";
    if (GetFileAttributesW(out.c_str()) == INVALID_FILE_ATTRIBUTES) return L"";
    return out;
}

bool read_ipc_db(const std::string& steamid, std::vector<uint8_t>& out)
{
    out.clear();

    std::wstring path = ipc_db_copy_dir(steamid);
    if (path.empty()) return false;

    auto bytes = read_file(path);
    if (!bytes || bytes->empty()) return false;

    out = std::move(*bytes);
    return true;
}

// ------------------------------------------------------------------ 登录态
//
// 完美客户端 2026 版换成了 Electron 外壳（%APPDATA%\perfectworldarena），
// 登录态不再落盘成 JSON：渲染进程每次请求都把 access_token 明文拼在 URL 的
// 查询串里，跟着 Chromium 的 HTTP 缓存写进 Cache\data_*。Cookies、Local
// Storage、客户端日志里都翻不到它 —— 磁盘上唯一能看到 token 的就是缓存块。
//
// 换号后缓存里会同时留着几个历史账号的 token，靠两个信号挑当前那个：
//   1) URL 里带 uid=，客户端只会用自己的 token 查自己的 uid；
//   2) 带签名的接口 URL 里有 t=<unix 秒>，越新的请求 t 越大。
// 挑出来还要用 season-list 真打一次（code==0）才写盘，避免拿死 token 糊弄界面。

namespace {

struct TokenHit
{
    std::string token;
    std::string uid;          // 最近一次同 URL 里看到的 uid
    int         hits      = 0;
    int         self_hits = 0;
    int64_t     newest    = 0;   // URL 里的 t=，unix 秒
};

bool ascii_hex(unsigned char c)
{
    return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
}

// pos 落在某条 URL 里：往前找 http(s)://，往后找到第一个不可打印字节。
bool url_around(const std::vector<uint8_t>& d, size_t pos, std::string& url)
{
    size_t lo    = pos > 4096 ? pos - 4096 : 0;
    size_t start = std::string::npos;
    for (size_t i = pos; i > lo; --i)
    {
        size_t k = i - 1;
        if (d[k] != 'h') continue;
        if (k + 4 <= d.size() && std::memcmp(&d[k], "http", 4) == 0)
        {
            start = k;
            break;
        }
    }
    if (start == std::string::npos) return false;

    size_t end = start;
    while (end < d.size() && d[end] > 0x20 && d[end] < 0x7f) ++end;
    url.assign(reinterpret_cast<const char*>(&d[start]), end - start);
    return true;
}

// 从 URL 查询串里取 uid= 与 t=
void url_meta(const std::string& url, std::string& uid, int64_t& t)
{
    size_t p = url.find("uid=");
    if (p != std::string::npos)
    {
        p += 4;
        std::string v;
        while (p < url.size() && url[p] >= '0' && url[p] <= '9' && v.size() < 20)
            v.push_back(url[p++]);
        if (is_steamid64(v)) uid = v;
    }

    static const char* KEYS[2] = { "?t=", "&t=" };
    for (const char* key : KEYS)
    {
        size_t q = url.find(key);
        if (q == std::string::npos) continue;
        q += 3;
        int64_t v = 0;
        int n = 0;
        while (q < url.size() && url[q] >= '0' && url[q] <= '9' && n < 12)
        {
            v = v * 10 + (url[q] - '0');
            ++q;
            ++n;
        }
        if (n >= 9)   // unix 秒
        {
            t = v;
            return;
        }
    }
}

void scan_tokens(const std::vector<uint8_t>& d, const std::string& self,
                 std::map<std::string, TokenHit>& out)
{
    static const char NEEDLE[] = "access_token=";
    const size_t nl = sizeof(NEEDLE) - 1;

    auto it = d.begin();
    while (true)
    {
        auto hit = std::search(it, d.end(), NEEDLE, NEEDLE + nl);
        if (hit == d.end()) break;

        size_t p = (size_t)(hit - d.begin());
        size_t v = p + nl;

        std::string tok;
        while (v < d.size() && ascii_hex(d[v]) && tok.size() < 64)
            tok.push_back((char)d[v++]);

        if (tok.size() >= 32)
        {
            std::string url;
            if (url_around(d, p, url))
            {
                std::string uid;
                int64_t t = 0;
                url_meta(url, uid, t);

                TokenHit& h = out[tok];
                h.token = tok;
                ++h.hits;
                if (!uid.empty())
                {
                    h.uid = uid;
                    if (!self.empty() && uid == self) ++h.self_hits;
                }
                if (t > h.newest) h.newest = t;
            }
        }
        it = hit + nl;
    }
}

void scan_cache_dir(const std::wstring& dir, const std::string& self,
                    std::map<std::string, TokenHit>& out)
{
    WIN32_FIND_DATAW fd{};
    HANDLE h = FindFirstFileW((dir + L"\\*").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return;

    do
    {
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;

        ULONGLONG sz = (static_cast<ULONGLONG>(fd.nFileSizeHigh) << 32) | fd.nFileSizeLow;
        if (sz < 512 || sz > 64ull * 1024 * 1024) continue;   // index/LOCK 之类没必要读

        auto bytes = read_file(dir + L"\\" + fd.cFileName);
        if (bytes && !bytes->empty()) scan_tokens(*bytes, self, out);
    } while (FindNextFileW(h, &fd));
    FindClose(h);
}

std::vector<std::wstring> cache_dirs()
{
    std::vector<std::wstring> out;
    std::wstring root = client_cache_root();
    if (root.empty()) return out;

    out.push_back(root + L"\\Cache");   // 主分区

    // 内嵌活动页走独立分区，缓存同样可能带 token
    WIN32_FIND_DATAW fd{};
    HANDLE h = FindFirstFileW((root + L"\\Partitions\\*").c_str(), &fd);
    if (h != INVALID_HANDLE_VALUE)
    {
        do
        {
            if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) continue;
            if (fd.cFileName[0] == L'.') continue;
            out.push_back(root + L"\\Partitions\\" + fd.cFileName + L"\\Cache");
        } while (FindNextFileW(h, &fd));
        FindClose(h);
    }
    return out;
}

// 拿 season-list 真打一次：只有 code==0 才算 token 还能用。
// 这一步顺便把「缓存里的历史 token」滤掉 —— 换号后旧 token 往往已失效。
bool token_works(const std::string& token, const std::string& sid)
{
    std::string url = url_with_query(
        std::string(CS_CSTR("https://pwaweblogin.wmpvp.com")) + "/user-info/season-list",
        { { "access_token", token },
          { "uid", sid },
          { "page", "1" },
          { "page_size", "1" } });

    HttpRequest req;
    req.url    = url;
    req.method = "GET";
    req.headers.emplace_back("User-Agent", "Mozilla/5.0 (Windows NT 10.0; Win64; x64)");
    req.headers.emplace_back("Referer", CS_CSTR("https://client.wmpvp.com"));
    req.headers.emplace_back("Accept", "application/json, text/plain, */*");
    req.headers.emplace_back("Content-Type", "application/x-www-form-urlencoded");
    req.headers.emplace_back("access_token", token);
    req.headers.emplace_back("PwaSteamId", sid);
    req.timeout_ms = 8000;

    HttpResponse hr = http_request(req);
    if (!hr.status_ok()) return false;

    Json j = Json::parse(hr.body);
    return j.is_object() && j["code"].as_int(-1) == 0;
}

} // namespace

std::wstring client_cache_root()
{
    std::wstring app = appdata_dir();
    if (app.empty()) return L"";
    return app + L"\\perfectworldarena";
}

bool capture_credentials(Credentials& out, std::string* why)
{
    auto fail = [&](const std::string& m) {
        if (why) *why = m;
        return false;
    };

    std::string sid = detect_active_account();
    if (sid.empty())
        return fail("没检出当前登录账号（客户端没开或没登录）");

    std::map<std::string, TokenHit> hits;
    for (const std::wstring& d : cache_dirs()) scan_cache_dir(d, sid, hits);
    if (hits.empty())
        return fail("客户端 HTTP 缓存里没有 access_token（客户端没登录过？）");

    std::vector<TokenHit> cands;
    cands.reserve(hits.size());
    for (const auto& kv : hits) cands.push_back(kv.second);

    std::sort(cands.begin(), cands.end(), [](const TokenHit& a, const TokenHit& b) {
        if ((a.self_hits > 0) != (b.self_hits > 0)) return a.self_hits > 0;
        if (a.newest != b.newest) return a.newest > b.newest;
        return a.hits > b.hits;
    });

    std::string tried;
    for (size_t i = 0; i < cands.size() && i < 4; ++i)
    {
        if (token_works(cands[i].token, sid))
        {
            out.access_token = cands[i].token;
            out.jt.clear();      // Pwa-Jt 只在客户端进程内存里，落盘侧拿不到
            out.steamid  = sid;
            out.saved_at = now_unix();

            if (!save_credentials(out))
                LOGW("完美登录态：抓到 token 但写不进 %s",
                     w_to_u8(credentials_path()).c_str());
            return true;
        }
        tried += (tried.empty() ? "" : ", ") + cands[i].token.substr(0, 6) + "…";
    }

    return fail("候选 token 都被接口拒绝（" + tried + "）");
}

Credentials ensure_credentials(std::string* why)
{
    Credentials c = load_credentials();
    std::string active = detect_active_account();

    bool need = !c.valid();

    // 换号：凭据里的 steamid 与客户端当前账号不一致
    if (!need && !active.empty() && !c.steamid.empty() && c.steamid != active)
        need = true;

    // 落盘凭据太老：access_token 自身也会过期，7 天主动重扫一次
    if (!need && c.saved_at > 0 && now_unix() - c.saved_at > 7 * 86400)
        need = true;

    // 每个进程验一次现有 token。Python 版写下的老凭据可能早就失效，
    // 不验就会一直拿死 token 去请求，界面表现为「有凭据但没数据」。
    static std::atomic<bool> checked{ false };
    if (!need && c.valid() && !checked.exchange(true))
    {
        if (!token_works(c.access_token, active.empty() ? c.steamid : active))
            need = true;
    }

    if (!need) return c;

    // 界面几秒刷一次；抓取失败后冷却，避免反复扫 30MB 缓存 + 打接口
    static std::mutex  cap_mtx;
    static int64_t     cap_at = 0;
    {
        std::lock_guard<std::mutex> lk(cap_mtx);
        int64_t now = monotonic_ms();
        if (cap_at != 0 && now - cap_at < 30 * 1000) return c;
        cap_at = now;
    }

    Credentials fresh = c;
    std::string w;
    if (capture_credentials(fresh, &w))
    {
        checked.store(true);   // 刚验过，别再为同一个 token 多打一次 season-list
        LOGI("完美登录态：已从客户端缓存抓到 access_token（账号 %s）", fresh.steamid.c_str());
        return fresh;
    }

    LOGW("完美登录态：抓取失败 —— %s", w.c_str());
    if (why) *why = w;
    return c;
}

// ------------------------------------------------------------------ 自检

bool wmcred_selfcheck(std::string& detail)
{
    std::string acc = detect_active_account();
    Credentials c = load_credentials();

    detail = "当前账号 ";
    detail += acc.empty() ? "(未检出)" : acc;
    detail += " · 凭据 ";
    detail += c.valid() ? "已缓存" : "无";

    if (c.valid())
    {
        detail += " · JWT ";
        if (!c.has_jt())
        {
            // 从客户端 HTTP 缓存抓来的凭据只有 access_token，Pwa-Jt 在进程内存里
            detail += "无（仅 access_token）";
        }
        else
        {
            int64_t e = c.jwt_exp();
            if (e <= 0)
            {
                detail += "无法解析";
            }
            else if (c.jwt_expired())
            {
                detail += "已过期";
            }
            else
            {
                detail += "有效至 ";
                detail += fmt_local(e);
            }
        }
        if (!c.steamid.empty())
        {
            detail += " · 凭据账号 ";
            detail += c.steamid;
        }
    }
    return !acc.empty() || c.valid();
}

} // namespace csbox
