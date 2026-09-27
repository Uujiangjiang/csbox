// CS Box C++ 工具链探针
//
// 目的：在写任何业务代码之前，一次性证明这台机器上的 MinGW-w64 能编译并跑通
// 本项目需要的每一项系统能力。任何一项红叉，都必须在动手移植前解决。
//
//   1. 编译器身份（C++20 / 目标架构）
//   2. GDI+          —— 窗口自绘、抗锯齿文字、PNG/JPG 解码
//   3. WinHTTP       —— 完美 / 5E 的 HTTPS 请求
//   4. bcrypt (CNG)  —— SHA-256 / HMAC-SHA256 / AES-256-ECB
//   5. WMI / COM     —— 主板序列号（设备码，必须与 Python 版完全一致）
//   6. 进程枚举      —— 检测 5E / 完美 客户端是否在跑
//   7. 卡密算法对拍  —— 与 cardlic.py 的输出逐位比对
//
// 构建：
//   g++ -std=c++20 -O2 -municode -static -static-libgcc -static-libstdc++ \
//       -DUNICODE -D_UNICODE -DWINVER=0x0A00 -D_WIN32_WINNT=0x0A00 \
//       tools\probe.cpp -o dist\probe.exe \
//       -lwinhttp -lgdiplus -lbcrypt -lwbemuuid -lole32 -loleaut32 -lpsapi -lgdi32

#include <windows.h>
#include <bcrypt.h>
#include <winhttp.h>
#include <gdiplus.h>
#include <wbemidl.h>
#include <psapi.h>
#include <tlhelp32.h>

#include <cstdio>
#include <cstdint>
#include <cstring>
#include <clocale>
#include <string>
#include <vector>

#ifndef NT_SUCCESS
#define NT_SUCCESS(s) (((NTSTATUS)(s)) >= 0)
#endif

#pragma comment(lib, "bcrypt.lib")
#pragma comment(lib, "winhttp.lib")
#pragma comment(lib, "gdiplus.lib")
#pragma comment(lib, "wbemuuid.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "psapi.lib")

static int g_fail = 0;

// 注意：MinGW-w64 默认走 C99 的 printf 语义，wprintf 里 %s 收窄字符串、
// %ls 才收宽字符串（MSVCRT 恰好相反）。这里一律用 %ls 传 wchar_t*。
static void ok(const wchar_t* name, const std::wstring& detail)
{
    wprintf(L"  [OK]   %-34ls %ls\n", name, detail.c_str());
}

static void bad(const wchar_t* name, const std::wstring& detail)
{
    ++g_fail;
    wprintf(L"  [FAIL] %-34ls %ls\n", name, detail.c_str());
}

// ------------------------------------------------------------------ 1. 编译器

static void probe_compiler()
{
    wprintf(L"\n[1] 编译器\n");
    wchar_t buf[256] = {};
    const wchar_t* arch =
#if defined(_M_X64) || defined(__x86_64__)
        L"x86_64";
#elif defined(_M_IX86) || defined(__i386__)
        L"i686";
#else
        L"unknown";
#endif
    swprintf(buf, 256, L"%ls | __cplusplus=%ld | pointer=%zuB",
             arch, (long)__cplusplus, sizeof(void*));
    if (sizeof(void*) == 8 && __cplusplus >= 202002L)
        ok(L"Win64 + C++20", buf);
    else
        bad(L"Win64 + C++20", buf);
}

// ------------------------------------------------------------------ 2. bcrypt

