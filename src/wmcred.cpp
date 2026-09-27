#include "wmcred.h"
#include "base.h"
#include "json.h"

#include <windows.h>

#include <utility>

namespace csbox {

// ------------------------------------------------------------------ JWT

namespace {

// base64url 解码（JWT 用的 url-safe 变体，可能不带 padding）
bool b64url_decode(const std::string& in, std::string& out)
{
    auto val = [](char c) -> int {
        if (c >= 'A' && c <= 'Z') return c - 'A';
        if (c >= 'a' && c <= 'z') return c - 'a' + 26;
        if (c >= '0' && c <= '9') return c - '0' + 52;
        if (c == '-') return 62;
        if (c == '_') return 63;
        return -1;
    };

    out.clear();
    out.reserve(in.size() * 3 / 4 + 3);
    int buf = 0, bits = 0;
    for (char c : in)
    {
        if (c == '=' || c == '\r' || c == '\n') continue;
        int v = val(c);
        if (v < 0) return false;
        buf = (buf << 6) | v;
        bits += 6;
        if (bits >= 8)
        {
            bits -= 8;
            out.push_back(static_cast<char>((buf >> bits) & 0xFF));
        }
    }
    return true;
}

// 从文件读文本，并吃掉 UTF-8 BOM（PowerShell 写出来的 json 常带）
std::string read_text_nobom(const std::wstring& path)
{
    auto r = read_text(path);
    if (!r) return "";
    std::string s = std::move(*r);
    if (s.size() >= 3 && static_cast<unsigned char>(s[0]) == 0xEF
                       && static_cast<unsigned char>(s[1]) == 0xBB
                       && static_cast<unsigned char>(s[2]) == 0xBF)
        s.erase(0, 3);
    return s;
}

std::wstring temp_dir()
{
    wchar_t buf[MAX_PATH * 2] = {0};
    DWORD n = GetTempPathW(MAX_PATH * 2, buf);
    if (n == 0 || n >= MAX_PATH * 2) return L"";
    std::wstring s(buf, n);
    while (!s.empty() && (s.back() == L'\\' || s.back() == L'/')) s.pop_back();
    return s;
}

} // namespace

int64_t Credentials::jwt_exp() const
{
    if (jt.empty()) return 0;

    size_t p1 = jt.find('.');
    if (p1 == std::string::npos) return 0;
    size_t p2 = jt.find('.', p1 + 1);
    std::string payload = (p2 == std::string::npos) ? jt.substr(p1 + 1)
                                                    : jt.substr(p1 + 1, p2 - p1 - 1);

    std::string raw;
    if (!b64url_decode(payload, raw)) return 0;

    Json j = Json::parse(raw);
    if (!j.is_object()) return 0;

    const Json& exp = j["exp"];
    if (exp.is_null()) return 0;
    return exp.as_int(0);
}

bool Credentials::jwt_expired() const
{
    int64_t e = jwt_exp();
    if (e <= 0) return false;   // 解不出来就别急着判它过期
    return e <= now_unix() + 60;
}

// ------------------------------------------------------------------ 路径

std::wstring wmpvp_root()
{
    std::wstring app = appdata_dir();
    if (app.empty()) return L"";
    if (app.back() != L'\\') app.push_back(L'\\');
    return app + L"Wmpvp";
}

std::wstring credentials_path()
{
    std::wstring d = pwstat_dir();
    if (d.empty()) return L"";
    if (d.back() != L'\\') d.push_back(L'\\');
    return d + L"pw_credentials.json";
}

// ------------------------------------------------------------------ 凭据

Credentials load_credentials()
{
    Credentials c;
    std::wstring p = credentials_path();
    if (p.empty()) return c;

    std::string text = read_text_nobom(p);
    if (text.empty()) return c;

    Json j = Json::parse(text);
    if (!j.is_object()) return c;

    c.access_token = j["access_token"].as_str();
    c.jt           = j["jt"].as_str();
    if (c.jt.empty()) c.jt = j["pwa_jt"].as_str();
    c.steamid      = j["steamid"].as_str();
    c.saved_at     = j["saved_at"].as_int(0);

    return c;
}

bool save_credentials(const Credentials& c)
{
    std::wstring p = credentials_path();
    if (p.empty()) return false;

    Json j = Json::object();
    j["access_token"] = Json(c.access_token);
    j["jt"]           = Json(c.jt);
    j["steamid"]      = Json(c.steamid);
    j["saved_at"]     = Json(static_cast<int64_t>(now_unix()));

    return write_text_atomic(p, j.dump(2));
}

// ------------------------------------------------------------------ 账号

bool is_steamid64(const std::string& s)
{
    // 与 pwapi.py 的 _STEAMID_RE = ^7656119\d{10}$ 完全一致：17 位、前缀 7656119
    if (s.size() != 17) return false;
    if (s.compare(0, 7, "7656119") != 0) return false;
    for (size_t i = 7; i < 17; ++i)
        if (s[i] < '0' || s[i] > '9') return false;
    return true;
}

std::string account_from_cdn_probe()
{
    std::wstring root = wmpvp_root();
    if (root.empty()) return "";

    std::string text = read_text_nobom(root + L"\\cdn-probe.json");
    if (text.empty()) return "";

    Json j = Json::parse(text);
    if (!j.is_object()) return "";

    std::string sid = j["reportedSteamId"].as_str();
    if (sid.empty()) sid = j["steamId"].as_str();
    if (sid.empty()) sid = j["steamid"].as_str();

    return is_steamid64(sid) ? sid : std::string();
}

std::string account_from_ipc_db()
{
    std::wstring root = wmpvp_root();
    if (root.empty()) return "";

    std::wstring dir = root + L"\\db";
    WIN32_FIND_DATAW fd{};
    HANDLE h = FindFirstFileW((dir + L"\\*.IPC.db").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return "";

    std::string best;
    ULONGLONG best_time = 0;
    do
    {
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;

        // 文件名形如 76561199246919683.IPC.db
        std::wstring stem = fd.cFileName;
        size_t dot = stem.rfind(L'.');
        if (dot != std::wstring::npos) stem = stem.substr(0, dot);
        dot = stem.rfind(L'.');
        if (dot != std::wstring::npos) stem = stem.substr(0, dot);

        std::string sid = w_to_u8(stem);
        if (!is_steamid64(sid)) continue;

        ULONGLONG t = (static_cast<ULONGLONG>(fd.ftLastWriteTime.dwHighDateTime) << 32)
                    | fd.ftLastWriteTime.dwLowDateTime;
        if (t > best_time)
        {
            best_time = t;
            best = sid;
        }
    } while (FindNextFileW(h, &fd));
    FindClose(h);

    return best;
}

std::string account_from_game_json()
{
    std::wstring root = wmpvp_root();
    if (root.empty()) return "";

    std::string text = read_text_nobom(root + L"\\setting\\game.json");
    if (text.empty()) return "";

    Json j = Json::parse(text);
    if (!j.is_object()) return "";

    // pwaDotSprayEnsuredIds 是历史登录过的账号列表，末位最新
    const Json& arr = j["pwaDotSprayEnsuredIds"];
    if (arr.is_array() && arr.size() > 0)
    {
        std::string sid = arr.at(arr.size() - 1).as_str();
        if (is_steamid64(sid)) return sid;
    }

    // 退一步：整个对象里找任意一个像 steamid 的字符串值
    for (const auto& kv : j.items())
    {
        std::string v = kv.second.as_str();
        if (is_steamid64(v)) return v;
    }
    return "";
}

std::string detect_active_account()
{
    std::string sid = account_from_cdn_probe();
    if (!sid.empty()) return sid;

    sid = account_from_ipc_db();
    if (!sid.empty()) return sid;

    return account_from_game_json();
}

// ------------------------------------------------------------------ IPC

std::wstring ipc_db_copy_dir(const std::string& steamid)
{
    if (!is_steamid64(steamid)) return L"";

    std::wstring root = wmpvp_root();
    if (root.empty()) return L"";

    std::wstring base = root + L"\\db\\" + u8_to_w(steamid) + L".IPC.db";
    if (GetFileAttributesW(base.c_str()) == INVALID_FILE_ATTRIBUTES) return L"";

    // SQLite 开了 WAL 的话主库文件本身可能没有最新数据 —— 主库 + -wal + -shm
    // 三个一起复制到临时目录再读，才能拿到 WAL 里的行。
    std::wstring tmp = temp_dir();
    if (tmp.empty()) return L"";
    tmp += L"\\csbox_ipc_" + u8_to_w(steamid);
    make_dirs(tmp);

    const wchar_t* suffix[3] = { L"", L"-wal", L"-shm" };
    for (int i = 0; i < 3; ++i)
    {
        std::wstring src = base + suffix[i];
        if (GetFileAttributesW(src.c_str()) == INVALID_FILE_ATTRIBUTES) continue;

        std::wstring dst = tmp + L"\\db" + suffix[i];
        CopyFileW(src.c_str(), dst.c_str(), FALSE);
    }

    std::wstring out = tmp + L"\\db";
    if (GetFileAttributesW(out.c_str()) == INVALID_FILE_ATTRIBUTES) return L"";
    return out;
}

bool read_ipc_db(const std::string& steamid, std::vector<uint8_t>& out)
{
    out.clear();

    std::wstring path = ipc_db_copy_dir(steamid);
    if (path.empty()) return false;

    auto bytes = read_file(path);
    if (!bytes || bytes->empty()) return false;

    out = std::move(*bytes);
    return true;
}

// ------------------------------------------------------------------ 自检

bool wmcred_selfcheck(std::string& detail)
{
    std::string acc = detect_active_account();
    Credentials c = load_credentials();

    detail = "当前账号 ";
    detail += acc.empty() ? "(未检出)" : acc;
    detail += " · 凭据 ";
    detail += c.valid() ? "已缓存" : "无";

    if (c.valid())
    {
        detail += " · JWT ";
        int64_t e = c.jwt_exp();
        if (e <= 0)
        {
            detail += "无法解析";
        }
        else if (c.jwt_expired())
        {
            detail += "已过期";
        }
        else
        {
            detail += "有效至 ";
            detail += fmt_local(e);
        }
        if (!c.steamid.empty())
        {
            detail += " · 凭据账号 ";
            detail += c.steamid;
        }
    }
    return !acc.empty() || c.valid();
}

} // namespace csbox
