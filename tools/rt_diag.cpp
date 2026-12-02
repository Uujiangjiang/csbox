// CS Box C++ 版 · RT 口径诊断（临时工具）
//
// 目的：把"程序的 RT 与完美平台客户端显示的 RT 不一致"这件事钉死在数据上。
// 打印四组东西：
//   1. ladder-info-by-season 的原始 JSON —— 平台自己算的赛季统计（若有 pw_rating_avg，
//      那就是平台口径的官方答案，可以直接拿来当标尺）
//   2. match-list 第一页原始 JSON —— 看 match-list 到底给了哪些字段（rating / pw_rating /
//      score 是否齐全，game_types 是否漏模式）
//   3. 逐条明细 —— 时间 / 赛季 / rating / pw_rating，肉眼对齐平台显示
//   4. 多种口径的平均值 —— 最近 N 场、整页、按赛季过滤，各自是多少

#include "../src/base.h"
#include "../src/json.h"
#include "../src/pwapi.h"
#include "../src/wmcred.h"

#include <windows.h>

#include <algorithm>
#include <cstdio>
#include <string>
#include <vector>

using namespace csbox;

static std::vector<std::pair<std::string, std::string>> P(
    std::initializer_list<std::pair<const std::string, std::string>> xs)
{
    std::vector<std::pair<std::string, std::string>> v;
    for (const auto& kv : xs) v.emplace_back(kv.first, kv.second);
    return v;
}

static void hr(const char* t)
{
    printf("\n----------------------------------------------------------------\n");
    printf(" %s\n", t);
    printf("----------------------------------------------------------------\n");
}

// 只统计 >0 的值（与现有实现一致）
static void avg_pos(const std::vector<double>& v, const char* label)
{
    double s = 0; int n = 0;
    for (double x : v) if (x > 0) { s += x; ++n; }
    if (n == 0) { printf("  %-28s (无有效值)\n", label); return; }
    printf("  %-28s %.4f   (n=%d)\n", label, s / n, n);
}

