#include "pwapi.h"

#include <windows.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <mutex>
#include <thread>
#include <utility>

#include "base.h"
#include "crypto.h"
#include "obf.h"
#include "sqlite_lite.h"

namespace csbox {

// ------------------------------------------------------------------ 常量

const char* PW_BASE_MATCH   = CS_CSTR("https://pwaweblogin.wmpvp.com");
const char* PW_BASE_EXPORTS = CS_CSTR("https://esports.wanmei.com");
const char* PW_GAME_TYPES   = "42, 12";
const char* PW_REFERER      = CS_CSTR("https://client.wmpvp.com");

// 与 pwapi.py 的 ENVELOPE_KEY 逐字节一致（26 字节，后接 t 的 6 位十进制凑满 32）
static const char ENVELOPE_KEY[] = "G#r%*VCDYj6P5$mny0838MhH8d";

// 信封密文的头：`<6位数字>$$<base64>`
static const char ENVELOPE_SEP[] = "$$";

// ------------------------------------------------------------------ 缓存

namespace {

struct CacheEntry
{
    int64_t     at_ms = 0;
    double      ttl_s = 0;
    Json        value;
};

std::mutex& cache_mutex()
{
    static std::mutex m;
    return m;
}

std::map<std::string, CacheEntry>& cache_map()
{
    static std::map<std::string, CacheEntry> m;
    return m;
}

Json cache_get(const std::string& key)
{
    std::lock_guard<std::mutex> lk(cache_mutex());
    auto it = cache_map().find(key);
    if (it == cache_map().end()) return Json();
    if (it->second.ttl_s > 0)
    {
        double age = (now_unix_ms() - it->second.at_ms) / 1000.0;
        if (age > it->second.ttl_s)
        {
            cache_map().erase(it);
            return Json();
        }
    }
    return it->second.value;
}

void cache_put(const std::string& key, const Json& v, double ttl_s)
{
    std::lock_guard<std::mutex> lk(cache_mutex());
    CacheEntry e;
    e.at_ms = now_unix_ms();
    e.ttl_s = ttl_s;
    e.value = v;
    cache_map()[key] = std::move(e);
}

// 从响应体里挑出字符串值：优先 UTF-8，失败再按 GBK 转
std::string body_to_utf8(const HttpResponse& r)
{
    const std::string& b = r.body;
    if (b.empty()) return "";

    // 已经是合法 UTF-8 就直接用
    bool utf8_ok = true;
    size_t i = 0;
    while (i < b.size())
    {
        unsigned char c = static_cast<unsigned char>(b[i]);
        size_t n = 0;
        if (c < 0x80) { ++i; continue; }
        else if ((c & 0xE0) == 0xC0) n = 1;
        else if ((c & 0xF0) == 0xE0) n = 2;
        else if ((c & 0xF8) == 0xF0) n = 3;
        else { utf8_ok = false; break; }

        if (i + n >= b.size()) { utf8_ok = false; break; }
        for (size_t k = 1; k <= n; ++k)
            if ((static_cast<unsigned char>(b[i + k]) & 0xC0) != 0x80) { utf8_ok = false; break; }
        if (!utf8_ok) break;
        i += n + 1;
    }
    if (utf8_ok) return b;

    // 退回 ANSI（中文 Windows 上是 936）
    std::wstring w = u8_to_w(b);   // 会尽力而为
    int need = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), nullptr, 0, nullptr, nullptr);
    if (need <= 0) return b;
    std::string out(static_cast<size_t>(need), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), out.data(), need, nullptr, nullptr);
    return out;
}

} // namespace

void pw_clear_cache()
{
    std::lock_guard<std::mutex> lk(cache_mutex());
    cache_map().clear();
}

// ------------------------------------------------------------------ 请求头

Headers pw_headers(const Credentials& c)
{
    Headers h;
    h.emplace_back("User-Agent", "Mozilla/5.0 (Windows NT 10.0; Win64; x64)");
    h.emplace_back("Referer", PW_REFERER);
    h.emplace_back("Content-Type", "application/x-www-form-urlencoded");
    h.emplace_back("Accept", "application/json, text/plain, */*");

    // 服务端两种写法都认，客户端也是两个都发
    if (!c.access_token.empty())
    {
        h.emplace_back("access_token", c.access_token);
        h.emplace_back("Access_token", c.access_token);
    }
    if (!c.jt.empty())
    {
        h.emplace_back("Pwa-Jt", c.jt);
        h.emplace_back("pwa-jt", c.jt);
    }
    if (!c.steamid.empty())
        h.emplace_back("PwaSteamId", c.steamid);

    return h;
}

// ------------------------------------------------------------------ 信封

Json decrypt_envelope(const std::string& t, const std::string& e)
{
    if (e.empty()) return Json();

    // 密文形态 1：`<6位数字>$$<base64>`
    std::string b64 = e;
    size_t sep = e.find(ENVELOPE_SEP);
    if (sep != std::string::npos) b64 = e.substr(sep + strlen(ENVELOPE_SEP));

    std::vector<uint8_t> ct = base64_decode(b64);
    if (ct.empty()) return Json();

    // key = 26 字节固定串 + t 的 6 位十进制文本，共 32 字节
    std::vector<uint8_t> key(ENVELOPE_KEY, ENVELOPE_KEY + strlen(ENVELOPE_KEY));
    std::string ts = t;
    if (ts.size() < 6) ts = std::string(6 - ts.size(), '0') + ts;
    else if (ts.size() > 6) ts = ts.substr(0, 6);
    key.insert(key.end(), ts.begin(), ts.end());
    if (key.size() != 32) return Json();

    // 客户端是标准 AES-256-ECB：padding 在**明文**尾部，密文永远是整块。
    // 早先这里按「密文最后一个字节」去截密文 —— 那个字节是随机的，只要落在
    // 1..16 之间就会把整块切坏，表现为偶发的「信封解密失败」，重试一次又好了。
    // 现在先按整块解；解不出 JSON 再退回旧的截断形态（兼容个别老响应）。
    auto decrypt_as = [&](const std::vector<uint8_t>& body) -> Json {
        std::vector<uint8_t> pt = aes256_ecb_decrypt(body, key);
        if (pt.empty()) return Json();

        std::string text(pt.begin(), pt.end());

        // 明文尾部可能还有 padding，取第一个完整 JSON 对象
        size_t b = text.find_first_of("{");
        if (b == std::string::npos) return Json();
        size_t epos = text.rfind("}");
        if (epos == std::string::npos || epos <= b) return Json();

        return Json::parse(text.substr(b, epos - b + 1));
    };

    Json out = decrypt_as(ct);
    if (out.is_null())
    {
        uint8_t last = ct.back();
        if (last >= 1 && last <= 16 && (size_t)last < ct.size())
            out = decrypt_as(std::vector<uint8_t>(ct.begin(), ct.end() - last));
    }
    return out;
}

