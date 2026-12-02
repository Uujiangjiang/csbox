// CS Box C++ 版 · json + http 模块自测
//
// 用法：  io_test.exe
// json 部分全部离线可跑；http 部分需要网络，失败不算致命。

#include "../src/base.h"
#include "../src/json.h"
#include "../src/http.h"
#include "../src/pacdb.h"
#include "../src/wmcred.h"

#include <cstdio>
#include <clocale>
#include <string>

using namespace csbox;

static int g_bad = 0;

static void check(bool ok, const std::string& name, const std::string& detail = "")
{
    std::string line = (ok ? "  [OK]   " : "  [FAIL] ") + name;
    if (!detail.empty()) line += "  " + detail;
    printf("%s\n", line.c_str());
    if (!ok) ++g_bad;
}

static void note(const std::string& name, const std::string& detail)
{
    printf("  [ -- ]  %s  %s\n", name.c_str(), detail.c_str());
}

int wmain()
{
    setlocale(LC_ALL, ".UTF8");
    SetConsoleOutputCP(CP_UTF8);

    printf("================================================================\n");
    printf("  json + http 模块自测\n");
    printf("================================================================\n\n");

    // ---------------------------------------------------------- JSON 基础
    printf("[1] JSON 基础解析\n");
    {
        std::string src = R"({"code":0,"msg":"","data":{"76561198776760424":[{"id":"3682894","nickname":"xaNTaRes","forbid_type":"1","forbid_seconds":"315360000","enable":"1"}]}})";
        Json j;
        std::string err;
        bool ok = Json::parse(src, j, err);
        check(ok, "解析成功", err);
        check(j.get("code").as_int(-1) == 0, "code == 0");
        check(j.get("msg").as_str("x") == "", "msg 为空串");

        const Json& arr = j.get("data.76561198776760424");
        check(arr.is_array() && arr.size() == 1, "路径穿透到数组",
              format("size=%d", (int)arr.size()));
        check(arr.at(0).get("nickname").as_str() == "xaNTaRes", "数组元素取值");
        check(arr.at(0).get("forbid_type").as_int() == 1, "字符串数字自动转 int");
        check(arr.at(0).get("forbid_seconds").as_int() == 315360000, "大数字");
        check(arr.at(0).get("enable").as_str() == "1", "数字自动转字符串");
    }

    // ---------------------------------------------------------- 中文与转义
    printf("\n[2] 中文与转义\n");
    {
        std::string src = R"({"nickname":"\u5c0f\u4ee3\u7801\u9171","emoji":"\ud83d\ude00","raw":"中文原样","tab":"a\tb"})";
        Json j = Json::parse(src);
        check(j.get("nickname").as_str() == "小代码酱", "\\uXXXX 解码",
              j.get("nickname").as_str());
        check(j.get("emoji").as_str() == "\xF0\x9F\x98\x80", "代理对解码成 emoji");
        check(j.get("raw").as_str() == "中文原样", "UTF-8 原样字节保留");
        check(j.get("tab").as_str() == "a\tb", "转义 \\t");
    }

    // ---------------------------------------------------------- 宽容取值
    printf("\n[3] 宽容取值（完美接口数字/字符串混用的对策）\n");
    {
        Json a = Json::parse(R"({"score":{"score":1741}})");
        Json b = Json::parse(R"({"score":{"score":"1741"}})");
        Json c = Json::parse(R"({"score":{"score":1741.6}})");
        Json d = Json::parse(R"({"score":{"score":"1741.0"}})");
        check(a.get("score.score").as_int() == 1741, "数字 -> int");
        check(b.get("score.score").as_int() == 1741, "字符串 -> int");
        check(c.get("score.score").as_int() == 1742, "浮点四舍五入");
        check(d.get("score.score").as_int() == 1741, "字符串浮点 -> int");
        check(a.get("score.score").as_str() == "1741", "数字 -> 字符串（不带小数点）");
        check(Json::parse(R"({"x":true})").get("x").as_bool() == true, "bool");
        check(Json::parse(R"({"x":"true"})").get("x").as_bool() == true, "字符串 true -> bool");
        check(Json::parse(R"({"x":null})").get("x").is_null(), "null");
    }

    // ---------------------------------------------------------- 缺键与路径
    printf("\n[4] 缺键与错误路径\n");
    {
        Json j = Json::parse(R"({"a":{"b":1}})");
        check(j.get("nope").is_null(), "缺键返回 null 不抛异常");
        check(j.get("a.nope.deep").is_null(), "深路径中途缺失也不抛");
        check(j.get("a").has("b"), "has() 命中");
        check(!j.get("a").has("c"), "has() 未命中");
        check(j.get("a.0").is_null(), "对对象用下标不会崩");
    }

    // ---------------------------------------------------------- 数组
    printf("\n[5] 数组\n");
    {
        Json j = Json::parse(R"([1,2,3,"four",{"five":5}])");
        check(j.is_array() && j.size() == 5, "长度");
        check(j.at(0).as_int() == 1, "下标 0");
        check(j.at(3).as_str() == "four", "下标 3");
        check(j.at(4).get("five").as_int() == 5, "嵌套对象");
        check(j.at(99).is_null(), "越界返回 null");

        Json built = Json::array();
        built.push_back(Json("x"));
        built.push_back(Json((int64_t)42));
        check(built.dump() == R"(["x",42])", "构造 + dump", built.dump());
    }

    // ---------------------------------------------------------- 错误输入
    printf("\n[6] 错误输入必须被拒\n");
    {
        struct { const char* src; const char* what; } bad[] = {
            { R"({"a":1)",          "对象未闭合" },
            { R"([1,2)",            "数组未闭合" },
            { R"({"a" 1})",         "缺冒号"     },
            { R"({"a":})",          "缺值"       },
            { R"({"a":1}extra)",    "尾部多余"   },
            { R"()",                "空输入"     },
            { R"({"a":"\u12"})",    "\\u 截断"   },
        };
        for (auto& b : bad)
        {
            Json j;
            std::string err;
            bool ok = Json::parse(b.src, j, err);
            check(!ok, std::string("拒绝：") + b.what, err);
        }
    }

    // ---------------------------------------------------------- dump 往返
    printf("\n[7] dump 往返\n");
    {
        std::string src = R"({"i":1741,"f":1.5,"s":"中文","b":true,"n":null,"a":[1,2]})";
        Json j1 = Json::parse(src);
        std::string out = j1.dump();
        Json j2 = Json::parse(out);
        check(j2.get("i").as_int() == 1741, "整数往返");
        check(j2.get("f").as_double() == 1.5, "浮点往返");
        check(j2.get("s").as_str() == "中文", "中文往返");
        check(j2.get("b").as_bool() == true, "bool 往返");
        check(j2.get("a").size() == 2, "数组往返");

        std::string pretty = j1.dump(2);
        check(pretty.find("\n") != std::string::npos, "缩进格式有多行");
        check(Json::parse(pretty).get("i").as_int() == 1741, "缩进格式仍可解析");
    }

    // ---------------------------------------------------------- URL 工具
    printf("\n[8] URL 工具\n");
    {
        check(url_encode("a b中文&=") == "a%20b%E4%B8%AD%E6%96%87%26%3D", "url_encode",
              url_encode("a b中文&="));
        check(url_encode("A-z0.9~_") == "A-z0.9~_", "不编码安全字符");
        check(url_query({ {"uid_list", "76561198776760424"},
                          {"season", "S25"} }) == "uid_list=76561198776760424&season=S25",
              "url_query");
        check(url_with_query("https://x.com/a", { {"p", "1"} }) == "https://x.com/a?p=1",
              "无 ? 时用 ?");
        check(url_with_query("https://x.com/a?z=0", { {"p", "1"} }) == "https://x.com/a?z=0&p=1",
              "有 ? 时用 &");
        check(url_host("https://pvp.wanmei.com/user-info/forbid-info?a=1") == "pvp.wanmei.com",
              "取主机名");
        check(url_host("http://127.0.0.1:43120/x") == "127.0.0.1", "带端口的主机名");
    }

    // ---------------------------------------------------------- 真实响应
    printf("\n[9] 真实完美 PAC 响应\n");
    {
        // 从 pvp.wanmei.com 实际抓下来的原文
        std::string src = R"({"code":0,"msg":"","data":{"76561198776760424":[{"id":"3682894","game_abbr":"CSGO","type":"0","steam_id64":"76561198776760424","nickname":"xaNTaRes","zq_id":"76601791","forbid_type":"1","forbid_sub_type":"2","forbid_seconds":"315360000","reason":"","enable":"1","unforbid_manual":"0","unforbid_uid":"","unforbid_reason":"","unforbid_time":"","source":"","is_green":"0","is_inform":"0","create_by":"","create_time":"1787277246","expire_time":"2102637246","update_time":"1787277246","update_uid":"","clear_ladder":"0"}]}})";
        Json j = Json::parse(src);
        check(j.get("code").as_int() == 0, "code");
        const Json& rec = j.get("data.76561198776760424").at(0);
        check(rec.get("nickname").as_str() == "xaNTaRes", "昵称");
        check(rec.get("forbid_type").as_int() == 1, "forbid_type == 1（外挂作弊）");
        check(rec.get("forbid_seconds").as_int() == 315360000, "封禁时长 10 年");
        check(rec.get("create_time").as_int() == 1787277246, "创建时间");
        check(rec.get("expire_time").as_int() == 2102637246, "到期时间");
        check(rec.get("enable").as_str() == "1", "enable");
        check(rec.get("unforbid_manual").as_str() == "0", "未人工解封");
        check(rec.get("forbid_type").as_str().size() == 1, "字段数抽查");

        // 空 data（干净账号）
        Json clean = Json::parse(R"({"code":0,"msg":"","data":[]})");
        check(clean.get("data").is_array() && clean.get("data").size() == 0,
              "干净账号 data 是空数组");
    }

    // ---------------------------------------------------------- HTTP 自检
    printf("\n[10] HTTP 模块（需要网络）\n");
    {
        std::string detail;
        bool ok = http_selfcheck(detail);
        if (ok) check(true, "http_selfcheck", detail);
        else    note("http_selfcheck 跳过（网络不可用）", detail);

        HttpResponse r = http_get(
            "https://pvp.wanmei.com/user-info/forbid-info?uid_list=76561198776760424",
            {}, 12000);
        if (r.ok)
        {
            check(r.status == 200, "状态码 200", format("%d", r.status));
            Json j = Json::parse(r.body);
            check(j.get("code").as_int(-1) == 0, "响应是合法 JSON 且 code==0");
            check(j.get("data.76561198776760424").at(0).get("nickname").as_str()
                      == "xaNTaRes",
                  "HTTP + JSON 端到端打通");
            note("耗时", format("%lld ms", (long long)r.elapsed_ms));

            std::string ct = r.header("Content-Type");
            check(!ct.empty(), "能从响应头取 Content-Type", ct);
        }
        else
        {
            note("HTTP 端到端跳过（网络不可用）", r.error);
        }

        // 失败路径：不存在的主机
        HttpResponse bad = http_get("https://this-host-should-not-exist-csbox.invalid/x", {}, 6000);
        check(!bad.ok, "不存在的主机被正确判失败", bad.error);
    }

    // ---------------------------------------------------------- 封禁库
    printf("\n[11] 封禁查询 pacdb（需要网络）\n");
    {
        if (!is_steamid64("76561198776760424"))
        {
            check(false, "SteamID64 形状识别", "误判合法 id");
        }
        else if (is_steamid64("7656119877676042") || is_steamid64("abcdefghijklmnopq")
                 || is_steamid64("86561198776760424"))
        {
            check(false, "SteamID64 形状识别", "误收非法 id");
        }
        else
        {
            check(true, "SteamID64 形状识别", "合法/非法都能判对");
        }

        std::string detail;
        bool ok = pacdb_selfcheck(detail);
        if (ok) check(true, "pacdb_selfcheck", detail);
        else    note("pacdb 跳过（网络不可用或接口变动）", detail);

        // 类型名与徽标
        BanRecord b;
        b.forbid_type = 1;
        b.forbid_sub_type = 2;
        b.forbid_seconds = 315360000;
        b.create_time = 1787277246;
        b.expire_time = 2102637246;
        b.enable = "1";
        b.nickname = "xaNTaRes";
        check(b.is_pac(), "forbid_type=1 判为 PAC");
        check(b.is_active(), "enable=1 且未解封 -> 生效中");
        check(b.duration_text() == "永久", "10 年显示为永久", b.duration_text());
        check(b.badge() == "⛔ 外挂作弊", "PAC 徽标", b.badge());

        b.unforbid_manual = "1";
        b.unforbid_time = 1790000000;
        check(!b.is_active(), "人工解封后不再生效");
        check(b.is_historical(), "解封后仍算有前科");
        check(b.badge() == "⛔ 外挂作弊", "解封后徽标仍是 PAC 类", b.badge());

        BanRecord c;
        c.forbid_type = 2;
        c.forbid_seconds = 86400 * 30;
        c.create_time = 1787277246;
        c.enable = "1";
        check(!c.is_pac(), "forbid_type=2 不是 PAC");
        check(c.duration_text() == "30 天", "30 天时长", c.duration_text());
        check(c.badge() == "⚠ 消极比赛", "非 PAC 徽标", c.badge());

        check(std::string(forbid_type_name(1)) == "外挂作弊", "类型名 1");
        check(std::string(forbid_type_name(10)) == "小号炸鱼", "类型名 10");
        check(std::string(forbid_type_name(100)) == "硬件指纹封禁", "类型名 100");
    }

    printf("\n[12] 完美本地凭据 wmcred\n");
    {
        // SteamID64 形状（与 pwapi.py 的 _STEAMID_RE 对齐：17 位、7656119 开头）
        check(is_steamid64("76561199246919683"), "合法 steamid 被接受");
        check(!is_steamid64("7656119924691968"), "16 位被拒");
        check(!is_steamid64("765611992469196831"), "18 位被拒");
        check(!is_steamid64("86561199246919683"), "前缀不对被拒");
        check(!is_steamid64("7656119924691968a"), "含非数字被拒");
        check(!is_steamid64(""), "空串被拒");

        std::string detail;
        bool ok = wmcred_selfcheck(detail);
        if (ok) check(true, "wmcred_selfcheck", detail);
        else    note("wmcred 无本机完美数据", detail);

        Credentials c = load_credentials();
        if (c.valid())
        {
            check(!c.access_token.empty(), "access_token 非空");
            // 从客户端 HTTP 缓存抓来的凭据只有 access_token：Pwa-Jt 只活在
            // 客户端进程内存里，落盘侧拿不到。不能因为「没 JWT」判失败。
            if (c.has_jt())
            {
                int64_t e = c.jwt_exp();
                check(e > 0, "JWT exp 能解出来", format("%lld", (long long)e));
                detail = format("账号 %s · JWT 至 %s",
                                c.steamid.empty() ? "(未记录)" : c.steamid.c_str(),
                                e > 0 ? fmt_local(e).c_str() : "无法解析");
            }
            else
            {
                detail = format("账号 %s · 仅 access_token（无 JWT，正常）",
                                c.steamid.empty() ? "(未记录)" : c.steamid.c_str());
            }
            note("本机缓存的完美凭据", detail);
        }
        else
        {
            note("本机缓存的完美凭据", "无（未登录过完美竞技平台或尚未写入）");
        }

        std::string acc = detect_active_account();
        note("本地推断的当前账号", acc.empty() ? "未检出" : acc);
        note("  来源 cdn-probe", account_from_cdn_probe().empty() ? "-" : account_from_cdn_probe());
        note("  来源 IPC.db   ", account_from_ipc_db().empty() ? "-" : account_from_ipc_db());
        note("  来源 game.json", account_from_game_json().empty() ? "-" : account_from_game_json());

        // 路径形状
        std::wstring r = wmpvp_root();
        note("Wmpvp 根目录", r.empty() ? "(取不到 APPDATA)" : w_to_u8(r));
        std::wstring cp = credentials_path();
        note("凭据缓存路径", cp.empty() ? "(取不到)" : w_to_u8(cp));
    }

    printf("\n================================================================\n");
    printf("  RESULT = %s\n",
           g_bad == 0 ? "ALL PASS" : format("%d FAILED", g_bad).c_str());
    printf("================================================================\n");
    return g_bad;
}