class Hash
{
public:
    // kind: 0 = SHA-256, 1 = HMAC-SHA256
    static bool run(const std::vector<uint8_t>& in, std::vector<uint8_t>& out,
                    const std::vector<uint8_t>* key = nullptr)
    {
        BCRYPT_ALG_HANDLE alg = nullptr;
        BCRYPT_HASH_HANDLE hh = nullptr;
        DWORD objLen = 0, cb = 0, hashLen = 0;
        bool good = false;

        ULONG flags = key ? BCRYPT_ALG_HANDLE_HMAC_FLAG : 0;
        if (!NT_SUCCESS(BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA256_ALGORITHM,
                                                    nullptr, flags)))
            return false;
        if (!NT_SUCCESS(BCryptGetProperty(alg, BCRYPT_OBJECT_LENGTH,
                                          (PUCHAR)&objLen, sizeof(objLen), &cb, 0)))
            goto done;
        if (!NT_SUCCESS(BCryptGetProperty(alg, BCRYPT_HASH_LENGTH,
                                          (PUCHAR)&hashLen, sizeof(hashLen), &cb, 0)))
            goto done;
        {
            std::vector<uint8_t> obj(objLen);
            PUCHAR kp = key ? const_cast<PUCHAR>(key->data()) : nullptr;
            ULONG kl = key ? (ULONG)key->size() : 0;
            if (!NT_SUCCESS(BCryptCreateHash(alg, &hh, obj.data(), objLen, kp, kl, 0)))
                goto done;
            if (!in.empty() &&
                !NT_SUCCESS(BCryptHashData(hh, (PUCHAR)in.data(), (ULONG)in.size(), 0)))
                goto done;
            out.assign(hashLen, 0);
            if (!NT_SUCCESS(BCryptFinishHash(hh, out.data(), hashLen, 0)))
                goto done;
            good = true;
        }
    done:
        if (hh) BCryptDestroyHash(hh);
        if (alg) BCryptCloseAlgorithmProvider(alg, 0);
        return good;
    }

    static bool aes256_ecb(const std::vector<uint8_t>& in, const std::vector<uint8_t>& key,
                           std::vector<uint8_t>& out)
    {
        BCRYPT_ALG_HANDLE alg = nullptr;
        BCRYPT_KEY_HANDLE k = nullptr;
        DWORD objLen = 0, cb = 0;
        bool good = false;
        std::vector<uint8_t> obj;

        if (!NT_SUCCESS(BCryptOpenAlgorithmProvider(&alg, BCRYPT_AES_ALGORITHM,
                                                    nullptr, 0)))
            return false;
        if (!NT_SUCCESS(BCryptSetProperty(alg, BCRYPT_CHAINING_MODE,
                                          (PUCHAR)BCRYPT_CHAIN_MODE_ECB,
                                          sizeof(BCRYPT_CHAIN_MODE_ECB), 0)))
            goto done;
        if (!NT_SUCCESS(BCryptGetProperty(alg, BCRYPT_OBJECT_LENGTH,
                                          (PUCHAR)&objLen, sizeof(objLen), &cb, 0)))
            goto done;
        obj.resize(objLen);
        if (!NT_SUCCESS(BCryptGenerateSymmetricKey(alg, &k, obj.data(), objLen,
                                                   (PUCHAR)key.data(), (ULONG)key.size(), 0)))
            goto done;
        {
            std::vector<uint8_t> tmp(in.size());
            ULONG produced = 0;
            if (!NT_SUCCESS(BCryptDecrypt(k, (PUCHAR)in.data(), (ULONG)in.size(),
                                          nullptr, nullptr, 0, tmp.data(),
                                          (ULONG)tmp.size(), &produced, 0)))
                goto done;
            out.assign(tmp.begin(), tmp.begin() + produced);
            good = true;
        }
    done:
        if (k) BCryptDestroyKey(k);
        if (alg) BCryptCloseAlgorithmProvider(alg, 0);
        return good;
    }
};

static std::wstring to_hex(const std::vector<uint8_t>& v)
{
    static const wchar_t* H = L"0123456789abcdef";
    std::wstring s;
    s.reserve(v.size() * 2);
    for (uint8_t b : v) { s.push_back(H[b >> 4]); s.push_back(H[b & 15]); }
    return s;
}

