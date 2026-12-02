// CS Box C++ 版 · 完美侧数据层 / 渲染层
//
// 对应 Python 版的 pwsrc.py。分三块：
//   1. 段位换算   rank_by_score / grade_display / rank_index / bands_for
//   2. 数据装配   player_history_api / snapshot_api
//   3. 渲染契约   ui_rows —— GUI 只认这个结构，字段名与 5E 侧对齐
//
// 数据一律用 Json 流转（对应 Python 的 dict），GUI 与自检都能直接复用。

#pragma once

#include "json.h"
#include "pwapi.h"
#include "wmcred.h"

#include <string>
#include <vector>

namespace csbox {

// ------------------------------------------------------------------ 段位

// "S25" -> 25；取不到返回 -1。21 赛季起换表。
int season_number(const std::string& season);

struct Band { int lo; int hi; const char* name; };

// 一个赛季该用哪张分数段表（返回的是静态数组，不要释放）
const Band* bands_for(const std::string& season, int& count);

// 段位顺序（低 -> 高），rank_index() 用
extern const char* const RANK_ORDER[];
extern const int RANK_ORDER_N;

// 分数 -> 段位名。闭区间扫描，不是 floor 查表。
//   score<=0 或转换失败 -> "未定级"
//   命中 S 档时：s_level 是 0..3 就映射成 普S/黄金S/钻石S/魔王S；非数字则原样用；
//   没有 s_level 时按 s_stars 分（<10 普S / <25 黄金S / <50 钻石S / 其余 魔王S）；
//   两者都空只返回 "S"，不臆测子级。
std::string rank_by_score(double score,
                          const std::string& season = "",
                          const std::string& s_level = "",
                          int s_stars = -1);

// 服务端的 精英档 用 "A++"/"B++"/"C++" 表示 -> 显示成 "精英A+" 之类
std::string grade_display(const std::string& name);

// RANK_ORDER 里的下标，不在表里返回 -1
int rank_index(const std::string& name);

// "12"/"42" -> 天梯；"51" -> 快速模式；"1" -> 匹配
std::string mode_name(const std::string& mode_id);

// ------------------------------------------------------------------ 数据层

// 每个 uid 的：最近 n 把明细 + 平均 RT/RWS/ADR + 赛季整季 RT + 历史最高段位。
// 内部按 uid 并发（Python 版串行 10 人约 9 秒，并发后 1~2 秒）。
// 无任何对局记录的 uid 会被整条丢弃 —— 与 Python 版一致。
Json player_history_api(const std::vector<std::string>& uids,
                        int n,
                        const Credentials& creds,
                        const std::string& season);

// 完整快照：当前对局双方名单 + 每人历史 + 自己的当前/最高段位。
// 拿不到当前对局时抛 std::runtime_error("API 未返回当前对局")。
Json snapshot_api(const std::string& steamid, int n, std::string* api_err = nullptr);

// ------------------------------------------------------------------ 渲染

// snapshot -> {mode, season, me, mine[], foes[], games[], current, peak, live,
//              card_at, avg_rt, source, api_err}
// mine/foes 每项的字段见 ui_rows 实现，与 5E 侧对齐。
Json ui_rows(const Json& snap);

// 顶部信息条：地图 · 赛季 · 当前阶段
std::string match_headline(const Json& snap);

// ------------------------------------------------------------------ 自检

bool pwsrc_selfcheck(std::string& detail, bool with_net);

} // namespace csbox
