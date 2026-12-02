// api5e.h -- 5E 对战平台网关接口
//
// 两条通路：
//   topcrane  https://gate.5eplay.com/topcrane   —— 直接接受用户 JWT，无签名
//   cranenew  https://gate.5eplay.com/cranenew   —— 必须带 x-ca-* 签名，否则 401 Invalid Key
// 规则：/^g12[1|7]/i.test(match_id) ? topcrane : cranenew
#pragma once

#include <string>
#include <vector>

#include "http.h"
#include "json.h"

namespace csbox
{
extern const char* const FIVE_E_GATE;            // https://gate.5eplay.com
extern const char* const FIVE_E_TOPCRANE;        // {GATE}/topcrane
extern const char* const FIVE_E_CRANE;           // {GATE}/cranenew
extern const char* const FIVE_E_CLIENT_API;      // https://api-client-arena.5eplay.com
extern const char* const FIVE_E_HMAC_SECRET;     // 阿里云网关签名密钥
extern const char* const FIVE_E_CA_KEY;          // "5eplay"
extern const char* const FIVE_E_DEFAULT_SEASON;  // "2026s4"

struct FiveEResult
{
    bool ok = false;
    int status_code = 0;
    std::string message;
    Json data;
    std::string error;

    bool has_data() const { return ok; }
};

// x-ca-signature：签名覆盖完整 pathname（含 /cranenew 前缀）与仅 authorization
// 一项列入 x-ca-signature-headers，服务端据此只校验它。
std::string crane_signature(const std::string& method,
                            const std::string& path_and_query,
                            const std::string& authorization);
Headers crane_headers(const std::string& method,
                      const std::string& path_and_query,
                      const std::string& authorization);

// 带 Authorization: Bearer 的普通 GET（topcrane / client-arena）
FiveEResult five_e_get(const std::string& url, const Headers& query,
                       const std::string& jwt, int timeout_ms = 15000);

// 向 cranenew 发签名 GET。path_and_query 是含网关前缀的完整 pathname。
FiveEResult five_e_signed_get(const std::string& path_and_query,
                              const std::string& jwt, int timeout_ms = 15000);

// ------------------------------------------------------------ 端点
std::vector<Json> five_e_season_list(const std::string& jwt);
std::string five_e_current_season(const std::string& jwt);
Json five_e_player_season(const std::string& uuid, const std::string& season,
                          const std::string& jwt);
// 「最近 5 把」的数据源。服务端固定返回 5 条，count/size/page 全无效。
Json five_e_player_match(const std::string& uuid, const std::string& season,
                         const std::string& jwt);
// 「历史最高段位」的数据源：career_data.elo_9
Json five_e_player_career(const std::string& uuid, const std::string& season,
                          const std::string& jwt);
Json five_e_match_detail(const std::string& match_id, const std::string& season,
                         const std::string& jwt);
Json five_e_user_info(const std::string& jwt);

struct FiveESide
{
    std::string side;              // "group_1" / "group_2" / ""（没认出来）
    std::vector<Json> mine;
    std::vector<Json> foes;
    Json to_json() const;
};

// 把 match_detail 整理成双方各 5 名玩家 + 定位自己所在组。
// my_uid 可选：内存扫描没带出 uuid 时按数字 uid 兜底（JWT 的 uid 与
// match_detail 的 user_data.uid 是同一套编号，实测可对上）。
Json five_e_match_players(const std::string& match_code, const std::string& jwt);
FiveESide five_e_find_my_side(const Json& players, const std::string& my_uuid,
                              const std::string& my_uid = "");

// ------------------------------------------------------------ 派生计算
// 5E 的数值字段大量以字符串返回（"1.69"），统一转 double，失败返回 0.0
double five_e_to_double(const Json& v);
double five_e_avg_rating(const std::vector<Json>& matches);
double five_e_avg_of(const std::vector<Json>& matches, const std::string& field);
Json five_e_summarize(const std::vector<Json>& matches);

// ------------------------------------------------------------ 缓存
void five_e_clear_cache();

bool api5e_selfcheck(std::string& detail);

}  // namespace csbox