// ------------------------------------------------------------------ unwrap

ApiResult unwrap(const Json& outer)
{
    ApiResult r;
    if (!outer.is_object())
    {
        r.error = "响应不是 JSON 对象";
        return r;
    }

    r.code = static_cast<int>(outer["code"].as_int(0));
    r.msg  = outer["msg"].as_str();

    if (r.code != 0)
    {
        r.error = r.msg.empty() ? format("接口返回 code=%d", r.code) : r.msg;
        return r;
    }

    const Json& d = outer["data"];

    // 信封形态：data 是 {t, e}
    if (d.is_object() && d.has("e") && (d.has("t") || d.has("T")))
    {
        std::string t = d["t"].as_str();
        if (t.empty()) t = d["T"].as_str();
        Json inner = decrypt_envelope(t, d["e"].as_str());
        if (inner.is_null())
        {
            r.error = "信封解密失败";
            return r;
        }
        r.data = inner;
        r.ok = true;
        return r;
    }

    r.data = d;
    r.ok = true;
    return r;
}

// ------------------------------------------------------------------ GET

ApiResult api_get(const std::string& url,
                  const std::vector<std::pair<std::string, std::string>>& params,
                  const Credentials& c,
                  int timeout_ms)
{
    std::string full = params.empty() ? url : url_with_query(url, params);

    HttpRequest req;
    req.url = full;
    req.method = "GET";
    req.headers = pw_headers(c);
    req.timeout_ms = timeout_ms;

    // 完美侧偶发抽风：同样的请求，200 但 body 里是空 data，或者干脆超时。
    // 之前这里是「一次不成就算了」，上层（match_list）拿到的空列表和「这人真
    // 没打过排位」长得一模一样 —— 界面上就会随机少几个人的峰值。重试两次。
    ApiResult r;
    for (int attempt = 0; attempt < 3; ++attempt)
    {
        HttpResponse hr = http_request(req);

        if (!hr.ok)
        {
            r = ApiResult{};
            r.error = hr.error.empty() ? format("HTTP 层失败 status=%d", hr.status) : hr.error;
        }
        else if (hr.status < 200 || hr.status >= 300)
        {
            r = ApiResult{};
            r.error = format("HTTP %d", hr.status);
        }
        else
        {
            std::string text = body_to_utf8(hr);
            Json obj = Json::parse(text);
            if (obj.is_null())
            {
                r = ApiResult{};
                r.error = "响应无法解析为 JSON";
            }
            else
            {
                r = unwrap(obj);
                if (!r.ok && r.error.empty()) r.error = format("接口返回 code=%d", r.code);
                if (r.ok) return r;
            }
        }

        if (attempt == 2) break;
        LOGW("GET %s 第 %d 次失败：%s（重试）", url.c_str(), attempt + 1, r.error.c_str());
        std::this_thread::sleep_for(std::chrono::milliseconds(180 * (attempt + 1)));
    }

    LOGE("GET %s 三次都失败：%s", url.c_str(), r.error.c_str());
    return r;
}

// ------------------------------------------------------------------ 赛季

Json season_list(const Credentials& c)
{
    Json hit = cache_get("season_list");
    if (!hit.is_null()) return hit;

    ApiResult r = api_get(std::string(PW_BASE_MATCH) + "/user-info/season-list",
                          { { "access_token", c.access_token },
                            { "uid", c.steamid },
                            { "page", "1" },
                            { "page_size", "999" } },
                          c);
    if (!r.ok) return Json();

    Json out = Json::array();
    if (r.data.is_object())
    {
        const Json& l = r.data["list"];
        if (l.is_array()) out = l;
        else if (r.data["data"].is_array()) out = r.data["data"];
    }
    else if (r.data.is_array())
    {
        out = r.data;
    }

    cache_put("season_list", out, 1800.0);
    return out;
}

std::string current_season(const Credentials& c)
{
    Json hit = cache_get("current_season");
    if (hit.is_string()) return hit.as_str();

    Json list = season_list(c);
    std::string found;
    for (size_t i = 0; i < list.size(); ++i)
    {
        const Json& s = list.at(i);
        std::string cur = s["is_current"].as_str();
        if (cur == "1" || s["is_current"].as_bool(false))
        {
            found = s["season"].as_str();
            if (found.empty()) found = s["name"].as_str();
            break;
        }
    }

    if (!found.empty()) cache_put("current_season", Json(found), 1800.0);
    return found;
}

// ------------------------------------------------------------------ 对局列表

Json match_list(const std::string& uid, int page, int page_size,
                const Credentials& c, const std::string& game_types)
{
    std::string gt = game_types.empty() ? PW_GAME_TYPES : game_types;

    ApiResult r = api_get(std::string(PW_BASE_MATCH) + "/user-info/match-list",
                          { { "access_token", c.access_token },
                            { "uid", uid },
                            { "page", std::to_string(page) },
                            { "page_size", std::to_string(page_size) },
                            { "game_types", gt } },
                          c);
    if (!r.ok || !r.data.is_object())
    {
        Json empty = Json::object();
        empty["total"] = Json(static_cast<int64_t>(0));
        empty["total_page"] = Json(static_cast<int64_t>(0));
        empty["list"] = Json::array();
        empty["page"] = Json(static_cast<int64_t>(page));
        empty["page_size"] = Json(static_cast<int64_t>(page_size));
        return empty;
    }
    return r.data;
}

Json recent_matches(const std::string& uid, int n, const Credentials& c)
{
    std::string key = format("ml|%s|%d", uid.c_str(), n);
    Json hit = cache_get(key);
    if (!hit.is_null()) return hit;

    Json ml = match_list(uid, 1, n, c);
    Json list = ml["list"];
    if (!list.is_array()) list = Json::array();

    cache_put(key, list, 45.0);
    return list;
}

// ------------------------------------------------------------------ 详情

