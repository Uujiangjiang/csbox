// pw5e.cpp -- 5E 客户端进程内存扫描
#include "pw5e.h"

#include <windows.h>
#include <tlhelp32.h>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cstring>
#include <ctime>
#include <functional>
#include <map>
#include <mutex>
#include <thread>
#include <vector>

#include "base.h"
#include "http.h"
#include "obf.h"
#include "matchstate.h"

namespace csbox
{

const char* const PW5E_PROC_NAMES[2] = {"5EClient.exe", nullptr};

// ============================================================ 小工具

std::string lower_ascii(const std::string& s)
{
    std::string r = s;
    for (char& c : r)
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    return r;
}

static bool b64u_is(int c)
{
    return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')
           || c == '-' || c == '_';
}

static bool hex_digit(int c)
{
    return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
}

bool is_jwt_shape(const std::string& s)
{
    // eyJ<8+>.<10+>.<5+>
    if (s.size() < 3 + 8 + 1 + 10 + 1 + 5) return false;
    if (s.compare(0, 3, "eyJ") != 0) return false;
    size_t i = 3;
    while (i < s.size() && b64u_is(static_cast<unsigned char>(s[i]))) ++i;
    if (i - 3 < 8 || i >= s.size() || s[i] != '.') return false;
    ++i;
    size_t seg = i;
    while (i < s.size() && b64u_is(static_cast<unsigned char>(s[i]))) ++i;
    if (i - seg < 10 || i >= s.size() || s[i] != '.') return false;
    ++i;
    seg = i;
    while (i < s.size() && b64u_is(static_cast<unsigned char>(s[i]))) ++i;
    if (i - seg < 5) return false;
    return i == s.size();
}

bool is_uuid_shape(const std::string& s)
{
    if (s.size() != 36) return false;
    static const int dash_at[4] = {8, 13, 18, 23};
    int d = 0;
    for (int i = 0; i < 36; ++i)
    {
        if (d < 4 && i == dash_at[d])
        {
            if (s[i] != '-') return false;
            ++d;
        }
        else if (!hex_digit(static_cast<unsigned char>(s[i])))
        {
            return false;
        }
    }
    return true;
}

// ============================================================ base64url

static std::string b64u_decode(const std::string& in)
{
    static int8_t tbl[256];
    static bool init = false;
    if (!init)
    {
        for (int i = 0; i < 256; ++i) tbl[i] = -1;
        const char* a = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";
        for (int i = 0; i < 64; ++i) tbl[static_cast<unsigned char>(a[i])] = static_cast<int8_t>(i);
        init = true;
    }
    std::string out;
    out.reserve(in.size() * 3 / 4 + 3);
    uint32_t acc = 0;
    int bits = 0;
    for (char ch : in)
    {
        if (ch == '=') break;
        int8_t v = tbl[static_cast<unsigned char>(ch)];
        if (v < 0) continue;
        acc = (acc << 6) | static_cast<uint32_t>(v);
        bits += 6;
        if (bits >= 8)
        {
            bits -= 8;
            out.push_back(static_cast<char>((acc >> bits) & 0xFF));
        }
    }
    return out;
}

Json jwt_payload(const std::string& token)
{
    size_t p1 = token.find('.');
    if (p1 == std::string::npos) return Json();
    size_t p2 = token.find('.', p1 + 1);
    if (p2 == std::string::npos) return Json();
    std::string mid = token.substr(p1 + 1, p2 - p1 - 1);
    std::string raw = b64u_decode(mid);
    if (raw.empty()) return Json();
    Json j;
    std::string err;
    if (!Json::parse(raw, j, err)) return Json();
    return j;
}

// ============================================================ 时间

int64_t pw5e_now()
{
    return now_unix();
}

int64_t pw5e_code_time(const std::string& code)
{
    // g161-20260917220211436713595 -> 连字符后前 14 位
    size_t dash = code.find('-');
    if (dash == std::string::npos) return 0;
    if (dash < 1 || code[0] != 'g') return 0;
    if (dash + 1 + 14 > code.size()) return 0;
    std::string ts14 = code.substr(dash + 1, 14);
    for (char c : ts14)
        if (c < '0' || c > '9') return 0;

    struct tm tmv;
    std::memset(&tmv, 0, sizeof(tmv));
    tmv.tm_year = std::atoi(ts14.substr(0, 4).c_str()) - 1900;
    tmv.tm_mon  = std::atoi(ts14.substr(4, 2).c_str()) - 1;
    tmv.tm_mday = std::atoi(ts14.substr(6, 2).c_str());
    tmv.tm_hour = std::atoi(ts14.substr(8, 2).c_str());
    tmv.tm_min  = std::atoi(ts14.substr(10, 2).c_str());
    tmv.tm_sec  = std::atoi(ts14.substr(12, 2).c_str());
    if (tmv.tm_year < 100 || tmv.tm_mon < 0 || tmv.tm_mon > 11) return 0;
    tmv.tm_isdst = -1;
    time_t tt = std::mktime(&tmv);
    return tt > 0 ? static_cast<int64_t>(tt) : 0;
}

// ============================================================ 权限

static bool token_is_elevated()
{
    HANDLE tok = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &tok)) return false;
    TOKEN_ELEVATION el{};
    DWORD got = 0;
    bool ok = false;
    if (GetTokenInformation(tok, TokenElevation, &el, sizeof(el), &got))
        ok = el.TokenIsElevated != 0;
    CloseHandle(tok);
    return ok;
}