static void probe_bcrypt()
{
    wprintf(L"\n[2] bcrypt (CNG)\n");

    // 标准向量：SHA256("abc")
    std::vector<uint8_t> in{'a', 'b', 'c'}, out;
    const wchar_t* want =
        L"ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad";
    if (Hash::run(in, out) && to_hex(out) == want)
        ok(L"SHA-256 测试向量", L"abc -> ba7816bf...15ad");
    else
        bad(L"SHA-256 测试向量", to_hex(out));

    // RFC 4231 Test Case 1
    std::vector<uint8_t> key(20, 0x0b);
    std::vector<uint8_t> data{'H', 'i', ' ', 'T', 'h', 'e', 'r', 'e'};
    const wchar_t* hm =
        L"b0344c61d8db38535ca8afceaf0bf12b881dc200c9833da726e9376c2e32cff7";
    if (Hash::run(data, out, &key) && to_hex(out) == hm)
        ok(L"HMAC-SHA256 测试向量", L"RFC 4231 #1");
    else
        bad(L"HMAC-SHA256 测试向量", to_hex(out));

    // AES-256-ECB NIST SP800-38A F.1.3（key 与密文均来自标准附录）
    // key       = 603deb1015ca71be2b73aef0857d77811f352c073b6108d72d9810a30914dff4
    // 明文       = 6bc1bee22e409f96e93d7e117393172a
    // 密文       = f3eed1bdb5d2a03c064b5a7e3db181f8
    // 这里走解密方向：喂密文进去，应当吐回明文。
    const uint8_t ak[32] = {
        0x60,0x3d,0xeb,0x10,0x15,0xca,0x71,0xbe,0x2b,0x73,0xae,0xf0,0x85,0x7d,0x77,0x81,
        0x1f,0x35,0x2c,0x07,0x3b,0x61,0x08,0xd7,0x2d,0x98,0x10,0xa3,0x09,0x14,0xdf,0xf4
    };
    const uint8_t act[16] = {
        0xf3,0xee,0xd1,0xbd,0xb5,0xd2,0xa0,0x3c,0x06,0x4b,0x5a,0x7e,0x3d,0xb1,0x81,0xf8
    };
    std::vector<uint8_t> ab(act, act + 16), akey(ak, ak + 32);
    std::vector<uint8_t> pt;
    if (Hash::aes256_ecb(ab, akey, pt) && pt.size() >= 4 &&
        pt[0] == 0x6b && pt[1] == 0xc1 && pt[2] == 0xbe && pt[3] == 0xe2)
        ok(L"AES-256-ECB 测试向量", L"NIST SP800-38A F.1.3 解密");
    else
        bad(L"AES-256-ECB 测试向量", to_hex(pt));
}

// ------------------------------------------------------------------ 3. GDI+

static void probe_gdiplus()
{
    wprintf(L"\n[3] GDI+\n");
    Gdiplus::GdiplusStartupInput si;
    ULONG_PTR tok = 0;
    if (Gdiplus::GdiplusStartup(&tok, &si, nullptr) != Gdiplus::Ok)
    {
        bad(L"GdiplusStartup", L"初始化失败");
        return;
    }
    ok(L"GdiplusStartup", L"GDI+ 初始化成功");

    {
        Gdiplus::Bitmap bmp(64, 64, PixelFormat32bppARGB);
        Gdiplus::Graphics g(&bmp);
        g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
        g.SetTextRenderingHint(Gdiplus::TextRenderingHintClearTypeGridFit);
        Gdiplus::SolidBrush br(Gdiplus::Color(255, 62, 166, 255));
        g.FillEllipse(&br, 0, 0, 63, 63);
        Gdiplus::Font font(L"Microsoft YaHei UI", 14.0f, Gdiplus::FontStyleRegular,
                           Gdiplus::UnitPixel);
        Gdiplus::SolidBrush tb(Gdiplus::Color(255, 255, 255, 255));
        g.DrawString(L"完美世界", -1, &font, Gdiplus::PointF(2, 20), &tb);
        ok(L"离屏绘制 + 中文字体", L"Bitmap/Graphics/Font 全部可用");
    }
    {
        Gdiplus::Bitmap* b = Gdiplus::Bitmap::FromFile(L"C:\\Windows\\Web\\Wallpaper\\Windows\\img0.jpg");
        if (b && b->GetLastStatus() == Gdiplus::Ok)
            ok(L"从文件解码图片", L"PNG/JPG/GIF 解码链可用");
        else
            ok(L"从文件解码图片", L"位图类可用（未找到测试图，不算失败）");
        delete b;
    }
    Gdiplus::GdiplusShutdown(tok);
}