Json match_detail(const std::string& match_id, const Credentials& c, double ttl)
{
    std::string key = "detail|" + match_id;
    Json hit = cache_get(key);
    if (!hit.is_null()) return hit;

    // 这个接口在 esports.wanmei.com，而且免签名免 token
    std::string url = url_with_query(std::string(PW_BASE_EXPORTS) + "/match-api/detail",
                                     { { "match_id", match_id } });

    HttpRequest req;
    req.url = url;
    req.method = "GET";
    req.timeout_ms = 20000;
    req.headers.emplace_back("User-Agent", "Mozilla/5.0 (Windows NT 10.0; Win64; x64)");

    HttpResponse hr = http_request(req);
    Json out = Json::object();

    if (hr.ok && hr.status >= 200 && hr.status < 300)
    {
        Json obj = Json::parse(body_to_utf8(hr));
        if (obj.is_object() && obj["status"].as_str() == "success")
        {
            out = obj["result"];
            if (!out.is_object()) out = Json::object();
        }
    }

    cache_put(key, out, ttl);
    return out;
}

// ------------------------------------------------------------------ 天梯

Json ladder_by_season(const std::string& season, const Credentials& c,
                      const std::string& uid)
{
    std::string who = uid.empty() ? c.steamid : uid;
    std::string key = format("ladder|%s|%s", season.c_str(), who.c_str());
    Json hit = cache_get(key);
    if (!hit.is_null()) return hit;

    // ★ access_token 必须放进 query：这个接口只读查询串里的 token，只放在
    //   请求头里（pw_headers 那份）会回 1002 [PvpException]。实测 query 带上就正常。
    ApiResult r = api_get(std::string(PW_BASE_MATCH) + "/user-info/ladder-info-by-season",
                          { { "season", season }, { "uid", who },
                            { "access_token", c.access_token } },
                          c);
    if (!r.ok) return Json();

    cache_put(key, r.data, 300.0);
    return r.data;
}

Json season_stats_all(const Credentials& c, int limit)
{
    Json hit = cache_get("season_stats");
    if (!hit.is_null()) return hit;

    // ★ 这里曾经打的是 /user-info/season-stats-all —— 那个路径不存在（404）。
    //   正确做法是逐赛季调 ladder-info-by-season。返回里的 score 是**赛季末**
    //   分（不是该赛季的最高分，实测 S25 赛季末 2509 < 逐场最高 2564）；
    //   max_score / all_season_max_score 字段实测恒为 null，别指望它们，
    //   峰值要拿 match-list 逐场分来补（见 pwsrc 的 snapshot_api）。
    std::string cur = current_season(c);
    int cur_n = 0;
    for (char ch : cur)
        if (ch >= '0' && ch <= '9') cur_n = cur_n * 10 + (ch - '0');
    if (cur_n <= 0) cur_n = 30;

    std::vector<int> nums;
    for (int n = cur_n; n >= 1; --n)
    {
        if (limit > 0 && (int)nums.size() >= limit) break;
        nums.push_back(n);
    }
    if (nums.empty()) return Json::array();

    std::vector<Json> got(nums.size());
    {
        size_t workers = std::min<size_t>(8, nums.size());
        std::atomic<size_t> next{0};
        std::vector<std::thread> pool;
        pool.reserve(workers);
        for (size_t t = 0; t < workers; ++t)
        {
            pool.emplace_back([&]() {
                size_t i;
                while ((i = next.fetch_add(1)) < nums.size())
                {
                    try { got[i] = ladder_by_season(format("S%d", nums[i]), c, c.steamid); }
                    catch (const std::exception& e)
                    {
                        LOGW("ladder_by_season(S%d) 失败：%s", nums[i], e.what());
                        got[i] = Json();
                    }
                }
            });
        }
        for (std::thread& th : pool) th.join();
    }

    Json out = Json::array();
    for (size_t i = 0; i < nums.size(); ++i)      // 保持赛季倒序
    {
        if (got[i].is_null() || !got[i].is_object()) continue;
        Json row = got[i];
        row["season"] = Json(format("S%d", nums[i]));
        out.push_back(row);
    }

    cache_put("season_stats", out, 600.0);
    return out;
}

// ------------------------------------------------------------------ 峰值

Json peak_from_matches(const std::string& uid, int max_pages, int page_size,
                       const Credentials& c)
{
    std::string key = format("peak|%s|%d|%d", uid.c_str(), max_pages, page_size);
    Json hit = cache_get(key);
    if (!hit.is_null()) return hit;

    double best = 0.0;
    std::string best_season;
    std::string best_lv;      // 峰值那局打完后的 S 段档位（0..3）
    int best_st = -1;         // 峰值那局的星数
    int pages = 0;

    for (int p = 1; p <= max_pages; ++p)
    {
        Json ml = match_list(uid, p, page_size, c);
        Json list = ml["list"];
        if (!list.is_array() || list.size() == 0) break;

        pages = p;
        for (size_t i = 0; i < list.size(); ++i)
        {
            const Json& rec = list.at(i);
            double s = rec.get("score.score").as_double(0.0);
            if (s <= 0.0) s = rec["score"].as_double(0.0);
            if (s > best)
            {
                best = s;
                best_season = rec.get("score.season").as_str();
                if (best_season.empty()) best_season = rec["season"].as_str();
                best_lv = rec.get("score.curr_s_level").as_str();
                best_st = (int)rec.get("score.curr_s_stars").as_int(-1);
            }
        }

        // 到最后一页就停
        int64_t tp = ml["total_page"].as_int(0);
        if (tp > 0 && p >= tp) break;
    }

    Json out = Json::object();
    out["peak"]   = Json(best);
    out["season"] = Json(best_season);
    out["pages"]  = Json(static_cast<int64_t>(pages));
    out["peak_s_level"] = Json(best_lv);
    out["peak_s_stars"] = Json(best_st);

    // match-list 服务端只保留最近一段时间窗口的对局（实测 ~230 场），新比赛
    // 会把更早的挤出去；粘合层让已经看到过的峰值不因窗口滑动或某次失败而回退
    if (Json merged = peak_sticky_merge(uid, out); !merged.is_null())
        out = merged;
    // pages 描述的是本次扫描的窗口，粘合层的记录不携带它，补回来
    out["pages"] = Json(static_cast<int64_t>(pages));
    cache_put(key, out, 600.0);
    return out;
}

