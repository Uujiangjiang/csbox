#include "matchstate.h"

#include <windows.h>
#include <tlhelp32.h>

#include <algorithm>
#include <cstdio>
#include <ctime>

#include "base.h"

namespace csbox {

// ------------------------------------------------------------------ 特征串

const char* MS_5E_PATTERNS[4]  = { "5eclient", "5e对战平台", "5earena", nullptr };
const char* MS_PW_PATTERNS[3]  = { "完美世界竞技平台", "perfectworldarena", nullptr };
const char* MS_GAME_PROCS[3]   = { "cs2.exe", "csgo.exe", nullptr };

// ------------------------------------------------------------------ 进程

std::vector<ProcInfo> list_processes()
{
    std::vector<ProcInfo> out;

    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return out;

    PROCESSENTRY32W pe{};
    pe.dwSize = sizeof(pe);

    if (Process32FirstW(snap, &pe))
    {
        do
        {
            ProcInfo p;
            p.name = lower(w_to_u8(pe.szExeFile));
            p.pid  = pe.th32ProcessID;

            // 判提权：能拿到 PROCESS_QUERY_LIMITED_INFORMATION 说明同级别或更低
            // （5E 客户端跑在更高完整性级别，普通权限打不开它的句柄）
            HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, p.pid);
            p.elevated = (h == nullptr);
            if (h) CloseHandle(h);

            out.push_back(std::move(p));
        } while (Process32NextW(snap, &pe));
    }

    CloseHandle(snap);
    return out;
}

bool proc_name_contains(const std::string& name, const std::string& pat)
{
    if (pat.empty()) return false;
    return lower(name).find(lower(pat)) != std::string::npos;
}

// ------------------------------------------------------------------ 判定

ClientState client_running()
{
    ClientState s;

    for (const ProcInfo& p : list_processes())
    {
        for (int i = 0; MS_5E_PATTERNS[i]; ++i)
        {
            if (proc_name_contains(p.name, MS_5E_PATTERNS[i]))
            {
                s.five_e = true;
                s.five_e_procs.push_back(p.name);
                break;
            }
        }

        for (int i = 0; MS_PW_PATTERNS[i]; ++i)
        {
            if (proc_name_contains(p.name, MS_PW_PATTERNS[i]))
            {
                s.perfect = true;
                s.perfect_procs.push_back(p.name);
                break;
            }
        }

        for (int i = 0; MS_GAME_PROCS[i]; ++i)
        {
            if (p.name == MS_GAME_PROCS[i])
            {
                s.cs2 = true;
                if (s.game_proc.empty()) s.game_proc = p.name;
            }
        }
    }

    // 去重（客户端常见多个同名进程）
    auto uniq = [](std::vector<std::string>& v) {
        std::sort(v.begin(), v.end());
        v.erase(std::unique(v.begin(), v.end()), v.end());
    };
    uniq(s.five_e_procs);
    uniq(s.perfect_procs);

    return s;
}

uint32_t five_e_pid()
{
    for (const ProcInfo& p : list_processes())
        for (int i = 0; MS_5E_PATTERNS[i]; ++i)
            if (proc_name_contains(p.name, MS_5E_PATTERNS[i]))
                return p.pid;
    return 0;
}

uint32_t perfect_pid()
{
    for (const ProcInfo& p : list_processes())
        for (int i = 0; MS_PW_PATTERNS[i]; ++i)
            if (proc_name_contains(p.name, MS_PW_PATTERNS[i]))
                return p.pid;
    return 0;
}

// ------------------------------------------------------------------ 代号时间

int64_t match_code_time(const std::string& code)
{
    size_t dash = code.find('-');
    if (dash == std::string::npos) return 0;

    std::string head = code.substr(dash + 1);
    if (head.size() < 14) return 0;

    std::string ts = head.substr(0, 14);
    for (char ch : ts)
        if (ch < '0' || ch > '9') return 0;

    int Y = 0, M = 0, D = 0, h = 0, mi = 0, sec = 0;
    if (sscanf(ts.c_str(), "%4d%2d%2d%2d%2d%2d", &Y, &M, &D, &h, &mi, &sec) != 6) return 0;
    if (Y < 2000 || Y > 2100 || M < 1 || M > 12 || D < 1 || D > 31) return 0;

    std::tm tmv{};
    tmv.tm_year = Y - 1900;
    tmv.tm_mon  = M - 1;
    tmv.tm_mday = D;
    tmv.tm_hour = h;
    tmv.tm_min  = mi;
    tmv.tm_sec  = sec;
    tmv.tm_isdst = -1;

    time_t t = mktime(&tmv);
    return t > 0 ? static_cast<int64_t>(t) : 0;
}

bool match_code_fresh(const std::string& code, int64_t max_age)
{
    int64_t t = match_code_time(code);
    if (t <= 0) return false;
    int64_t age = now_unix() - t;
    return age >= -300 && age <= max_age;
}

// ------------------------------------------------------------------ 快照

Json MatchSnapshot::to_json() const
{
    Json j = Json::object();
    j["in_match"] = Json(in_match);
    j["reason"]   = Json(reason);

    Json c = Json::object();
    c["5e"]      = Json(clients.five_e);
    c["perfect"] = Json(clients.perfect);
    c["cs2"]     = Json(clients.cs2);
    c["game"]    = Json(clients.game_proc);
    j["clients"] = c;

    j["match_code"]   = Json(match_code);
    j["match_status"] = Json(static_cast<int64_t>(match_status));
    j["status_text"]  = Json(status_text);
    j["checked_at"]   = Json(checked_at);
    return j;
}

MatchSnapshot snapshot()
{
    MatchSnapshot s;
    s.clients = client_running();
    s.checked_at = now_unix();

    if (!s.clients.any_client())
    {
        s.reason = "两个平台的客户端都没在跑";
        if (s.clients.cs2) s.reason += "（只有游戏本体）";
        return s;
    }

    std::vector<std::string> who;
    if (s.clients.five_e)  who.push_back("5E");
    if (s.clients.perfect) who.push_back("完美");

    std::string joined;
    for (size_t i = 0; i < who.size(); ++i)
    {
        if (i) joined += " + ";
        joined += who[i];
    }

    s.reason = "客户端在线：" + joined;
    if (s.clients.cs2) s.reason += " · 游戏本体已启动";
    s.in_match = s.clients.cs2;   // 进程层的粗判；细判由上层用 match_code 补充

    return s;
}

// ------------------------------------------------------------------ 自检

bool matchstate_selfcheck(std::string& detail)
{
    ClientState s = client_running();

    detail = "5E ";
    detail += s.five_e ? "在线" : "离线";
    if (!s.five_e_procs.empty()) detail += "(" + s.five_e_procs[0] + ")";
    detail += " · 完美 ";
    detail += s.perfect ? "在线" : "离线";
    if (!s.perfect_procs.empty()) detail += "(" + s.perfect_procs[0] + ")";
    detail += " · 游戏 ";
    detail += s.cs2 ? s.game_proc : "未启动";

    // 代号时间解析
    int64_t t = match_code_time("g161-20260917220211436713595");
    if (t > 0)
    {
        detail += " · 代号时间解析 ";
        detail += fmt_local(t);
    }

    return true;
}

} // namespace csbox
