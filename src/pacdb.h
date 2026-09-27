// CS Box C++ 版 · 完美世界封禁查询（PAC）
//
// 走完美公示接口，零凭据：
//   GET https://pvp.wanmei.com/user-info/forbid-info?uid_list=<steam64>[,<steam64>...]
//
// 返回的是**历史**记录 —— 包括早已解封的临时封禁。这一点是刻意的：
// 界面上要展示"这个号曾经因为什么被封过"，而不是"现在是否在封"。
//
// 接口特性（实测）：
//   · 无需 UA / Referer / token / 签名，Access-Control-Allow-Origin: *
//   · 无速率限制（15 次连续请求 2.02 秒）
//   · 一次最多 200 个 id
//   · 接受 SteamID64，也接受 account_id（服务端自动换算）
//   · uid_list 是**唯一**被接受的参数名（试过 14 种变体全部 code:102）
//   · 干净账号返回 data: []，被封返回 data: { "<steam64>": [24 个字段] }

#pragma once

#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace csbox {

// ------------------------------------------------------------------ 类型枚举

// forbid_type 全量枚举（从官方 umi.js 提取）
enum class ForbidType : int
{
    Unknown      = 0,
    Cheat        = 1,    // 外挂作弊 —— 这就是 PAC
    Passive      = 2,    // 消极比赛
    Abuse        = 3,    // 谩骂侮辱
    Idle         = 4,    // 挂机
    Harass       = 5,    // 骚扰
    IllegalInfo  = 6,    // 传播违规信息
    DataAbnormal = 7,    // 数据异常
    Disorder     = 8,    // 破坏游戏秩序
    TeamKill     = 9,    // 恶意伤害队友
    Smurf        = 10,   // 小号炸鱼
    BlackAccount = 11,   // 黑号
    StatAbnormal = 12,   // 战绩异常
    Hardware     = 13,   // 硬件异常
    LowCredit    = 14,   // 信誉分过低
    HwFingerprint= 100,  // 硬件指纹封禁
};

const char* forbid_type_name(int t);

// ------------------------------------------------------------------ 记录

struct BanRecord
{
    std::string steam_id64;
    std::string nickname;        // 平台昵称
    std::string zq_id;
    int         forbid_type     = 0;
    int         forbid_sub_type = 0;
    int64_t     forbid_seconds  = 0;   // 315360000 = 10 年 = 服务端的"永久"
    std::string reason;                // 官方给出的原因原文
    std::string enable;                // "1" = 封禁记录生效
    std::string unforbid_manual;       // "1" = 被人工解封
    std::string unforbid_reason;
    int64_t     unforbid_time   = 0;
    int64_t     create_time     = 0;   // unix 秒
    int64_t     expire_time     = 0;   // unix 秒，0 = 无到期
    std::string source;

    // ---- 派生 ----

    // 是不是外挂作弊类（PAC 的主体）
    bool is_pac() const { return forbid_type == (int)ForbidType::Cheat; }

    // 现在还处于封禁中吗
    bool is_active(int64_t now = 0) const;

    // 曾经的封禁（无论是否已解），即"有过前科"
    bool is_historical() const { return forbid_type != 0; }

    // "永久" / "10 年" / "30 天"
    std::string duration_text() const;

    // 一行摘要，直接能给界面用
    //   例：曾因「外挂作弊」被封禁（子类 2） · 2026-08-21 · 时长 永久 · 仍在封禁中
    std::string summary() const;

    // 徽标短文本
    //   PAC   -> "⛔ 外挂作弊"
    //   其他  -> "⚠ 消极比赛"
    std::string badge() const;
};

// ------------------------------------------------------------------ 查询

// 批量查询。steamids 里非 SteamID64 形状的会被忽略。
// 返回 map 以 steamid 为键；查不到的 id 不在 map 里。
//
// 单批上限 200，内部自动分批。查询失败时 ok 置 false 并清空结果 ——
// 调用方应把"查不到"和"没封过"当成同一件事处理（静默降级）。
struct BanQueryResult
{
    bool     ok = false;
    int      queried = 0;     // 实际发出的 id 数
    int      banned  = 0;     // 命中前科的 id 数
    std::string error;
    std::map<std::string, BanRecord> records;
};

BanQueryResult query_bans(const std::vector<std::string>& steamids,
                          int timeout_ms = 15000);

// 单查
BanQueryResult query_ban_one(const std::string& steamid, int timeout_ms = 15000);

// （SteamID64 形状判断见 wmcred.h 的 is_steamid64 —— 只在那里声明一份）

// ------------------------------------------------------------------ 自测

bool pacdb_selfcheck(std::string& detail);

} // namespace csbox
