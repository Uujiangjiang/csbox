// CS Box C++ 版 · 完美接口层第二批（season_rt / ipc_match_players / live_roster）
//
// 这三个函数是 V1.03 后期补上的：
//   · season_rt        当前赛季平均 RT（逐页翻 match-list 按 season 过滤）
//   · ipc_match_players 房间/选图阶段的本场名单（客户端 IPC 内存缓存）
//   · live_roster       本场双方名单（双本地信号源 + 服务端详情）
//
// 判断自己在哪一队依赖 players_info 的**下发顺序**，所以 Json 补了 key_order()。
// 第一段先把保序这件事钉死，后面才敢用。

#include "../src/base.h"
#include "../src/json.h"
#include "../src/pwapi.h"
#include "../src/wmcred.h"

#include <windows.h>

#include <cstdio>
#include <string>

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
    printf(" CS Box C++ · 完美接口层第二批\n");
    printf("================================================================\n");

    // ---------------------------------------------------------- 离线
    printf("\n[1] 离线：Json 插入序（key_order）\n");
    {
        Json o = Json::object();
        o["zeta"]  = Json("1");
        o["alpha"] = Json("2");
        o["mid"]   = Json("3");

        const std::vector<std::string>& ko = o.key_order();
        std::string got;
        for (const std::string& k : ko) { if (!got.empty()) got += ","; got += k; }
        ok(got == "zeta,alpha,mid", "key_order 保持插入序", got);

        std::string dic;
        for (const auto& kv : o.items()) { if (!dic.empty()) dic += ","; dic += kv.first; }
        ok(dic == "alpha,mid,zeta", "items() 仍是字典序（不动老行为）", dic);

        // 重复写同一个键不能重复登记
        o["zeta"] = Json("9");
        ok(o.key_order().size() == 3, "重复写键不重复登记",
           format("%d 个", (int)o.key_order().size()));
        ok(o["zeta"].as_str() == "9", "重复写键值被覆盖");

        // 解析出来的对象也要保序
        Json parsed = Json::parse(R"({"ccc":1,"aaa":2,"bbb":3})");
        std::string pk;
        for (const std::string& k : parsed.key_order()) { if (!pk.empty()) pk += ","; pk += k; }
        ok(pk == "ccc,aaa,bbb", "parse 后 key_order 是原文顺序", pk);
    }

    // ---------------------------------------------------------- 真机
    printf("\n[2] 离线：season_rt 空参数短路\n");
    {
        Credentials c;
        Json a = season_rt("", "S25", c);
        ok(a["matches"].as_int(-1) == 0, "空 uid 直接返回 0 场");
        Json b = season_rt("76561198970626337", "", c);
        ok(b["matches"].as_int(-1) == 0, "空 season 直接返回 0 场");
        ok(a["rt"].is_null(), "无数据时 rt 是 null");
    }

    std::string sid = detect_active_account();
    note("当前账号", sid.empty() ? "(未检出)" : sid);

    Credentials creds = load_credentials();
    note("凭据", creds.access_token.empty() ? "(无 access_token)"
                                            : format("access_token %d 字符 · steamid %s",
                                                     (int)creds.access_token.size(),
                                                     creds.steamid.c_str()));

    printf("\n[3] 真机：ipc_match_players（房间/选图阶段）\n");
    {
        Json ipc = ipc_match_players();
        note("sid", ipc["sid"].as_str());
        note("error", ipc["error"].as_str().empty() ? "(无)" : ipc["error"].as_str());
        note("名单", format("%d 人", (int)ipc["uids"].size()));
        if (!ipc["age"].is_null())
            note("记录年龄", format("%.0f 秒", ipc["age"].as_double()));
        if (!ipc["own_index"].is_null())
            note("自己位置", format("%d", (int)ipc["own_index"].as_int(0)));

        // 有名单时必须自洽：own_index 指向的就是自己
        if (ipc["uids"].size() > 0)
        {
            size_t idx = (size_t)ipc["own_index"].as_int(-1);
            ok(idx < ipc["uids"].size(), "own_index 在名单范围内",
               format("%zu / %zu", idx, ipc["uids"].size()));
            ok(ipc["uids"].at(idx).as_str() == ipc["sid"].as_str(),
               "own_index 指向自己");
            ok(ipc["players"].size() == ipc["uids"].size(),
               "players 与 uids 数量一致");
            if (ipc["players"].size() > 0)
                note("首人", format("%s %s",
                                    ipc["players"].at(0)["uid"].as_str().c_str(),
                                    ipc["players"].at(0)["name"].as_str().c_str()));
        }
        else
        {
            note("说明", "客户端此刻不在房间/选图阶段，与 Python 版同义");
        }
    }

    printf("\n[4] 真机：season_rt\n");
    {
        if (sid.empty() || creds.access_token.empty())
        {
            note("跳过", "缺当前账号或 access_token");
        }
        else
        {
            std::string season = current_season(creds);
            note("当前赛季", season.empty() ? "(取不到)" : season);

            Json sr = season_rt(sid, season, creds, 3, 100);
            note("赛季 RT", sr["rt"].is_null() ? "(无有效 RT)"
                                               : format("%.3f", sr["rt"].as_double()));
            note("赛季场次", format("%lld 场 · 胜 %lld",
                                    (long long)sr["matches"].as_int(0),
                                    (long long)sr["wins"].as_int(0)));
            ok(sr["matches"].as_int(0) >= 0, "matches 非负");
            if (!sr["rt"].is_null())
                ok(sr["rt"].as_double() > 0.0 && sr["rt"].as_double() < 3.0,
                   "RT 落在合理区间", format("%.3f", sr["rt"].as_double()));
        }
    }

    printf("\n[5] 真机：live_roster\n");
    {
        if (sid.empty())
        {
            note("跳过", "未检出当前账号");
        }
        else
        {
            Json lr = live_roster(creds, 5);
            if (lr.items().size() == 0)
            {
                note("结果", "空（无当前对局，且 match-list 兜底也失败）");
            }
            else
            {
                note("match_id", lr["match_id"].as_str());
                note("source", lr["source"].as_str());
                note("pregame", lr["pregame"].as_bool() ? "是" : "否");
                note("settled", lr["settled"].as_bool() ? "是" : "否");
                note("己方 / 对方",
                     format("%d 人 / %d 人",
                            (int)lr["t"].items().size(), (int)lr["ct"].items().size()));
                if (!lr["live"].is_null() && lr["live"].is_object())
                    note("live.source", lr["live"]["source"].as_str());

                bool has_self = false;
                for (const auto& kv : lr["t"].items())  if (kv.first == sid) has_self = true;
                for (const auto& kv : lr["ct"].items()) if (kv.first == sid) has_self = true;
                ok(has_self, "自己出现在某一队里");

                int total = (int)lr["t"].items().size() + (int)lr["ct"].items().size();
                ok(total > 0, "双方人数非零", format("%d 人", total));
            }
        }
    }

    printf("\n PASS %d · FAIL %d\n", g_pass, g_fail);
    printf("================================================================\n");
    return g_fail ? 1 : 0;
}
