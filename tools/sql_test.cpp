// sql_test.cpp -- SQLite 只读读取器自测
//
// 两段：
//   [1] 离线：信封拆分形状判定
//   [2] 真机：打开 %APPDATA%\Wmpvp\db\<sid>.IPC.db，找到
//       COMMON_GET_QUERY_MATCH_PLAYER_REQ 那条缓存，解密 data 字段，
//       解析 players_info —— 这一步直接证明「房间里/选图阶段拿得到 10 个人」。
#include <windows.h>

#include <cstdio>
#include <string>
#include <vector>

#include "../src/base.h"
#include "../src/json.h"
#include "../src/pwapi.h"
#include "../src/sqlite_lite.h"
#include "../src/wmcred.h"

using namespace csbox;
using namespace csbox::sqlite;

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

int wmain(int, wchar_t**)
{
    SetConsoleOutputCP(CP_UTF8);

    printf("================================================================\n");
    printf(" CS Box C++ / SQLite 只读读取器\n");
    printf("================================================================\n");

    // ---------------------------------------------------------- [1] 信封
    printf("[1] 缓存字段信封\n");
    {
        struct C { const char* text; bool ok; const char* head; const char* tail; };
        const C cs[] = {
            { "123456$$AAAA", true,  "123456", "AAAA" },
            { "000000$$x",    true,  "000000", "x"    },
            { "12345$$AAAA",  false, "",       ""     },
            { "1234567$$A",   false, "",       ""     },
            { "abcdef$$AAAA", false, "",       ""     },
            { "123456AAAA",   false, "",       ""     },
            { "123456$$",     false, "",       ""     },
        };
        int good = 0;
        for (const C& c : cs)
        {
            std::string p, b;
            bool got = split_envelope(c.text, p, b);
            if (got == c.ok && (!got || (p == c.head && b == c.tail))) ++good;
        }
        ok(good == 7, "7 例形状判定", format("%d/7", good));
    }

    // ---------------------------------------------------------- [2] 真机库
    printf("[2] 真机 IPC.db\n");

    std::string sid = detect_active_account();
    if (sid.empty())
    {
        note("当前账号", "未检出（跳过真机部分）");
        printf("\n PASS %d · FAIL %d\n", g_pass, g_fail);
        return g_fail ? 1 : 0;
    }
    note("当前账号", sid);

    // 诊断：把路径链上的每一环打出来，失败时能一眼看出卡在哪
    {
        std::wstring root = wmpvp_root();
        note("wmpvp_root", w_to_u8(root));

        std::wstring base = root + L"\\db\\" + u8_to_w(sid) + L".IPC.db";
        note("主库路径", w_to_u8(base));
        note("主库存在", GetFileAttributesW(base.c_str()) == INVALID_FILE_ATTRIBUTES ? "否" : "是");
        note("主库字节", std::to_string((long long)(read_file(base) ? read_file(base)->size() : 0)));

        std::wstring tmp = L"";
        {
            wchar_t buf[MAX_PATH * 2] = {0};
            DWORD n = GetTempPathW(MAX_PATH * 2, buf);
            if (n > 0 && n < MAX_PATH * 2) tmp.assign(buf, n);
        }
        note("temp_dir", w_to_u8(tmp));

        std::wstring dir = tmp;
        if (!dir.empty() && dir.back() == L'\\') dir.pop_back();
        dir += L"\\csbox_ipc_" + u8_to_w(sid);
        note("目标目录", w_to_u8(dir));
        note("make_dirs", make_dirs(dir) ? "成功" : "失败");
        note("目录存在", dir_exists(dir) ? "是" : "否");

        std::wstring dst = dir + L"\\db";
        BOOL cp = CopyFileW(base.c_str(), dst.c_str(), FALSE);
        note("CopyFileW", cp ? "成功" : format("失败 GetLastError=%lu", (unsigned long)GetLastError()));
        note("副本存在", GetFileAttributesW(dst.c_str()) == INVALID_FILE_ATTRIBUTES ? "否" : "是");
    }

    std::wstring copy = ipc_db_copy_dir(sid);
    ok(!copy.empty(), "三件套复制到临时目录", w_to_u8(copy));

    csbox::sqlite::Database zdb;
    std::string zerr;
    bool zok = csbox::sqlite::open_ipc_db(sid, zdb, &zerr);
    note("debug_info", zok ? zdb.debug_info() : ("打开失败 " + zerr));

    Database db;
    std::string err;
    if (!open_ipc_db(sid, db, &err))
    {
        ok(false, "打开 IPC.db", err);
        printf("\n PASS %d · FAIL %d\n", g_pass, g_fail);
        return 1;
    }
    ok(true, "打开 IPC.db", format("页大小 %d · 页数 %d", db.page_size(), db.page_count()));
    ok(db.page_size() >= 512 && (db.page_size() & (db.page_size() - 1)) == 0, "页大小是 2 的幂");
    ok(!db.tables().empty(), "解析出表", format("%d 张", (int)db.tables().size()));

    // sqlite_master 里应该有 IPC_MEMORY_CACHE__prod
    const TableSchema* t = db.table("IPC_MEMORY_CACHE__prod");
    ok(t != nullptr, "找到 IPC_MEMORY_CACHE__prod");
    if (!t)
    {
        printf("\n PASS %d · FAIL %d\n", g_pass, g_fail);
        return 1;
    }
    ok(!t->columns.empty(), "解析出列名", format("%d 列", (int)t->columns.size()));

    std::string cols;
    for (const Column& c : t->columns)
    {
        if (!cols.empty()) cols += ", ";
        cols += c.name;
    }
    note("列", cols);

    // 列名应当和 Python 版 SELECT 的 four 列对得上
    ok(t->column_index("org") >= 0, "有 org 列");
    ok(t->column_index("data") >= 0, "有 data 列");
    ok(t->column_index("update_time") >= 0, "有 update_time 列");
    ok(t->column_index("expire_time") >= 0, "有 expire_time 列");

    int total = 0;
    db.scan("IPC_MEMORY_CACHE__prod", [&](const Row&) -> bool { ++total; return true; }, nullptr);
    ok(total > 0, "全表扫描出行", format("%d 行", total));

    // 把库里现有的 org 值列出来（客户端此刻不在房间阶段时能看出来）
    {
        int io = t->column_index("org");
        std::vector<std::string> orgs;
        db.scan("IPC_MEMORY_CACHE__prod", [&](const Row& r) -> bool {
            if ((size_t)io < r.size())
            {
                std::string v = r[io].as_text();
                bool dup = false;
                for (const std::string& x : orgs) if (x == v) { dup = true; break; }
                if (!dup) orgs.push_back(v);
            }
            return true;
        }, nullptr, 200000);
        std::string all;
        for (size_t i = 0; i < orgs.size() && i < 8; ++i)
        {
            if (!all.empty()) all += " · ";
            all += orgs[i];
        }
        note("库内 org", format("%d 种 → %s", (int)orgs.size(), all.c_str()));
    }

    // 本场玩家记录。客户端只在「进房间 / 选图」时批量查一次本场 10 人，
    // 那条 org 平时不在库里 —— 缺了不算失败，只报告。
    Row row;
    bool found = db.latest_text_row("IPC_MEMORY_CACHE__prod",
                                    "org", "COMMON_GET_QUERY_MATCH_PLAYER_REQ",
                                    "update_time", row);
    if (!found)
        note("本场玩家记录", "无（客户端此刻不在房间/选图阶段，与 Python 版同义）");
    if (!found)
    {
        printf("\n PASS %d · FAIL %d\n", g_pass, g_fail);
        return g_fail ? 1 : 0;
    }
    ok(true, "找到本场玩家记录（COMMON_GET_QUERY_MATCH_PLAYER_REQ）");

    int ic = t->column_index("data");
    int it = t->column_index("update_time");
    int ie = t->column_index("expire_time");

    int64_t ts  = (size_t)it < row.size() ? row[(size_t)it].as_time_sec() : 0;
    int64_t exp = (size_t)ie < row.size() ? row[(size_t)ie].as_time_sec() : 0;
    int64_t age = ts ? now_unix() - ts : 0;

    note("update_time", format("%lld (%s)", (long long)ts, fmt_local(ts).c_str()));
    note("expire_time", exp ? format("%lld (%s)", (long long)exp, fmt_local(exp).c_str()) : "无");
    note("记录年龄", format("%lld 秒", (long long)age));

    std::string raw = (size_t)ic < row.size() ? row[(size_t)ic].as_text() : "";
    ok(!raw.empty(), "data 列非空", format("%d 字节", (int)raw.size()));

    std::string prefix, b64;
    ok(split_envelope(raw, prefix, b64), "data 是 <6位>$$<base64> 形态", "前缀 " + prefix);

    Json obj = decrypt_envelope(prefix, raw);
    ok(obj.is_object(), "AES-256-ECB 解密成功");
    if (!obj.is_object())
    {
        printf("\n PASS %d · FAIL %d\n", g_pass, g_fail);
        return 1;
    }

    const Json& info = obj.get("data.players_info");
    ok(info.is_object(), "解出 data.players_info");
    if (!info.is_object())
    {
        note("顶层键", format("%d 个", (int)obj.items().size()));
        printf("\n PASS %d · FAIL %d\n", g_pass, g_fail);
        return g_fail ? 1 : 0;
    }

    ok(info.items().size() == 10, "本场 10 个玩家",
       format("%d 人", (int)info.items().size()));

    bool anyone = false;
    for (const auto& kv : info.items())
    {
        const Json& p = kv.second;
        std::string nick = p["nickname"].as_str();
        if (nick.empty()) nick = p["name"].as_str();
        int64_t sc = p["score"].as_int(0);
        std::string grade = p["ladderGrade"].as_str();
        if (!nick.empty()) anyone = true;

        printf("      %s  %-24s score=%-6lld %s\n",
               kv.first.c_str(), nick.c_str(), (long long)sc, grade.c_str());
    }
    ok(anyone, "至少一人有昵称");
    ok(info.items().count(sid) > 0, "自己在本场名单里");

    // 列名和 Python 版 SELECT 的字段名一致，这样两边分片能直接对拍
    printf("\n PASS %d · FAIL %d\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