// 历史峰值粘合层：按 uid 记住见过的最大峰值记录（进程内存活）。
// 历史最高在语义上只升不降 —— 某个来源偶发失败给出更小值时不回退。
Json peak_sticky_merge(const std::string& uid, const Json& peak)
{
    if (!peak.is_object()) return Json();
    const double sc = peak["peak"].as_double(0);
    if (!(sc > 0)) return Json();

    const std::string key = "peakhi|" + uid;
    const Json old = cache_get(key);
    if (old.is_object() && old["peak"].as_double(0) >= sc) return old;

    Json out = Json::object();
    out["peak"]         = Json(sc);
    out["season"]       = peak["season"];
    out["peak_s_level"] = peak["peak_s_level"];
    out["peak_s_stars"] = peak["peak_s_stars"];
    cache_put(key, out, 31536000.0);
    return out;
}

// ------------------------------------------------------------------ 行转换

// ------------------------------------------------------------------ 时间解析

namespace {

// "2026-09-25 16:21:59.549" / "2026-09-25 16:21:59" / "2026-09-25" → unix 秒
// 失败返回 0。按本地时区解释（服务端给的就是本地墙钟时间）。
int64_t parse_datetime(const std::string& s)
{
    if (s.size() < 10) return 0;

    int Y = 0, M = 0, D = 0, h = 0, mi = 0, sec = 0;
    if (sscanf(s.c_str(), "%d-%d-%d %d:%d:%d", &Y, &M, &D, &h, &mi, &sec) < 3) return 0;
    if (Y < 1970 || M < 1 || M > 12 || D < 1 || D > 31) return 0;

    std::tm tmv{};
    tmv.tm_year = Y - 1900;
    tmv.tm_mon  = M - 1;
    tmv.tm_mday = D;
    tmv.tm_hour = h;
    tmv.tm_min  = mi;
    tmv.tm_sec  = sec;
    tmv.tm_isdst = -1;

    time_t t = mktime(&tmv);
    return t > 0 ? static_cast<int64_t>(t) : 0;
}

} // namespace

Json game_row(const Json& rec)
{
    if (!rec.is_object()) return Json::object();

    Json row = Json::object();

    // ★ 对局 id 的键名是 `match`，不是 match_id（实测）
    std::string mid = rec["match"].as_str();
    if (mid.empty()) mid = rec.get("score.match").as_str();
    row["match_id"] = Json(mid);

    // ★ match_name 是**模式**名（"天梯绿色对局"），地图要取 map 对象里的 name_en
    row["mode"] = Json(rec["match_name"].as_str());

    const Json& mp = rec["map"];
    std::string map_name;
    if (mp.is_object())
    {
        map_name = mp["name_en"].as_str();
        row["map_cn"] = Json(mp["name_cn"].as_str());
    }
    else if (mp.is_string())
    {
        map_name = mp.as_str();
    }
    row["map"] = Json(map_name);

    row["win"]       = Json(rec["is_win"].as_int(0) == 1);
    row["rating"]    = Json(rec["rating"].as_double(0.0));
    row["pw_rating"] = Json(rec["pw_rating"].as_double(0.0));
    row["rws"]       = Json(rec["rws"].as_double(0.0));
    row["adpr"]      = Json(rec["adpr"].as_double(0.0));
    row["pri"]       = Json(rec["pri"].as_double(0.0));
    row["kills"]     = Json(rec["kill"].as_int(0));
    row["deaths"]    = Json(rec["death"].as_int(0));
    row["assists"]   = Json(rec["assist"].as_int(0));
    row["mvp"]       = Json(rec["mvp_count"].as_int(0));
    row["headshot"]  = Json(rec["headshot_kill_count"].as_int(0));
    row["dmg"]       = Json(rec["dmg_health"].as_int(0));

    double k = row["kills"].as_double(0.0);
    double d = row["deaths"].as_double(0.0);
    row["kda"] = Json(d > 0 ? k / d : k);

    // ★ 时间：顶层 date 是 "2026-09-25 15:49 - 16:21" 这种时间段字符串，
    //    真正能算的是 score.timestamp（unix 秒）。回退解析 create_time。
    int64_t ts = rec.get("score.timestamp").as_int(0);
    if (ts <= 0) ts = parse_datetime(rec["create_time"].as_str());
    if (ts <= 0) ts = parse_datetime(rec["update_time"].as_str());
    // 顶层 date 若是纯数字就当时间戳用（别的接口形态）
    if (ts <= 0)
    {
        const Json& dv = rec["date"];
        if (dv.is_number())
        {
            ts = dv.as_int(0);
            if (ts > 100000000000LL) ts /= 1000;
        }
    }
    row["date"] = Json(ts);

    // 段位分
    double sc = rec.get("score.score").as_double(0.0);
    if (sc <= 0.0) sc = rec["score"].as_double(0.0);
    row["score"] = Json(sc);
    // S 段细分：最近一把打完后，服务端在 score 里给 curr_s_level(0..3) 和星数
    row["s_level"]    = rec.get("score.curr_s_level");
    row["s_stars"]    = rec.get("score.curr_s_stars");
    row["devil_rank"] = rec.get("score.devil_rank");
    row["score_change"] = Json(rec.get("score.score_change").as_int(0));

    std::string season = rec.get("score.season").as_str();
    if (season.empty()) season = rec["season"].as_str();
    row["season"] = Json(season);

    return row;
}

Json avg_of(const Json& rows, const std::string& key)
{
    if (!rows.is_array() || rows.size() == 0) return Json();

    double sum = 0.0;
    int n = 0;
    for (size_t i = 0; i < rows.size(); ++i)
    {
        double v = rows.at(i)[key].as_double(0.0);
        if (v != 0.0)
        {
            sum += v;
            ++n;
        }
    }
    if (n == 0) return Json();
    return Json(sum / n);
}

// ------------------------------------------------------------------ 汇总