bool is_admin()
{
    static int cached = -1;
    if (cached < 0) cached = token_is_elevated() ? 1 : 0;
    return cached == 1;
}

std::vector<uint32_t> pw5e_pids()
{
    std::vector<uint32_t> out;
    for (const ProcInfo& p : list_processes())
    {
        for (int i = 0; PW5E_PROC_NAMES[i]; ++i)
        {
            if (proc_name_contains(p.name, PW5E_PROC_NAMES[i]))
            {
                out.push_back(p.pid);
                break;
            }
        }
    }
    return out;
}

// ============================================================ 扫描器
// 手写匹配，不用 std::regex —— 每次要过几百 MB 内存，正则引擎在这里太贵。

using Counter = std::map<std::string, int>;

static inline void counter_add(Counter& c, const char* p, size_t n)
{
    c[std::string(p, n)] += 1;
}

// JWT：eyJ + [A-Za-z0-9_-]{8,} '.' ... '.' ...
static void find_jwts(const char* data, size_t n,
                      const std::function<void(const char*, size_t)>& cb)
{
    if (n < 3) return;
    for (size_t i = 0; i + 3 <= n; ++i)
    {
        if (data[i] != 'e' || data[i + 1] != 'y' || data[i + 2] != 'J') continue;
        size_t j = i + 3, seg = j;
        while (j < n && b64u_is(static_cast<unsigned char>(data[j]))) ++j;
        if (j - seg < 8 || j >= n || data[j] != '.') { i = j; continue; }
        ++j; seg = j;
        while (j < n && b64u_is(static_cast<unsigned char>(data[j]))) ++j;
        if (j - seg < 10 || j >= n || data[j] != '.') { i = j; continue; }
        ++j; seg = j;
        while (j < n && b64u_is(static_cast<unsigned char>(data[j]))) ++j;
        if (j - seg < 5) { i = j; continue; }
        cb(data + i, j - i);
        i = j;
    }
}

static void find_uuids(const char* data, size_t n, Counter& out)
{
    if (n < 36) return;
    for (size_t i = 0; i + 36 <= n; ++i)
    {
        if (data[i + 8] != '-' || data[i + 13] != '-' || data[i + 18] != '-'
            || data[i + 23] != '-')
            continue;
        bool ok = true;
        for (int k = 0; k < 36 && ok; ++k)
        {
            int c = static_cast<unsigned char>(data[i + k]);
            if (k == 8 || k == 13 || k == 18 || k == 23) continue;
            if (!hex_digit(c)) ok = false;
        }
        if (!ok) continue;
        // 前后不能还粘着 hex，否则是更长串的一部分
        if (i > 0 && hex_digit(static_cast<unsigned char>(data[i - 1]))) continue;
        if (i + 36 < n && hex_digit(static_cast<unsigned char>(data[i + 36]))) continue;
        counter_add(out, data + i, 36);
        i += 35;
    }
}

