// CS Box C++ 版 · 对局判定与段位表自检

#include "../src/base.h"
#include "../src/json.h"
#include "../src/levels.h"
#include "../src/matchstate.h"

#include <windows.h>

#include <cstdio>
#include <string>
#include <vector>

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
    printf(" CS Box C++ · 对局判定 + 段位表\n");
    printf("================================================================\n");

    // ---------------------------------------------------------- 段位表
    printf("\n[1] 5E 段位表\n");
    {
        std::string detail;
        ok(levels_selfcheck(detail), "levels_selfcheck", detail);

        // floor lookup：缝隙值不能被误判成最高档
        ok(level_name_by_elo_new(2000.1) == "B++", "2000.1 落在 B++（1 的缝隙）",
           level_name_by_elo_new(2000.1));
        ok(level_name_by_elo_new(1200.5) == "D", "1200.5 落在 D");
        ok(level_name_by_elo_new(0.0) == "D", "0 落在 D");
        ok(level_name_by_elo_new(99999.0) == "S", "超高分落在 S");

        // 偏移换算
        ok(level_name_by_level_id(108, -1.0) == "B+", "level_id 108 - 62 = 46 -> B+");
        ok(level_name_by_level_id(110, -1.0) == "A", "level_id 110 - 62 = 48 -> A");
        ok(level_name_by_level_id(102, -1.0) == "未定级", "102 是无战绩占位");
        ok(level_name_by_level_id(0, -1.0) == "未定级", "0 是无战绩占位");

        // 新表原始 id（match_detail 用，无偏移）
        ok(level_name_by_new_id(46) == "B+", "新表原始 id 46 -> B+");
        ok(level_name_by_new_id(50) == "A++", "新表原始 id 50 -> A++");
        ok(level_name_by_new_id(999) == "ID999", "未知 id 回显");

        // 旧表
        ok(level_name_by_elo_old(2100.0) == "B+", "旧表 2100 -> B+");
        ok(level_name_by_elo_old(100.0) == "N", "旧表 100 -> N");
    }

    // ---------------------------------------------------------- resolve
    printf("\n[2] level_info 解析\n");
    {
        Json li = Json::object();
        li["level_id"]  = Json(static_cast<int64_t>(109));
        li["level_elo"] = Json(1873.15);
        li["rank"]      = Json(static_cast<int64_t>(3));

        Json r = resolve_level(li);
        ok(r["current"].as_str() == "B+", "elo 优先于 id", r["current"].as_str());
        ok(r["current_elo"].as_double() > 1873.0, "elo 透传");
        ok(r["rank"].as_int(0) == 3, "rank 透传");

        Json li2 = Json::object();
        li2["level_name"] = Json("精英A+");
        Json r2 = resolve_level(li2);
        ok(r2["current"].as_str() == "精英A+", "服务端 level_name 优先");

        // 生涯峰值倒挂保护
        Json career = Json::object();
        Json cd = Json::object();
        cd["elo_9"]       = Json(2269.08);
        cd["best_season"] = Json("2025s5");
        cd["match_total"] = Json(static_cast<int64_t>(312));
        career["career_data"] = cd;

        Json pk = peak_from_career(career, 2301.1);
        ok(pk["peak_elo"].as_double() > 2301.0, "生涯峰值不低于当前值（防倒挂）",
           format("%.2f", pk["peak_elo"].as_double()));
        ok(pk["peak"].as_str() == "A++", "2301.1 -> A++", pk["peak"].as_str());
        ok(!pk["estimated"].as_bool(), "生涯接口的值标记为非推算");
        note("best_season", pk["best_season"].as_str());

        // 多场取最大
        std::vector<Json> ms;
        Json m1 = Json::object();
        Json l1 = Json::object();
        l1["level_id"]  = Json(static_cast<int64_t>(108));
        l1["level_elo"] = Json(1751.0);
        m1["level_info"] = l1;
        ms.push_back(m1);
        Json m2 = Json::object();
        Json l2 = Json::object();
        l2["level_id"]  = Json(static_cast<int64_t>(110));
        l2["level_elo"] = Json(2001.0);
        m2["level_info"] = l2;
        ms.push_back(m2);

        Json mp = levels_peak_from_matches(ms);
        ok(mp["peak_elo"].as_double() == 2001.0, "多场取最大 elo");
        ok(mp["peak"].as_str() == "A", "2001 -> A", mp["peak"].as_str());

        Json cur = levels_current_from_matches(ms);
        ok(cur["current"].as_str() == "B+", "当前取首条 -> B+", cur["current"].as_str());

        // 无 level_id 但有 elo：仍判未定级（与 Python 版 levels.name_by_level_id 一致）
        Json m3 = Json::object();
        Json l3 = Json::object();
        l3["level_elo"] = Json(1751.0);
        m3["level_info"] = l3;
        std::vector<Json> only_elo{m3};
        ok(levels_current_from_matches(only_elo)["current"].as_str() == "未定级",
           "只有 elo 没有 level_id -> 未定级（与 Python 基线一致）");
    }

    // ---------------------------------------------------------- 进程
    printf("\n[3] 进程检测\n");
    {
        std::vector<ProcInfo> procs = list_processes();
        note("进程总数", std::to_string(procs.size()));
        ok(procs.size() > 0, "能枚举到进程");

        // 至少要能看到自己
        bool saw_self = false;
        uint32_t me = GetCurrentProcessId();
        for (const ProcInfo& p : procs)
            if (p.pid == me) saw_self = true;
        ok(saw_self, "枚举结果里有本进程");

        // 特征串匹配
        ok(proc_name_contains("5EClient.exe", "5eclient"), "大小写不敏感匹配");
        ok(proc_name_contains("5eclient.exe", "5eclient"), "全小写匹配");
        ok(!proc_name_contains("notepad.exe", "5eclient"), "无关进程不匹配");
        ok(proc_name_contains("完美世界竞技平台.exe", "完美世界竞技平台"), "中文名匹配");

        ClientState s = client_running();
        std::string detail;
        matchstate_selfcheck(detail);
        note("客户端状态", detail);
        note("5E 进程", s.five_e ? s.five_e_procs[0] : "(未运行)");
        note("完美进程", s.perfect ? s.perfect_procs[0] : "(未运行)");
        note("游戏进程", s.cs2 ? s.game_proc : "(未运行)");
        ok(true, "client_running 不抛异常");

        // 代号时间戳
        int64_t t = match_code_time("g161-20260917220211436713595");
        ok(t > 0, "代号内嵌时间戳能解析", fmt_local(t));
        ok(fmt_local(t).find("2026-09-17") == 0, "解析结果日期正确", fmt_local(t));
        ok(match_code_time("") == 0, "空代号返回 0");
        ok(match_code_time("nodeash") == 0, "无连字符返回 0");
        ok(match_code_time("g161-abc") == 0, "非法字符返回 0");

        // 新鲜度
        ok(!match_code_fresh("g161-20260917220211436713595", 3600), "旧代号判为不新鲜");
        std::string today = format("g161-%s00000000000", fmt_date(now_unix()).substr(0, 4).c_str());
        (void)today;
        note("新鲜度阈值", "14400 秒（4 小时）");

        // 快照
        MatchSnapshot snap = snapshot();
        Json sj = snap.to_json();
        note("快照 in_match", sj["in_match"].as_bool() ? "true" : "false");
        note("快照 reason", sj["reason"].as_str());
        ok(sj.has("clients") && sj.has("reason"), "快照 JSON 结构完整");
    }

    printf("\n================================================================\n");
    printf(" PASS %d · FAIL %d\n", g_pass, g_fail);
    printf("================================================================\n");

    log_close();
    return g_fail == 0 ? 0 : 1;
}
