// CS Box C++ 版 · 完美数据层/渲染层（pwsrc）测试
//
// 重点不是"能不能跑"，而是钉住三件历史上错过的事：
//   1. 分数段是闭区间扫描，换赛季表后边界值不能串档
//   2. 「当前段位」取服务端直出的 score，不能拿峰值顶替（A≈ 那个 bug）
//   3. ui_rows 的字段名与 5E 侧对齐，界面才能同一套渲染

#include "../src/base.h"
#include "../src/json.h"
#include "../src/pwsrc.h"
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

static void dump_row(const char* tag, const Json& r)
{
    printf("  %s %-18s 当前 %-6s %-5.0f  最高 %-6s %-5.0f%s  最近RT %.3f  赛季 %lld 场%s\n",
           tag,
           r["username"].as_str().c_str(),
           r["current_name"].as_str().c_str(),
           (double)r["current_score"].as_int(0),
           r["peak_name"].as_str().empty() ? "-" : r["peak_name"].as_str().c_str(),
           r["peak_score"].as_double(0.0),
           r["peak"]["estimated"].as_bool(false) ? "≈" : " ",
           r["summary"]["avg_rt"].as_double(0.0),
           (long long)r["summary"]["season_matches"].as_int(0),
           r["peak"]["best_season"].as_str().empty()
               ? "" : ("（峰值来自 " + r["peak"]["best_season"].as_str() + "）").c_str());
}