// "uuid":"xxxx-..." / "guid":"..."
static void find_archive_uuids(const char* data, size_t n, Counter& out)
{
    if (n < 50) return;
    for (size_t i = 0; i + 8 < n; ++i)
    {
        if (data[i] != '"') continue;
        size_t k = i + 1;
        bool is_uuid_key = (n - k >= 4 && std::strncmp(data + k, "uuid", 4) == 0);
        bool is_guid_key = !is_uuid_key && (n - k >= 4 && std::strncmp(data + k, "guid", 4) == 0);
        if (!is_uuid_key && !is_guid_key) continue;
        k += 4;
        if (k >= n || data[k] != '"') continue;
        ++k;
        while (k < n && (data[k] == ' ' || data[k] == '\t')) ++k;
        if (k >= n || data[k] != ':') continue;
        ++k;
        while (k < n && (data[k] == ' ' || data[k] == '\t')) ++k;
        if (k >= n || data[k] != '"') continue;
        ++k;
        if (k + 36 > n) continue;
        std::string cand(data + k, 36);
        if (!is_uuid_shape(cand)) continue;
        counter_add(out, data + k, 36);
        i = k + 35;
    }
}

// g<3digits>-<14digits><6+digits>
static void find_match_codes(const char* data, size_t n, Counter& out)
{
    for (size_t i = 0; i + 4 < n; ++i)
    {
        if (data[i] != 'g') continue;
        if (i > 0 && (std::isalnum(static_cast<unsigned char>(data[i - 1])) || data[i - 1] == '-'))
            continue;
        size_t j = i + 1;
        int d = 0;
        while (j < n && d < 3 && data[j] >= '0' && data[j] <= '9') { ++j; ++d; }
        if (d != 3) continue;
        if (j >= n || data[j] != '-') continue;
        ++j;
        size_t ds = j;
        while (j < n && data[j] >= '0' && data[j] <= '9') ++j;
        if (j - ds < 20) continue;      // 14 位时间戳 + 至少 6 位
        counter_add(out, data + i, j - i);
        i = j;
    }
}

// ============================================================ 区域枚举

// winnt.h 里已经有 PAGE_GUARD，这里必须换名字，否则 "expected unqualified-id
// before numeric constant"。
static const DWORD PW5E_PAGE_READABLE = 0x02 | 0x04 | 0x20 | 0x40;
static const DWORD PW5E_PAGE_GUARD    = 0x100;

