// CS Box C++ 版 · 完美接口层真机对拍
//
// 与 Python 版 pwapi.py 的结果逐项比对。没有本地凭据时只跑离线段。

#include "../src/base.h"
#include "../src/json.h"
#include "../src/pwapi.h"
#include "../src/wmcred.h"

#include <windows.h>

#include <cstdio>
#include <string>

using namespace csbox;

static int g_pass = 0;
static int g_fail = 0;

static void ok(bool cond, const char* name, const std::string& extra = "")
{
    if (cond) { ++g_pass; printf("  [OK]   %s", name); }
    else      { ++g_fail; printf("  [FAIL] %s", name); }
    if (!extra.empty()) printf("  %s", extra.c_str());
    printf("\n");
}

static void note(const char* name, const std::string& extra)
{
    printf("  [ -- ] %s  %s\n", name, extra.c_str());
}

int wmain()
{
    SetConsoleOutputCP(CP_UTF8);
    log_init(true);

    printf("================================================================\n");
    printf(" CS Box C++ · 完美接口层真机对拍\n");
    printf("================================================================\n");

    // ---------------------------------------------------------- 离线
    printf("\n[1] 离线：行转换与平均\n");
    {
        Json rec = Json::object();
        rec["match"]      = Json("9209055209740665228");
        rec["match_name"] = Json("天梯绿色对局");
        Json mobj = Json::object();
        mobj["name_en"] = Json("de_mirage");
        mobj["name_cn"] = Json("荒漠迷城");
        rec["map"]        = mobj;
        rec["is_win"]     = Json(static_cast<int64_t>(1));
        rec["rating"]     = Json(1.24);
        rec["rws"]        = Json(12.5);
        rec["adpr"]       = Json(88.3);
        rec["kill"]       = Json(static_cast<int64_t>(21));
        rec["death"]      = Json(static_cast<int64_t>(15));
        rec["assist"]     = Json(static_cast<int64_t>(7));
        Json sc = Json::object();
        sc["timestamp"] = Json("1787277246");
        sc["score"]     = Json("1920");
        sc["season"]    = Json("S25");
        rec["score"] = sc;

        Json row = game_row(rec);
        ok(row["match_id"].as_str() == "9209055209740665228", "match 键提取 id");
        ok(row["map"].as_str() == "de_mirage", "地图取 map.name_en");
        ok(row["mode"].as_str() == "天梯绿色对局", "模式名另存");
        ok(row["win"].as_bool(), "胜负判定");
        ok(row["rating"].as_double() > 1.23 && row["rating"].as_double() < 1.25, "rating 提取");
        ok(row["date"].as_int(0) == 1787277246LL, "score.timestamp 取时间",
           format("%lld", (long long)row["date"].as_int(0)));
        ok(row["score"].as_double() == 1920.0, "段位分");
        ok(row["season"].as_str() == "S25", "赛季");

        // 数字被写成字符串也要吃
        Json rec2 = Json::object();
        rec2["rating"] = Json("0.98");
        Json sc2 = Json::object();
        sc2["timestamp"] = Json("1787000000");
        rec2["score"] = sc2;
        Json row2 = game_row(rec2);
        ok(row2["rating"].as_double() > 0.97, "字符串型 rating 被容忍");
        ok(row2["date"].as_int(0) == 1787000000LL, "秒级时间戳不被二次除");

        // 顶层 date 是时间段字符串、没有 score.timestamp 时，回退解析 create_time
        Json rec3 = Json::object();
        rec3["date"]        = Json("2026-09-25 15:49 - 16:21");
        rec3["create_time"] = Json("2026-09-25 16:21:59.549");
        Json row3 = game_row(rec3);
        ok(row3["date"].as_int(0) > 1787000000LL, "回退解析 create_time",
           format("%lld", (long long)row3["date"].as_int(0)));

        Json rows = Json::array();
        Json r1 = Json::object();
        r1["rws"] = Json(10.0);
        rows.push_back(r1);
        Json r2 = Json::object();
        r2["rws"] = Json(20.0);
        rows.push_back(r2);
        ok(avg_of(rows, "rws").as_double() == 15.0, "平均值计算");

        Json empty = Json::array();
        ok(avg_of(empty, "rws").is_null(), "空数组平均返回 null");
    }

    // ---------------------------------------------------------- 凭据
    printf("\n[2] 凭据\n");
    {
        // 走业务层同一个入口：缺失 / 过期 / 换号时它会自动从客户端缓存重扫
        std::string why;
        Credentials probed = ensure_credentials(&why);
        if (!probed.valid() && !why.empty()) note("自动抓取登录态", why);
    }
    Credentials c = load_credentials();
    std::string acc = detect_active_account();
    if (!c.valid())
    {
        note("无本地完美凭据", "跳过所有联网段（先在完美客户端登录一次即可）");
        printf("\n================================================================\n");
        printf(" PASS %d · FAIL %d\n", g_pass, g_fail);
        printf("================================================================\n");
        return g_fail == 0 ? 0 : 1;
    }

    note("凭据账号", c.steamid.empty() ? acc : c.steamid);
    note("本地账号", acc.empty() ? "(未检出)" : acc);
    ok(!c.access_token.empty(), "access_token 存在");

    // ---------------------------------------------------------- 赛季
    printf("\n[3] 赛季\n");
    std::string season = current_season(c);
    note("当前赛季", season.empty() ? "(未取到)" : season);
    ok(!season.empty(), "当前赛季能取到");

    // ---------------------------------------------------------- 列表
    printf("\n[4] 最近对局\n");
    std::string uid = c.steamid.empty() ? acc : c.steamid;
    Json ml = match_list(uid, 1, 5, c);
    int64_t total = ml["total"].as_int(0);
    note("match-list total", std::to_string(total));
    note("total_page", std::to_string(ml["total_page"].as_int(0)));
    ok(total > 0, "match-list 有数据");

    Json list = ml["list"];
    ok(list.is_array() && list.size() > 0, "list 非空",
       format("size=%zu", list.is_array() ? list.size() : 0));

    if (list.is_array() && list.size() > 0)
    {
        Json row = game_row(list.at(0));
        note("最近一把", format("%s · %s · rating=%.3f · %s",
                                row["match_id"].as_str().c_str(),
                                row["map"].as_str().c_str(),
                                row["rating"].as_double(),
                                row["date"].as_int(0) > 0 ? fmt_local(row["date"].as_int(0)).c_str() : "(无时间)"));
        ok(row["rating"].as_double() != 0.0, "首场 rating 非零");
        ok(row["date"].as_int(0) > 1700000000LL, "首场时间合理");
    }

    // 去掉 game_types 应当退化（total 变 0）
    Json ml_nogt = match_list(uid, 1, 5, c, "-1");
    note("传非天梯 game_types 的 total", std::to_string(ml_nogt["total"].as_int(0)));

    // ---------------------------------------------------------- 汇总
    printf("\n[5] 玩家汇总（最近 10 把）\n");
    Json sum = player_summary(uid, 10, c);
    note("最近 10 把条数", std::to_string(sum["count"].as_int(0)));
    if (!sum["rt"].is_null())   note("平均 RT", format("%.3f", sum["rt"].as_double()));
    if (!sum["rws"].is_null())  note("平均 RWS", format("%.2f", sum["rws"].as_double()));
    if (!sum["adpr"].is_null()) note("平均 ADPR", format("%.2f", sum["adpr"].as_double()));
    note("当前分 score", format("%.0f", sum["score"].as_double()));
    note("当前赛季", sum["season"].as_str());
    ok(sum["count"].as_int(0) > 0, "汇总拿到对局");

    // ---------------------------------------------------------- 峰值
    printf("\n[6] 历史最高分（翻 match-list）\n");
    Json peak = peak_from_matches(uid, 6, 100, c);
    note("峰值", format("%.0f · %s · 翻了 %lld 页",
                        peak["peak"].as_double(),
                        peak["season"].as_str().c_str(),
                        (long long)peak["pages"].as_int(0)));
    ok(peak["peak"].as_double() > 0, "能算出峰值");
    ok(peak["peak"].as_double() >= sum["score"].as_double(),
       "峰值 >= 当前分（关键不变式）");

    // ---------------------------------------------------------- 详情
    printf("\n[7] 逐场详情\n");
    if (list.is_array() && list.size() > 0)
    {
        std::string mid = list.at(0)["match"].as_str();
        if (mid.empty()) mid = list.at(0).get("score.match").as_str();
        note("取 match_id", mid);
        if (!mid.empty())
        {
            Json d = match_detail(mid, c, 60.0);
            bool has_base = d.has("baseInfo");
            ok(has_base, "detail 里有 baseInfo",
               format("keys=%zu", d.is_object() ? d.items().size() : 0));
            if (has_base)
            {
                note("baseInfo 地图", d.get("baseInfo.map").as_str());
                note("baseInfo 比分", format("%s : %s",
                     d.get("baseInfo.t_score").as_str().c_str(),
                     d.get("baseInfo.ct_score").as_str().c_str()));
            }
            const Json& tp = d["Tplayers"];
            const Json& ctp = d["CTplayers"];
            if (tp.is_array())  note("T 方人数", std::to_string(tp.size()));
            if (ctp.is_array()) note("CT 方人数", std::to_string(ctp.size()));
        }
    }

    // ---------------------------------------------------------- 已结算
    printf("\n[8] 已结算 id 列表\n");
    Json ids = settled_match_ids(uid, 10, c);
    ok(ids.is_array() && ids.size() > 0, "拿到已结算 id",
       format("n=%zu", ids.is_array() ? ids.size() : 0));

    // ---------------------------------------------------------- 当前对局
    printf("\n[9] 当前对局信号（本地缓存）\n");
    Json live = local_live_match(900.0);
    std::string lmid = live["match_id"].as_str();
    note("match_id", lmid.empty() ? "(无进行中的对局)" : lmid);
    if (!lmid.empty())
    {
        note("来源", live["source"].as_str());
        note("地图", live["map"].as_str());
        if (!live["age"].is_null()) note("距今", format("%.0f 秒", live["age"].as_double()));
    }
    ok(true, "local_live_match 不抛异常");

    // ---------------------------------------------------------- 信封
    printf("\n[10] 信封解密实战\n");
    {
        ApiResult r = api_get(std::string(PW_BASE_MATCH) + "/user-info/season-list",
                              { { "access_token", c.access_token },
                                { "uid", c.steamid },
                                { "page", "1" }, { "page_size", "999" } },
                              c);
        ok(r.ok, "season-list 能取到", r.error);
        if (r.ok)
        {
            note("返回形态", r.data.is_array() ? "数组" : (r.data.is_object() ? "对象" : "其它"));
            const Json& lst = r.data.is_object() ? r.data["list"] : r.data;
            if (lst.is_array() && lst.size() > 0)
            {
                note("赛季条数", std::to_string(lst.size()));
                note("最新一条", format("%s · is_current=%s",
                     lst.at(0)["season"].as_str().c_str(),
                     lst.at(0)["is_current"].as_str().c_str()));
                ok(!lst.at(0)["season"].as_str().empty(), "赛季条目有字段");
            }
        }
    }

    printf("\n================================================================\n");
    printf(" PASS %d · FAIL %d\n", g_pass, g_fail);
    printf("================================================================\n");

    log_close();
    return g_fail == 0 ? 0 : 1;
}
