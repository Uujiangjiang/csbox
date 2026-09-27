#include "pacdb.h"
#include "base.h"
#include "http.h"
#include "obf.h"
#include "wmcred.h"
#include "json.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>

namespace csbox {

namespace {

const char* const FORBID_INFO_URL =
    CS_CSTR("https://pvp.wanmei.com/user-info/forbid-info");

// 服务端把 10 年当作"永久"
constexpr int64_t PERMANENT_SECONDS = 315360000;

// 单次请求最多带多少个 id
constexpr size_t BATCH_MAX = 200;

std::string jstr(const Json& j, const char* key)
{
    return j.get(key).as_str();
}

int64_t jnum(const Json& j, const char* key)
{
    return j.get(key).as_int(0);
}

} // namespace

// ------------------------------------------------------------------ 类型名

const char* forbid_type_name(int t)
{
    switch ((ForbidType)t)
    {
        case ForbidType::Cheat:        return "外挂作弊";
        case ForbidType::Passive:      return "消极比赛";
        case ForbidType::Abuse:        return "谩骂侮辱";
        case ForbidType::Idle:         return "挂机";
        case ForbidType::Harass:       return "骚扰";
        case ForbidType::IllegalInfo:  return "传播违规信息";
        case ForbidType::DataAbnormal: return "数据异常";
        case ForbidType::Disorder:     return "破坏游戏秩序";
        case ForbidType::TeamKill:     return "恶意伤害队友";
        case ForbidType::Smurf:        return "小号炸鱼";
        case ForbidType::BlackAccount: return "黑号";
        case ForbidType::StatAbnormal: return "战绩异常";
        case ForbidType::Hardware:     return "硬件异常";
        case ForbidType::LowCredit:    return "信誉分过低";
        case ForbidType::HwFingerprint:return "硬件指纹封禁";
        case ForbidType::Unknown:      return "未知";
        default:                       return "其他";
    }
}

// ------------------------------------------------------------------ 派生

bool BanRecord::is_active(int64_t now) const
{
    if (enable != "1") return false;          // 记录未生效
    if (unforbid_manual == "1") return false; // 已被人工解封
    if (now <= 0) now = now_unix();
    if (expire_time > 0 && expire_time <= now) return false;  // 已到期
    return true;
}

std::string BanRecord::duration_text() const
{
    if (forbid_seconds <= 0) return "未标注";
    if (forbid_seconds >= PERMANENT_SECONDS) return "永久";

    const int64_t day = 86400;
    // ⚠ 括号不能省：% 与 * 同级左结合，写成 forbid_seconds % 365 * day 会先取余再乘
    if (forbid_seconds % (365 * day) == 0)
    {
        int64_t y = forbid_seconds / (365 * day);
        if (y >= 1) return format("%lld 年", (long long)y);
    }
    if (forbid_seconds % day == 0)
    {
        int64_t d = forbid_seconds / day;
        if (d >= 1) return format("%lld 天", (long long)d);
    }
    int64_t h = forbid_seconds / 3600;
    if (h >= 1) return format("%lld 小时", (long long)h);
    return format("%lld 秒", (long long)forbid_seconds);
}

std::string BanRecord::summary() const
{
    if (!is_historical()) return "";

    std::string s = format("曾因「%s」被封禁", forbid_type_name(forbid_type));
    if (forbid_sub_type > 0)
        s += format("（子类 %d）", forbid_sub_type);
    if (create_time > 0)
        s += " · " + fmt_date(create_time);
    s += " · 时长 " + duration_text();

    if (is_active())
    {
        s += " · 仍在封禁中";
    }
    else if (unforbid_manual == "1")
    {
        if (unforbid_time > 0) s += " · 已于 " + fmt_date(unforbid_time) + " 解封";
        else                   s += " · 已人工解封";
    }
    else if (expire_time > 0 && expire_time <= now_unix())
    {
        s += " · 已于 " + fmt_date(expire_time) + " 到期";
    }
    else if (enable != "1")
    {
        s += " · 记录未生效";
    }

    if (!nickname.empty())
        s += " · 平台昵称 " + nickname;
    if (!reason.empty())
        s += " · 原因：" + reason;

    return s;
}

std::string BanRecord::badge() const
{
    if (is_pac()) return format("⛔ %s", forbid_type_name(forbid_type));
    if (is_historical()) return format("⚠ %s", forbid_type_name(forbid_type));
    return "";
}

// ------------------------------------------------------------------ 校验
// is_steamid64 定义在 wmcred.cpp（全工程只此一份，与 pwapi.py 的
// _STEAMID_RE = ^7656119\d{10}$ 对齐），这里直接用。

// ------------------------------------------------------------------ 解析

namespace {

bool parse_records(const std::string& body, BanQueryResult& out, std::string& err)
{
    Json j;
    if (!Json::parse(body, j, err))
        return false;

    if (j.get("code").as_int(-1) != 0)
    {
        err = format("接口返回 code=%lld msg=%s",
                     (long long)j.get("code").as_int(-1),
                     j.get("msg").as_str().c_str());
        return false;
    }

    const Json& data = j.get("data");
    if (data.is_null())
        return true;                        // 干净：data 是 null 或 []
    if (data.is_array())
    {
        out.banned += (int)data.size();
        return true;
    }
    if (!data.is_object())
    {
        err = "data 既不是数组也不是对象";
        return false;
    }

    for (auto& kv : data.items())
    {
        const std::string& sid = kv.first;
        const Json& arr = kv.second;

        // 正常是一条记录；万一将来返回数组，取最后一条（最新）
        const Json& rec = arr.is_array() ? (arr.size() ? arr.at(arr.size() - 1) : arr) : arr;

        BanRecord b;
        b.steam_id64      = jstr(rec, "steam_id64");
        if (b.steam_id64.empty()) b.steam_id64 = sid;
        b.nickname        = jstr(rec, "nickname");
        b.zq_id           = jstr(rec, "zq_id");
        b.forbid_type     = (int)jnum(rec, "forbid_type");
        b.forbid_sub_type = (int)jnum(rec, "forbid_sub_type");
        b.forbid_seconds  = jnum(rec, "forbid_seconds");
        b.reason          = jstr(rec, "reason");
        b.enable          = jstr(rec, "enable");
        b.unforbid_manual = jstr(rec, "unforbid_manual");
        b.unforbid_reason = jstr(rec, "unforbid_reason");
        b.unforbid_time   = jnum(rec, "unforbid_time");
        b.create_time     = jnum(rec, "create_time");
        b.expire_time     = jnum(rec, "expire_time");
        b.source          = jstr(rec, "source");

        if (b.is_historical())
        {
            out.records[sid] = b;
            ++out.banned;
        }
    }
    return true;
}

} // namespace

// ------------------------------------------------------------------ 查询

BanQueryResult query_bans(const std::vector<std::string>& steamids, int timeout_ms)
{
    BanQueryResult out;

    // 去重 + 只留合法 id
    std::vector<std::string> ids;
    for (const std::string& s : steamids)
    {
        if (!is_steamid64(s)) continue;
        if (std::find(ids.begin(), ids.end(), s) != ids.end()) continue;
        ids.push_back(s);
    }
    if (ids.empty())
    {
        out.ok = true;      // 没有可查的，不算失败
        return out;
    }

    for (size_t i = 0; i < ids.size(); i += BATCH_MAX)
    {
        size_t n = std::min(BATCH_MAX, ids.size() - i);
        std::string list;
        for (size_t k = 0; k < n; ++k)
        {
            if (k) list.push_back(',');
            list += ids[i + k];
        }

        std::string url = url_with_query(FORBID_INFO_URL, {{"uid_list", list}});
        HttpResponse r = http_get(url, {}, timeout_ms);

        if (!r.ok || !r.status_ok())
        {
            out.ok = false;
            out.error = r.ok ? format("HTTP %d", r.status) : r.error;
            out.records.clear();
            out.banned = 0;
            return out;
        }

        std::string err;
        if (!parse_records(r.body, out, err))
        {
            out.ok = false;
            out.error = err;
            out.records.clear();
            out.banned = 0;
            return out;
        }
        out.queried += (int)n;
    }

    out.ok = true;
    return out;
}

BanQueryResult query_ban_one(const std::string& steamid, int timeout_ms)
{
    return query_bans({steamid}, timeout_ms);
}

// ------------------------------------------------------------------ 自测

bool pacdb_selfcheck(std::string& detail)
{
    // 已验证被封的一批回归样本
    static const struct { const char* id; const char* note; } KNOWN_BANNED[] = {
        { "76561198776760424", "xaNTaRes" },
        { "76561198721745861", "m0nesy120" },
        { "76561199863025579", "可以交流一下吗" },
        { "76561199809090596", "无叹世间情缘." },
        { "76561198719284428", "用户9284428" },
    };
    static const char* KNOWN_CLEAN[] = {
        "76561198970626337",
        "76561199246919683",
        "76561190000000000",
    };

    std::vector<std::string> bad_ids, clean_ids;
    for (auto& k : KNOWN_BANNED) bad_ids.push_back(k.id);
    for (const char* c : KNOWN_CLEAN) clean_ids.push_back(c);

    std::vector<std::string> all = bad_ids;
    all.insert(all.end(), clean_ids.begin(), clean_ids.end());

    BanQueryResult r = query_bans(all);
    if (!r.ok)
    {
        detail = "查询失败：" + r.error;
        return false;
    }

    int hit = 0;
    for (auto& k : KNOWN_BANNED)
        if (r.records.count(k.id)) ++hit;

    int fp = 0;
    for (const char* c : KNOWN_CLEAN)
        if (r.records.count(c)) ++fp;

    // 字段抽验
    bool fields_ok = false;
    std::string sample;
    auto it = r.records.find("76561198776760424");
    if (it != r.records.end())
    {
        const BanRecord& b = it->second;
        fields_ok = (b.forbid_type == 1
                     && b.forbid_seconds == 315360000
                     && b.nickname == "xaNTaRes"
                     && b.create_time > 0
                     && b.expire_time > b.create_time);
        sample = b.summary();
    }

    detail = format("查 %d 个 id · 命中 %d/%d 前科 · 误报 %d · 字段抽验 %s",
                    r.queried, hit, (int)(sizeof(KNOWN_BANNED) / sizeof(KNOWN_BANNED[0])),
                    fp, fields_ok ? "通过" : "不通过");
    if (!sample.empty()) detail += "\n         样本：" + sample;

    return hit == (int)(sizeof(KNOWN_BANNED) / sizeof(KNOWN_BANNED[0]))
        && fp == 0
        && fields_ok;
}

} // namespace csbox