Json player_summary(const std::string& uid, int n, const Credentials& c)
{
    Json out = Json::object();
    out["uid"] = Json(uid);

    Json list = recent_matches(uid, n, c);

    Json rows = Json::array();
    for (size_t i = 0; i < list.size(); ++i)
        rows.push_back(game_row(list.at(i)));
    out["recent"] = rows;
    out["count"]  = Json(static_cast<int64_t>(rows.size()));

    out["rt"]     = avg_of(rows, "pw_rating");
    out["rws"]    = avg_of(rows, "rws");
    out["adpr"]   = avg_of(rows, "adpr");
    out["kd"]     = avg_of(rows, "kda");

    // 当前分：第一把（最近那把）的 score
    double cur = 0.0;
    std::string season;
    if (rows.size() > 0)
    {
        cur = rows.at(0)["score"].as_double(0.0);
        season = rows.at(0)["season"].as_str();
    }
    out["score"]  = Json(cur);
    out["season"] = Json(season);

    // ★ player_summary 的 score 是"最近一把打完之后"的分，不是历史最高 ——
    //    峰值必须另外翻 match-list，见 peak_from_matches。

    return out;
}

// ------------------------------------------------------------------ 已结算

Json settled_match_ids(const std::string& uid, int n, const Credentials& c)
{
    Json out = Json::array();

    Json list = recent_matches(uid, n, c);
    for (size_t i = 0; i < list.size(); ++i)
    {
        const Json& rec = list.at(i);
        std::string mid = rec["match"].as_str();          // ★ 键名是 match
        if (mid.empty()) mid = rec.get("score.match").as_str();
        if (!mid.empty()) out.push_back(Json(mid));
    }
    return out;
}

// ------------------------------------------------------------------ 当前对局

Json local_live_match(double max_age)
{
    Json out = Json::object();
    out["match_id"]   = Json("");
    out["map"]        = Json("");
    out["age"]        = Json();
    out["source"]     = Json("");
    out["ready_type"] = Json();
    out["t_win"]      = Json();
    out["ct_win"]     = Json();
    out["started"]    = Json(false);
    out["ts"]         = Json();          // 这条信号的时间（unix 秒）
    out["uids"]       = Json::array();   // 本场 10 人（reportData 才有）
    out["ended"]      = Json(false);

    std::wstring cache = wmpvp_root();
    if (cache.empty()) return out;
    cache += L"\\cache";

    int64_t now = now_unix();

    auto file_age = [&](const std::wstring& p) -> double {
        WIN32_FILE_ATTRIBUTE_DATA fad{};
        if (!GetFileAttributesExW(p.c_str(), GetFileExInfoStandard, &fad)) return -1.0;
        ULARGE_INTEGER u;
        u.LowPart = fad.ftLastWriteTime.dwLowDateTime;
        u.HighPart = fad.ftLastWriteTime.dwHighDateTime;
        // FILETIME 1601 起算，100ns 单位
        int64_t sec = static_cast<int64_t>(u.QuadPart / 10000000ULL)
                    - 11644473600LL;
        return static_cast<double>(now - sec);
    };

    // reportData：明文 JSON，**赛后**报告（对局结束那一刻才写）。
    // ★ 字段名是 report.map / report.t_win_times / report.ct_win_times，
    //   不是 report.t_score / ct_score —— 写错时地图为空、比分恒为 0。
    // ★ 点号路径必须用 get()，operator[] 只查字面键。
    std::wstring rd = cache + L"\\reportData";
    double age = file_age(rd);
    if (age >= 0 && age <= max_age)
    {
        auto txt = read_text(rd);
        if (txt)
        {
            Json obj = Json::parse(*txt);
            if (obj.is_object())
            {
                std::string mid = obj["match_id"].as_str();
                if (!mid.empty())
                {
                    out["match_id"] = Json(mid);
                    out["map"]      = Json(obj.get("report.map").as_str());
                    out["age"]      = Json(age);
                    out["ts"]       = Json(static_cast<int64_t>(now - (int64_t)age));
                    out["source"]   = Json("reportData");
                    out["t_win"]    = Json(obj.get("report.t_win_times").as_int(0));
                    out["ct_win"]   = Json(obj.get("report.ct_win_times").as_int(0));

                    int64_t end_ms   = obj.get("report.match_endtime").as_int(0);
                    int64_t start_ms = obj.get("report.match_starttime").as_int(0);
                    if (start_ms > 0) out["start_ts"] = Json(start_ms / 1000);
                    if (end_ms > 0)
                    {
                        int64_t end_s = end_ms / 1000;
                        out["end_ts"] = Json(end_s);
                        out["ended"]  = Json(end_s <= now);
                    }

                    // 本场 10 人：report.players[] 里每人的 user_id
                    Json uids = Json::array();
                    const Json& pl = obj.get("report.players");
                    if (pl.is_array())
                    {
                        for (const Json& p : pl.elems())
                        {
                            std::string u = p["user_id"].as_str();
                            if (!u.empty()) uids.push_back(Json(u));
                        }
                    }
                    out["uids"] = uids;
                    return out;
                }
            }
        }
    }

    // reportReady：<6位数字>$$<base64> 信封。解出来的 content 是**字符串形式的
    // JSON**（{"content":"{\"match_id\":...}"}），要先 Json::parse 再取字段；
    // 直接 get("content.match_id") 永远取不到。
    std::wstring rr = cache + L"\\reportReady";
    age = file_age(rr);
    if (age >= 0 && age <= max_age)
    {
        auto txt = read_text(rr);
        if (txt)
        {
            std::string s = trim(*txt);
            if (s.find(ENVELOPE_SEP) != std::string::npos)
            {
                Json env = decrypt_envelope(s.substr(0, s.find(ENVELOPE_SEP)), s);
                if (env.is_object())
                {
                    Json content = env["content"];
                    if (content.is_string()) content = Json::parse(content.as_str());
                    if (content.is_object())
                    {
                        std::string mid = content["match_id"].as_str();
                        if (mid.empty()) mid = env["match_id"].as_str();
                        if (!mid.empty())
                        {
                            out["match_id"]   = Json(mid);
                            out["map"]        = Json(content["map_en_name"].as_str());
                            out["age"]        = Json(age);
                            out["ts"]         = Json(static_cast<int64_t>(now - (int64_t)age));
                            out["source"]     = Json("reportReady");
                            out["ready_type"] = env["type"];
                            std::string st = content["type"].as_str();
                            out["ready_state"] = Json(st);
                            out["ended"] = Json(st == "parsed");
                            return out;
                        }
                    }
                }
            }
        }
    }

    return out;
}

// ------------------------------------------------------------------ 赛季 RT

// 与 pwapi.py 的 DATA_TTL 一致：界面 8 秒刷一次，缓存 45 秒免得打爆接口
static const double DATA_TTL = 45.0;