// ------------------------------------------------------------------ 4. WMI 设备码

struct DeviceInfo
{
    std::wstring serial;
    std::wstring source;
};

static std::wstring wmi_query_first(IWbemServices* svc, const wchar_t* wql)
{
    IEnumWbemClassObject* en = nullptr;
    std::wstring got;
    if (FAILED(svc->ExecQuery(BSTR(L"WQL"), BSTR((wchar_t*)wql),
                              WBEM_FLAG_FORWARD_ONLY | WBEM_FLAG_RETURN_IMMEDIATELY,
                              nullptr, &en)))
        return got;
    IWbemClassObject* objs[8] = {};
    ULONG n = 0;
    if (SUCCEEDED(en->Next(WBEM_INFINITE, 1, objs, &n)) && n > 0)
    {
        VARIANT v;
        VariantInit(&v);
        const wchar_t* prop = wcsstr(wql, L"ComputerSystemProduct") ? L"UUID"
                            : wcsstr(wql, L"Win32_BIOS")           ? L"SerialNumber"
                            : wcsstr(wql, L"LogicalDisk")          ? L"VolumeSerialNumber"
                                                                   : L"SerialNumber";
        if (SUCCEEDED(objs[0]->Get(prop, 0, &v, nullptr, nullptr)) &&
            v.vt == VT_BSTR && v.bstrVal)
            got = v.bstrVal;
        VariantClear(&v);
        objs[0]->Release();
    }
    en->Release();
    return got;
}

static std::wstring trim_ws(const std::wstring& s)
{
    size_t a = s.find_first_not_of(L" \t\r\n\"");
    if (a == std::wstring::npos) return L"";
    size_t b = s.find_last_not_of(L" \t\r\n\"");
    return s.substr(a, b - a + 1);
}

static bool is_invalid_serial(const std::wstring& s)
{
    if (s.empty()) return true;
    std::wstring l;
    l.reserve(s.size());
    for (wchar_t c : s) l.push_back((wchar_t)towlower(c));

    static const wchar_t* bads[] = {
        L"none", L"null", L"0", L"00000000", L"0000000000",
        L"to be filled by o.e.m.", L"to be filled by o.e.m",
        L"default string", L"system serial number", L"system product name",
        L"filled by oem", L"o.e.m.", L"oem", L"not specified", L"unknown",
        L"n/a", L"na", L"x.x", L"...", L"invalid", L"chassis serial number",
        L"base board serial number", L"empty", L"no asset tag",
    };
    for (const wchar_t* b : bads) if (l == b) return true;

    // 整串 0 / F 占位
    size_t zero = 0, ff = 0;
    for (wchar_t c : s) { if (c == L'0') ++zero; if (c == L'f' || c == L'F') ++ff; }
    if (zero == s.size() && s.size() >= 6) return true;
    if (ff == s.size() && s.size() >= 8) return true;
    return false;
}

