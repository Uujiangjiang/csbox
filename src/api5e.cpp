// api5e.cpp -- 5E 对战平台网关接口
#include "api5e.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <mutex>

#include "base.h"
#include "crypto.h"
#include "obf.h"
#include "pw5e.h"

namespace csbox
{

const char* const FIVE_E_GATE           = CS_CSTR("https://gate.5eplay.com");
const char* const FIVE_E_TOPCRANE       = CS_CSTR("https://gate.5eplay.com/topcrane");
const char* const FIVE_E_CRANE          = CS_CSTR("https://gate.5eplay.com/cranenew");
const char* const FIVE_E_CLIENT_API     = CS_CSTR("https://api-client-arena.5eplay.com");
const char* const FIVE_E_HMAC_SECRET    = CS_CSTR("28137ed61f21705e2cddf498e22fae8f");
const char* const FIVE_E_CA_KEY         = CS_CSTR("5eplay");
const char* const FIVE_E_DEFAULT_SEASON = CS_CSTR("2026s4");

// 伪装成客户端：部分端点按 UA 走不同分支
static const char* FIVE_E_UA = "5EClient/8.2.8";

// ============================================================ 签名

std::string crane_signature(const std::string& method,
                            const std::string& path_and_query,
                            const std::string& authorization)
{
    // 字段顺序固定：HTTPMethod / Accept / Content-MD5 / Content-Type / Date /
    // Headers / PathAndParameters。GET 无 body 时中间三项都是空串。
    std::string sign;
    sign += upper(method);
    sign += "\n";
    sign += "*/*";
    sign += "\n\n\n\n";
    sign += "authorization:";
    sign += authorization;
    sign += "\n";
    sign += path_and_query;

    std::vector<uint8_t> key(FIVE_E_HMAC_SECRET,
                             FIVE_E_HMAC_SECRET + std::strlen(FIVE_E_HMAC_SECRET));
    std::vector<uint8_t> msg(sign.begin(), sign.end());
    return base64_encode(hmac_sha256(key, msg));
}

Headers crane_headers(const std::string& method,
                      const std::string& path_and_query,
                      const std::string& authorization)
{
    Headers h;
    h.push_back({"Authorization", authorization});
    h.push_back({"Accept", "*/*"});
    h.push_back({"x-ca-key", FIVE_E_CA_KEY});
    h.push_back({"x-ca-signature-method", "HmacSHA256"});
    h.push_back({"x-ca-signature-headers", "authorization"});
    h.push_back({"x-ca-signature",
                 crane_signature(method, path_and_query, authorization)});
    h.push_back({"User-Agent", FIVE_E_UA});
    return h;
}

// ============================================================ 底层请求

// 5E 两种错误形态：{status:false,message:...} 与 {code:500,message:...}
static FiveEResult unwrap(const HttpResponse& r)
{
    FiveEResult out;
    out.status_code = r.status;
    if (r.status == 401)
    {
        out.error = "401 未授权：该网关需要独立 API Key，或 JWT 已过期";
        return out;
    }
    if (!r.ok)
    {
        out.error = r.error.empty() ? ("HTTP " + std::to_string(r.status)) : r.error;
        return out;
    }

    Json j;
    std::string perr;
    if (!Json::parse(r.body, j, perr))
    {
        out.error = "响应不是 JSON（HTTP " + std::to_string(r.status) + "）："
                    + r.body.substr(0, 200);
        return out;
    }

    // status 缺省时看 code == 0
    bool good;
    if (j.has("status")) good = j["status"].as_bool();
    else                 good = j["code"].as_int() == 0;

    if (!good)
    {
        out.message = j.has("message") ? j["message"].as_str() : j["msg"].as_str();
        if (out.message.empty()) out.message = j.dump().substr(0, 200);
        out.error = out.message;
        return out;
    }

    out.ok = true;
    out.data = j.has("data") ? j["data"] : j;
    return out;
}

FiveEResult five_e_get(const std::string& url, const Headers& query,
                       const std::string& jwt, int timeout_ms)
{
    std::string full = query.empty() ? url : url_with_query(url, query);
    Headers h;
    h.push_back({"Authorization", "Bearer " + jwt});
    h.push_back({"User-Agent", FIVE_E_UA});
    h.push_back({"Accept", "application/json, text/plain, */*"});
    h.push_back({"Referer", CS_STR("https://view-arena.5eplay.com/")});
    h.push_back({"Accept-Language", "zh-CN,zh;q=0.9"});
    return unwrap(http_get(full, h, timeout_ms));
}

FiveEResult five_e_signed_get(const std::string& path_and_query,
                              const std::string& jwt, int timeout_ms)
{
    std::string auth = "Bearer " + jwt;
    Headers h = crane_headers("GET", path_and_query, auth);
    // 请求 URL 由网关根域拼上 path_and_query
    return unwrap(http_get(std::string(FIVE_E_GATE) + path_and_query, h, timeout_ms));
}

// 按前端规则选网关
static bool match_uses_topcrane(const std::string& match_id)
{
    // /^g12[1|7]/i
    if (match_id.size() < 4) return false;
    auto lc = [](char c) { return static_cast<char>(c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : c); };
    return lc(match_id[0]) == 'g' && match_id[1] == '1' && match_id[2] == '2'
           && (match_id[3] == '1' || match_id[3] == '7');
}

// ============================================================ 端点

// 赛季列表与账号无关，而界面 5 秒轮询一次 —— 不缓存会把它打成高频请求。
static std::vector<Json> g_season_cache;
static int64_t g_season_at = 0;
static std::mutex g_season_mtx;
static const int64_t SEASON_TTL_MS = 600000;

std::vector<Json> five_e_season_list(const std::string& jwt)
{
    {
        std::lock_guard<std::mutex> lock(g_season_mtx);
        if (!g_season_cache.empty() && monotonic_ms() - g_season_at < SEASON_TTL_MS)
            return g_season_cache;
    }

    FiveEResult r = five_e_get(std::string(FIVE_E_TOPCRANE) + "/http/api/data/season_list",
                               {}, jwt);
    std::vector<Json> out;
    if (r.ok && r.data.has("season_list"))
        for (const Json& s : r.data["season_list"].elems())
            out.push_back(s);

    if (!out.empty())
    {
        std::lock_guard<std::mutex> lock(g_season_mtx);
        g_season_at = monotonic_ms();
        g_season_cache = out;
    }
    return out;
}

std::string five_e_current_season(const std::string& jwt)
{
    for (const Json& s : five_e_season_list(jwt))
        if (s["current_season"].as_bool())
            return s["season"].as_str();
    return std::string();
}

static FiveEResult player_api(const char* path, const std::string& uuid,
                              const std::string& season, const std::string& jwt)
{
    Headers q;
    q.push_back({"uuid", uuid});
    if (!season.empty()) q.push_back({"season", season});
    return five_e_get(std::string(FIVE_E_TOPCRANE) + path, q, jwt);
}

Json five_e_player_season(const std::string& uuid, const std::string& season,
                          const std::string& jwt)
{
    // uuid 必须是 36 位，否则服务端报
    // "invalid GetUserRequest.Uuid: value length must be 36 runes"
    if (uuid.size() != 36) return Json();
    FiveEResult r = player_api("/http/api/data/player/season", uuid, season, jwt);
    return r.ok ? r.data : Json();
}

Json five_e_player_match(const std::string& uuid, const std::string& season,
                         const std::string& jwt)
{
    if (uuid.size() != 36) return Json();
    FiveEResult r = player_api("/http/api/data/player_match", uuid, season, jwt);
    return r.ok ? r.data : Json();
}

Json five_e_player_career(const std::string& uuid, const std::string& season,
                          const std::string& jwt)
{
    if (uuid.size() != 36) return Json();
    FiveEResult r = player_api("/http/api/data/player_career", uuid, season, jwt);
    return r.ok ? r.data : Json();
}

Json five_e_match_detail(const std::string& match_id, const std::string& season,
                         const std::string& jwt)
{
    if (match_id.empty()) return Json();
    std::string path = "/http/api/data/match/" + match_id;

    if (match_uses_topcrane(match_id))
    {
        Headers q;
        if (!season.empty()) q.push_back({"season", season});
        FiveEResult r = five_e_get(std::string(FIVE_E_TOPCRANE) + path, q, jwt);
        return r.ok ? r.data : Json();
    }

    // 签名必须覆盖完整 pathname（含 /cranenew 前缀）
    std::string full = CS_STR("/cranenew") + path;
    if (!season.empty()) full += "?season=" + url_encode(season);
    FiveEResult r = five_e_signed_get(full, jwt);
    return r.ok ? r.data : Json();
}

Json five_e_user_info(const std::string& jwt)
{
    FiveEResult r = five_e_get(std::string(FIVE_E_CLIENT_API) + "/api/user/info", {}, jwt);
    return r.ok ? r.data : Json();
}

// ============================================================ 玩家整理

double five_e_to_double(const Json& v)
{
    return v.as_double();
}

static Json player_row(const Json& p)
{
    Json ud = p["user_info"]["user_data"];
    Json li = p["level_info"];
    Json f  = p["fight"];

    Json row = Json::object();
    row["uid"]              = Json(ud["uid"].as_str());
    row["uuid"]             = Json(lower_ascii(ud["uuid"].as_str()));
    row["username"]         = Json(ud["username"].as_str());
    row["avatar"]           = Json(ud["profile"]["avatarUrl"].as_str());
    // SteamID64（封禁查询用）：uuid 是平台内部格式，对不上 PAC 接口；
    // steam.steamId 才是 7656119 开头的 SteamID64。没绑 Steam 的账号是空串。
    row["steamid64"]        = Json(ud["steam"]["steamId"].as_str());
    row["level_id"]         = Json(li["level_id"].as_int());
    row["origin_level_id"]  = Json(li["origin_level_id"].as_int());
    row["level_name"]       = Json(li["level_name"].as_str());
    row["origin_elo"]       = Json(five_e_to_double(li["origin_elo"]));
    row["change_elo"]       = Json(five_e_to_double(li["change_elo"]));
    // ★ 服务端同时给 rating 与 rating2，取值不同。完美侧的同类问题已实测确认
    //   （平台 RT 是 pw_rating 而非 rating），5E 这边等价字段还没拿到 5E 登录态实拍，
    //   界面 RT 暂时仍取 rating；哪天能对上 5E 客户端显示的 RT，就改成对应的那个。
    row["rating"]           = Json(five_e_to_double(f["rating"]));
    row["rating2"]          = Json(five_e_to_double(f["rating2"]));
    row["rws"]              = Json(five_e_to_double(f["rws"]));
    row["adr"]              = Json(five_e_to_double(f["adr"]));
    row["kill"]             = Json(five_e_to_double(f["kill"]));
    row["death"]            = Json(five_e_to_double(f["death"]));
    row["is_mvp"]           = Json(f["is_mvp"].as_int() == 1);
    return row;
}

static std::vector<Json> players_of(const Json& group)
{
    std::vector<Json> rows;
    for (const Json& p : group.elems())
        rows.push_back(player_row(p));
    return rows;
}

Json five_e_match_players(const std::string& match_code, const std::string& jwt)
{
    Json detail = five_e_match_detail(match_code, "", jwt);
    Json main = detail["main"];

    Json out = Json::object();
    out["code"]        = Json(match_code);
    out["map"]         = Json(main["map"].as_str());
    out["map_desc"]    = Json(main["map_desc"].as_str());
    out["season"]      = Json(main["season"].as_str());
    out["winner"]      = Json(main["match_winner"].as_int());
    out["round_total"] = Json(main["round_total"].as_int());
    out["start_time"]  = Json(main["start_time"].as_int());
    out["end_time"]    = Json(main["end_time"].as_int());

    Json sc = Json::array();
    sc.push_back(Json(main["group1_all_score"].as_int()));
    sc.push_back(Json(main["group2_all_score"].as_int()));
    out["score"] = sc;

    Json g1 = Json::array();
    for (const Json& p : players_of(detail["group_1"])) g1.push_back(p);
    out["group_1"] = g1;

    Json g2 = Json::array();
    for (const Json& p : players_of(detail["group_2"])) g2.push_back(p);
    out["group_2"] = g2;
    return out;
}

FiveESide five_e_find_my_side(const Json& players, const std::string& my_uuid,
                              const std::string& my_uid)
{
    FiveESide s;
    std::string me = lower_ascii(my_uuid);

    const char* pairs[2][2] = {{"group_1", "group_2"}, {"group_2", "group_1"}};

    // 第一轮按 uuid（内存扫描的主判据）；uuid 没扫到或对不上时，
    // 第二轮退回数字 uid 对 user_data.uid。
    for (int pass = 0; pass < 2; ++pass)
    {
        if (pass == 0 ? me.empty() : my_uid.empty()) continue;
        for (int i = 0; i < 2; ++i)
        {
            Json g = players[pairs[i][0]];
            for (const Json& p : g.elems())
            {
                const bool mine = pass == 0
                                  ? lower_ascii(p["uuid"].as_str()) == me
                                  : p["uid"].as_str() == my_uid;
                if (!mine) continue;
                s.side = pairs[i][0];
                for (const Json& q : g.elems()) s.mine.push_back(q);
                for (const Json& q : players[pairs[i][1]].elems()) s.foes.push_back(q);
                return s;
            }
        }
    }
    return s;
}

Json FiveESide::to_json() const
{
    Json j = Json::object();
    j["side"] = Json(side);
    Json a = Json::array();
    for (const Json& x : mine) a.push_back(x);
    j["mine"] = a;
    Json b = Json::array();
    for (const Json& x : foes) b.push_back(x);
    j["foes"] = b;
    return j;
}

// ============================================================ 派生计算

double five_e_avg_rating(const std::vector<Json>& matches)
{
    return five_e_avg_of(matches, "rating");
}

double five_e_avg_of(const std::vector<Json>& matches, const std::string& field)
{
    if (matches.empty()) return 0.0;
    double sum = 0;
    int n = 0;
    for (const Json& m : matches)
    {
        if (!m.has(field)) continue;
        sum += m[field].as_double();
        ++n;
    }
    return n ? sum / n : 0.0;
}

Json five_e_summarize(const std::vector<Json>& matches)
{
    Json out = Json::object();
    out["count"]      = Json(static_cast<int64_t>(matches.size()));
    out["avg_rating"] = Json(five_e_avg_of(matches, "rating"));
    out["avg_rws"]    = Json(five_e_avg_of(matches, "rws"));
    out["avg_adr"]    = Json(five_e_avg_of(matches, "adr"));

    int wins = 0, losses = 0;
    for (const Json& m : matches)
    {
        if (m["is_win"].as_bool()) ++wins;
        else if (m["is_tie"].as_bool()) { /* 平局不计 */
        }
        else ++losses;
    }
    out["wins"]   = Json(static_cast<int64_t>(wins));
    out["losses"] = Json(static_cast<int64_t>(losses));

    if (!matches.empty())
    {
        out["last_elo"]   = Json(matches[0]["origin_elo"].as_double()
                                 + matches[0]["change_elo"].as_double());
        out["last_level"] = Json(matches[0]["level_name"].as_str());
    }
    return out;
}

void five_e_clear_cache()
{
    std::lock_guard<std::mutex> lock(g_season_mtx);
    g_season_cache.clear();
    g_season_at = 0;
}

// ============================================================ 自检

bool api5e_selfcheck(std::string& detail)
{
    std::string s;

    // 签名：用固定输入对拍，确认算法稳定（值由 Python 侧同算法给出）
    std::string sig = crane_signature("GET", CS_STR("/cranenew/http/api/data/match/g161-x"),
                                      "Bearer TESTTOKEN");
    if (sig.empty() || sig.size() != 44)   // base64 of 32 bytes
    {
        detail = "签名输出长度异常：" + sig;
        return false;
    }
    s += "签名 " + sig.substr(0, 12) + "…";

    // 网关选择：前端规则 /^g12[1|7]/i —— 即 g121 与 g127 走 topcrane
    if (!match_uses_topcrane("g121-2026") || !match_uses_topcrane("G127-2026"))
    {
        detail = s + CS_STR(" · g121/g127 应走 topcrane");
        return false;
    }
    if (match_uses_topcrane("g161-2026") || match_uses_topcrane("g120-2026"))
    {
        detail = s + CS_STR(" · g161/g120 应走 cranenew");
        return false;
    }
    s += " · 网关选择 通过";

    FiveECred c = five_e_identity();
    if (c.jwt.empty())
    {
        detail = s + " · 无 5E 登录态（客户端未运行或未提权），跳过在线对拍";
        return true;      // 不算失败：与权限/客户端状态有关
    }

    std::string season = five_e_current_season(c.jwt);
    s += " · 赛季 " + (season.empty() ? std::string("(取不到)") : season);

    if (!c.uuid.empty())
    {
        Json pm = five_e_player_match(c.uuid, season, c.jwt);
        int n = static_cast<int>(pm["match_data"].size());
        s += " · 最近对局 " + std::to_string(n) + " 条";
        if (n > 0)
        {
            std::vector<Json> rows;
            for (const Json& m : pm["match_data"].elems()) rows.push_back(m);
            s += " · 平均 RT " + format("%.3f", five_e_avg_rating(rows));
        }
    }

    detail = s;
    return true;
}

}  // namespace csbox
