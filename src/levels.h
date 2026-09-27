// CS Box C++ 版 · 5E 段位表
//
// 两套表：
//   旧表 OLD_TABLE —— 从 bundle 里挖出来的 {level_id, 名字, elo 下限}，19 档
//   新表 NEW_TABLE —— 2025 版 {levelId 41..51, 名字, min, max}
//
// ★ 换算关系（实测标定）：player_match 里的 level_id = 新表 levelId + 62。
//   所以 108/109/110 对应 46/47/48 即 B+/B++/A。
//   match_detail 的 level_id / origin_level_id **没有**这个偏移，是原始 41..51。
//
// ★ 反查必须用 floor lookup（取最后一个 lo <= elo 的档位），不能用
//   `lo <= elo <= hi` —— 表里相邻档位写成 (0,1200)/(1201,1350) 这种闭区间，
//   中间有 1 的缝隙，实测 elo2=2000.1 会落空并被误判成最高档。

#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "json.h"

namespace csbox {

struct LevelRow
{
    int         level_id = 0;
    const char* label = "";
    double      lo = 0.0;   // 新表是 min，旧表是 elo 下限
    double      hi = 0.0;   // 旧表不用
    const char* remark = ""; // 仅旧表
};

extern const LevelRow LEVELS_OLD[19];
extern const LevelRow LEVELS_NEW[11];

// player_match 的 level_id 与新表 levelId 的偏移
constexpr int LEVELS_ID_OFFSET = 62;

// level_info.max_level 的实测恒定值，判定为占位
constexpr int LEVELS_MAX_SENTINEL = 115;

// 按 elo 查新表段位名（floor lookup）
std::string level_name_by_elo_new(double elo);

// 按 elo 查旧表段位名
std::string level_name_by_elo_old(double elo);

// 按新表原始 id（41..51）查名
std::string level_name_by_new_id(int level_id);

// 由 level_id 推段位名（兜底）。102 和 0 是无战绩账号的占位，判「未定级」。
std::string level_name_by_level_id(int level_id, double elo = -1.0);

// 解析一条 level_info
// 返回 {current, current_id, current_elo, rank, origin_rank, peak_elo, peak_estimated}
Json resolve_level(const Json& level_info);

// 从多场对局的 level_info 推历史最高段位
// 返回 {peak, peak_elo, estimated}
Json levels_peak_from_matches(const std::vector<Json>& matches);

// 从 player_career 的 career_data 读生涯最高段位（权威值）
// 返回 {peak, peak_elo, estimated, best_season, match_total, career_rating}
Json peak_from_career(const Json& career, double current_elo = 0.0);

// 取最近一场（列表首条）的段位作为当前段位
Json levels_current_from_matches(const std::vector<Json>& matches);

bool levels_selfcheck(std::string& detail);

} // namespace csbox