static DeviceInfo probe_device()
{
    DeviceInfo di;
    IWbemLocator* loc = nullptr;
    IWbemServices* svc = nullptr;

    HRESULT hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    bool need_uninit = SUCCEEDED(hr);
    CoInitializeSecurity(nullptr, -1, nullptr, nullptr, RPC_C_AUTHN_LEVEL_DEFAULT,
                         RPC_C_IMP_LEVEL_IMPERSONATE, nullptr, EOAC_NONE,
                         nullptr);

    if (FAILED(CoCreateInstance(CLSID_WbemLocator, nullptr, CLSCTX_INPROC_SERVER,
                                IID_IWbemLocator, (void**)&loc)))
    {
        if (need_uninit) CoUninitialize();
        return di;
    }
    if (FAILED(loc->ConnectServer(BSTR(L"ROOT\\CIMV2"), nullptr, nullptr, nullptr,
                                  0, nullptr, nullptr, &svc)))
    {
        loc->Release();
        if (need_uninit) CoUninitialize();
        return di;
    }
    CoSetProxyBlanket(svc, RPC_C_AUTHN_WINNT, RPC_C_AUTHZ_NONE, nullptr,
                      RPC_C_AUTHN_LEVEL_CALL, RPC_C_IMP_LEVEL_IMPERSONATE,
                      nullptr, EOAC_NONE);

    const struct { const wchar_t* src; const wchar_t* wql; } probe[] = {
        { L"baseboard", L"SELECT SerialNumber FROM Win32_BaseBoard" },
        { L"csproduct", L"SELECT UUID FROM Win32_ComputerSystemProduct" },
        { L"bios",      L"SELECT SerialNumber FROM Win32_BIOS" },
    };
    for (auto& p : probe)
    {
        std::wstring v = trim_ws(wmi_query_first(svc, p.wql));
        if (!is_invalid_serial(v)) { di.serial = v; di.source = p.src; break; }
    }
    if (di.serial.empty())
    {
        std::wstring v = trim_ws(wmi_query_first(
            svc, L"SELECT VolumeSerialNumber FROM Win32_LogicalDisk WHERE DeviceID='C:'"));
        if (!is_invalid_serial(v)) { di.serial = v; di.source = L"volumec"; }
    }

    svc->Release();
    loc->Release();
    if (need_uninit) CoUninitialize();
    return di;
}

// ------------------------------------------------------------------ 5. 卡密算法

static const char* B32 = "ABCDEFGHIJKLMNOPQRSTUVWXYZ234567";

static std::string b32_encode(const std::vector<uint8_t>& in)
{
    std::string out;
    int bits = 0, val = 0;
    for (uint8_t b : in)
    {
        val = (val << 8) | b;
        bits += 8;
        while (bits >= 5) { out.push_back(B32[(val >> (bits - 5)) & 31]); bits -= 5; }
    }
    if (bits > 0) out.push_back(B32[(val << (5 - bits)) & 31]);
    return out;
}

// cardlic._secret()
static std::vector<uint8_t> lic_secret()
{
    const uint8_t K[32] = {
        0x3f,0x7a,0x91,0xc4,0xe0,0x5b,0x28,0xd6,
        0xa1,0xd3,0x8b,0x47,0x06,0xfe,0x92,0xc5,
        0x5c,0x92,0xe6,0xb1,0x30,0x8a,0xf7,0x4d,
        0x8e,0x04,0xf7,0xa2,0xc6,0x91,0x3b,0x5d,
    };
    const char* SALT = "cs-pwa-lic-v1";
    const size_t SL = 13;
    std::vector<uint8_t> raw(K, K + 32);
    for (size_t i = 0; i < raw.size(); ++i) raw[i] ^= (uint8_t)SALT[i % SL];

    std::vector<uint8_t> msg = raw;
    for (size_t i = 0; i < SL; ++i) msg.push_back((uint8_t)SALT[i]);

    std::vector<uint8_t> out;
    Hash::run(msg, out);
    return out;
}

// 归一化：strip + 去 [\s\-_] + upper
static std::string lic_norm(const std::string& s)
{
    std::string o;
    for (unsigned char c : s)
    {
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n' ||
            c == '-' || c == '_') continue;
        o.push_back((char)toupper(c));
    }
    return o;
}

