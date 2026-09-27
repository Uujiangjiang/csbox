// CS Box C++ 版 · 对局状态判定
//
// 三层判据，从粗到细：
//   1) 进程层 —— 5E / 完美 客户端在不在跑，CS2 在不在跑
//   2) 身份层 —— 5E 客户端内存里的 matchCode（见 pw5e）
//   3) 数据层 —— 5E 的 level_info.match_status
//
// 注意：客户端进程列表用 Toolhelp32 直接枚举，不起 tasklist 子进程 ——
// 后者每次要几十毫秒，15 秒一轮的轮询里不值得。

#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "json.h"

namespace csbox {

// 客户端进程特征串（小写匹配）
extern const char* MS_5E_PATTERNS[4];       // "5eclient" / "5e对战平台" / "5earena" / nullptr
extern const char* MS_PW_PATTERNS[3];       // "完美世界竞技平台" / "perfectworldarena" / nullptr
extern const char* MS_GAME_PROCS[3];        // "cs2.exe" / "csgo.exe" / nullptr

// 本地缓存超过这么久就算过期（秒）—— 4 小时
constexpr int64_t MS_STORAGE_MAX_AGE = 14400;

struct ProcInfo
{
    std::string name;       // 小写进程名
    uint32_t    pid = 0;
    bool        elevated = false;   // 是否以管理员身份运行（5E 需要）
};

// 全部进程（只读名字和 pid，不打开句柄，很快）
std::vector<ProcInfo> list_processes();

// 进程名里是否含某个特征串（大小写不敏感）
bool proc_name_contains(const std::string& name, const std::string& pat);

struct ClientState
{
    bool five_e = false;        // 5E 客户端在跑
    bool perfect = false;       // 完美客户端在跑
    bool cs2 = false;           // 游戏本体在跑
    std::vector<std::string> five_e_procs;
    std::vector<std::string> perfect_procs;
    std::string game_proc;      // cs2.exe 或 csgo.exe

    bool any_client() const { return five_e || perfect; }
};

// 枚举一次进程，判三件事
ClientState client_running();

// 5E 客户端的 pid（没有返回 0）—— 扫内存用
uint32_t five_e_pid();

// 完美客户端的 pid（没有返回 0）
uint32_t perfect_pid();

struct MatchSnapshot
{
    bool        in_match = false;
    std::string reason;         // 人话解释为什么这么判
    ClientState clients;
    std::string match_code;     // 5E 的代号，如 g161-20260917220211436713595
    int         match_status = -1;
    std::string status_text;    // "常规对局" / "定级赛中"
    int64_t     checked_at = 0;

    Json to_json() const;
};

// 综合快照。需要 5E 内存才准的部分由 pw5e 提供，这里只用进程层 + 本地缓存。
MatchSnapshot snapshot();

// 5E 代号里自带开局时间戳：g161-20260917220211436713595 的连字符后前 14 位
// 是 YYYYMMDDHHMMSS。★ 文件 mtime 完全不可信 —— 客户端重启会把旧代号原样
// 重写，mtime 变成新的。只有这个内嵌时间戳能判新鲜度。
int64_t match_code_time(const std::string& code);

// 代号是否还在有效期（内嵌时间戳距今不超过 max_age 秒）
bool match_code_fresh(const std::string& code, int64_t max_age = MS_STORAGE_MAX_AGE);

bool matchstate_selfcheck(std::string& detail);

} // namespace csbox
