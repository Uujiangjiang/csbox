// ---------------------------------------------------------------------------
//  CS Box C++ 版 · 数据通路
//
//  两条互斥的路，由"客户端有没有在跑"决定：
//    5E 客户端在跑   -> build_5e()：扫内存拿 JWT，走 gate.5eplay.com
//    否则            -> build_pw()：读落盘凭据，走 pwaweblogin.wmpapi
//
//  封禁查询对两条路都做：完美侧 uuid 就是 SteamID64；5E 侧用 match_detail
//  里 user_data.steam.steamId（TRow::steamid64），没绑 Steam 的玩家跳过。
// ---------------------------------------------------------------------------
#include "app.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <exception>
#include <thread>

#include "api5e.h"
#include "base.h"
#include "levels.h"
#include "matchstate.h"
#include "pw5e.h"
#include "pwapi.h"
#include "pwsrc.h"
#include "wmcred.h"

namespace csbox {
namespace ui {

// ===========================================================================
//  局部工具
// ===========================================================================

static std::wstring W(const std::string& s) { return u8_to_w(s); }

static std::wstring num(double v, int digits)
{
    if (!(v == v) || v == 0.0) return L"-";
    char b[64];
    snprintf(b, sizeof(b), "%.*f", digits, v);
    return W(b);
}

static std::wstring inum(double v)
{
    if (!(v == v) || v <= 0) return L"-";
    char b[64];
    snprintf(b, sizeof(b), "%lld", (long long)llround(v));
    return W(b);
}

static std::wstring kd_text(double kill, double death)
{
    if (death > 0) return num(kill / death, 2);
    return L"-";
}

// ===========================================================================
//  完美侧
// ===========================================================================

static TRow row_from_pw(const Json& r)
{
    TRow t;
    t.uuid = r["uuid"].as_str();
    t.steamid64 = t.uuid;                                // 完美侧 uuid 就是 SteamID64

    const Json& sm = r["summary"];

    t.cells[0] = W(r["username"].as_str());
    t.cells[1] = L"";                                    // 封禁列，稍后由 attach_bans 填
    t.cells[2] = W(r["current_name"].as_str());
    t.cells[3] = W(r["peak_name"].as_str());
    t.cells[4] = num(sm["season_rt"].as_double(), 2);
    t.cells[5] = inum(sm["season_matches"].as_double());
    t.cells[6] = num(sm["avg_rt"].as_double(), 2);
    t.cells[7] = num(sm["avg_rws"].as_double(), 2);
    t.cells[8] = num(sm["avg_adr"].as_double(), 1);
    t.cells[9] = kd_text(r["kill"].as_double(), r["death"].as_double());

    if (r["recent"].is_array()) t.recent = r["recent"].elems();
    t.raw = r;
    return t;
}

Snap App::build_pw()
{
    Snap s;
    s.mode = "pw";

    // ensure_credentials：落盘凭据缺失 / 过期 / 换号时会自动从客户端缓存重扫，
    // 不再依赖别处预先写好的 pw_credentials.json。
    std::string cred_err;
    Credentials c = ensure_credentials(&cred_err);
    std::string sid = detect_active_account();
    if (!sid.empty()) c.steamid = sid;

    if (!c.valid())
    {
        s.status      = L"没读到完美世界客户端的登录态（客户端没开或未登录）";
        s.status_kind = 1;
        s.err         = cred_err.empty() ? "credentials 缺失" : cred_err;
        LOGW("完美侧：没有可用的落盘凭据（%s）", s.err.c_str());
        return s;
    }
    s.steamid = c.steamid;

    std::string api_err;
    Json snap = snapshot_api(c.steamid, prefs_.recent_n, &api_err);
    if (snap.is_null())
    {
        s.status      = L"接口没有返回当前对局";
        s.status_kind = 1;
        s.err         = api_err.empty() ? "snapshot_api 返回空" : api_err;
        LOGW("完美侧：%s", s.err.c_str());
        return s;
    }

    Json rows = ui_rows(snap);
    s.season = rows["season"].as_str();
    s.valid  = true;

    for (const Json& r : rows["mine"].elems()) s.mine.push_back(row_from_pw(r));
    for (const Json& r : rows["foes"].elems()) s.foes.push_back(row_from_pw(r));

    // 标题：地图 + 比分
    {
        std::wstring head;
        const Json& live = rows["live"];
        std::string mp = live["map"].as_str();
        if (mp.empty() && rows["games"].is_array() && rows["games"].size() > 0)
            mp = rows["games"].at(0)["map"].as_str();
        if (!mp.empty()) head = W(mp);

        // ★ 比分键名是 t_win / ct_win（snapshot_api 从 baseInfo.t_win_times 归一
        //   出来的），不是 score_t / score_ct —— 写成后者时标题里的比分恒为 0。
        int sc1 = (int)live["t_win"].as_int();
        int sc2 = (int)live["ct_win"].as_int();
        if (sc1 || sc2)
        {
            char b[64];
            snprintf(b, sizeof(b), "   %d : %d", sc1, sc2);
            head += W(b);
        }
        if (live["settled"].as_bool(false)) head += L"   （已结束）";
        if (!head.empty()) s.headline = head + L"   ·   完美世界竞技平台";
        else               s.headline = L"完美世界竞技平台 · 已取到双方名单";
    }

    {
        char b[160];
        snprintf(b, sizeof(b), "赛季 %s   ·   己方 %d 人 / 对方 %d 人   ·   最近 %d 把",
                 s.season.empty() ? "?" : s.season.c_str(),
                 (int)s.mine.size(), (int)s.foes.size(), prefs_.recent_n);
        s.season_line = W(b);
    }

    s.source = "api";
    if (!api_err.empty()) s.err = api_err;
    LOGI("完美侧数据就绪：赛季=%s 己方=%d 对方=%d",
         s.season.c_str(), (int)s.mine.size(), (int)s.foes.size());
    return s;
}

// ===========================================================================
//  5E 侧
// ===========================================================================

static TRow row_from_5e(const Json& p, const Json& matches, const Json& career)
{
    TRow t;
    t.uuid = p["uuid"].as_str();
    t.steamid64 = p["steamid64"].as_str();               // match_detail 带出的 SteamID64

    t.cells[0] = W(p["username"].as_str());
    t.cells[1] = L"";

    // 当前段位
    std::string cur = p["level_name"].as_str();
    if (cur.empty()) cur = level_name_by_level_id((int)p["level_id"].as_int(),
                                                  p["origin_elo"].as_double());
    t.cells[2] = W(cur);

    // 历史最高：career_data.elo_9 / level_id_9（生涯峰值，权威）
    {
        double elo9 = career["career_data"]["elo_9"].as_double();
        int    id9  = (int)career["career_data"]["level_id_9"].as_int();
        std::string pk = level_name_by_level_id(id9, elo9);
        if (pk.empty() && elo9 > 0) pk = level_name_by_elo_new(elo9);
        t.cells[3] = W(pk);
    }

    const Json& sum = matches;   // 下面现算

    // 最近 5 把的平均值 —— 5E 服务端固定只给 5 条
    std::vector<Json> ms;
    if (matches.is_array()) ms = matches.elems();

    t.cells[4] = num(five_e_avg_of(ms, "rating"), 2);          // 赛季 RT（用最近 5 把近似）
    t.cells[5] = inum((double)ms.size());                      // 场次
    t.cells[6] = num(five_e_avg_of(ms, "rating"), 2);          // 最近平均 rt
    t.cells[7] = num(five_e_avg_of(ms, "rws"), 2);
    t.cells[8] = num(five_e_avg_of(ms, "adr"), 1);
    {
        double k = five_e_avg_of(ms, "kill");
        double d = five_e_avg_of(ms, "death");
        t.cells[9] = d > 0 ? num(k / d, 2) : L"-";
    }

    // 详情表：5E 的比赛记录形状跟完美不同，这里归一成一样的键
    for (const Json& m : ms)
    {
        Json g = Json::object();
        g["map"]     = Json(m["map"].as_str());
        g["date"]    = Json(m["match_time"].as_str());
        g["is_win"]  = Json(m["is_win"].as_bool());
        g["rating"]  = Json(m["rating"].as_double());
        g["rws"]     = Json(m["rws"].as_double());
        g["adr"]     = Json(m["adr"].as_double());
        g["kill"]    = Json(m["kill"].as_double());
        g["death"]   = Json(m["death"].as_double());
        Json li = Json::object();
        li["level_elo"] = Json(m["origin_elo"].as_double());
        g["level_info"] = li;
        t.recent.push_back(g);
    }

    t.raw = p;
    (void)sum;
    return t;
}

Snap App::build_5e()
{
    Snap s;
    s.mode = "5e";

    FiveECred id = five_e_identity();
    if (!id.ok())
    {
        s.status      = is_admin()
                      ? L"没扫到 5E 登录态（客户端没开或未登录）"
                      : L"扫不到 5E 登录态 —— 需要以管理员身份运行";
        s.status_kind = 1;
        s.err         = "5E 身份缺失";
        return s;
    }

    s.steamid = id.uid;

    std::string code = id.match_code;
    if (code.empty()) code = five_e_live_match_code();
    if (code.empty())
    {
        s.status      = L"5E 客户端在跑，但没有活跃对局";
        s.status_kind = 1;
        s.err         = "无活跃 match_code";
        return s;
    }
    // 内存里的代号是「最新的一局」，可能是几小时前刚结束的 —— 没过期才算进行中
    const bool code_fresh = match_code_fresh(code);

    std::string season = five_e_current_season(id.jwt);
    s.season = season;

    Json players = five_e_match_players(code, id.jwt);
    if (players.is_null())
    {
        s.status      = L"5E 对局详情取不到";
        s.status_kind = 1;
        s.err         = "match_detail 空";
        return s;
    }

    // uuid 对不上时退回数字 uid 定位（JWT 的 uid 与 user_data.uid 同套）
    FiveESide side = five_e_find_my_side(players, id.uuid, id.uid);
    if (side.mine.empty() && side.foes.empty())
    {
        s.status      = L"5E 名单里没找到自己（uuid 对不上）";
        s.status_kind = 1;
        s.err         = "定位自己失败";
        return s;
    }

    // 每人两个请求（player_match + player_career），10 人 20 个 —— 串行要好几秒，
    // 与完美侧一样并发到 8 路，结果按槽位写回保序。
    {
        auto fetch = [&](const Json& p) -> TRow {
            const std::string u = p["uuid"].as_str();
            Json pm = five_e_player_match(u, season, id.jwt);
            Json ca = five_e_player_career(u, season, id.jwt);
            Json ms = pm.is_null() ? Json::array() : pm["match_data"];
            if (ms.is_null()) ms = Json::array();
            return row_from_5e(p, ms, ca);
        };
        std::vector<TRow> mine_rows(side.mine.size()), foe_rows(side.foes.size());
        struct Task { const Json* src; TRow* dst; };
        std::vector<Task> tasks;
        tasks.reserve(side.mine.size() + side.foes.size());
        for (size_t i = 0; i < side.mine.size(); ++i) tasks.push_back({&side.mine[i], &mine_rows[i]});
        for (size_t i = 0; i < side.foes.size(); ++i) tasks.push_back({&side.foes[i], &foe_rows[i]});

        size_t workers = std::min<size_t>(8, tasks.size());
        std::atomic<size_t> next{0};
        // 工作线程里的异常不能穿出线程（会 terminate）：记下来，汇合后重抛，
        // 交给 work() 的 try/catch 变成状态栏文案 —— 与串行版行为一致。
        std::mutex err_mtx;
        std::exception_ptr err;
        std::vector<std::thread> pool;
        pool.reserve(workers);
        for (size_t t = 0; t < workers; ++t)
            pool.emplace_back([&] {
                try
                {
                    size_t i;
                    while ((i = next.fetch_add(1)) < tasks.size())
                        *tasks[i].dst = fetch(*tasks[i].src);
                }
                catch (...)
                {
                    std::lock_guard<std::mutex> lk(err_mtx);
                    if (!err) err = std::current_exception();
                }
            });
        for (std::thread& th : pool) th.join();
        if (err) std::rethrow_exception(err);

        for (TRow& r : mine_rows) s.mine.push_back(std::move(r));
        for (TRow& r : foe_rows)  s.foes.push_back(std::move(r));
    }
    s.valid = true;

    {
        std::string mp = players["map"].as_str();
        std::wstring head = L"5E 对战平台";
        if (!mp.empty()) head = W(mp) + L"   ·   5E 对战平台";
        const Json& sc = players["score"];
        if (sc.is_array() && sc.size() >= 2)
        {
            char b[64];
            snprintf(b, sizeof(b), "   %lld : %lld",
                     (long long)sc.at(0).as_int(), (long long)sc.at(1).as_int());
            head += W(b);
        }
        // 代号已过期、或服务端给的 end_time 在 5 分钟前 —— 都不是正在打的局
        const int64_t ended = players["end_time"].as_int();
        const bool finished = !code_fresh || (ended > 0 && now_unix() - ended > 300);
        if (finished) head += L"   （已结束）";
        s.headline = head;
    }

    {
        char b[180];
        snprintf(b, sizeof(b), "%s %s   ·   赛季 %s   ·   双方各 %d 人",
                 code_fresh ? "对局" : "最近一局",
                 code.c_str(), season.empty() ? "?" : season.c_str(),
                 (int)s.mine.size());
        s.season_line = W(b);
    }

    s.source = "5E 网关";
    LOGI("5E 侧数据就绪：code=%s 己方=%d 对方=%d",
         code.c_str(), (int)s.mine.size(), (int)s.foes.size());
    return s;
}

// ===========================================================================
//  封禁
// ===========================================================================

void App::attach_bans(Snap& s)
{
    std::vector<std::string> ids;
    auto collect = [&](const std::vector<TRow>& rows) {
        for (const TRow& r : rows)
        {
            // 完美侧 uuid 就是 SteamID64；5E 侧 uuid 是平台内部格式，
            // 用 match_detail 带出的 steam.steamId（没有则跳过该行）
            if (!r.steamid64.empty() && is_steamid64(r.steamid64))
                ids.push_back(r.steamid64);
            else if (is_steamid64(r.uuid))
                ids.push_back(r.uuid);
        }
    };
    collect(s.mine);
    collect(s.foes);

    if (ids.empty())
    {
        LOGD("封禁查询跳过：没有 SteamID64 形状的身份");
        return;
    }

    BanQueryResult q = query_bans(ids);
    if (!q.ok)
    {
        LOGW("封禁查询失败（静默降级）：%s", q.error.c_str());
        return;
    }

    s.bans    = q.records;
    s.bans_ok = true;

    auto apply = [&](std::vector<TRow>& rows) {
        for (TRow& r : rows)
        {
            const std::string& key = (!r.steamid64.empty() && is_steamid64(r.steamid64))
                                     ? r.steamid64 : r.uuid;
            auto it = q.records.find(key);
            if (it == q.records.end()) continue;

            const BanRecord& b = it->second;
            r.ban_ok  = true;
            r.ban_pac = b.is_pac();
            r.cells[1] = b.badge().empty() ? (b.is_pac() ? L"⛔ 作弊" : L"⚠ 违规")
                                           : W(b.badge());
            r.ban = W(b.summary());
        }
    };
    apply(s.mine);
    apply(s.foes);

    LOGI("封禁查询：发出 %d 个 id，命中 %d 条", q.queried, q.banned);
}

// ===========================================================================
//  入口
// ===========================================================================

Snap App::build()
{
    Snap s;
    ClientState cs = client_running();

    // 进程状态行
    {
        std::wstring p;
        if (cs.five_e)  p += L"5E 客户端运行中";
        if (cs.perfect) p += (p.empty() ? L"" : L"   ·   ") + std::wstring(L"完美客户端运行中");
        if (cs.cs2)     p += (p.empty() ? L"" : L"   ·   ") + std::wstring(L"CS2 运行中");
        if (p.empty())  p = L"未检测到平台客户端";
        s.procs = p;
    }

    // 5E 优先：客户端在跑就说明用户在用 5E
    if (cs.five_e)
    {
        s = build_5e();
        std::wstring p = L"5E 客户端运行中";
        if (cs.perfect) p += L"   ·   完美客户端运行中";
        if (cs.cs2)     p += L"   ·   CS2 运行中";
        s.procs = p;
    }

    if (!s.valid)
    {
        Snap p = build_pw();
        p.procs = s.procs;
        if (!s.status.empty() && p.status_kind != 0)
            p.err = p.err.empty() ? s.err : (p.err + " / " + s.err);
        s = p;
    }

    // 状态文案按实际数据来源写 —— 5E 客户端在跑但没走通时会回落到完美侧，
    // 之前按 tried_5e 写死「5E 通路正常」，出现过完美数据配 5E 文案的样子
    if (s.valid)
    {
        s.status = s.mode == "5e" ? L"5E 通路正常" : L"完美通路正常";
        s.status_kind = 0;
    }
    else if (s.status_kind == 0)
    {
        s.status_kind = 1;
    }

    attach_bans(s);
    return s;
}

// ===========================================================================
//  线程
// ===========================================================================

void App::work()
{
    Snap s;
    try
    {
        s = build();
    }
    catch (const std::exception& e)
    {
        s.status      = W(e.what());
        s.status_kind = 2;
        s.err         = e.what();
        LOGE("刷新线程抛异常：%s", e.what());
    }
    catch (...)
    {
        s.status      = L"刷新时发生未知错误";
        s.status_kind = 2;
        s.err         = "unknown exception";
        LOGE("刷新线程抛未知异常");
    }

    s.at = now_unix_ms();

    {
        std::lock_guard<std::mutex> lk(mu_);
        incoming_     = std::move(s);
        has_incoming_ = true;
    }

    busy_ = false;
    PostMessageW(hwnd_, WM_DATA, 0, 0);
}

void App::on_incoming()
{
    {
        std::lock_guard<std::mutex> lk(mu_);
        if (!has_incoming_) return;
        snap_ = std::move(incoming_);
        has_incoming_ = false;
    }

    if (snap_.valid) fails_ = 0;
    else             ++fails_;

    // 选中行越界就复位
    if (sel_side_ == 0 && sel_row_ >= (int)snap_.mine.size()) { sel_side_ = -1; sel_row_ = -1; }
    if (sel_side_ == 1 && sel_row_ >= (int)snap_.foes.size()) { sel_side_ = -1; sel_row_ = -1; }

    InvalidateRect(hwnd_, nullptr, FALSE);
}

// ---------------------------------------------------------------------------
}  // namespace ui
}  // namespace csbox
