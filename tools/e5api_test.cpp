// e5api_test.cpp -- 5E 网关接口层自测
//
// 签名用 Python 侧同算法算出的固定值对拍（不依赖网络）。
// 在线部分需要 5E 客户端登录态（内存扫 JWT，需提权）——拿不到就跳过。
#include <windows.h>

#include <cmath>
#include <cstdio>
#include <string>

#include "../src/api5e.h"
#include "../src/base.h"
#include "../src/crypto.h"
#include "../src/json.h"
#include "../src/pw5e.h"

using namespace csbox;

static int g_pass = 0, g_fail = 0;

static void ok(bool cond, const char* name)
{
    if (cond) { ++g_pass; printf("  [OK]   %s\n", name); }
    else      { ++g_fail; printf("  [FAIL] %s\n", name); }
}

static void ok(bool cond, const char* name, const std::string& info)
{
    if (cond) { ++g_pass; printf("  [OK]   %s  %s\n", name, info.c_str()); }
    else      { ++g_fail; printf("  [FAIL] %s  %s\n", name, info.c_str()); }
}

static void note(const char* name, const std::string& info)
{
    printf("  [ -- ] %s  %s\n", name, info.c_str());
}

int wmain()
{
    SetConsoleOutputCP(CP_UTF8);

    printf("================================================================\n");
    printf(" CS Box C++ · 5E 网关接口层\n");
    printf("================================================================\n");

    // ---------------------------------------------------- 签名对拍
    printf("\n[1] cranenew x-ca 签名\n");
    {
        // Python 同算法基准：
        // hmac_sha256(secret, "GET\n*/*\n\n\n\n" +
        //   "authorization:Bearer TESTTOKEN\n/cranenew/http/api/data/match/g161-x")
        const char* want = "beF/MRX319ArmzzU9HgvuVelVn8tM2Ju5lvAQfr27t0=";
        std::string got = crane_signature("GET", "/cranenew/http/api/data/match/g161-x",
                                          "Bearer TESTTOKEN");
        ok(got == want, "签名与 Python 基准逐字符一致", got);
        ok(got.size() == 44, "base64 长度 44", std::to_string(got.size()));

        // 大小写归一：method 内部 upper
        ok(crane_signature("get", "/cranenew/http/api/data/match/g161-x",
                           "Bearer TESTTOKEN") == want, "小写 method 归一后同值");

        // 改一个字符签名必须变
        ok(crane_signature("GET", "/cranenew/http/api/data/match/g161-y",
                           "Bearer TESTTOKEN") != want, "路径变化 -> 签名变化");
        ok(crane_signature("GET", "/cranenew/http/api/data/match/g161-x",
                           "Bearer OTHER") != want, "token 变化 -> 签名变化");

        Headers h = crane_headers("GET", "/cranenew/http/api/data/match/g161-x",
                                  "Bearer TESTTOKEN");
        bool has_key = false, has_m = false, has_sh = false, has_sig = false, has_ac = false;
        for (const auto& kv : h)
        {
            if (kv.first == "x-ca-key" && kv.second == "5eplay") has_key = true;
            if (kv.first == "x-ca-signature-method" && kv.second == "HmacSHA256") has_m = true;
            if (kv.first == "x-ca-signature-headers" && kv.second == "authorization") has_sh = true;
            if (kv.first == "x-ca-signature" && kv.second == want) has_sig = true;
            if (kv.first == "Accept" && kv.second == "*/*") has_ac = true;
        }
        ok(has_key && has_m && has_sh && has_sig && has_ac, "六个签名头齐备");
    }

    // ---------------------------------------------------- 派生计算
    printf("\n[2] 派生计算\n");
    {
        auto mk = [](const char* rt, bool win, const char* rws, const char* adr)
        {
            Json m = Json::object();
            m["rating"] = Json(std::string(rt));
            m["is_win"] = Json(win);
            m["is_tie"] = Json(false);
            m["rws"]    = Json(std::string(rws));
            m["adr"]    = Json(std::string(adr));
            return m;
        };
        std::vector<Json> ms{mk("1.69", true, "12.5", "95.2"),
                             mk("0.84", false, "7.5", "60.8"),
                             mk("1.05", true, "10.0", "78.0")};

        double ar = five_e_avg_rating(ms);
        ok(std::abs(ar - (1.69 + 0.84 + 1.05) / 3.0) < 1e-9, "平均 RT",
           format("%.6f", ar));
        ok(std::abs(five_e_avg_of(ms, "rws") - 10.0) < 1e-9, "平均 RWS",
           format("%.2f", five_e_avg_of(ms, "rws")));

        Json s = five_e_summarize(ms);
        ok(s["count"].as_int() == 3, "场次 3");
        ok(s["wins"].as_int() == 2, "胜 2");
        ok(s["losses"].as_int() == 1, "负 1");
        ok(std::abs(s["avg_rating"].as_double() - ar) < 1e-9, "汇总里的平均 RT 一致");

        // 字符串数值必须能被宽容转
        ok(five_e_to_double(Json(std::string("1.69"))) == 1.69, "字符串数值转 double");
        ok(five_e_to_double(Json(1.69)) == 1.69, "数字数值转 double");
        ok(five_e_to_double(Json()) == 0.0, "空值转 0");
        ok(five_e_to_double(Json(std::string("abc"))) == 0.0, "非数值转 0");

        ok(five_e_avg_rating({}) == 0.0, "空列表平均 RT 为 0");
        ok(five_e_summarize({})["count"].as_int() == 0, "空列表汇总场次 0");
    }

    // ---------------------------------------------------- 分组定位
    printf("\n[3] 己方/对方定位\n");
    {
        auto mkp = [](const char* uuid, const char* name, const char* uid)
        {
            Json p = Json::object();
            p["uuid"] = Json(std::string(uuid));
            p["username"] = Json(std::string(name));
            p["uid"] = Json(std::string(uid));
            p["rating"] = Json(1.0);
            return p;
        };

        Json players = Json::object();
        Json g1 = Json::array(), g2 = Json::array();
        g1.push_back(mkp("aaaaaaaa-1111-1111-1111-111111111111", "我", "100"));
        g1.push_back(mkp("bbbbbbbb-2222-2222-2222-222222222222", "队友", "200"));
        g2.push_back(mkp("cccccccc-3333-3333-3333-333333333333", "对手1", "300"));
        g2.push_back(mkp("dddddddd-4444-4444-4444-444444444444", "对手2", "400"));
        players["group_1"] = g1;
        players["group_2"] = g2;

        FiveESide s1 = five_e_find_my_side(players,
                                           "AAAAAAAA-1111-1111-1111-111111111111", "100");
        ok(s1.side == "group_1", "group_1 里找到自己", s1.side);
        ok(s1.mine.size() == 2, "己方 2 人");
        ok(s1.foes.size() == 2, "对方 2 人");

        FiveESide s2 = five_e_find_my_side(players,
                                           "dddddddd-4444-4444-4444-444444444444", "400");
        ok(s2.side == "group_2", "group_2 里找到自己（大小写不敏感）", s2.side);
        ok(s2.mine.size() == 2 && s2.foes.size() == 2, "两侧人数正确");

        FiveESide s3 = five_e_find_my_side(players, "", "");
        ok(s3.side.empty() && s3.mine.empty() && s3.foes.empty(), "无 uuid 无 uid -> 空结果");
        FiveESide s4 = five_e_find_my_side(players,
                                           "eeeeeeee-5555-5555-5555-555555555555", "999");
        ok(s4.side.empty(), "不在场上 -> side 为空");

        // uuid 没扫到时按 JWT 的数字 uid 兜底定位
        FiveESide s5 = five_e_find_my_side(players, "", "300");
        ok(s5.side == "group_2", "uuid 缺失时按 uid 定位", s5.side);
        ok(s5.mine.size() == 2 && s5.foes.size() == 2, "uid 兜底人数正确");
        // uuid 命中优先，不落到 uid 轮
        FiveESide s6 = five_e_find_my_side(players,
                                           "AAAAAAAA-1111-1111-1111-111111111111", "300");
        ok(s6.side == "group_1", "uuid 优先于 uid", s6.side);

        Json sj = s1.to_json();
        ok(sj["side"].as_str() == "group_1" && sj["mine"].size() == 2, "to_json 结构");
    }

    // ---------------------------------------------------- 离线容错
    printf("\n[4] 无凭据时的容错\n");
    {
        // 空 JWT 不应崩，只是拿不到数据
        Json d = five_e_player_match("aaaaaaaa-1111-1111-1111-111111111111", "", "");
        ok(d.is_null() || d.size() == 0, "空 JWT 请求返回空而不抛");

        // uuid 长度不对直接短路，不发请求
        Json bad = five_e_player_match("too-short", "", "");
        ok(bad.is_null() || bad.size() == 0, "非法 uuid 长度被短路");

        // season_list 是全局数据，部分网关不校验账号 —— 会不会拿到不重要，
        // 重要的是空 JWT 不发崩、不无限等。
        int64_t t0 = monotonic_ms();
        std::vector<Json> sl = five_e_season_list("");
        int64_t dt = monotonic_ms() - t0;
        note("空 JWT 的 season_list",
             std::to_string(sl.size()) + " 条 · " + std::to_string(dt) + " ms");
        ok(dt < 20000, "空 JWT 请求有超时上限，不挂死");
        if (!sl.empty())
        {
            note("注意", "season_list 端点在无凭据时也会返回数据（全局数据，未鉴权）");
            ok(sl[0].has("season"), "返回项形状正确",
               sl[0]["season"].as_str());
        }
    }

    // ---------------------------------------------------- 网关选择
    printf("\n[5] 网关选择 + 在线自检\n");
    {
        std::string detail;
        bool r = api5e_selfcheck(detail);
        if (r) ok(true, "api5e_selfcheck", detail);
        else   note("自检未通过", detail);
    }

    printf("\n================================================================\n");
    printf(" PASS %d · FAIL %d\n", g_pass, g_fail);
    printf("================================================================\n");
    return g_fail == 0 ? 0 : 1;
}