int wmain(int argc, char** argv)
{
    SetConsoleOutputCP(CP_UTF8);
    log_init(true);

    bool net = true;
    for (int i = 1; i < argc; ++i)
        if (std::string(argv[i]) == "--offline") net = false;

    printf("================================================================\n");
    printf(" CS Box C++ · 完美数据层 / 渲染层\n");
    printf("================================================================\n");

    printf("\n[1] 离线断言（段位 / 契约）\n");
    {
        std::string detail;
        bool okk = pwsrc_selfcheck(detail, false);
        ok(okk, "pwsrc_selfcheck(false)", detail);
    }

    Credentials creds = load_credentials();
    std::string sid = detect_active_account();
    note("当前账号", sid.empty() ? "(未检出)" : sid);
    note("凭据", creds.access_token.empty() ? "(无)" : "有 access_token");

    std::string season_now = current_season(creds);
    if (net && !sid.empty() && !season_now.empty())
    {
        printf("\n[1.5] 单线程基准（对照并发结果）\n");
        // ★ 第一件事就调它：如果这里是好的、后面变成空，那就是被限流了
        {
            pw_clear_cache();
            Json h0 = player_history_api({sid}, 10, creds, season_now);
            note("最早一次 player_history_api", format("人数=%d", (int)h0.items().size()));
        }

        Json sr = season_rt(sid, season_now, creds, 3, 100);
        note("season_rt", format("rt=%s matches=%lld wins=%lld",
                                 sr["rt"].is_null() ? "null"
                                                     : format("%.3f", sr["rt"].as_double()).c_str(),
                                 (long long)sr["matches"].as_int(0),
                                 (long long)sr["wins"].as_int(0)));

        Json pm = peak_from_matches(sid, 12, 20, creds);
        note("peak_from_matches", format("peak=%.0f season=%s pages=%lld",
                                         pm["peak"].as_double(0.0),
                                         pm["season"].as_str().c_str(),
                                         (long long)pm["pages"].as_int(0)));

        // 对照：对**别人**也直接调一次（不走 player_history_api）
        {
            Json ml = match_list("76561199246919683", 1, 20, creds);
            note("别人 match_list", format("total=%lld list=%d",
                                           (long long)ml["total"].as_int(0),
                                           (int)ml["list"].size()));
            Json pm2 = peak_from_matches("76561199246919683", 12, 20, creds);
            note("别人 peak_from_matches", format("peak=%.0f season=%s pages=%lld",
                                                  pm2["peak"].as_double(0.0),
                                                  pm2["season"].as_str().c_str(),
                                                  (long long)pm2["pages"].as_int(0)));
            Json sr2 = season_rt("76561199246919683", season_now, creds, 3, 100);
            note("别人 season_rt", format("rt=%s matches=%lld",
                                          sr2["rt"].is_null() ? "null"
                                                              : format("%.3f", sr2["rt"].as_double()).c_str(),
                                          (long long)sr2["matches"].as_int(0)));

            pw_clear_cache();
            Json h = player_history_api({sid, "76561199246919683"}, 10, creds, season_now);
            note("history 条数", format("%d（传入 2 人）", (int)h.items().size()));
            for (const auto& kv : h.items())
                note(("history[" + kv.first + "]").c_str(),
                     format("games=%d peak_score=%s peak_grade=%s season_rt=%s season_matches=%s",
                            (int)kv.second["games"].size(),
                            kv.second["peak_score"].is_null() ? "null"
                                : format("%.0f", kv.second["peak_score"].as_double(0)).c_str(),
                            kv.second["peak_grade"].is_null() ? "null"
                                : kv.second["peak_grade"].as_str().c_str(),
                            kv.second["season_rt"].is_null() ? "null"
                                : format("%.3f", kv.second["season_rt"].as_double(0)).c_str(),
                            kv.second["season_matches"].is_null() ? "null"
                                : format("%lld", (long long)kv.second["season_matches"].as_int(0)).c_str()));
        }

        pw_clear_cache();   // 清掉，让 [2] 真去联网取一次，好和上面的对照
        note("说明", "上面这两个值若与 [2] 里并发跑出来的不一致，就是并发把请求打爆了");
    }

    if (net && !sid.empty())
    {
        printf("\n[2] 真机：snapshot_api -> ui_rows\n");
        std::string err;
        Json snap;
        bool threw = false;
        try
        {
            snap = snapshot_api("", 10, &err);
        }
        catch (const std::exception& e)
        {
            threw = true;
            note("异常", e.what());
        }

        if (threw)
        {
            note("说明", "当前没有进行中的对局，且兜底也失败 —— 与 Python 版同义");
        }
        else
        {
            note("steamid", snap["steamid"].as_str());
            note("season", snap["season"].as_str());
            note("source", snap["source"].as_str());
            {
                const Json& lv = snap["live"];
                note("live", format("match_id=%s source=%s pregame=%s settled=%s history=%s",
                                    lv["match_id"].as_str().c_str(),
                                    lv["source"].as_str().c_str(),
                                    lv["pregame"].as_bool(false) ? "是" : "否",
                                    lv["settled"].as_bool(false) ? "是" : "否",
                                    lv["history"].as_bool(false) ? "是" : "否"));
            }

            Json rows = ui_rows(snap);
            note("mine / foes", format("%d 人 / %d 人",
                                       (int)rows["mine"].size(), (int)rows["foes"].size()));

            ok(rows["mode"].as_str() == "pw", "ui_rows.mode == pw");
            ok(rows["mine"].size() > 0, "己方非空");
            ok(rows["me"].as_str() == snap["steamid"].as_str(), "me 与快照一致");

            printf("\n  --- 己方 ---\n");
            for (const Json& r : rows["mine"].elems()) dump_row("·", r);
            printf("  --- 对方 ---\n");
            for (const Json& r : rows["foes"].elems()) dump_row("·", r);

            // 契约检查：每一行的关键字段都要在
            bool contract = true;
            std::string miss;
            Json allp = Json::array();
            for (const Json& r : rows["mine"].elems()) allp.push_back(r);
            for (const Json& r : rows["foes"].elems()) allp.push_back(r);
            for (const Json& r : allp.elems())
            {
                for (const char* k : { "uuid", "username", "current_name", "current_score",
                                       "peak_name", "peak_score", "summary", "recent", "peak" })
                {
                    if (!r.has(k)) { contract = false; if (miss.empty()) miss = k; }
                }
            }
            ok(contract, "每行都含 ui_rows 契约字段", miss);

            // 「当前」与「最高」不能是同一个数 —— 这就是当年 A≈ 那个 bug 的守门员
            int same = 0;
            for (const Json& r : allp.elems())
                if (r["current_score"].as_double(0) > 0 &&
                    r["current_score"].as_double(0) == r["peak_score"].as_double(-1))
                    ++same;
            note("当前分 == 峰值 的人数", format("%d / %d", same, (int)allp.size()));
            ok(same < (int)allp.size() || allp.size() == 0,
               "不是所有人都当前==最高");

            note("headline", match_headline(snap));

            // 段位显示不能漏出 A++/B++ 这种服务端原始值
            bool raw_leak = false;
            for (const Json& r : allp.elems())
            {
                std::string cn = r["current_name"].as_str();
                if (cn == "A++" || cn == "B++" || cn == "C++") raw_leak = true;
            }
            ok(!raw_leak, "界面上不出现 A++/B++/C++ 原值");

            // 守门员：历史数据这一路曾经整条丢失（player_summary 的明细键是
            // "recent"，这里却按 "games" 取 -> 全都 continue 掉了），界面上
            // 表现为峰值恒 0、最近 RT 悄悄退回成本场 rating。钉住峰值必须 > 0。
            int zero_peak = 0;
            for (const Json& r : allp.elems())
                if (!(r["peak_score"].as_double(0) > 0)) ++zero_peak;
            note("峰值缺失人数", format("%d / %d", zero_peak, (int)allp.size()));
            ok(zero_peak <= 1, "峰值没有整片丢失（至多 1 人真无历史）");

            int zero_season = 0;
            for (const Json& r : allp.elems())
                if (r["summary"]["season_matches"].as_int(0) <= 0) ++zero_season;
            note("赛季场次缺失人数", format("%d / %d", zero_season, (int)allp.size()));
            ok(zero_season <= 2, "赛季场次基本齐全");
        }
    }
    else if (net)
    {
        printf("\n[2] 跳过（未检出当前账号）\n");
    }

    printf("\n PASS %d · FAIL %d\n", g_pass, g_fail);
    printf("================================================================\n");
    return g_fail ? 1 : 0;
}