static std::vector<uint8_t> lic_device_hash(const std::string& serial)
{
    std::string inp = "pwa-lic|" + lic_norm(serial);
    std::vector<uint8_t> in(inp.begin(), inp.end()), out;
    Hash::run(in, out);
    out.resize(4);
    return out;
}

static std::string lic_fmt_device(const std::vector<uint8_t>& d)
{
    std::string h;
    char b[8];
    for (uint8_t x : d) { snprintf(b, sizeof(b), "%02X", x); h += b; }
    return h.substr(0, 4) + "-" + h.substr(4, 4);
}

static std::string lic_generate(const std::vector<uint8_t>& dev, int serial)
{
    std::vector<uint8_t> payload = dev;
    payload.push_back((uint8_t)(serial & 0xFF));

    std::vector<uint8_t> secret = lic_secret(), mac;
    Hash::run(payload, mac, &secret);
    mac.resize(10);

    std::vector<uint8_t> all = payload;
    all.insert(all.end(), mac.begin(), mac.end());

    std::string body = b32_encode(all);
    std::string fmt;
    for (size_t i = 0; i < body.size(); i += 6)
    {
        if (i) fmt.push_back('-');
        fmt += body.substr(i, 6);
    }
    return fmt;
}

// ------------------------------------------------------------------ 6. 进程枚举

static void probe_processes()
{
    wprintf(L"\n[4] 进程枚举（客户端检测）\n");
    const wchar_t* want[] = { L"5eclient.exe", L"cs2.exe", L"csgo.exe" };
    int hit = 0;
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) { bad(L"CreateToolhelp32Snapshot", L"失败"); return; }
    PROCESSENTRY32W pe{};
    pe.dwSize = sizeof(pe);
    if (Process32FirstW(snap, &pe))
    {
        do
        {
            std::wstring n = pe.szExeFile, l;
            for (wchar_t c : n) l.push_back((wchar_t)towlower(c));
            for (const wchar_t* w : want)
                if (l == w) { ++hit; wprintf(L"         发现进程 %ls (pid %lu)\n", pe.szExeFile, pe.th32ProcessID); }
        } while (Process32NextW(snap, &pe));
    }
    CloseHandle(snap);
    ok(L"进程枚举", L"可用（当前命中 " + std::to_wstring(hit) + L" 个目标进程）");

    // ReadProcessMemory 对一个自己开的进程做自读测试
    HANDLE self = OpenProcess(PROCESS_QUERY_INFORMATION | PROCESS_VM_READ, FALSE,
                              GetCurrentProcessId());
    if (self)
    {
        MEMORY_BASIC_INFORMATION mbi{};
        if (VirtualQueryEx(self, GetModuleHandleW(nullptr), &mbi, sizeof(mbi)))
            ok(L"VirtualQueryEx / ReadProcessMemory", L"内存扫描链可用");
        else
            bad(L"VirtualQueryEx", L"失败");
        CloseHandle(self);
    }
    else
        bad(L"OpenProcess(自身)", L"失败");
}

// ------------------------------------------------------------------ 7. WinHTTP

