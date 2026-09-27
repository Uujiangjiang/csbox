#include "levels.h"

#include <cstdio>

#include "base.h"

namespace csbox {

// ------------------------------------------------------------------ 表

// 旧表：从 bundle 提取的 {level_name, elo, level_id, remark}
const LevelRow LEVELS_OLD[19] = {
    { 19, "S+", 3000.0, 0, "3000+" },
    { 18, "S",  2800.0, 0, "2800-2999" },
    { 17, "A+", 2600.0, 0, "2600-2799" },
    { 16, "A",  2400.0, 0, "2400-2599" },
    { 15, "A-", 2200.0, 0, "2200-2399" },
    { 14, "B+", 2000.0, 0, "2000-2199" },
    { 13, "B",  1850.0, 0, "1850-1999" },
    { 12, "B-", 1700.0, 0, "1700-1849" },
    { 11, "C+", 1600.0, 0, "1600-1699" },
    { 10, "C",  1500.0, 0, "1500-1599" },
    {  9, "C-", 1400.0, 0, "1400-1499" },
    {  8, "D+", 1300.0, 0, "1300-1399" },
    {  7, "D",  1200.0, 0, "1200-1299" },
    {  6, "D-", 1100.0, 0, "1100-1199" },
    {  5, "E+", 1000.0, 0, "1000-1099" },
    {  4, "E",   900.0, 0, "900-999" },
    {  3, "E-",  800.0, 0, "800-899" },
    {  2, "R",   700.0, 0, "700-799" },
    {  1, "N",     1.0, 0, "0-699" },
};

// 新表（2025 版）：{levelId, label, min, max}
const LevelRow LEVELS_NEW[11] = {
    { 41, "D",   0.0,    1200.0, "" },
    { 42, "C",   1201.0, 1350.0, "" },
    { 43, "C+",  1351.0, 1500.0, "" },
    { 44, "C++", 1501.0, 1600.0, "" },
    { 45, "B",   1601.0, 1750.0, "" },
    { 46, "B+",  1751.0, 1900.0, "" },
    { 47, "B++", 1901.0, 2000.0, "" },
    { 48, "A",   2001.0, 2150.0, "" },
    { 49, "A+",  2151.0, 2300.0, "" },
    { 50, "A++", 2301.0, 2400.0, "" },
    { 51, "S",   2401.0, 9999.0, "" },
};

// ------------------------------------------------------------------ 查表

std::string level_name_by_elo_new(double elo)
{
    const char* best = LEVELS_NEW[0].label;
    for (const LevelRow& r : LEVELS_NEW)
        if (elo >= r.lo) best = r.label;
    return best;
}

std::string level_name_by_elo_old(double elo)
{
    // ★ 必须按 elo 升序遍历再取最后一个命中的：LEVELS_OLD 是按 elo **降序**
    //   写的（S+ 3000 在最前），直接顺序扫会把 best 一路压到最低档 "N"。
    //   pwapi 那边的 Python 版本同样是先 sorted(key=elo) 再 floor lookup。
    double best_floor = -1.0;
    const char* best = "N";
    for (const LevelRow& r : LEVELS_OLD)
    {
        if (elo >= r.lo && r.lo > best_floor)
        {
            best_floor = r.lo;
            best = r.label;
        }
    }
    return best;
}

std::string level_name_by_new_id(int level_id)
{
    for (const LevelRow& r : LEVELS_NEW)
        if (r.level_id == level_id) return r.label;
    return format("ID%d", level_id);
}

std::string level_name_by_level_id(int level_id, double elo)
{
    if (level_id == 0 || level_id == 102) return "未定级";

    // 有 elo 就用 elo 区间查表 —— 唯一自洽的方式
    if (elo > 0.0) return level_name_by_elo_new(elo);

    int mapped = level_id - LEVELS_ID_OFFSET;
    for (const LevelRow& r : LEVELS_NEW)
        if (r.level_id == mapped) return r.label;

    return format("ID%d", level_id);
}

// ------------------------------------------------------------------ 解析

Json resolve_level(const Json& level_info)
{
    int    lid   = static_cast<int>(level_info["level_id"].as_int(0));
    double elo   = level_info["level_elo"].as_double(0.0);
    std::string srv = trim(level_info["level_name"].as_str());

    std::string current = srv.empty()
                        ? level_name_by_level_id(lid, elo > 0.0 ? elo : -1.0)
                        : srv;

    Json out = Json::object();
    out["current"]        = Json(current);
    out["current_id"]     = Json(static_cast<int64_t>(lid));
    out["current_elo"]    = Json(elo);
    out["rank"]           = Json(level_info["rank"].as_int(0));
    out["origin_rank"]    = Json(level_info["origin_rank"].as_int(0));
    out["peak_elo"]       = Json(elo);
    out["peak_estimated"] = Json(true);
    return out;
}

Json levels_peak_from_matches(const std::vector<Json>& matches)
{
    double best_elo = 0.0;
    int    best_lid = 0;

    for (const Json& m : matches)
    {
        const Json& li = m["level_info"];
        double e = li["level_elo"].as_double(0.0);
        if (e > best_elo) best_elo = e;

        int lid = static_cast<int>(li["level_id"].as_int(0));
        if (lid > best_lid) best_lid = lid;
    }

    Json out = Json::object();
    if (best_elo <= 0.0)
    {
        out["peak"]      = Json("未知");
        out["peak_elo"]  = Json(0.0);
        out["estimated"] = Json(true);
        return out;
    }

    out["peak"]      = Json(level_name_by_elo_new(best_elo));
    out["peak_elo"]  = Json(best_elo);
    out["estimated"] = Json(true);   // 服务端未提供权威的赛季最高段位
    return out;
}

Json peak_from_career(const Json& career, double current_elo)
{
    // ★ elo_9 是模式 9（5E 排位）的生涯峰值，真实但**更新滞后** —— 实测出现过
    //   生涯峰值低于本场 origin_elo 的倒挂，所以要和当前值取 max。
    //   level_id_9 不能用：出现过 26 这种既不在新表(41..51)也不在旧表(0..19)的
    //   旧赛季遗留编码。
    const Json& cd = career["career_data"];
    double elo = cd["elo_9"].as_double(0.0);
    if (elo < current_elo) elo = current_elo;

    Json out = Json::object();
    if (elo <= 0.0)
    {
        out["peak"]      = Json("未知");
        out["peak_elo"]  = Json(0.0);
        out["estimated"] = Json(true);
        return out;
    }

    out["peak"]          = Json(level_name_by_elo_new(elo));
    out["peak_elo"]      = Json(elo);
    out["estimated"]     = Json(false);   // 生涯接口给的权威值，非推算
    out["best_season"]   = Json(cd["best_season"].as_str());
    out["match_total"]   = Json(cd["match_total"].as_int(0));
    out["career_rating"] = Json(cd["rating"].as_double(0.0));
    return out;
}

Json levels_current_from_matches(const std::vector<Json>& matches)
{
    if (matches.empty())
    {
        Json out = Json::object();
        out["current"]     = Json("未知");
        out["current_elo"] = Json(0.0);
        out["rank"]        = Json(static_cast<int64_t>(0));
        return out;
    }
    return resolve_level(matches[0]["level_info"]);
}

// ------------------------------------------------------------------ 自检

bool levels_selfcheck(std::string& detail)
{
    struct Case { double elo; const char* want; };
    static const Case cases[] = {
        { 1751.0, "B+" }, { 1901.0, "B++" }, { 2001.0, "A" },
        { 1501.0, "C++" }, { 2401.0, "S" }, { 500.0, "D" },
    };

    int bad = 0;
    for (const Case& c : cases)
    {
        std::string got = level_name_by_elo_new(c.elo);
        if (got != c.want) ++bad;
    }

    // level_id 108/109/110 → B+/B++/A
    struct Case2 { int lid; double elo; const char* want; };
    static const Case2 cases2[] = {
        { 108, 1751.0, "B+" }, { 109, 1901.0, "B++" }, { 110, 2001.0, "A" },
    };
    for (const Case2& c : cases2)
    {
        std::string got = level_name_by_level_id(c.lid, c.elo);
        if (got != c.want) ++bad;
    }

    if (level_name_by_level_id(102) != "未定级") ++bad;

    detail = format("6 组 elo 区间 + 3 组 level_id 偏移 + 102 占位 · %s",
                    bad == 0 ? "全部通过" : format("有 %d 处不符", bad).c_str());
    return bad == 0;
}

} // namespace csbox
