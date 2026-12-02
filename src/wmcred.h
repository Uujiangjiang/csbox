// CS Box C++ 版 · 完美世界本地凭据与账号检测
//
// 全部走 %APPDATA%\Wmpvp 下的落盘文件，**不需要管理员权限**。
//
// 换账号的坑：pw_credentials.json 里那份凭据的 JWT 有 7 天效期，换号后它还是
// 有效的，于是不会被重扫，所有按 uid 取的接口都查到旧账号头上 —— 界面上看着
// 就是"不刷新"。所以要有一个纯本地的、能反映**当前**登录账号的信号：
//
//   1) cdn-probe.json 的 reportedSteamId   客户端启动时上报，最新最准
//   2) db\<steamid>.IPC.db 里 mtime 最新的   一登录就建库
//   3) setting\game.json 的 pwaDotSprayEnsuredIds 末位   兜底
//
// 三路都取不到时返回空串，调用方退回凭据里的 steamid。

#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace csbox {

// ------------------------------------------------------------------ 类型

struct Credentials
{
    std::string access_token;
    std::string jt;          // Pwa-Jt，JWT
    std::string steamid;
    int64_t     saved_at = 0;

    bool valid() const { return !access_token.empty(); }
    bool has_jt() const { return !jt.empty(); }

    // JWT 的 exp 字段（unix 秒）。解析失败返回 0。
    int64_t jwt_exp() const;
    bool    jwt_expired() const;
};

// ------------------------------------------------------------------ 路径

// %APPDATA%\Wmpvp
std::wstring wmpvp_root();

// %APPDATA%\pwstat\pw_credentials.json
std::wstring credentials_path();

// ------------------------------------------------------------------ 凭据

// 读取；不存在或格式不对时返回 valid()==false 的空对象
Credentials load_credentials();

// 原子写入。返回是否成功。
bool save_credentials(const Credentials& c);

// ------------------------------------------------------------------ 账号

// steamid64 形状：17 位、7656119 开头
bool is_steamid64(const std::string& s);

// 从 cdn-probe.json 取
std::string account_from_cdn_probe();

// 从 db\<steamid>.IPC.db 的文件 mtime 取最新的那个
std::string account_from_ipc_db();

// 从 setting\game.json 兜底
std::string account_from_game_json();

// 三路依次尝试，返回第一个命中的。全失败返回空串。
std::string detect_active_account();

// ------------------------------------------------------------------ 登录态抓取

// 完美客户端（Electron 版）的 HTTP 缓存根目录：
//   %APPDATA%\perfectworldarena\Cache
// 客户端把 access_token 明文拼在请求 URL 的查询串里，随 Chromium 缓存落盘。
// 这是磁盘上唯一还能看到 token 的地方（Cookies / Local Storage / 日志都没有）。
std::wstring client_cache_root();

// 从客户端缓存里抓一份当前账号可用的凭据，并写入 pw_credentials.json。
// 失败返回 false，why 里带中文原因；不抛异常。
bool capture_credentials(Credentials& out, std::string* why = nullptr);

// 业务层唯一应该调用的入口：读落盘凭据，缺失 / 过期 / 与当前登录账号不符时
// 先尝试自动抓一份。直接调 load_credentials() 会永远读不到刚登录的账号 ——
// 因为 pw_credentials.json 只有这里会写。
Credentials ensure_credentials(std::string* why = nullptr);

// ------------------------------------------------------------------ 其它

// 读 %APPDATA%\Wmpvp\db\<steamid>.IPC.db（连同 -wal / -shm 一起复制到临时目录再读）
// 返回文件字节；失败返回 false。
bool read_ipc_db(const std::string& steamid, std::vector<uint8_t>& out);

// 把 db / -wal / -shm 三件套复制到临时目录，返回**复制后主库的完整路径**。
// 客户端独占该库，只读打开看不到 WAL 里的最新行 —— 想解析必须走这份副本。
// 路径形如 %TEMP%\csbox_ipc_<steamid>\db，伴随文件是同目录下的 db-wal / db-shm。
// 失败返回空串。
std::wstring ipc_db_copy_dir(const std::string& steamid);

bool wmcred_selfcheck(std::string& detail);

} // namespace csbox