Json season_rt(const std::string& uid, const std::string& season,
               const Credentials& c, int max_pages, int page_size)
{
    Json out = Json::object();
    out["rt"]      = Json();
    out["matches"] = Json(static_cast<int64_t>(0));
    out["wins"]    = Json(static_cast<int64_t>(0));
    out["season"]  = Json(season);
    out["source"]  = Json("api:match-list");
    if (uid.empty() || season.empty() || max_pages <= 0) return out;

    std::string key = format("srt|%s|%s|%d", uid.c_str(), season.c_str(), max_pages);
    Json hit = cache_get(key);
    if (!hit.is_null()) return hit;

    double rt_sum = 0.0;
    int    rated = 0, matches = 0, wins = 0;

    for (int page = 1; page <= max_pages; ++page)
    {
        Json ml = match_list(uid, page, page_size, c);
        const std::vector<Json>& rows = ml["list"].elems();
        int hits = 0;

        for (const Json& r : rows)
        {
            std::string sn = r.get("score.season").as_str();
            if (sn.empty()) sn = r["season"].as_str();
            if (sn != season) continue;

            ++hits;
            ++matches;                       // ★ 累计要放在循环里，早先在
                                             //   每页开头清零，于是 matches 恒为 0
            // ★ 平台显示的 RT 是 pw_rating（平台口径），不是 rating。
            //   ladder-info-by-season 的 pw_rating_avg 与按 pw_rating 逐把平均
            //   逐位一致；用 rating 会差 0.05~0.10，肉眼一看就对不上。
            double rt = r["pw_rating"].as_double(0.0);
            if (rt > 0.0)
            {
                rt_sum += rt;
                ++rated;
                if (r["is_win"].as_int(0) == 1) ++wins;
            }
        }

        int64_t total_page = ml["total_page"].as_int(0);
        // 本页一条都没命中、或者这一页没满、或者已经翻到底 —— 都没必要再翻
        if (hits == 0 || (int)rows.size() < page_size
            || (total_page > 0 && (int64_t)page >= total_page))
            break;
    }

    out["rt"]      = rated > 0 ? Json(rt_sum / (double)rated) : Json();
    out["matches"] = Json(static_cast<int64_t>(matches));
    out["wins"]    = Json(static_cast<int64_t>(wins));
    out["rated"]   = Json(static_cast<int64_t>(rated));
    out["no_rt"]   = Json(static_cast<int64_t>(matches - rated));

    cache_put(key, out, 600.0);
    return out;
}

// ------------------------------------------------------------------ IPC 本场名单

namespace {

std::mutex& ipc_memo_mutex()
{
    static std::mutex m;
    return m;
}

std::map<std::string, std::pair<int64_t, Json>>& ipc_memo_map()
{
    static std::map<std::string, std::pair<int64_t, Json>> m;
    return m;
}

double file_mtime_sec(const std::wstring& p)
{
    WIN32_FILE_ATTRIBUTE_DATA fad{};
    if (!GetFileAttributesExW(p.c_str(), GetFileExInfoStandard, &fad)) return 0.0;
    ULARGE_INTEGER u;
    u.LowPart  = fad.ftLastWriteTime.dwLowDateTime;
    u.HighPart = fad.ftLastWriteTime.dwHighDateTime;
    return static_cast<double>(u.QuadPart) / 10000000.0;
}

} // namespace

Json ipc_match_players(double max_age, double memo)
{
    Json out = Json::object();
    out["uids"]      = Json::array();
    out["players"]   = Json::array();
    out["age"]       = Json();
    out["source"]    = Json("");
    out["expire_in"] = Json();
    out["own_index"] = Json();
    out["sid"]       = Json("");
    out["error"]     = Json("");

    std::string sid = detect_active_account();
    if (sid.empty()) { out["error"] = Json("无当前账号"); return out; }
    out["sid"] = Json(sid);

    std::wstring root = wmpvp_root();
    if (root.empty()) { out["error"] = Json("无 Wmpvp 目录"); return out; }
    std::wstring db = root + L"\\db\\" + u8_to_w(sid) + L".IPC.db";

    // 客户端只在「进房间 / 选图」时批量查一次本场 10 人，那条记录会一直挂着不动，
    // 所以 max_age 必须覆盖一整局的时长（实测天梯一局能跑 49 分钟）。
    double stamp = file_mtime_sec(db);
    if (stamp <= 0.0) { out["error"] = Json("IPC.db 不存在"); return out; }
    {
        double w = file_mtime_sec(db + L"-wal");     // 最新行只在 WAL 里
        if (w > stamp) stamp = w;
    }

    std::string mkey = format("%s|%.2f", sid.c_str(), stamp);

    auto finish = [&](const Json& v) -> Json {
        std::lock_guard<std::mutex> lk(ipc_memo_mutex());
        auto& mm = ipc_memo_map();
        mm[mkey] = std::make_pair(now_unix_ms(), v);
        while (mm.size() > 16) mm.erase(mm.begin());
        return v;
    };

    {
        std::lock_guard<std::mutex> lk(ipc_memo_mutex());
        auto& mm = ipc_memo_map();
        auto it = mm.find(mkey);
        if (it != mm.end() && (now_unix_ms() - it->second.first) / 1000.0 <= memo)
            return it->second.second;
    }

    sqlite::Database sdb;
    std::string err;
    if (!sqlite::open_ipc_db(sid, sdb, &err))
    {
        out["error"] = Json("sqlite: " + err);
        return finish(out);
    }

    sqlite::Row row;
    if (!sdb.latest_text_row("IPC_MEMORY_CACHE__prod", "org",
                             "COMMON_GET_QUERY_MATCH_PLAYER_REQ",
                             "update_time", row))
    {
        out["error"] = Json("无本场玩家记录");
        return finish(out);
    }

    const sqlite::TableSchema* t = sdb.table("IPC_MEMORY_CACHE__prod");
    if (!t)
    {
        out["error"] = Json("表结构缺失");
        return finish(out);
    }

    int ic = t->column_index("data");
    int iu = t->column_index("update_time");
    int ie = t->column_index("expire_time");

    std::string raw = (ic >= 0 && (size_t)ic < row.size()) ? row[(size_t)ic].as_text() : "";
    if (raw.empty())
    {
        out["error"] = Json("data 列为空");
        return finish(out);
    }

    std::string prefix, b64;
    if (!sqlite::split_envelope(raw, prefix, b64))
    {
        out["error"] = Json("data 不是 <6位>$$<base64> 形态");
        return finish(out);
    }

    Json obj = decrypt_envelope(prefix, raw);
    const Json& info = obj.get("data.players_info");
    if (!info.is_object())
    {
        out["error"] = Json("players_info 为空");
        return finish(out);
    }

    double now = static_cast<double>(now_unix());
    double ts  = (iu >= 0 && (size_t)iu < row.size())
               ? static_cast<double>(row[(size_t)iu].as_time_sec()) : 0.0;
    double exp = (ie >= 0 && (size_t)ie < row.size())
               ? static_cast<double>(row[(size_t)ie].as_time_sec()) : 0.0;
    if (ts <= 0.0)
    {
        out["error"] = Json("无 update_time");
        return finish(out);
    }

    double age = now - ts;
    if (age > max_age)
    {
        out["age"]   = Json(age);
        out["error"] = Json(format("记录过旧 %.0fs", age));
        return finish(out);
    }

    // ★ 必须按服务端下发的顺序遍历（自己那队 5 人 + 另一队 5 人），
    //   字典序会让 _ipc_roster 的「切一半」判断失效。见 json.h 的 key_order()。
    Json uids = Json::array();
    Json ps   = Json::array();
    for (const std::string& uid : info.key_order())
    {
        const Json& p = info[uid];

        uids.push_back(Json(uid));

        Json one = Json::object();
        one["uid"] = Json(uid);

        std::string nm = p["nickname"].as_str();
        if (nm.empty()) nm = p["name"].as_str();
        one["name"] = Json(nm);

        const Json& sc = p["score"];
        one["score"] = sc.is_number() ? sc : Json();

        one["grade"]   = Json(p["ladderGrade"].as_str());
        one["s_level"] = p["s_level"].is_null() ? Json() : p["s_level"];
        one["s_stars"] = p["s_stars"].is_null() ? Json() : p["s_stars"];
        one["adr"]     = p["adpr"].is_null()    ? Json() : p["adpr"];

        ps.push_back(one);
    }

    out["uids"]      = uids;
    out["players"]   = ps;
    out["age"]       = Json(age);
    out["source"]    = Json("ipc-memory");
    out["expire_in"] = exp > 0.0 ? Json(exp - now) : Json();

    for (size_t i = 0; i < uids.size(); ++i)
    {
        if (uids.at(i).as_str() == sid)
        {
            out["own_index"] = Json(static_cast<int64_t>(i));
            break;
        }
    }

    return finish(out);
}