ScanHit pw5e_scan_pid(uint32_t pid, size_t max_bytes)
{
    ScanHit hit;
    HANDLE h = OpenProcess(PROCESS_VM_READ | PROCESS_QUERY_INFORMATION, FALSE, pid);
    if (!h) return hit;

    std::vector<char> buf;
    Counter jwt_c, near_c, arch_c, code_c;
    std::vector<std::pair<size_t, size_t>> jwt_spans;   // 相对当前块的偏移区间

    MEMORY_BASIC_INFORMATION mbi;
    unsigned char* addr = nullptr;

    for (;;)
    {
        if (VirtualQueryEx(h, addr, &mbi, sizeof(mbi)) == 0) break;

        SIZE_T size = mbi.RegionSize;
        bool usable = mbi.State == MEM_COMMIT
                      && (mbi.Protect & PW5E_PAGE_READABLE)
                      && !(mbi.Protect & PW5E_PAGE_GUARD)
                      && size > 0 && size <= PW5E_MAX_REGION;
        if (usable)
        {
            if (buf.size() < size) buf.resize(size);
            SIZE_T got = 0;
            if (ReadProcessMemory(h, addr, buf.data(), size, &got) && got > 0)
            {
                const char* data = buf.data();
                size_t n = static_cast<size_t>(got);
                hit.bytes += n;

                jwt_spans.clear();
                auto cb = [&](const char* p, size_t len)
                {
                    counter_add(jwt_c, p, len);
                    jwt_spans.push_back({static_cast<size_t>(p - data), len});
                };
                find_jwts(data, n, cb);
                find_archive_uuids(data, n, arch_c);
                find_match_codes(data, n, code_c);

                // JWT 前后各 PW5E_NEAR_WINDOW 字节里的 uuid
                for (const auto& sp : jwt_spans)
                {
                    size_t lo = sp.first > PW5E_NEAR_WINDOW ? sp.first - PW5E_NEAR_WINDOW : 0;
                    size_t hi = std::min(n, sp.first + sp.second + PW5E_NEAR_WINDOW);
                    find_uuids(data + lo, hi - lo, near_c);
                }

                if (max_bytes && hit.bytes >= max_bytes) break;
            }
        }

        unsigned char* next = addr + size;
        if (next <= addr) break;         // 溢出保护
        addr = next;
        if (max_bytes && hit.bytes >= max_bytes) break;
    }

    CloseHandle(h);

    hit.jwt.assign(jwt_c.begin(), jwt_c.end());
    hit.near_uuid.assign(near_c.begin(), near_c.end());
    hit.archive_uuid.assign(arch_c.begin(), arch_c.end());
    hit.match_code.assign(code_c.begin(), code_c.end());
    return hit;
}

static void merge_counter(std::vector<std::pair<std::string, int>>& dst, const Counter& src)
{
    std::map<std::string, int> m(dst.begin(), dst.end());
    for (const auto& kv : src) m[kv.first] += kv.second;
    dst.assign(m.begin(), m.end());
}

ScanHit pw5e_scan_memory(size_t max_bytes, size_t* read_bytes, double* seconds,
                         int* proc_count)
{
    int64_t t0 = monotonic_ms();
    ScanHit total;
    std::vector<uint32_t> pids = pw5e_pids();
    if (proc_count) *proc_count = static_cast<int>(pids.size());

    if (!pids.empty())
    {
        unsigned hw = std::thread::hardware_concurrency();
        size_t workers = std::min<size_t>(pids.size(), hw ? hw : 4);
        if (workers < 1) workers = 1;

        std::vector<ScanHit> parts(pids.size());
        std::atomic<size_t> next{0};
        std::vector<std::thread> pool;
        for (size_t w = 0; w < workers; ++w)
        {
            pool.emplace_back([&]()
            {
                for (;;)
                {
                    size_t i = next.fetch_add(1);
                    if (i >= pids.size()) break;
                    parts[i] = pw5e_scan_pid(pids[i], max_bytes);
                }
            });
        }
        for (auto& th : pool) th.join();

        for (const ScanHit& p : parts)
        {
            total.bytes += p.bytes;
            merge_counter(total.jwt, Counter(p.jwt.begin(), p.jwt.end()));
            merge_counter(total.near_uuid, Counter(p.near_uuid.begin(), p.near_uuid.end()));
            merge_counter(total.archive_uuid, Counter(p.archive_uuid.begin(), p.archive_uuid.end()));
            merge_counter(total.match_code, Counter(p.match_code.begin(), p.match_code.end()));
        }
    }

    if (read_bytes) *read_bytes = total.bytes;
    if (seconds) *seconds = static_cast<double>(monotonic_ms() - t0) / 1000.0;
    return total;
}

// ============================================================ 身份归并

static const std::pair<std::string, int>* most_common(const std::vector<std::pair<std::string, int>>& v)
{
    const std::pair<std::string, int>* best = nullptr;
    for (const auto& kv : v)
        if (!best || kv.second > best->second) best = &kv;
    return best;
}

static FiveECred g_cache;
static std::mutex  g_cache_mtx;

