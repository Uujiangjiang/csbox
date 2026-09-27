// pw5e.h -- 5E 客户端进程内存扫描：登录态 JWT、账号 uuid、比赛代号
//
// 5E 客户端把 `Authorization: Bearer eyJ...` 明文放在进程堆里，扫内存就能拿到。
// 同一个堆里还留着历史对局的比赛代号（g161-2026...），代号自带开局时间戳，
// 因此新鲜度自己就能算，不用信文件 mtime。
//
// 需要管理员权限：5E 客户端以高完整性级别运行，普通权限 OpenProcess 会被拒。
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "json.h"

namespace csbox
{
// 5E 客户端主进程名（不含路径，比对时大小写不敏感）
extern const char* const PW5E_PROC_NAMES[2];   // {"5EClient.exe", nullptr}

// 扫一次内存很贵：结果缓存 15 秒。轮询间隔 5 秒，缓存略长于它才不会每轮全量扫，
// 又短到开新局十几秒内能被认出来。
constexpr int64_t PW5E_MEM_TTL_MS = 15000;

// 单块区域超过 64 MB 直接跳过：那不是数据堆，是显存映射之类的空洞。
constexpr size_t PW5E_MAX_REGION = 64u * 1024u * 1024u;

// 以 JWT 为中心前后各看这么多字节找 uuid（实测 uuid 就贴在 token 旁边）。
constexpr int PW5E_NEAR_WINDOW = 400;

// 判 JWT 是否过期用的时间基准
int64_t pw5e_now();

// ------------------------------------------------------------ 形状判定
bool is_jwt_shape(const std::string& s);      // eyJxxx.yyy.zzz
bool is_uuid_shape(const std::string& s);     // 8-4-4-4-12 hex
std::string lower_ascii(const std::string& s);

// 解 JWT 中段 payload（base64url），失败返回 Null
Json jwt_payload(const std::string& token);

// 比赛代号里前 14 位就是开局时间（YYYYMMDDHHMMSS），解成本地 unix 秒。
// 形状不对返回 0。与 matchstate 的 match_code_time 同语义。
int64_t pw5e_code_time(const std::string& code);

// ------------------------------------------------------------ 扫描
std::vector<uint32_t> pw5e_pids();
bool is_admin();

struct ScanHit
{
    size_t bytes = 0;
    // 出现频次表：值 -> 次数
    std::vector<std::pair<std::string, int>> jwt;
    std::vector<std::pair<std::string, int>> near_uuid;
    std::vector<std::pair<std::string, int>> archive_uuid;
    std::vector<std::pair<std::string, int>> match_code;
};

// max_bytes > 0 时读到这个量就停（快速失败用，正常传 0 = 不限）
ScanHit pw5e_scan_pid(uint32_t pid, size_t max_bytes = 0);
ScanHit pw5e_scan_memory(size_t max_bytes = 0, size_t* read_bytes = nullptr,
                         double* seconds = nullptr, int* proc_count = nullptr);

// ------------------------------------------------------------ 身份
struct FiveECred
{
    std::string jwt;
    std::string uid;
    std::string uuid;
    std::string match_code;
    std::string uuid_source;     // "jwt-near" / "archive" / ""
    int64_t exp = 0;
    int64_t match_code_at = 0;
    int64_t scanned_at = 0;      // 本地单调钟毫秒
    int64_t read_bytes = 0;
    int jwt_candidates = 0;
    int procs = 0;
    bool admin = false;

    bool ok() const { return !jwt.empty(); }
    // 是否够新（PW5E_MEM_TTL_MS 内扫的）
    bool fresh() const;
};

// 扫一遍拿身份（带 15 秒缓存，force=true 无视缓存）
FiveECred five_e_identity(bool force = false, size_t max_bytes = 0);

// 内存里最新的比赛代号；超过 max_age_s 就返回空串
std::string five_e_live_match_code(int64_t max_age_s = 14400, bool force = false);

// ------------------------------------------------------------ 落盘缓存
std::wstring five_e_cache_path();       // %APPDATA%\pwstat\5e_credentials.json
bool save_five_e_cred(const FiveECred& c);
FiveECred load_five_e_cred();
void pw5e_clear_cache();

// 拿 5E 侧玩家 uuid（用于 match_detail 之外的一些接口；需要 match_code + uid）
std::string api_uuid(const std::string& match_code, const std::string& uid,
                     int timeout_ms = 15000);

bool pw5e_selfcheck(std::string& detail);

}  // namespace csbox
