// CS Box C++ 版 · 完美侧数据层 / 渲染层
//
// 移植自 Python 版的 pwsrc.py。三块职责：
//   段位换算 · 数据装配 · 渲染契约
//
// 有几处是踩过坑之后定下来的，改之前先读注释：
//   · 分数段是**闭区间扫描**，不是 floor 查表（赛季换表后边界值会错档）
//   · 「当前段位」取 match_detail 直出的 score，不是峰值（曾经两者恒等）
//   · 峰值只能来自 peak_from_matches / season_stats_all（player_summary 的
//     score 是最近一把打完之后的分）
//   · raw_win_camp 只有在 settled 时才是最终结果，否则只是当时的领先方

#include "pwsrc.h"

#include "base.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <mutex>
#include <set>
#include <thread>

namespace csbox {

// ================================================================== 段位表

// 21 赛季起换表。两张表都是闭区间 [lo, hi]。
static const Band T2_BANDS[] = {
    { 0,    1000, "D"   },
    { 1001, 1150, "C"   },
    { 1151, 1300, "C+"  },
    { 1301, 1450, "C++" },
    { 1451, 1600, "B"   },
    { 1601, 1750, "B+"  },
    { 1751, 1900, "B++" },
    { 1901, 2050, "A"   },
    { 2051, 2200, "A+"  },
    { 2201, 2400, "A++" },
    { 2401, 1000000000, "S" },
};

static const Band T1_BANDS[] = {
    { 0,    999,  "D"   },
    { 1000, 1200, "D+"  },
    { 1201, 1400, "C"   },
    { 1401, 1600, "C+"  },
    { 1601, 1800, "B"   },
    { 1801, 2000, "B+"  },
    { 2001, 2200, "A"   },
    { 2201, 2400, "A+"  },
    { 2401, 1000000000, "S" },
};

const char* const RANK_ORDER[] = {
    "D", "D+", "C", "C+", "C++", "B", "B+", "B++", "A", "A+", "A++", "S"
};
const int RANK_ORDER_N = 12;

int season_number(const std::string& season)
{
    // 取第一段连续数字："S25" -> 25，"2026S3" -> 2026
    size_t i = 0;
    while (i < season.size() && !(season[i] >= '0' && season[i] <= '9')) ++i;
    if (i >= season.size()) return -1;
    long v = 0;
    while (i < season.size() && season[i] >= '0' && season[i] <= '9')
    {
        v = v * 10 + (season[i] - '0');
        if (v > 1000000) break;
        ++i;
    }
    return (int)v;
}

const Band* bands_for(const std::string& season, int& count)
{
    int n = season_number(season);
    if (n >= 0 && n < 21) { count = (int)(sizeof(T1_BANDS) / sizeof(Band)); return T1_BANDS; }
    count = (int)(sizeof(T2_BANDS) / sizeof(Band));
    return T2_BANDS;
}

std::string rank_by_score(double score, const std::string& season,
                          const std::string& s_level, int s_stars)
{
    if (!(score > 0)) return "未定级";

    int s = (int)score;
    int count = 0;
    const Band* bands = bands_for(season, count);

    for (int i = 0; i < count; ++i)
    {
        // 闭区间，不是 floor 查表 —— 换赛季表之后边界值才不会串档
        if (s >= bands[i].lo && s <= bands[i].hi)
        {
            std::string name = bands[i].name;
            if (name != "S") return name;

            // S 档再细分：普S / 黄金S / 钻石S / 魔王S。
            // 服务端的 s_level 就是档位编号（0=普S … 3=魔王S），优先用它；
            // 没有档位时再按星数阈值（10 / 25 / 50）兜底；都没有就只回 "S"。
            if (!s_level.empty())
            {
                if (s_level.size() == 1 && s_level[0] >= '0' && s_level[0] <= '3')
                {
                    static const char* SEG[] = { "普S", "黄金S", "钻石S", "魔王S" };
                    return SEG[s_level[0] - '0'];
                }
                return s_level;   // 服务端直接给了名字（如「顶级S」）
            }
            if (s_stars >= 0)
            {
                if (s_stars < 10) return "普S";
                if (s_stars < 25) return "黄金S";
                if (s_stars < 50) return "钻石S";
                return "魔王S";
            }
            return "S";
        }
    }
    return "未定级";
}

std::string grade_display(const std::string& name)
{
    if (name.empty()) return "";

    // 服务端对精英档直出 "C++"/"B++"/"A++"，界面上要读成 "精英C+" 这类
    if (name == "C++") return "精英C+";
    if (name == "B++") return "精英B+";
    if (name == "A++") return "精英A+";

    if (name.size() == 3 && name[1] == '+' && name[2] == '+' &&
        name[0] >= 'A' && name[0] <= 'C')
        return std::string("精英") + name[0] + "+";

    return name;
}

int rank_index(const std::string& name)
{
    for (int i = 0; i < RANK_ORDER_N; ++i)
        if (name == RANK_ORDER[i]) return i;
    return -1;
}

std::string mode_name(const std::string& mode_id)
{
    if (mode_id == "12" || mode_id == "42") return "天梯";
    if (mode_id == "51") return "快速模式";
    if (mode_id == "1")  return "匹配";
    return "";
}

// ================================================================== 小工具

static int64_t jint(const Json& v, int64_t def = 0)
{
    return v.as_int(def);
}

static double jnum(const Json& v, double def = 0.0)
{
    return v.as_double(def);
}

// null / 空串 / 0 一律当"没有"
static bool has_text(const Json& v)
{
    return !v.is_null() && !v.as_str().empty();
}

// ============================================================ player_history_api

namespace {

struct FetchOut
{
    bool has_sum = false, has_srt = false, has_pk = false;
    Json sum, srt, pk;
};

void fetch_one(const std::string& uid, int n, const Credentials& creds,
               const std::string& season, FetchOut& out)
{
    try
    {
        out.sum = player_summary(uid, n, creds);
        out.has_sum = !out.sum.is_null();
    }
    catch (const std::exception& e)
    {
        LOGW("player_summary(%s) 失败：%s", uid.c_str(), e.what());
        out.has_sum = false;
    }
    catch (...) { out.has_sum = false; }

    if (!season.empty())
    {
        try
        {
            out.srt = season_rt(uid, season, creds);
            out.has_srt = !out.srt.is_null();
        }
        catch (const std::exception& e)
        {
            LOGW("season_rt(%s,%s) 失败：%s", uid.c_str(), season.c_str(), e.what());
            out.has_srt = false;
        }
        catch (...) { out.has_srt = false; }
    }

    try
    {
        // 100/页 × 12 页 = 1200 场：match-list 服务端只保留最近的一段时间窗口
        //（实测 ~230 场），页给大一点才能把窗口里的比赛全部看到
        out.pk = peak_from_matches(uid, 12, 100, creds);
        out.has_pk = !out.pk.is_null();
    }
    catch (const std::exception& e)
    {
        LOGW("peak_from_matches(%s) 失败：%s", uid.c_str(), e.what());
        out.has_pk = false;
    }
    catch (...) { out.has_pk = false; }
}

} // namespace

Json player_history_api(const std::vector<std::string>& uids_in,
                        int n,
                        const Credentials& creds,
                        const std::string& season)
{
    Json out = Json::object();

    std::vector<std::string> uids;
    for (const std::string& u : uids_in)
        if (!u.empty()) uids.push_back(u);
    if (uids.empty()) return out;

    // 每人要翻三次 match-list（最近 n 把 / 本赛季 RT / 历史最高）。串行 10 人
    // 要 9 秒左右，并发后 1~2 秒 —— 界面上这一下是卡在刷新里的，值得并发。
    std::vector<FetchOut> outs(uids.size());
    {
        size_t workers = std::min<size_t>(8, uids.size());
        // 调试用：CSBOX_WORKERS=N 可以把并发压到 N 路，排查限流用
        {
            char env[32] = {0};
            DWORD n = GetEnvironmentVariableA("CSBOX_WORKERS", env, sizeof(env));
            if (n > 0 && n < sizeof(env))
            {
                int v = atoi(env);
                if (v > 0) workers = std::min<size_t>((size_t)v, uids.size());
            }
        }
        std::atomic<size_t> next{0};
        std::vector<std::thread> pool;
        pool.reserve(workers);
        for (size_t t = 0; t < workers; ++t)
        {
            pool.emplace_back([&]() {
                size_t i;
                while ((i = next.fetch_add(1)) < uids.size())
                    fetch_one(uids[i], n, creds, season, outs[i]);
            });
        }
        for (std::thread& th : pool) th.join();
    }

    for (size_t k = 0; k < uids.size(); ++k)
    {
        const std::string& uid = uids[k];
        const FetchOut& f = outs[k];
        if (!f.has_sum) continue;

        // ★ player_summary 把明细放在 "recent" 里（不是 "games"）。
        //   这里曾经写的是 f.sum["games"]，取不到数组 -> 整条 continue，
        //   于是界面上所有人的峰值/赛季场次恒为 0、最近 RT 退回成本场 rating。
        const Json& rows = f.sum["recent"];
        if (!rows.is_array() || rows.size() == 0) continue;   // 没记录的整条丢弃

        Json games = Json::array();
        std::vector<double> ratings;
        for (const Json& r : rows.elems())
        {
            // ★ 平台口径的 RT 是 pw_rating；rating 是原始分，两者差 0.05~0.10。
            //   界面「近期RT」和明细里的 RT 列必须用 pw_rating，否则和客户端对不上。
            double rt = jnum(r["pw_rating"]);
            if (rt != 0.0) ratings.push_back(rt);

            Json g = Json::object();
            // ★ game_row 的键名是 win / kills / deaths（不是 is_win / kill /
            //   death）—— 曾经按后者取，明细表的「结果」和「K/D」两列恒为 "—"
            g["match_id"]   = r["match_id"];
            g["map"]        = r["map"];
            g["date"]       = r["date"];
            g["is_win"]     = r["win"];
            g["is_tie"]     = Json(false);
            g["rating"]     = Json(rt);
            g["rws"]        = Json(jnum(r["rws"]));
            g["adr"]        = Json(jnum(r["adpr"]));
            g["kill"]       = Json(jint(r["kills"]));
            g["death"]      = Json(jint(r["deaths"]));
            {
                Json li = Json::object();
                li["level_elo"] = Json(jnum(r["score"]));
                g["level_info"] = li;
            }
            g["source"]     = Json("api");
            games.push_back(g);
        }

        int64_t total = jint(f.sum["total"], (int64_t)rows.size());

        // ★ 峰值只能来自 peak_from_matches（翻完历史取 max）。
        //   曾经用 sum["score"]，那是**最近一把打完之后**的分，于是界面上的
        //   「最高」列恒等于「当前」列（A 对 A、B+ 对 B+）。
        // ★ 返回键是 "peak" 不是 "score" —— pwapi 那边刻意用了不同的名字，
        //   免得又被当成 player_summary 的 score 混用。
        double pk_score = f.has_pk ? jnum(f.pk["peak"]) : 0.0;
        std::string pk_season = f.has_pk ? f.pk["season"].as_str() : "";

        Json e = Json::object();
        e["games"]        = games;
        e["total"]        = Json(total);
        e["report_total"] = Json(total);
        if (ratings.empty())
            e["avg_rt"] = Json();
        else
        {
            double s = 0;
            for (double v : ratings) s += v;
            e["avg_rt"] = Json(std::round(s / ratings.size() * 1000.0) / 1000.0);
        }
        e["avg_rws"]      = avg_of(rows, "rws");
        e["avg_adr"]      = avg_of(rows, "adpr");
        e["wins"]         = f.sum["wins"];
        e["losses"]       = Json(std::max<int64_t>(0, total - jint(f.sum["wins"])));
        e["known"]        = Json(total);

        if (f.has_srt && !f.srt["rt"].is_null())
            e["season_rt"] = f.srt["rt"];
        else
            e["season_rt"] = Json();
        if (f.has_srt && !f.srt["matches"].is_null())
            e["season_matches"] = f.srt["matches"];
        else
            e["season_matches"] = Json();

        if (pk_score > 0)
        {
            std::string pk_lv = f.has_pk ? f.pk["peak_s_level"].as_str() : "";
            int pk_st = f.has_pk ? (int)f.pk["peak_s_stars"].as_int(-1) : -1;
            e["peak_score"] = Json(pk_score);
            e["peak_grade"] = Json(rank_by_score(pk_score,
                                                 pk_season.empty() ? season : pk_season,
                                                 pk_lv, pk_st));
            // 原始档位/星数透传：snapshot_api 合并两路峰值时要带上
            e["peak_s_level"] = f.has_pk ? f.pk["peak_s_level"] : Json();
            e["peak_s_stars"] = f.has_pk ? f.pk["peak_s_stars"] : Json();
        }
        else
        {
            e["peak_score"] = Json();
            e["peak_grade"] = Json();
        }
        // 翻完历史才算准；被截断时留给界面标「≈」
        e["peak_estimated"] = Json(pk_score > 0
                                   ? (f.has_pk ? f.pk["estimated"].as_bool(true) : true)
                                   : true);
        e["peak_season"] = pk_season.empty() ? Json() : Json(pk_season);
        e["season"]      = has_text(f.sum["season"]) ? f.sum["season"] : Json(season);

        // 最近一把打完后的 S 段档位/星数，给「当前」列细分用
        if (rows.size() > 0)
        {
            e["curr_score"]   = rows.at(0)["score"];
            e["curr_s_level"] = rows.at(0)["s_level"];
            e["curr_s_stars"] = rows.at(0)["s_stars"];
        }

        out[uid] = e;
    }

    return out;
}

// ============================================================ _person_api

static Json person_api(const std::string& uid, const Json& raw, const Json& meta)
{
    Json p = Json::object();
    p["steamid"] = Json(uid);

    std::string nick = meta["nickname"].as_str();
    if (nick.empty()) nick = raw["steam_nick"].as_str();
    p["nickname"] = Json(nick);
    p["avatar"]   = Json(meta["avatar"].as_str());

    p["rating"]    = Json(jnum(raw["rating"]));
    p["pw_rating"] = Json(jnum(raw["pw_rating"]));
    p["rws"]       = Json(jnum(raw["rws"]));
    p["adpr"]      = Json(jnum(raw["adpr"]));
    p["kill"]      = Json(jint(raw["kill"]));
    p["death"]     = Json(jint(raw["death"]));
    p["assist"]    = Json(jint(raw["assist"]));
    p["mvp_count"] = Json(jint(raw["mvp_count"]));
    p["is_win"]    = raw["is_win"];
    p["camp"]      = Json(raw["camp"].as_str());
    p["pri"]       = Json(jnum(raw["pri"]));
    p["avg_reaction_time"]   = Json(jint(raw["avg_reaction_time"]));
    p["headshot_kill_count"] = Json(jint(raw["headshot_kill_count"]));
    p["first_kill"]          = Json(jint(raw["first_kill"]));
    p["mm_score"] = Json();   // 由 cards 补
    p["grade"]    = Json();   // 由 cards 补
    p["source"]   = Json("api");
    return p;
}

// ============================================================ snapshot_api

Json snapshot_api(const std::string& steamid, int n, std::string* api_err)
{
    auto fail = [&](const std::string& msg) -> Json {
        if (api_err) *api_err = msg;
        throw std::runtime_error(msg);
    };

    Credentials creds = ensure_credentials();

    // 优先用客户端当前登录账号：换账号后凭据文件可能还是旧的（JWT 未过期就
    // 不会重扫），拿旧 sid 去查会一直看到上一个账号的战绩。
    std::string sid = steamid;
    if (sid.empty()) sid = detect_active_account();
    if (sid.empty()) sid = creds.steamid;
    if (sid.empty()) return fail("缺少 steamid");

    std::string season = current_season(creds);

    Json roster = live_roster(creds, n);
    if (roster.is_null() || roster.items().empty())
        return fail("API 未返回当前对局");

    std::string mid = roster["match_id"].as_str();
    const Json& base = roster["base"];
    Json info = roster["info"];
    if (!info.is_object()) info = Json::object();
    const Json& t_p  = roster["t"];
    const Json& ct_p = roster["ct"];

    // detail 的 playersInfo 只有昵称/头像，没有段位分；IPC 名单（进房间时
    // 客户端缓存的本场 10 人）里带 score / s_level / s_stars。按 uid 合并，
    // 否则详情路径的「当前段位」会一律显示未定级，S 段也细分不出来。
    {
        Json ipc = ipc_match_players();
        for (const Json& p : ipc["players"].elems())
        {
            std::string u = p["uid"].as_str();
            if (u.empty() || !info.has(u)) continue;
            if (jnum(info[u]["score"]) <= 0 && !p["score"].is_null())
                info[u]["score"] = p["score"];
            if (info[u]["s_level"].is_null() && !p["s_level"].is_null())
                info[u]["s_level"] = p["s_level"];
            if (info[u]["s_stars"].is_null() && !p["s_stars"].is_null())
                info[u]["s_stars"] = p["s_stars"];
            if (info[u]["ladderGrade"].as_str().empty())
                info[u]["ladderGrade"] = p["grade"];
        }
    }

    // 自己在哪一队：players_info 的 key_order 是下发顺序，位置即阵营
    std::string my_camp;
    const Json* my_raw  = nullptr;
    const Json* foe_raw = nullptr;
    if (t_p.has(sid))  { my_camp = "2"; my_raw = &t_p;  foe_raw = &ct_p; }
    else               { my_camp = "3"; my_raw = &ct_p; foe_raw = &t_p; }

    std::vector<std::string> all;
    for (const std::string& k : my_raw->key_order())  all.push_back(k);
    for (const std::string& k : foe_raw->key_order()) all.push_back(k);

    // 每人一次 match-list：既拿最近 n 把，也拿当前段位分
    Json hist = player_history_api(all, n, creds, season);

    // 「当前段位」要取服务端直出的 score（本场打完之后的分）。
    // ★ 曾经这里填的是 cf["peak_score"]，于是「当前」列和「最高」列永远一样。
    // ★ match_detail 的 ladder_grade / grade / official_grade 实测全是 null，
    //   段位名只能由分数换算。
    Json cards = Json::object();
    {
        std::vector<std::string> seen;
        for (int pass = 0; pass < 2; ++pass)
        {
            const Json& src = pass == 0 ? *my_raw : *foe_raw;
            for (const auto& kv : src.items())
            {
                const std::string& uid = kv.first;
                if (std::find(seen.begin(), seen.end(), uid) != seen.end()) continue;
                seen.push_back(uid);

                const Json& raw = kv.second;
                const Json& cf = hist[uid];

                double sc = jnum(raw["score"]);
                // IPC 名单那一路 t/ct 里是空对象：分数与段位在 info[] 里
                // （客户端内存缓存 COMMON_GET_QUERY_MATCH_PLAYER_REQ 直接带）
                if (!(sc > 0)) sc = jnum(info[uid]["score"]);
                // 详情路径两边都没有分数时，用最近一把打完后的大分兜底
                if (!(sc > 0)) sc = jnum(cf["curr_score"]);

                // S 段细分用的档位(0..3)与星数：优先玩家档案，其次最近一把战绩
                const Json& lv = raw["s_level"].is_null() ? info[uid]["s_level"] : raw["s_level"];
                const Json& st = raw["s_stars"].is_null() ? info[uid]["s_stars"] : raw["s_stars"];
                std::string s_level = lv.as_str();
                int s_stars = st.is_null() ? -1 : (int)st.as_int(-1);
                if (s_level.empty() && !cf["curr_s_level"].is_null())
                {
                    s_level = cf["curr_s_level"].as_str();
                    s_stars = (int)cf["curr_s_stars"].as_int(s_stars);
                }

                std::string lg = raw["ladder_grade"].as_str();
                if (lg.empty()) lg = raw["grade"].as_str();
                if (lg.empty()) lg = raw["official_grade"].as_str();
                if (lg.empty()) lg = info[uid]["ladderGrade"].as_str();
                // 服务端只给大类 "S" 时，用档位/星数细分成普S/黄金S/钻石S/魔王S
                if ((lg.empty() || lg == "S") && sc > 0)
                {
                    std::string s2 = cf["season"].as_str();
                    lg = rank_by_score(sc, s2.empty() ? season : s2, s_level, s_stars);
                }

                std::string nick = info[uid]["nickname"].as_str();
                if (nick.empty()) nick = raw["steam_nick"].as_str();

                Json c = Json::object();
                c["steamid"]     = Json(uid);
                c["nickname"]    = Json(nick);
                c["avatar"]      = Json(info[uid]["avatar"].as_str());
                c["score"]       = sc > 0 ? Json(sc) : Json();
                c["ladder_grade"] = lg.empty() ? Json() : Json(lg);
                c["s_level"]     = Json(s_level);
                c["s_stars"]     = Json(s_stars);
                c["season"]      = has_text(cf["season"]) ? cf["season"] : Json(season);
                c["source"]      = Json("api");
                cards[uid] = c;
            }
        }
    }

    auto person = [&](const std::string& uid, const Json& raw) -> Json {
        Json p = person_api(uid, raw, info[uid]);
        const Json& c = cards[uid];
        p["mm_score"] = c["score"];
        p["grade"]    = c["ladder_grade"];
        return p;
    };

    // 己方名单含自己（界面靠 me_uuid 给这一行打 self 标签），自己排第一
    Json allies = Json::array();
    {
        Json self_row;
        bool has_self = false;
        for (const auto& kv : my_raw->items())
        {
            Json p = person(kv.first, kv.second);
            if (kv.first == sid) { self_row = p; has_self = true; }
            else allies.push_back(p);
        }
        if (has_self)
        {
            Json ordered = Json::array();
            ordered.push_back(self_row);
            for (const Json& v : allies.elems()) ordered.push_back(v);
            allies = ordered;
        }
    }
    Json foes = Json::array();
    for (const auto& kv : foe_raw->items())
        foes.push_back(person(kv.first, kv.second));

    Json me = Json::object();
    {
        bool found = false;
        for (const Json& p : allies.elems())
            if (p["steamid"].as_str() == sid) { me = p; found = true; }
        if (!found) me = person(sid, Json::object());
    }

    std::string mp = base["map_info"]["name_en"].as_str();
    std::string raw_win = base["raw_win_camp"].as_str();
    std::string my_camp_num = (my_camp == "2") ? "2" : "3";

    // ★ 只有服务端已经收录这一局（出现在 match-list 里），raw_win_camp 才是最终
    //   结果；打到一半时它只是「当时的领先方」（实测 3:8 时返回 raw_win='3'），
    //   拿它算胜负会出错。
    bool settled = roster["settled"].as_bool(false);
    Json win;
    if (settled && !raw_win.empty()) win = Json(my_camp_num == raw_win);
    else                             win = Json();

    std::string mode_id = base["match_type_id"].as_str();
    std::string roster_src = roster["source"].as_str();

    // IPC 那一路上只有「这一场有谁」，对局还没开始：没有 match_id、没有地图
    // 与比分、也没有本场表现，双方战绩仍然全部由服务端接口取。
    bool pregame = roster["pregame"].as_bool(false) || roster_src == "ipc";

    // 「两路本地信号都落空，退回最近一场已结算」—— 这不是当前局，界面必须
    // 说清楚，否则会把上一局（可能是昨天）的战绩当成正在打的对手。
    bool history = (roster_src == "history");

    Json live = Json::object();
    live["match_id"]   = Json(mid);
    live["map"]        = Json(mp);
    {
        std::string mn = mode_name(mode_id);
        if (mn.empty()) mn = base["match_type"].as_str();
        live["mode"] = Json(mn);
    }
    live["started"]    = Json(!pregame);
    live["t_win"]      = base["t_win_times"];
    live["ct_win"]     = base["ct_win_times"];
    live["win_camp"]   = settled ? base["win_camp"] : Json();
    live["start_time"] = base["match_start_time"];
    live["end_time"]   = base["match_end_time"];
    live["raw_end"]    = base["raw_match_end_time"];
    live["zone"]       = base["zone_name"];
    live["settled"]    = Json(settled);
    live["local_hint"] = Json(!roster["live"].is_null() && roster["live"].as_bool(false));
    live["pregame"]    = Json(pregame);
    live["history"]    = Json(history);
    live["source"]     = Json(pregame ? "ipc" : "api");

    Json players = Json::array();
    for (const Json& p : allies.elems()) players.push_back(p);
    for (const Json& p : foes.elems())   players.push_back(p);

    Json game0 = Json::object();
    game0["match_id"] = Json(mid);
    game0["map"]      = Json(mp);
    game0["win"]      = win;
    game0["t_win"]    = Json(jint(base["t_win_times"]));
    game0["ct_win"]   = Json(jint(base["ct_win_times"]));
    game0["my_camp"]  = Json(my_camp);
    game0["me"]       = me;
    game0["allies"]   = allies;
    game0["foes"]     = foes;
    game0["players"]  = players;
    game0["source"]   = Json(pregame ? "ipc" : "api");
    game0["pregame"]  = Json(pregame);

    // 历史最高：两个互补来源取最大，再过 peak_sticky_merge 只升不降。
    //   a) 逐赛季官方统计（只有 token 所属账号能查）—— 全历史，但 score 是
    //      **赛季末**分（实测 S25 赛季末 2509 < 逐场最高 2564），而且单赛季
    //      请求偶发失败会把那一季整个丢掉，最高值随之跳动 —— 这就是界面上的
    //      「最高」有时候不对的来源；
    //   b) match-list 逐场分（翻 hist 里自己那份）—— 分值真实，但服务端只
    //      保留最近一段时间窗口（实测 ~230 场），老峰值可能不在里面。
    Json peak;
    {
        double ss_sc = 0;
        std::string ss_season, ss_lv;
        int ss_st = -1;
        Json seasons = season_stats_all(creds);
        if (seasons.is_array())
        {
            for (const Json& s : seasons.elems())
            {
                double sc = jnum(s["score"]);
                if (sc > ss_sc)
                {
                    ss_sc = sc;
                    ss_season = s["season"].as_str();
                    if (ss_season.empty()) ss_season = s["id"].as_str();
                    // 该赛季的 S 段档位/星数（赛季统计里带 curr_s_level/curr_s_stars）
                    ss_lv = s["curr_s_level"].as_str();
                    ss_st = (int)s["curr_s_stars"].as_int(-1);
                }
            }
        }

        double best_sc = ss_sc;
        std::string best_season = ss_season.empty() ? season : ss_season;
        std::string best_lv = ss_lv;
        int best_st = ss_st;
        const char* best_source = ss_sc > 0 ? "api:ladder-info-by-season" : "";

        // match-list 逐场分可能高于赛季末分，取更大的一方
        const double ms_sc = jnum(hist[sid]["peak_score"]);
        if (ms_sc > best_sc)
        {
            best_sc = ms_sc;
            best_lv = hist[sid]["peak_s_level"].as_str();
            best_st = (int)hist[sid]["peak_s_stars"].as_int(-1);
            const std::string ms_season = hist[sid]["peak_season"].as_str();
            best_season = ms_season.empty() ? season : ms_season;
            best_source = "api:match-list";
        }

        if (best_sc > 0)
        {
            Json rec = Json::object();
            rec["peak"]         = Json(best_sc);
            rec["season"]       = Json(best_season);
            rec["peak_s_level"] = Json(best_lv);
            rec["peak_s_stars"] = Json(static_cast<int64_t>(best_st));
            Json hi = peak_sticky_merge(sid, rec);
            if (hi.is_null()) hi = rec;

            const std::string hi_season = hi["season"].as_str();
            const double hi_sc = jnum(hi["peak"]);
            peak = Json::object();
            peak["score"]  = Json(hi_sc);
            peak["grade"]  = Json(rank_by_score(hi_sc,
                                                hi_season.empty() ? season : hi_season,
                                                hi["peak_s_level"].as_str(),
                                                (int)hi["peak_s_stars"].as_int(-1)));
            peak["season"] = Json(hi_season);
            peak["source"] = Json(best_source[0] ? best_source : "api:current");
            peak["estimated"] = Json(std::string(best_source) != "api:ladder-info-by-season");
        }
    }
    if ((peak.is_null() || !peak.is_object()) && !sid.empty())
    {
        // hist 里没有自己（player_summary 那路失败）时的兜底，带缓存与粘合层
        Json pm = peak_from_matches(sid, 12, 100, creds);
        double sc = jnum(pm["peak"]);          // 键名是 "peak"，不是 "score"
        if (sc > 0)
        {
            std::string pse = pm["season"].as_str();
            peak = Json::object();
            peak["score"]  = Json(sc);
            peak["grade"]  = Json(rank_by_score(sc, pse.empty() ? season : pse,
                                                pm["peak_s_level"].as_str(),
                                                (int)pm["peak_s_stars"].as_int(-1)));
            peak["season"] = pm["season"];
            peak["source"] = Json("api:match-list");
            peak["estimated"] = Json(true);
        }
    }

    double cur_score = jnum(cards[sid]["score"]);
    std::string cur_grade = cards[sid]["ladder_grade"].as_str();
    if (cur_grade.empty() && cur_score > 0)
        cur_grade = rank_by_score(cur_score, season, cards[sid]["s_level"].as_str(),
                                  (int)cards[sid]["s_stars"].as_int(-1));
    Json current = Json::object();
    current["score"]  = cur_score > 0 ? Json(cur_score) : Json();
    current["grade"]  = cur_grade.empty() ? Json() : Json(cur_grade);
    current["season"] = Json(season);
    current["source"] = Json("api:match-list");

    if ((peak.is_null() || !peak.is_object()) && cur_score > 0)
    {
        peak = Json::object();
        peak["score"]     = Json(cur_score);
        peak["grade"]     = current["grade"];
        peak["season"]    = Json(season);
        peak["source"]    = Json("api:current");
        peak["estimated"] = Json(true);
    }

    Json out = Json::object();
    out["steamid"] = Json(sid);
    out["season"]  = Json(season);
    out["cards"]   = cards;
    out["history"] = hist;

    Json games = Json::array();
    games.push_back(game0);
    out["games"]   = games;
    out["peak"]    = peak.is_object() ? peak : Json();
    out["current"] = current;
    out["live"]    = live;
    out["card_at"] = Json((int64_t)(now_unix_ms()));
    out["avg_rt"]  = hist[sid]["avg_rt"];
    out["source"]  = Json("api");
    out["cache"]   = Json::object();

    if (api_err) api_err->clear();
    return out;
}

// ============================================================ ui_rows

Json ui_rows(const Json& snap)
{
    std::string sid = snap["steamid"].as_str();
    const Json& cards = snap["cards"];
    const Json& hist  = snap["history"];
    const Json& games = snap["games"];
    const Json& peak  = snap["peak"];

    const Json* newest = nullptr;
    if (games.is_array() && games.size() > 0) newest = &games.at(0);

    auto row_for = [&](const Json& person) -> Json {
        std::string psid = person["steamid"].as_str();
        const Json& h = hist[psid];
        const Json& card = cards[psid];

        double pk_score = 0;
        std::string pk_grade;
        bool estimated = false;
        std::string best_season;

        if (psid == sid)
        {
            // 自己走 peak_rank()：它还能吃到各赛季 home_score（S24 的 2313 由此而来）
            pk_score = jnum(peak["score"]);
            if (!(pk_score > 0)) pk_score = jnum(h["peak_score"]);
            pk_grade = peak["grade"].as_str();
            if (pk_grade.empty()) pk_grade = h["peak_grade"].as_str();
            estimated = peak["estimated"].as_bool(false);
            best_season = peak["season"].as_str();
        }
        else
        {
            pk_score = jnum(h["peak_score"]);
            pk_grade = h["peak_grade"].as_str();
            // 别人也走 peak_from_matches：翻完全部历史就是确定值，不再一律标「推算」
            estimated = h["peak_estimated"].as_bool(true);
            best_season = h["peak_season"].as_str();
            if (best_season.empty()) best_season = snap["season"].as_str();
        }

        Json avg_rt = h["avg_rt"];
        if (avg_rt.is_null()) avg_rt = Json(jnum(person["rating"]));  // 无历史 -> 退回本场

        std::string cur_name = grade_display(card["ladder_grade"].as_str());
        if (cur_name.empty()) cur_name = grade_display(person["grade"].as_str());
        if (cur_name.empty()) cur_name = "未定级";

        double cur_score = jnum(card["score"]);
        if (!(cur_score > 0)) cur_score = jnum(person["mm_score"]);

        Json summary = Json::object();
        summary["avg_rt"]  = avg_rt;
        summary["avg_rws"] = h["avg_rws"].is_null() ? Json(jnum(person["rws"])) : h["avg_rws"];
        summary["avg_adr"] = h["avg_adr"].is_null() ? Json(jnum(person["adpr"])) : h["avg_adr"];
        summary["wins"]    = Json(jint(h["wins"]));
        summary["losses"]  = Json(jint(h["losses"]));
        // 其中有多少场的胜负是已知的（高光来源没有胜负，只有 report 才有）
        summary["known"]   = Json(jint(h["known"]));
        summary["this_rt"] = Json(jnum(person["rating"]));
        // 本赛季整季的场次与平均 RT（与「最近 10 把」是两个维度）
        summary["season_rt"]      = h["season_rt"];
        summary["season_matches"] = h["season_matches"];

        Json pk = Json::object();
        pk["peak"]         = pk_grade.empty() ? Json() : Json(pk_grade);
        pk["peak_elo"]     = Json(pk_score);
        pk["estimated"]    = Json(estimated);
        pk["best_season"]  = best_season.empty() ? Json() : Json(best_season);
        pk["match_total"]  = Json(jint(h["total"]));
        pk["report_total"] = Json(jint(h["report_total"]));

        Json r = Json::object();
        r["uuid"]          = Json(psid);
        r["username"]      = Json(person["nickname"].as_str().empty()
                                  ? "?" : person["nickname"].as_str());
        r["current_name"]  = Json(cur_name);
        r["current_score"] = Json(cur_score);
        r["peak_name"]     = Json(grade_display(pk_grade));
        r["peak_score"]    = Json(pk_score);
        r["kill"]          = person["kill"];
        r["death"]         = person["death"];
        r["summary"]       = summary;
        r["recent"]        = h["games"].is_array() ? h["games"] : Json::array();
        r["peak"]          = pk;
        return r;
    };

    Json mine = Json::array();
    if (newest && (*newest)["allies"].is_array())
        for (const Json& p : (*newest)["allies"].elems()) mine.push_back(row_for(p));

    Json foes = Json::array();
    if (newest && (*newest)["foes"].is_array())
        for (const Json& p : (*newest)["foes"].elems()) foes.push_back(row_for(p));

    Json out = Json::object();
    out["mode"]    = Json("pw");
    out["season"]  = snap["season"];
    out["me"]      = Json(sid);
    out["mine"]    = mine;
    out["foes"]    = foes;
    out["games"]   = games;
    out["current"] = snap["current"];
    out["peak"]    = peak;
    out["live"]    = snap["live"];
    out["card_at"] = snap["card_at"];
    out["avg_rt"]  = snap["avg_rt"];
    out["source"]  = Json(snap["source"].as_str().empty() ? "local" : snap["source"].as_str());
    out["api_err"] = Json(snap["api_err"].as_str());
    return out;
}

// ============================================================ match_headline

std::string match_headline(const Json& snap)
{
    const Json& live = snap["live"];
    const Json* newest = nullptr;
    if (snap["games"].is_array() && snap["games"].size() > 0)
        newest = &snap["games"].at(0);

    std::string mp = newest ? (*newest)["map"].as_str() : "";
    if (mp.empty()) mp = live["map"].as_str();

    // IPC 名单里有十个人，但没有地图 —— 房间阶段地图还没定，别显示 "?"
    std::vector<std::string> bits;
    if (!mp.empty()) bits.push_back(mp);
    if (!snap["season"].as_str().empty()) bits.push_back("赛季 " + snap["season"].as_str());

    if (live["history"].as_bool(false))
    {
        // 两路本地信号都没拿到当前局，退到了最近一场已结算 —— 必须明说，
        // 否则地图和比分看起来完全像是正在打的那局。
        bits.push_back("未检测到对局 · 下面是最近一局");
    }
    else if (live["pregame"].as_bool(false))
    {
        int n = 0;
        if (newest && (*newest)["players"].is_array()) n = (int)(*newest)["players"].size();
        bits.push_back(n > 0 ? format("已进房间 · %d 人已就位", n) : "已进房间");
    }
    else if (!live["match_id"].as_str().empty())
    {
        Json t = live["t_win"], c = live["ct_win"];
        bool has = (!t.is_null() && !c.is_null()) && (jint(t) != 0 || jint(c) != 0);
        bool done = live["settled"].as_bool(false);
        if (has)
            bits.push_back(format(done ? "已结束 · T %lld : %lld CT"
                                       : "T %lld : %lld CT",
                                  (long long)jint(t), (long long)jint(c)));
        else
            bits.push_back(done ? "本局已结束" : "本局已开始");
    }
    else
    {
        // 没进服务器时 reportData 是旧的，但卡片批次能证明「刚接受了比赛」
        int64_t card_at = jint(snap["card_at"]);
        bool fresh = card_at > 0 && (now_unix_ms() - card_at) < 15LL * 60 * 1000;
        if (fresh)         bits.push_back("已接受比赛 · 等待进入服务器");
        else if (newest)   bits.push_back("最近一局");
    }

    std::string s;
    for (size_t i = 0; i < bits.size(); ++i)
    {
        if (i) s += "   ·   ";
        s += bits[i];
    }
    return s;
}

// ============================================================ 自检

bool pwsrc_selfcheck(std::string& detail, bool with_net)
{
    int pass = 0, fail = 0;
    std::string bad;

    auto check = [&](bool cond, const char* what) {
        if (cond) ++pass;
        else { ++fail; if (bad.empty()) bad = what; }
    };

    // ---- 分数段边界（闭区间，换表后最容易错的就是边界）
    check(rank_by_score(1000, "S25") == "D",    "1000 -> D");
    check(rank_by_score(1001, "S25") == "C",    "1001 -> C（T2 表下界）");
    check(rank_by_score(1150, "S25") == "C",    "1150 -> C");
    check(rank_by_score(1151, "S25") == "C+",   "1151 -> C+");
    check(rank_by_score(1450, "S25") == "C++",  "1450 -> C++");
    check(rank_by_score(1451, "S25") == "B",    "1451 -> B");
    check(rank_by_score(1751, "S25") == "B++",  "1751 -> B++");
    check(rank_by_score(1901, "S25") == "A",    "1901 -> A");
    check(rank_by_score(2201, "S25") == "A++",  "2201 -> A++");
    check(rank_by_score(2401, "S25") == "S",    "2401 -> S");
    check(rank_by_score(2401, "S25", "", 5) == "普S",    "S + 5 星 -> 普S");
    check(rank_by_score(2401, "S25", "", 12) == "黄金S", "S + 12 星 -> 黄金S");
    check(rank_by_score(2401, "S25", "", 30) == "钻石S", "S + 30 星 -> 钻石S");
    check(rank_by_score(2401, "S25", "", 60) == "魔王S", "S + 60 星 -> 魔王S");
    check(rank_by_score(2401, "S25", "0", -1) == "普S",   "s_level=0 -> 普S");
    check(rank_by_score(2401, "S25", "1", -1) == "黄金S", "s_level=1 -> 黄金S");
    check(rank_by_score(2401, "S25", "2", -1) == "钻石S", "s_level=2 -> 钻石S");
    check(rank_by_score(2401, "S25", "3", -1) == "魔王S", "s_level=3 -> 魔王S");
    check(rank_by_score(2401, "S25", "顶级S", -1) == "顶级S", "服务端给了名字就优先用");
    check(rank_by_score(1665, "S20") == "B",    "S20 走 T1 表 1665 -> B");
    check(rank_by_score(2000, "S20") == "B+",   "S20 走 T1 表 2000 -> B+");
    check(rank_by_score(0, "S25") == "未定级",  "0 分 -> 未定级");
    check(rank_by_score(-1, "S25") == "未定级", "负数 -> 未定级");

    // ---- 精英档显示
    check(grade_display("A++") == "精英A+", "A++ -> 精英A+");
    check(grade_display("B++") == "精英B+", "B++ -> 精英B+");
    check(grade_display("C++") == "精英C+", "C++ -> 精英C+");
    check(grade_display("A+") == "A+",      "A+ 原样");
    check(grade_display("S") == "S",        "S 原样");

    // ---- 顺序与模式
    check(rank_index("D") == 0, "D 是 0");
    check(rank_index("S") == 11, "S 是 11");
    check(rank_index("精英A+") == -1, "精英A+ 不在顺序表里");
    check(mode_name("42") == "天梯", "42 -> 天梯");
    check(mode_name("51") == "快速模式", "51 -> 快速模式");

    // ---- season_number
    check(season_number("S25") == 25, "S25 -> 25");
    check(season_number("2026S3") == 2026, "2026S3 -> 2026");
    check(season_number("") == -1, "空串 -> -1");

    // ---- ui_rows 契约（用一份手工快照喂进去）
    {
        Json snap = Json::object();
        snap["steamid"] = Json("76561198970626337");
        snap["season"]  = Json("S25");

        Json hist = Json::object();
        Json h = Json::object();
        {
            Json g = Json::object();
            g["match_id"] = Json("1001");
            g["map"]      = Json("de_mirage");
            g["rating"]   = Json(1.28);
            Json gs = Json::array();
            gs.push_back(g);
            h["games"]        = gs;
            h["total"]        = Json((int64_t)40);
            h["avg_rt"]       = Json(1.11);
            h["avg_rws"]      = Json(9.5);
            h["avg_adr"]      = Json(88.0);
            h["wins"]         = Json((int64_t)22);
            h["losses"]       = Json((int64_t)18);
            h["known"]        = Json((int64_t)40);
            h["peak_score"]   = Json(2790.0);
            h["peak_grade"]   = Json("S");
            h["peak_season"]  = Json("S15");
            h["peak_estimated"] = Json(false);
            h["season_rt"]    = Json(1.09);
            h["season_matches"] = Json((int64_t)21);
        }
        hist["76561198970626337"] = h;
        snap["history"] = hist;

        Json cards = Json::object();
        Json c = Json::object();
        c["score"] = Json(1869.0);
        c["ladder_grade"] = Json("B++");
        cards["76561198970626337"] = c;
        snap["cards"] = cards;

        Json me = Json::object();
        me["steamid"]  = Json("76561198970626337");
        me["nickname"] = Json("h0peQwQ");
        me["rating"]   = Json(1.05);
        me["rws"]      = Json(8.0);
        me["adpr"]     = Json(80.0);
        me["kill"]     = Json((int64_t)20);
        me["death"]    = Json((int64_t)15);

        Json allies = Json::array();
        allies.push_back(me);

        Json game0 = Json::object();
        game0["allies"] = allies;
        game0["foes"]   = Json::array();
        Json games = Json::array();
        games.push_back(game0);
        snap["games"] = games;

        Json cur = Json::object();
        cur["score"] = Json(1869.0);
        cur["grade"] = Json("B++");
        cur["season"] = Json("S25");
        snap["current"] = cur;
        snap["peak"] = Json::object();
        snap["live"] = Json::object();
        snap["card_at"] = Json((int64_t)0);
        snap["source"] = Json("api");

        Json rows = ui_rows(snap);
        check(rows["mode"].as_str() == "pw", "ui_rows.mode == pw");
        check(rows["me"].as_str() == "76561198970626337", "ui_rows.me");
        check(rows["mine"].size() == 1, "ui_rows.mine 有 1 行");

        const Json& r0 = rows["mine"].at(0);
        check(r0["username"].as_str() == "h0peQwQ", "username");
        check(r0["current_name"].as_str() == "精英B+", "current_name 走 grade_display");
        check(jnum(r0["current_score"]) == 1869.0, "current_score");
        check(r0["peak_name"].as_str() == "S", "peak_name");
        check(jnum(r0["peak_score"]) == 2790.0, "peak_score 是峰值而不是当前分");
        check(jnum(r0["summary"]["avg_rt"]) == 1.11, "summary.avg_rt");
        check(jint(r0["summary"]["wins"]) == 22, "summary.wins");
        check(r0["recent"].size() == 1, "recent 有 1 行");
        check(jint(r0["peak"]["match_total"]) == 40, "peak.match_total");
        // ★ 这条就是当年 A≈ 那个 bug 的守门员
        check(jnum(r0["current_score"]) != jnum(r0["peak_score"]),
              "当前分 != 峰值（守住 A≈ 那个 bug）");
    }

    // ---- 联网（可选）
    if (with_net)
    {
        std::string sid = detect_active_account();
        Credentials creds = ensure_credentials();
        if (sid.empty())
        {
            check(false, "联网自检需要当前登录账号");
        }
        else
        {
            std::string season = current_season(creds);
            check(!season.empty(), "能取到当前赛季");

            Json hist = player_history_api({sid}, 10, creds, season);
            check(hist.has(sid), "player_history_api 拿到自己的历史");
            if (hist.has(sid))
            {
                const Json& e = hist[sid];
                check(e["games"].is_array() && e["games"].size() > 0, "有对局明细");
                check(jnum(e["peak_score"]) > 0, "峰值 > 0");
                std::string pg = e["peak_grade"].as_str();
                check(!pg.empty(), "峰值段位非空");
                if (!e["games"].is_array() || e["games"].size() == 0)
                    check(false, "对局明细为空");
            }
        }
    }

    std::string note;
    if (fail && !bad.empty()) note = format("（首例 %s）", bad.c_str());
    detail = format("段位/装配/ui_rows 断言 %d/%d 通过%s%s",
                    pass, pass + fail, note.c_str(),
                    with_net ? "" : "；联网段跳过");
    return fail == 0;
}

} // namespace csbox