FiveECred five_e_identity(bool force, size_t max_bytes)
{
    std::lock_guard<std::mutex> lock(g_cache_mtx);

    int64_t now_ms = monotonic_ms();
    if (!force && g_cache.scanned_at && now_ms - g_cache.scanned_at < PW5E_MEM_TTL_MS)
        return g_cache;

    size_t read_bytes = 0;
    double secs = 0;
    int procs = 0;
    ScanHit hit = pw5e_scan_memory(max_bytes, &read_bytes, &secs, &procs);

    FiveECred c;
    c.procs = procs;
    c.read_bytes = static_cast<int64_t>(read_bytes);
    c.jwt_candidates = static_cast<int>(hit.jwt.size());
    c.admin = is_admin();
    c.scanned_at = monotonic_ms();

    // JWT：先丢掉已过期的，再取「出现次数最多、其次 exp 最大」的那条
    int64_t now = pw5e_now();
    int best_cnt = -1;
    int64_t best_exp = -1;
    for (const auto& kv : hit.jwt)
    {
        Json info = jwt_payload(kv.first);
        int64_t exp = info.has("exp") ? info["exp"].as_int() : 0;
        if (exp && exp < now) continue;
        if (kv.second > best_cnt || (kv.second == best_cnt && exp > best_exp))
        {
            best_cnt = kv.second;
            best_exp = exp;
            c.jwt = kv.first;
            c.exp = exp;
            c.uid = info.has("uid") ? info["uid"].as_str() : std::string();
        }
    }

    // 比赛代号：内存里会留着好几局历史，取开局时间最新的
    int64_t newest = 0;
    for (const auto& kv : hit.match_code)
    {
        int64_t ts = pw5e_code_time(kv.first);
        if (ts && ts > newest)
        {
            newest = ts;
            c.match_code = kv.first;
        }
    }
    c.match_code_at = newest;

    // uuid：JWT 邻近优先，退而求其次用档案形态最高频的
    if (const auto* p = most_common(hit.near_uuid))
    {
        c.uuid = lower_ascii(p->first);
        c.uuid_source = "jwt-near";
    }
    else if (const auto* q = most_common(hit.archive_uuid))
    {
        c.uuid = lower_ascii(q->first);
        c.uuid_source = "archive";
    }

    g_cache = c;
    if (c.ok()) save_five_e_cred(c);
    return c;
}

bool FiveECred::fresh() const
{
    if (!scanned_at) return false;
    return monotonic_ms() - scanned_at < PW5E_MEM_TTL_MS;
}

std::string five_e_live_match_code(int64_t max_age_s, bool force)
{
    FiveECred c = five_e_identity(force);
    if (c.match_code.empty()) return std::string();
    if (!c.match_code_at) return std::string();
    if (max_age_s > 0 && pw5e_now() - c.match_code_at > max_age_s) return std::string();
    return c.match_code;
}

void pw5e_clear_cache()
{
    std::lock_guard<std::mutex> lock(g_cache_mtx);
    g_cache = FiveECred();
}

// ============================================================ 落盘

std::wstring five_e_cache_path()
{
    return pwstat_dir() + L"\\5e_credentials.json";
}

bool save_five_e_cred(const FiveECred& c)
{
    Json j = Json::object();
    j["jwt"] = Json(c.jwt);
    j["uid"] = Json(c.uid);
    j["uuid"] = Json(c.uuid);
    j["match_code"] = Json(c.match_code);
    j["uuid_source"] = Json(c.uuid_source);
    j["exp"] = Json(c.exp);
    j["match_code_at"] = Json(c.match_code_at);
    j["saved_at"] = Json(now_unix());
    return write_text_atomic(five_e_cache_path(), j.dump());
}

