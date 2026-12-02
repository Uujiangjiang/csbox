// pw_rt_verify.cpp -- 验证「程序里显示的 RT == 完美平台显示的 RT」
//
// 口径事实（实测得出，见 build/rt_diag_out.txt）：
//   match-list 每条同时带 rating 与 pw_rating，取值不同；
//   平台 ladder-info-by-season 的 pw_rating_avg 与按 pw_rating 逐把平均逐位一致。
// 因此本工具把三个层面的值都和平台官方值对拍：
//   1) pwapi::season_rt          -> 界面「赛季RT」列
//   2) pwapi::player_summary.rt  -> 界面「近期RT」列（最近 n 把）
//   3) pwsrc::player_history_api -> 界面 summary.avg_rt / season_rt
#include <windows.h>

#include <cmath>
#include <cstdio>
#include <string>

#include "../src/base.h"
#include "../src/json.h"
#include "../src/pwapi.h"
#include "../src/pwsrc.h"

using namespace csbox;

static int g_bad = 0;

static void want_near(const char* what, double got, double ref, double tol)
{
    double d = std::fabs(got - ref);
    bool ok = d <= tol;
    if (!ok) ++g_bad;
    printf("  %s %-38s 程序=%.4f  平台=%.4f  差=%.4f\n",
           ok ? "[OK]  " : "[FAIL]", what, got, ref, d);
}

int wmain()
{
    SetConsoleOutputCP(CP_UTF8);

    Credentials c = load_credentials();
    if (!c.valid())
    {
        printf("没有可用的完美凭据，跳过\n");
        return 0;
    }
    std::string sid = detect_active_account();
    if (!sid.empty()) c.steamid = sid;
    printf("账号 %s\n", c.steamid.c_str());

    std::string season = current_season(c);
    printf("赛季 %s\n\n", season.c_str());

    // 平台官方标尺（这个接口只认 query 里的 access_token，放请求头会回 1002）
    ApiResult lad = api_get("https://pwaweblogin.wmpvp.com/user-info/ladder-info-by-season",
                            { {"season", season}, {"uid", c.steamid},
                              {"access_token", c.access_token} }, c);
    if (!lad.ok)
    {
        printf("拿不到 ladder 官方值：%s\n", lad.error.c_str());
        return 1;
    }
    double plat_rt = lad.data["pw_rating_avg"].as_double(0.0);
    int64_t plat_n  = lad.data["match_count"].as_int(0);
    printf("平台官方 pw_rating_avg = %.4f（%lld 场）\n\n", plat_rt, (long long)plat_n);

    // 1) 赛季 RT
    printf("[1] season_rt()\n");
    Json srt = season_rt(c.steamid, season, c);
    printf("      rt=%.4f matches=%lld wins=%lld rated=%lld no_rt=%lld\n",
           srt["rt"].as_double(0.0), (long long)srt["matches"].as_int(0),
           (long long)srt["wins"].as_int(0), (long long)srt["rated"].as_int(0),
           (long long)srt["no_rt"].as_int(0));
    want_near("season_rt.rt 应为平台 pw_rating_avg", srt["rt"].as_double(0.0), plat_rt, 0.0001);
    if (srt["matches"].as_int(0) != plat_n)
        printf("  [!!] 场次也不等：程序 %lld vs 平台 %lld\n",
               (long long)srt["matches"].as_int(0), (long long)plat_n);
    else
        printf("  [OK]   场次一致 %lld\n", (long long)plat_n);

    // 2) 近期 RT（最近 n 把）
    printf("\n[2] player_summary(n).rt\n");
    for (int n : {5, 10, 20})
    {
        Json s = player_summary(c.steamid, n, c);
        const Json& rows = s["recent"];
        // 独立复核：直接从 recent 里分别按两个字段求平均
        double a_pw = 0, a_rt = 0; int np = 0, nr = 0;
        for (const Json& r : rows.elems())
        {
            double v = r["pw_rating"].as_double(0.0);
            if (v != 0.0) { a_pw += v; ++np; }
            double w = r["rating"].as_double(0.0);
            if (w != 0.0) { a_rt += w; ++nr; }
        }
        a_pw = np ? a_pw / np : 0.0;
        a_rt = nr ? a_rt / nr : 0.0;
        printf("      n=%d  player_summary.rt=%.4f  手算pw=%.4f  手算rating=%.4f\n",
               n, s["rt"].as_double(0.0), a_pw, a_rt);
        want_near("player_summary.rt 应等于手算 pw 均值", s["rt"].as_double(0.0), a_pw, 0.0001);
    }

    // 3) 数据层
    printf("\n[3] player_history_api()\n");
    Json hist = player_history_api({c.steamid}, 20, c, season);
    if (!hist.has(c.steamid))
    {
        printf("  [!!] 没拿到历史\n");
        ++g_bad;
    }
    else
    {
        const Json& e = hist[c.steamid];
        // 把「最近 n 把」的 avg_rt 与真实明细重算一遍对拍
        double sum = 0; int n = 0;
        for (const Json& g : e["games"].elems())
        {
            double v = g["rt"].as_double(0.0);
            if (v == 0.0) v = g["rating"].as_double(0.0);
            if (v != 0.0) { sum += v; ++n; }
        }
        double manual = n ? sum / n : 0.0;
        printf("      avg_rt=%.4f  games=%d  手算=%.4f  season_rt=%.4f  season_matches=%lld\n",
               e["avg_rt"].as_double(0.0), n, manual, e["season_rt"].as_double(0.0),
               (long long)e["season_matches"].as_int(0));
        want_near("history.avg_rt 应等于明细重算值", e["avg_rt"].as_double(0.0), manual, 0.0005);
        want_near("history.season_rt 应为平台值", e["season_rt"].as_double(0.0), plat_rt, 0.0001);
    }

    printf("\n================================================\n");
    printf(g_bad == 0 ? " 全部一致 —— 程序 RT 与平台 RT 同口径\n"
                      : " 有 %d 处不一致\n", g_bad);
    return g_bad == 0 ? 0 : 1;
}
