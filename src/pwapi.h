// CS Box C++ 版 · 完美世界数据接口层
//
// 全部走 https://pwaweblogin.wmpvp.com，靠 wmcred 里缓存的登录态（access_token
// 明文放 query，Pwa-Jt 放请求头）。这一层不碰本地数据库 —— 按 m01738 的架构
// 规矩，业务数据一律服务端取，本地只用来推断"当前是哪个账号"。
//
// 响应有两种形态：
//   {code:0, data:{...}}                   直接可用
//   {code:0, data:{t:1234567, e:"base64"}}  AES-256-ECB 信封，用 str(t)+固定 key 解
// 统一由 unwrap() 处理。

#pragma once

#include <cstdint>
#include <map>
#include <string>
#include <vector>

#include "http.h"
#include "json.h"
#include "wmcred.h"

namespace csbox {

// ------------------------------------------------------------------ 常量

extern const char* PW_BASE_MATCH;      // https://pwaweblogin.wmpvp.com
extern const char* PW_BASE_EXPORTS;    // https://esports.wanmei.com
extern const char* PW_GAME_TYPES;      // "42, 12" —— 不带这个 match-list 的 total 恒为 0
extern const char* PW_REFERER;         // https://client.wmpvp.com

// ------------------------------------------------------------------ 结果

struct ApiResult
{
    bool        ok = false;
    int         code = 0;
    std::string msg;
    Json        data;       // unwrap 之后的业务数据
    std::string error;      // 网络层或解析层错误

    bool has_data() const { return ok && !data.is_null(); }
};

// ------------------------------------------------------------------ 底层

// 按 pwapi.py 的 _headers 组请求头
Headers pw_headers(const Credentials& c);

// AES-256-ECB 信封解密：key = ENVELOPE_KEY(26 字节) + t 的 6 位十进制文本
Json decrypt_envelope(const std::string& t, const std::string& e);

// GET 一个接口并 unwrap。url 用完整地址。
ApiResult api_get(const std::string& url,
                  const std::vector<std::pair<std::string, std::string>>& params,
                  const Credentials& c,
                  int timeout_ms = 20000);

// 对已经拿到手的外层对象做 code 检查 + 信封解密
ApiResult unwrap(const Json& outer);

// ------------------------------------------------------------------ 接口

// 赛季列表；is_current=="1" 的那条是当前赛季
Json season_list(const Credentials& c);

// 当前赛季代号，如 "S25"。取不到返回空串。
std::string current_season(const Credentials& c);

// 任意玩家最近的对局列表。返回 {total, total_page, list[], page, page_size}
// game_types 传空则用 PW_GAME_TYPES
Json match_list(const std::string& uid, int page, int page_size,
                const Credentials& c, const std::string& game_types = "");

// 最近 n 把（含 45 秒本地缓存）
Json recent_matches(const std::string& uid, int n, const Credentials& c);

// 逐场详情。免签名免 token，任意 match_id 可查，进行中的也能查（比分是实时快照）。
Json match_detail(const std::string& match_id, const Credentials& c,
                  double ttl = 3600.0);

// 天梯分（当前赛季）。返回 {score, season, ...}
Json ladder_by_season(const std::string& season, const Credentials& c,
                      const std::string& uid = "");

// 各赛季汇总
Json season_stats_all(const Credentials& c, int limit = 30);

// 翻 match-list 找历史最高分。返回 {peak, season, pages}
Json peak_from_matches(const std::string& uid, int max_pages, int page_size,
                       const Credentials& c);

// 历史峰值粘合层：按 uid 记住见过的最大峰值记录（进程内存活）。
// peak 是 peak_from_matches 的记录形状 {peak, season, peak_s_level,
// peak_s_stars}；新值更大才覆盖，否则原样返回记住的那份。
// 历史最高在语义上只升不降 —— 某个数据源偶发失败（match-list 窗口滑动、
// 单赛季统计请求失败）给出更小值时，界面上的「最高」不再跟着跳。
Json peak_sticky_merge(const std::string& uid, const Json& peak);

// 把一条 match-list 记录压成界面要的行
Json game_row(const Json& rec);

// 某几行某个字段的平均值；无有效值返回 null
Json avg_of(const Json& rows, const std::string& key);

// 单个玩家的汇总：最近 n 把 + 平均 RT + 当前/最高段位
Json player_summary(const std::string& uid, int n, const Credentials& c);

// 最近 n 场已结算的 match_id 列表（用于剔重）
Json settled_match_ids(const std::string& uid, int n, const Credentials& c);

// 当前赛季的平均 RT。逐页翻 match-list，只统计 score.season == season 的行。
// 返回 {rt, matches, wins, season, source}；rt 是 double 或 null（无有效 RT 时）。
Json season_rt(const std::string& uid, const std::string& season,
               const Credentials& c, int max_pages = 3, int page_size = 100);

// 客户端通信缓存里的"当前对局"信号
Json local_live_match(double max_age = 900.0);

// 客户端 IPC 内存缓存里的"本场玩家"—— 进房间/选图时客户端会批量查本场 10 人，
// 响应原样落在 <steamid>.IPC.db 的 IPC_MEMORY_CACHE__prod 表，org 是
// COMMON_GET_QUERY_MATCH_PLAYER_REQ。这一路没有 match_id，只给名单和各自段位分。
// 返回 {uids[], players[], age, source, expire_in, own_index, sid, error}
Json ipc_match_players(double max_age = 3600.0, double memo = 10.0);

// 当前对局的双方名单。match_id 优先级：显式传入 → local_live_match →
// ipc_match_players（无 match_id）→ recent_matches 最新一条（已结算的上一场）。
// 返回 {match_id, base, info, t, ct, raw, live, settled, source, pregame}
Json live_roster(const Credentials& c, int n = 5, const std::string& match_id = "");

// 清掉本地缓存（换账号时用）
void pw_clear_cache();

bool pwapi_selfcheck(std::string& detail);

} // namespace csbox