int wmain()
{
    SetConsoleOutputCP(CP_UTF8);
    log_init(false);

    Credentials creds = load_credentials();
    printf("access_token: %s\n", creds.access_token.empty() ? "(无)" : "有");
    printf("steamid     : %s\n", creds.steamid.c_str());
    printf("jt          : %s\n", creds.jt.empty() ? "(无)" : "有");

    std::string sid = detect_active_account();
    printf("当前账号     : %s\n", sid.empty() ? "(未检出)" : sid.c_str());
    if (!sid.empty()) creds.steamid = sid;

    if (creds.access_token.empty())
    {
        printf("\n没有 access_token，无法继续。\n");
        return 1;
    }

    // ---------------------------------------------------------------- 赛季
    hr("current_season");
    std::string season = current_season(creds);
    printf("当前赛季: [%s]\n", season.c_str());

    // ---------------------------------------------------------------- ladder
    hr("1) ladder-info-by-season 原始 JSON（平台自己的统计）");
    {
        ApiResult r = api_get("https://pwaweblogin.wmpvp.com/user-info/ladder-info-by-season",
                              P({ {"season", season}, {"uid", creds.steamid} }), creds);
        printf("ok=%d code=%d err=%s\n", r.ok ? 1 : 0, r.code, r.error.c_str());
        printf("%s\n", r.data.dump(2).c_str());
    }

    // ---------------------------------------------------------------- match-list
    hr("2) match-list 第一页原始 JSON（page_size=20）");
    Json ml;
    {
        ApiResult r = api_get("https://pwaweblogin.wmpvp.com/user-info/match-list",
                              P({ {"access_token", creds.access_token},
                                  {"uid", creds.steamid},
                                  {"page", "1"},
                                  {"page_size", "20"},
                                  {"game_types", PW_GAME_TYPES} }), creds);
        printf("ok=%d code=%d err=%s\n", r.ok ? 1 : 0, r.code, r.error.c_str());
        ml = r.data;
        if (ml.is_object())
        {
            printf("total=%lld total_page=%lld page=%lld 本页条数=%d\n",
                   (long long)ml["total"].as_int(0),
                   (long long)ml["total_page"].as_int(0),
                   (long long)ml["page"].as_int(0),
                   (int)ml["list"].size());
            if (ml["list"].size() > 0)
                printf("\n第一条原始 JSON:\n%s\n", ml["list"].at(0).dump(2).c_str());
        }
    }

    // ---------------------------------------------------------------- 逐条
    hr("3) 逐条明细");
    const Json& list = ml["list"];
    printf("%-3s %-20s %-6s %-8s %-8s %-8s %-8s %-6s %-6s\n",
           "#", "create_time/date", "season", "rating", "pw_rating", "rws", "adpr", "is_win", "mode");

    std::vector<double> a_rating, a_pw;
    std::vector<double> s_rating, s_pw;     // 仅本赛季
    int rated0 = 0, pw0 = 0;

    for (size_t i = 0; i < list.size(); ++i)
    {
        const Json& r = list.at(i);
        double rt  = r["rating"].as_double(0.0);
        double pwr = r["pw_rating"].as_double(0.0);
        std::string sn = r.get("score.season").as_str();
        if (sn.empty()) sn = r["season"].as_str();
        std::string ct = r["create_time"].as_str();
        if (ct.empty()) ct = format("%lld", (long long)r.get("score.timestamp").as_int(0));

        printf("%-3d %-20s %-6s %-8.3f %-8.3f %-8.3f %-8.3f %-6lld %s\n",
               (int)i, ct.substr(0, 19).c_str(), sn.c_str(), rt, pwr,
               r["rws"].as_double(0.0), r["adpr"].as_double(0.0),
               (long long)r["is_win"].as_int(-1), r["match_name"].as_str().c_str());

        a_rating.push_back(rt);
        a_pw.push_back(pwr);
        if (rt  == 0.0) ++rated0;
        if (pwr == 0.0) ++pw0;
        if (!season.empty() && sn == season) { s_rating.push_back(rt); s_pw.push_back(pwr); }
    }
    printf("\nrating==0 的条数: %d / %d   pw_rating==0 的条数: %d / %d\n",
           rated0, (int)list.size(), pw0, (int)list.size());

    // ---------------------------------------------------------------- 口径
    hr("4) 各种口径的平均值");
    {
        std::vector<double> r5(a_rating.begin(), a_rating.begin() + std::min<size_t>(5, a_rating.size()));
        std::vector<double> r10(a_rating.begin(), a_rating.begin() + std::min<size_t>(10, a_rating.size()));
        std::vector<double> r20(a_rating.begin(), a_rating.end());

        printf("  原始序列(前8) rating  : ");
        for (size_t i = 0; i < std::min<size_t>(8, a_rating.size()); ++i) printf("%.4f ", a_rating[i]);
        printf("\n  原始序列(前8) pw_rating: ");
        for (size_t i = 0; i < std::min<size_t>(8, a_pw.size()); ++i) printf("%.4f ", a_pw[i]);
        printf("\n\n[rating 字段]\n");
        avg_pos(r5,  "最近 5 场 avg(rating)");
        avg_pos(r10, "最近 10 场 avg(rating)");
        avg_pos(r20, "最近 20 场 avg(rating)");
        avg_pos(s_rating, format("本赛季(%s) avg(rating)", season.c_str()).c_str());

        printf("\n[pw_rating 字段]\n");
        avg_pos(r5,  "最近 5 场 avg(pw_rating)");
        avg_pos(r10, "最近 10 场 avg(pw_rating)");
        avg_pos(r20, "最近 20 场 avg(pw_rating)");
        avg_pos(s_pw, format("本赛季(%s) avg(pw_rating)", season.c_str()).c_str());

        // 本次会话手工之和，用来核对 avg_pos 没出岔子
        {
            double sr2 = 0, sp2 = 0;
            for (double x : s_rating) sr2 += x;
            for (double x : s_pw) sp2 += x;
            printf("\n  核对: 本赛季 n=%d  sum(rating)=%.4f  sum(pw_rating)=%.4f\n",
                   (int)s_rating.size(), sr2, sp2);
        }

        printf("\n[不排除 0 值时的 avg(rating)]\n");
        double s = 0; for (double x : r20) s += x;
        printf("  %-28s %.4f   (n=%d)\n", "最近 20 场(含0)", s / (double)r20.size(), (int)r20.size());
    }

    // ---------------------------------------------------------------- 现有实现
    hr("5) 现有实现给界面的值");
    {
        Json sr = season_rt(creds.steamid, season, creds, 3, 100);
        printf("season_rt(): rt=%s matches=%lld wins=%lld\n",
               sr["rt"].is_null() ? "null" : format("%.4f", sr["rt"].as_double()).c_str(),
               (long long)sr["matches"].as_int(0), (long long)sr["wins"].as_int(0));

        for (int n : {5, 10, 20})
        {
            Json ps = player_summary(creds.steamid, n, creds);
            printf("player_summary(n=%d): avg_rt=%s  count=%lld\n", n,
                   ps["rt"].is_null() ? "null" : format("%.4f", ps["rt"].as_double()).c_str(),
                   (long long)ps["count"].as_int(0));
        }

        // 平台官方赛季统计的标尺
        ApiResult lad = api_get("https://pwaweblogin.wmpvp.com/user-info/ladder-info-by-season",
                                P({ {"season", season}, {"uid", creds.steamid} }), creds);
        double plat_avg = lad.ok ? lad.data["pw_rating_avg"].as_double(0.0) : 0.0;
        double plat_n   = lad.ok ? lad.data["match_count"].as_double(0.0) : 0.0;
        printf("\n平台官方: pw_rating_avg=%.4f  match_count=%lld  pw_rating_avg_change=%.6f\n",
               plat_avg, (long long)plat_n,
               lad.ok ? lad.data["pw_rating_avg_change"].as_double(0.0) : 0.0);

        // 反推：platform_avg * match_count 与 我们的和 差多少
        if (plat_avg > 0 && plat_n > 0)
        {
            double s2 = 0, p2 = 0;
            for (double x : s_rating) s2 += x;
            for (double x : s_pw) p2 += x;
            printf("反推: 平台 %.4f * %lld = %.4f ；我们 sum(rating)=%.4f sum(pw_rating)=%.4f（各比平台少 %lld 场）\n",
                   plat_avg, (long long)plat_n, plat_avg * plat_n, s2, p2,
                   (long long)plat_n - (long long)s_rating.size());
        }

        // 第二页：把本赛季剩下的那 1 场捞出来看
        ApiResult p2 = api_get("https://pwaweblogin.wmpvp.com/user-info/match-list",
                               P({ {"access_token", creds.access_token},
                                   {"uid", creds.steamid},
                                   {"page", "2"},
                                   {"page_size", "20"},
                                   {"game_types", PW_GAME_TYPES} }), creds);
        printf("\n第二页（page=2, size=20）本页 %d 条：\n", (int)p2.data["list"].size());
        double s2r = 0, s2p = 0; int n2 = 0;
        for (size_t i = 0; i < p2.data["list"].size(); ++i)
        {
            const Json& r = p2.data["list"].at(i);
            std::string sn = r.get("score.season").as_str();
            double rt = r["rating"].as_double(0.0), pwr = r["pw_rating"].as_double(0.0);
            printf("  #%-3d %-20s %-6s rating=%.3f pw_rating=%.3f %s\n",
                   (int)i, r["create_time"].as_str().substr(0, 19).c_str(), sn.c_str(),
                   rt, pwr, r["match_name"].as_str().c_str());
            if (sn == season) { s2r += rt; s2p += pwr; ++n2; }
        }
        printf("  第二页本赛季条数=%d  sum(rating)=%.4f sum(pw_rating)=%.4f\n", n2, s2r, s2p);
        if (n2 > 0)
        {
            double t1r = 0, t1p = 0;
            for (double x : s_rating) t1r += x;
            for (double x : s_pw) t1p += x;
            printf("  两页合计 21 场: avg(rating)=%.4f  avg(pw_rating)=%.4f\n",
                   (t1r + s2r) / (double)(s_rating.size() + n2),
                   (t1p + s2p) / (double)(s_pw.size() + n2));
            printf("  平台官方 pw_rating_avg = %.4f\n", plat_avg);
        }

        // 平台总数对比：total 是全部对局（含非天梯？）还是当前模式
        printf("\nmatch-list total=%lld（game_types=%s）\n",
               (long long)ml["total"].as_int(0), PW_GAME_TYPES);
    }

    printf("\n");
    return 0;
}