FiveECred load_five_e_cred()
{
    FiveECred c;
    std::wstring p = five_e_cache_path();
    if (!file_exists(p)) return c;
    std::optional<std::string> maybe = read_text(p);
    if (!maybe || maybe->empty()) return c;
    std::string text = *maybe;
    Json j;
    std::string err;
    if (!Json::parse(text, j, err)) return c;
    c.jwt = j["jwt"].as_str();
    c.uid = j["uid"].as_str();
    c.uuid = j["uuid"].as_str();
    c.match_code = j["match_code"].as_str();
    c.uuid_source = j["uuid_source"].as_str();
    c.exp = j["exp"].as_int();
    c.match_code_at = j["match_code_at"].as_int();
    return c;
}

// ============================================================ 5E 侧 uuid

std::string api_uuid(const std::string& match_code, const std::string& uid, int timeout_ms)
{
    if (match_code.empty() || uid.empty()) return std::string();
    // 5E 侧玩家档案：老代号走 topcrane，g12x/g17x 走 cranenew
    std::string base = CS_STR("https://gate.5eplay.com/cranenew");
    std::string url = base + "/http/api/data/player_detail";
    Headers h;
    FiveECred c = five_e_identity();
    if (!c.jwt.empty()) h.push_back({"Authorization", "Bearer " + c.jwt});
    h.push_back({"Content-Type", "application/json"});
    h.push_back({"User-Agent", "5EClient/1.0"});
    HttpResponse r = http_request({url, "POST",
                                   "{\"match_code\":\"" + match_code + "\",\"uid\":\"" + uid + "\"}",
                                   h, timeout_ms, true, "", "", false});
    if (!r.status_ok()) return std::string();
    Json j;
    std::string err;
    if (!Json::parse(r.body, j, err)) return std::string();
    return j["data.uuid"].as_str();
}

// ============================================================ 自检

bool pw5e_selfcheck(std::string& detail)
{
    std::string s;
    s += std::string("5EClient 进程 ") + std::to_string(pw5e_pids().size()) + " 个";
    s += " · ";
    s += is_admin() ? "已提权" : "未提权（扫内存会被拒）";

    // 形状判定
    if (!is_jwt_shape("eyJhbGciOiJIUzI1NiJ9.eyJ1aWQiOjIyNjM5OTIzfQ.abcde"))
    {
        detail = s + " · JWT 形状判定失败";
        return false;
    }
    if (is_jwt_shape("eyJ.short.x")) { detail = s + " · 过短的 JWT 被误收"; return false; }
    if (!is_uuid_shape("fc292e83-f31b-11ef-848e-506b4bfa3106"))
    {
        detail = s + " · UUID 形状判定失败";
        return false;
    }
    if (is_uuid_shape("fc292e83-f31b-11ef-848e-506b4bfa310")) { detail = s + " · 过短的 UUID 被误收"; return false; }

    // 代号时间
    int64_t t = pw5e_code_time("g161-20260917220211436713595");
    if (t <= 0) { detail = s + " · 比赛代号时间解析失败"; return false; }
    if (pw5e_code_time("nope") != 0) { detail = s + " · 非法代号未返回 0"; return false; }

    FiveECred c = five_e_identity(true);
    s += " · 扫描 ";
    s += std::to_string(c.read_bytes / 1024 / 1024);
    s += " MB";
    if (c.ok())
    {
        s += " · JWT uid=" + (c.uid.empty() ? std::string("(无)") : c.uid);
        s += " · uuid=" + (c.uuid.empty() ? std::string("(无)") : c.uuid.substr(0, 13));
        s += " · 来源 " + (c.uuid_source.empty() ? std::string("(无)") : c.uuid_source);
        if (!c.match_code.empty())
        {
            s += " · 代号 " + c.match_code;
            s += "（";
            s += fmt_local(c.match_code_at);
            s += "）";
        }
        else
        {
            s += " · 无进行中对局";
        }
        detail = s;
        return true;
    }

    if (!c.admin)
    {
        detail = s + " · 未提权，拿不到 5E 登录态（客户端以高完整性级别运行）";
        return false;
    }
    detail = s + " · 已提权但未扫到 JWT（客户端可能未登录，或内存布局变了）";
    return false;
}

}  // namespace csbox