// ------------------------------------------------------------------ 当前名单

namespace {

// 把 ipc_match_players() 的名单拼成 live_roster() 的形状。
// 没有 match_id、也没有本场表现，所以 t/ct 里每个 uid 对应空对象，base 也是空的；
// 上层照常按 uid 去服务端取每个人的战绩与段位，只是地图和比分暂时显示不出来。
Json ipc_roster(const Json& ipc, const std::string& sid)
{
    Json none = Json::object();
    if (!ipc["uids"].is_array() || ipc["uids"].size() == 0) return none;
    if (ipc["own_index"].is_null()) return none;

    std::vector<std::string> uids;
    for (const Json& u : ipc["uids"].elems()) uids.push_back(u.as_str());

    bool has_self = false;
    for (const std::string& u : uids) if (u == sid) { has_self = true; break; }
    if (!has_self) return none;

    size_t half = uids.size() / 2;
    size_t idx  = static_cast<size_t>(ipc["own_index"].as_int(0));
    if (idx >= uids.size()) return none;

    // 客户端批量查本场玩家时的返回顺序是「自己那一队 5 人 + 另一队 5 人」，
    // 自己的单人查询就落在自己那队的这批里，拿 own_index 的落点切一半。
    std::vector<std::string> mine, foes;
    if (idx < half)
    {
        mine.assign(uids.begin(), uids.begin() + half);
        foes.assign(uids.begin() + half, uids.end());
    }
    else
    {
        mine.assign(uids.begin() + half, uids.end());
        foes.assign(uids.begin(), uids.begin() + half);
    }

    Json info = Json::object();
    for (const Json& p : ipc["players"].elems())
    {
        std::string uid = p["uid"].as_str();
        if (uid.empty()) continue;
        Json one = Json::object();
        one["nickname"]    = Json(p["name"].as_str());
        one["avatar"]      = Json("");
        one["score"]       = p["score"];
        one["ladderGrade"] = Json(p["grade"].as_str());
        one["s_level"]     = p["s_level"];
        one["s_stars"]     = p["s_stars"];
        one["from_ipc"]    = Json(true);
        info[uid] = one;
    }

    Json jt = Json::object(), jct = Json::object();
    for (const std::string& u : mine) jt[u] = Json::object();   // camp 2 放己方
    for (const std::string& u : foes) jct[u] = Json::object();

    Json live = Json::object();
    live["source"]    = Json("ipc-memory");
    live["age"]       = ipc["age"];
    live["expire_in"] = ipc["expire_in"];
    live["started"]   = Json(false);
    live["reason"]    = ipc["error"];

    Json out = Json::object();
    out["match_id"] = Json("");
    out["base"]     = Json::object();
    out["info"]     = info;
    out["t"]        = jt;
    out["ct"]       = jct;
    out["raw"]      = Json::object();
    out["live"]     = live;
    out["settled"]  = Json(false);
    out["source"]   = Json("ipc");
    out["pregame"]  = Json(true);
    return out;
}

} // namespace