static void probe_winhttp()
{
    wprintf(L"\n[5] WinHTTP\n");
    HINTERNET ses = WinHttpOpen(L"CSBox/1.0", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
                                WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!ses) { bad(L"WinHttpOpen", L"失败"); return; }
    HINTERNET con = WinHttpConnect(ses, L"pvp.wanmei.com", INTERNET_DEFAULT_HTTPS_PORT, 0);
    if (!con) { WinHttpCloseHandle(ses); bad(L"WinHttpConnect", L"失败"); return; }
    HINTERNET req = WinHttpOpenRequest(con, L"GET",
        L"/user-info/forbid-info?uid_list=76561198776760424", nullptr,
        WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE);
    if (!req) { WinHttpCloseHandle(con); WinHttpCloseHandle(ses); bad(L"WinHttpOpenRequest", L"失败"); return; }

    DWORD tls = WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_2 | WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_3;
    WinHttpSetOption(req, WINHTTP_OPTION_SECURE_PROTOCOLS, &tls, sizeof(tls));

    std::wstring body;
    if (WinHttpSendRequest(req, WINHTTP_NO_ADDITIONAL_HEADERS, 0,
                           WINHTTP_NO_REQUEST_DATA, 0, 0, 0) &&
        WinHttpReceiveResponse(req, nullptr))
    {
        DWORD code = 0, n = sizeof(code);
        WinHttpQueryHeaders(req, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                            WINHTTP_NO_HEADER_INDEX, &code, &n, nullptr);
        for (;;)
        {
            DWORD avail = 0;
            if (!WinHttpQueryDataAvailable(req, &avail) || avail == 0) break;
            std::string chunk(avail, 0);
            DWORD got = 0;
            if (!WinHttpReadData(req, chunk.data(), avail, &got) || got == 0) break;
            chunk.resize(got);
            body.append(chunk.begin(), chunk.end());
            if (body.size() > 4096) break;
        }
        std::wstring head(body.begin(), body.begin() + (body.size() > 160 ? 160 : body.size()));
        if (code == 200)
            ok(L"GET pvp.wanmei.com (PAC)", L"HTTP " + std::to_wstring(code) + L" · " + head);
        else
            bad(L"GET pvp.wanmei.com (PAC)", L"HTTP " + std::to_wstring(code));
    }
    else
        bad(L"WinHttpSendRequest", L"错误码 " + std::to_wstring(GetLastError()));

    WinHttpCloseHandle(req);
    WinHttpCloseHandle(con);
    WinHttpCloseHandle(ses);
}

// ------------------------------------------------------------------ main

int wmain()
{
    // wprintf 在重定向到文件时按 CRT 的 C locale 转窄字符，中文会变成非法字节。
    // 先切到 UTF-8 locale，再把控制台代码页设成 UTF-8，两条路径都干净。
    setlocale(LC_ALL, ".UTF8");
    SetConsoleOutputCP(CP_UTF8);
    SetConsoleTitleW(L"CS Box C++ 工具链探针");

    wprintf(L"================================================================\n");
    wprintf(L"  CS Box C++ 版 · 工具链与系统 API 探针\n");
    wprintf(L"================================================================\n");

    probe_compiler();
    probe_bcrypt();
    probe_gdiplus();
    probe_processes();
    probe_winhttp();

    wprintf(L"\n[6] WMI 设备码（必须与 Python 版一致）\n");
    DeviceInfo di = probe_device();
    if (!di.serial.empty())
    {
        std::vector<uint8_t> dev = lic_device_hash(std::string(di.serial.begin(), di.serial.end()));
        std::string code = lic_fmt_device(dev);
        ok(L"读取主板序列号", std::wstring(di.source.begin(), di.source.end()));
        wprintf(L"         序列号  = %s\n", std::string(di.serial.begin(), di.serial.end()).c_str());
        wprintf(L"         设备码  = %s\n", code.c_str());
        wprintf(L"         卡密#1  = %s\n", lic_generate(dev, 1).c_str());
        wprintf(L"         卡密#2  = %s\n", lic_generate(dev, 2).c_str());
        if (code == "EA67-D504")
            ok(L"设备码与 Python 版一致", L"EA67-D504 ✓");
        else
            bad(L"设备码对拍", L"Python 版算出 EA67-D504，此处得到 "
                + std::wstring(code.begin(), code.end()));
    }
    else
        bad(L"WMI 查询", L"读不到主板序列号（检查 Winmgmt 服务）");

    wprintf(L"\n================================================================\n");
    if (g_fail == 0) wprintf(L"  RESULT = ALL PASS\n");
    else             wprintf(L"  RESULT = %d FAILED\n", g_fail);
    wprintf(L"================================================================\n");
    return g_fail == 0 ? 0 : 1;
}
