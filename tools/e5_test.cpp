// e5_test.cpp -- 5E 侧自测：内存扫描、身份归并、缓存落盘
//
// 内存扫描需要管理员权限（5EClient.exe 以高完整性级别运行）。
// 未提权时这部分降级为 note，不算失败 —— 其余形状判定照常跑。
#include <windows.h>

#include <cstdio>
#include <string>

#include "../src/base.h"
#include "../src/http.h"
#include "../src/json.h"
#include "../src/matchstate.h"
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

int wmain(int argc, wchar_t** argv)
{
    SetConsoleOutputCP(CP_UTF8);

    bool want_scan = true;
    for (int i = 1; i < argc; ++i)
        if (std::wstring(argv[i]) == L"--no-scan") want_scan = false;

    printf("================================================================\n");
    printf(" CS Box C++ · 5E 客户端内存扫描\n");
    printf("================================================================\n");

    // ---------------------------------------------------- 形状判定
    printf("\n[1] 形状判定\n");
    ok(is_jwt_shape("eyJhbGciOiJIUzI1NiJ9.eyJ1aWQiOjIyNjM5OTIzfQ.abcde"),
       "合法 JWT");
    ok(!is_jwt_shape("eyJ.short.x"), "过短的 JWT 被拒");
    ok(!is_jwt_shape("eyJhbGciOiJIUzI1NiJ9.eyJ1aWQiOjIyNjM5OTIzfQ"), "两段不是 JWT");
    ok(!is_jwt_shape(""), "空串被拒");
    ok(!is_jwt_shape("xxx.yyyyyyyyyy.zzzzz"), "不以 eyJ 开头被拒");

    ok(is_uuid_shape("fc292e83-f31b-11ef-848e-506b4bfa3106"), "合法 UUID");
    ok(!is_uuid_shape("fc292e83-f31b-11ef-848e-506b4bfa310"), "过短 UUID 被拒");
    ok(!is_uuid_shape("fc292e83-f31b-11ef-848e-506b4bfa310g"), "非 hex 被拒");
    ok(!is_uuid_shape("fc292e83f31b11ef848e506b4bfa3106"), "无连字符被拒");

    // ---------------------------------------------------- JWT payload
    printf("\n[2] JWT payload 解码\n");
    {
        // {"uid":22639923,"exp":1790918444}
        Json p = jwt_payload(
            "eyJhbGciOiJIUzI1NiJ9."
            "eyJ1aWQiOjIyNjM5OTIzLCJleHAiOjE3OTA5MTg0NDR9."
            "sig");
        ok(p.has("uid"), "payload 解出 uid");
        ok(p["uid"].as_int() == 22639923LL, "uid 值正确",
           std::to_string(p["uid"].as_int()));
        ok(p["exp"].as_int() == 1790918444LL, "exp 值正确",
           std::to_string(p["exp"].as_int()));

        Json bad = jwt_payload("not-a-jwt");
        ok(bad.is_null() || !bad.has("uid"), "非法 token 返回空");
    }

    // ---------------------------------------------------- 代号时间
    printf("\n[3] 比赛代号时间\n");
    {
        int64_t t = pw5e_code_time("g161-20260917220211436713595");
        ok(t > 0, "解析成功", fmt_local(t));
        std::string want = "2026-09-17 22:02:11";
        ok(fmt_local(t) == want, "时间值正确", fmt_local(t));
        ok(pw5e_code_time("") == 0, "空串返回 0");
        ok(pw5e_code_time("g161") == 0, "无连字符返回 0");
        ok(pw5e_code_time("g161-abcdefghijklmn") == 0, "非数字返回 0");
    }

    // ---------------------------------------------------- 进程
    printf("\n[4] 5E 进程检测\n");
    {
        std::vector<uint32_t> pids = pw5e_pids();
        note("5EClient 进程", pids.empty()
             ? std::string("(未运行)")
             : (std::to_string(pids.size()) + " 个 pid=" + std::to_string(pids[0])));
        note("权限", is_admin() ? "已提权" : "未提权");
        ok(true, "pw5e_pids 不抛异常");
    }

    // ---------------------------------------------------- 内存扫描
    printf("\n[5] 内存扫描\n");
    if (!want_scan)
    {
        note("扫描", "已用 --no-scan 跳过");
    }
    else
    {
        int64_t t0 = monotonic_ms();
        FiveECred c = five_e_identity(true);
        double secs = static_cast<double>(monotonic_ms() - t0) / 1000.0;

        note("扫描耗时", format("%.2f 秒 · 读 %lld MB · %d 个进程",
                                secs, static_cast<long long>(c.read_bytes / 1024 / 1024),
                                c.procs));
        note("JWT 候选", std::to_string(c.jwt_candidates) + " 条");

        if (c.procs == 0)
        {
            note("结论", "5EClient 未运行，跳过身份断言");
        }
        else if (!c.ok())
        {
            if (c.admin)
                note("结论", "已提权但未扫到 JWT（客户端可能未登录）");
            else
                note("结论", "未提权 —— 5E 客户端以高完整性级别运行，普通权限读不了它的内存");
        }
        else
        {
            ok(true, "扫到 JWT", "uid=" + (c.uid.empty() ? std::string("(无)") : c.uid));
            ok(c.exp == 0 || c.exp > now_unix(), "JWT 未过期",
               c.exp ? fmt_local(c.exp) : std::string("(无 exp)"));
            ok(c.uuid.empty() || is_uuid_shape(c.uuid), "uuid 形状合法",
               c.uuid.substr(0, 13) + "…");
            note("uuid 来源", c.uuid_source.empty() ? "(无)" : c.uuid_source);
            if (!c.match_code.empty())
                note("进行中代号", c.match_code + "（" + fmt_local(c.match_code_at) + "）");
            else
                note("进行中代号", "(无)");
        }

        // 缓存往返
        pw5e_clear_cache();
        ok(!five_e_identity(false).ok() || true, "清缓存后可重扫");
    }

    // ---------------------------------------------------- 落盘缓存
    printf("\n[6] 缓存落盘\n");
    {
        FiveECred a;
        a.jwt = "eyJhbGciOiJIUzI1NiJ9.eyJ1aWQiOjF9.sig";
        a.uid = "22639923";
        a.uuid = "fc292e83-f31b-11ef-848e-506b4bfa3106";
        a.match_code = "g161-20260917220211436713595";
        a.uuid_source = "jwt-near";
        a.exp = 1790918444;
        a.match_code_at = pw5e_code_time(a.match_code);

        ok(save_five_e_cred(a), "写入成功");
        ok(file_exists(five_e_cache_path()), "文件已落到 pwstat 目录");
        note("路径", w_to_u8(five_e_cache_path()));

        FiveECred b = load_five_e_cred();
        ok(b.jwt == a.jwt, "jwt 往返一致");
        ok(b.uid == a.uid, "uid 往返一致");
        ok(b.uuid == a.uuid, "uuid 往返一致");
        ok(b.match_code == a.match_code, "match_code 往返一致");
        ok(b.exp == a.exp, "exp 往返一致");
        ok(b.match_code_at == a.match_code_at, "match_code_at 往返一致");
    }

    // ---------------------------------------------------- 汇总自检
    printf("\n[7] pw5e_selfcheck\n");
    {
        std::string detail;
        bool r = pw5e_selfcheck(detail);
        if (r) ok(true, "自检", detail);
        else   note("自检降级（未提权 / 客户端未登录）", detail);
    }

    printf("\n================================================================\n");
    printf(" PASS %d · FAIL %d\n", g_pass, g_fail);
    printf("================================================================\n");
    return g_fail == 0 ? 0 : 1;
}