Json live_roster(const Credentials& c, int n, const std::string& match_id)
{
    (void)n;    // 保留签名与 Python 版一致；实际取多少把由调用方在 player_summary 决定
    // 身份校验用「客户端当前登录账号」，不是凭据里的 steamid：换账号后凭据还是
    // 旧的（JWT 有 7 天效期，不会自动重扫），而 /match-api/detail 免凭据，
    // 不该因为凭据过期就把新账号的整局丢掉。
    std::string sid = detect_active_account();
    if (sid.empty()) sid = c.steamid;

    std::string mid = match_id;
    Json live = Json::object();

    if (mid.empty())
    {
        Json local = local_live_match();
        mid  = local["match_id"].as_str();
        live = local;
    }

    if (!live.is_null() && live.is_object() && live.items().size() > 0)
    {
        // 本地两路信号谁代表「当前局」：
        //   reportData / reportReady —— 对局**结束**那一刻写的赛后报告；
        //   IPC 内存缓存 —— 「进房间」那一刻写的本场 10 人。
        //
        // ★ 不能直接比文件时间：赛后报告页的落盘比新房间的查询还晚几十秒
        //   （实测：对局 20:43:35 结束、20:44:39 进了下一局房间、20:44:55
        //   才写完 reportData）。所以拿「报告里的 match_endtime」跟 IPC 记录
        //   时间比，再用名单重合度兜底：
        //     · 结束 30 秒内           -> 还是这一局，用 report
        //     · 重合 >= 8 且 2 分钟内   -> 赛后页又查了一遍同一批人，用 report
        //     · 其余（换人 / 过了 2 分钟）-> 已经开了新一局，切到 IPC 名单
        Json probe = ipc_match_players();
        double p_age = probe["age"].is_number() ? probe["age"].as_double() : -1.0;
        double l_age = live["age"].is_number()  ? live["age"].as_double()  : -1.0;

        bool probe_has_self = false;
        for (const Json& u : probe["uids"].elems())
            if (u.as_str() == sid) { probe_has_self = true; break; }

        if (probe_has_self && p_age >= 0.0)
        {
            bool switch_to_ipc = mid.empty();     // 没有 report 时直接用 IPC 名单

            if (!switch_to_ipc)
            {
                int64_t end_ts = live["end_ts"].as_int(0);
                if (end_ts > 0)
                {
                    double gap = (double)(now_unix() - end_ts) - p_age;
                    if (gap > 30.0)
                    {
                        int overlap = 0;
                        for (const Json& u : probe["uids"].elems())
                        {
                            for (const Json& v : live["uids"].elems())
                                if (u.as_str() == v.as_str()) { ++overlap; break; }
                        }
                        bool same_lobby = live["uids"].is_array() && live["uids"].size() > 0
                                       && overlap >= 8 && gap <= 120.0;
                        switch_to_ipc = !same_lobby;
                    }
                }
                else if (l_age >= 0.0)
                {
                    // 报告里没有结束时间（可能是刚开局那份）：仍然按时间先后
                    switch_to_ipc = p_age < l_age;
                }
            }

            if (switch_to_ipc)
            {
                mid  = "";
                live = Json::object();
            }
        }
    }
    else
    {
        live = Json::object();
    }

    // 进行中的对局每回合都在变，缓存要短
    Json detail = mid.empty() ? Json::object()
                              : match_detail(mid, c, live.items().size() > 0 ? DATA_TTL : 3600.0);

    if (detail.is_object() && !detail.is_null() && detail.items().size() > 0 && !sid.empty())
    {
        bool seat_ok = false;
        for (const auto& kv : detail["Tplayers"].items())
            if (kv.first == sid) { seat_ok = true; break; }
        if (!seat_ok)
            for (const auto& kv : detail["CTplayers"].items())
                if (kv.first == sid) { seat_ok = true; break; }

        if (!seat_ok)
        {
            detail = Json::object();
            live   = Json::object();
        }
    }

    bool  settled  = false;
    bool  fallback = false;
    bool  have     = detail.is_object() && detail.items().size() > 0;

    if (!have)
    {
        // reportData / reportReady 要等对局真正开始才写；房间与选图阶段只有 IPC
        // 内存缓存里有本场名单，这一路能覆盖那段空窗。
        Json ipc = ipc_match_players();
        if (!sid.empty())
        {
            Json got = ipc_roster(ipc, sid);
            if (got.items().size() > 0) return got;
        }
    }

    if (!have)
    {
        // 两个本地信号源都落空，只能拿「最近一场已结算」充数。这条路径给的是
        // **上一局**，不是当前局 —— 必须显式标记，否则界面会把昨晚的战绩当成
        // 正在打的对手。
        Json own = recent_matches(sid, 1, c);
        if (!own.is_array() || own.size() == 0) return Json::object();

        mid    = own.at(0)["match"].as_str();
        detail = match_detail(mid, c);
        live   = Json::object();
        settled  = true;
        fallback = true;
        have = detail.is_object() && detail.items().size() > 0;
        if (!have) return Json::object();
    }

    if (!fallback)
    {
        // 本地 id 出现在已结算列表里 => 这局已经打完
        settled = false;
        Json ids = settled_match_ids(sid, 10, c);
        for (const Json& v : ids.elems())
            if (v.as_str() == mid) { settled = true; break; }
    }

    Json out = Json::object();
    out["match_id"] = Json(mid);
    out["base"]     = detail["baseInfo"];
    out["info"]     = detail["playersInfo"];
    out["t"]        = detail["Tplayers"];
    out["ct"]       = detail["CTplayers"];
    out["raw"]      = detail;
    out["live"]     = live;
    out["settled"]  = Json(settled);
    out["source"]   = Json(fallback ? "history" : "detail");
    out["pregame"]  = Json(false);
    return out;
}

// ------------------------------------------------------------------ 自检

bool pwapi_selfcheck(std::string& detail)
{
    Credentials c = ensure_credentials();
    if (!c.valid())
    {
        detail = "无本地凭据，跳过（先在完美客户端登录一次）";
        return false;
    }

    std::string season = current_season(c);
    detail = "赛季 ";
    detail += season.empty() ? "(未取到)" : season;

    ApiResult r = api_get(std::string(PW_BASE_MATCH) + "/user-info/match-list",
                          { { "access_token", c.access_token },
                            { "uid", c.steamid },
                            { "page", "1" },
                            { "page_size", "1" },
                            { "game_types", PW_GAME_TYPES } },
                          c);
    if (!r.ok)
    {
        detail += " · match-list 失败：";
        detail += r.error;
        return false;
    }

    detail += " · match-list total=";
    detail += std::to_string(r.data["total"].as_int(0));

    // 信封解密实战：season-stats-all 常常是信封
    ApiResult e = api_get(std::string(PW_BASE_MATCH) + "/user-info/season-list",
                          { { "access_token", c.access_token },
                            { "uid", c.steamid },
                            { "page", "1" },
                            { "page_size", "999" } },
                          c);
    detail += " · season-list ";
    detail += e.ok ? "OK" : "FAIL";

    return true;
}

} // namespace csbox
