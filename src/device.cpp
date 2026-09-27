#include "device.h"
#include "base.h"

#include <windows.h>
#include <wbemidl.h>
#include <cwctype>

namespace csbox {

// ------------------------------------------------------------------ 内部

namespace {

// 确保 COM 已初始化。
//
// ⚠ 这里**故意不做 CoUninitialize**：本进程是 GUI 程序，COM 生命周期本来就
//   贯穿整个进程（GDI+ / WinHTTP / WMI 都要它）。曾经写成"谁初始化谁反初始
//   化"，结果第二次调 detect_device() 时 COM 已被反初始化，WMI 静默失败。
//
// should_uninit 保留在签名里是为了不改调用点，恒为 false。
bool ensure_com(bool& should_uninit)
{
    static bool done = false;
    should_uninit = false;
    if (done) return true;

    HRESULT hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    if (hr == RPC_E_CHANGED_MODE)
    {
        // 已经以别的套间模式初始化过 —— 直接用
        done = true;
        return true;
    }
    if (FAILED(hr) && hr != S_FALSE) return false;

    // 进程级安全设置只能设一次，第二次返回 RPC_E_TOO_LATE，一并吞掉
    HRESULT sec = CoInitializeSecurity(nullptr, -1, nullptr, nullptr,
                                       RPC_C_AUTHN_LEVEL_DEFAULT,
                                       RPC_C_IMP_LEVEL_IMPERSONATE,
                                       nullptr, EOAC_NONE, nullptr);
    (void)sec;

    done = true;
    return true;
}

std::wstring trim_ws(const std::wstring& s)
{
    size_t a = s.find_first_not_of(L" \t\r\n\"");
    if (a == std::wstring::npos) return L"";
    size_t b = s.find_last_not_of(L" \t\r\n\"");
    return s.substr(a, b - a + 1);
}

std::wstring wmi_query_first(IWbemServices* svc, const wchar_t* wql)
{
    if (!svc || !wql) return L"";

    IEnumWbemClassObject* en = nullptr;
    std::wstring got;

    BSTR lang = SysAllocString(L"WQL");
    BSTR query = SysAllocString(wql);
    HRESULT hr = svc->ExecQuery(lang, query,
                                WBEM_FLAG_FORWARD_ONLY | WBEM_FLAG_RETURN_IMMEDIATELY,
                                nullptr, &en);
    SysFreeString(lang);
    SysFreeString(query);
    if (FAILED(hr) || !en) return got;

    IWbemClassObject* obj = nullptr;
    ULONG n = 0;
    if (SUCCEEDED(en->Next(WBEM_INFINITE, 1, &obj, &n)) && n > 0 && obj)
    {
        const wchar_t* prop = (wcsstr(wql, L"ComputerSystemProduct") ? L"UUID"
                             : wcsstr(wql, L"Win32_BIOS")           ? L"SerialNumber"
                             : wcsstr(wql, L"LogicalDisk")          ? L"VolumeSerialNumber"
                                                                    : L"SerialNumber");
        BSTR pname = SysAllocString(prop);
        VARIANT v;
        VariantInit(&v);
        if (SUCCEEDED(obj->Get(pname, 0, &v, nullptr, nullptr)) &&
            v.vt == VT_BSTR && v.bstrVal)
            got = v.bstrVal;
        VariantClear(&v);
        SysFreeString(pname);
        obj->Release();
    }
    en->Release();
    return got;
}

} // namespace

// ------------------------------------------------------------------ 公开

bool is_invalid_serial(const std::wstring& s)
{
    if (s.empty()) return true;

    std::wstring l;
    l.reserve(s.size());
    for (wchar_t c : s) l.push_back((wchar_t)towlower(c));

    // 常见 OEM 占位串（与 Python 版 cardlic._INVALID_SERIALS 保持一致）
    static const wchar_t* bads[] = {
        L"none", L"null", L"0", L"00000000", L"0000000000",
        L"to be filled by o.e.m.", L"to be filled by o.e.m",
        L"default string", L"system serial number", L"system product name",
        L"filled by oem", L"o.e.m.", L"oem", L"not specified", L"unknown",
        L"n/a", L"na", L"x.x", L"...", L"invalid", L"chassis serial number",
        L"base board serial number", L"empty", L"no asset tag",
    };
    for (const wchar_t* b : bads)
        if (l == b) return true;

    // 整串 0 / 整串 F 占位
    size_t zero = 0, ff = 0;
    for (wchar_t c : s)
    {
        if (c == L'0') ++zero;
        if (c == L'f' || c == L'F') ++ff;
    }
    if (zero == s.size() && s.size() >= 6) return true;
    if (ff == s.size() && s.size() >= 8) return true;

    return false;
}

std::string norm_serial(const std::string& s)
{
    std::string o;
    o.reserve(s.size());
    for (unsigned char c : s)
    {
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n' ||
            c == '-' || c == '_')
            continue;
        o.push_back((char)toupper(c));
    }
    return o;
}

DeviceInfo detect_device()
{
    DeviceInfo di;

    bool should_uninit = false;
    if (!ensure_com(should_uninit)) return di;

    IWbemLocator* loc = nullptr;
    IWbemServices* svc = nullptr;

    if (FAILED(CoCreateInstance(CLSID_WbemLocator, nullptr, CLSCTX_INPROC_SERVER,
                                IID_IWbemLocator, (void**)&loc)) || !loc)
    {
        LOGW("WMI: CoCreateInstance(WbemLocator) 失败");
        if (should_uninit) CoUninitialize();
        return di;
    }

    BSTR ns = SysAllocString(L"ROOT\\CIMV2");
    HRESULT hr = loc->ConnectServer(ns, nullptr, nullptr, nullptr, 0, nullptr,
                                    nullptr, &svc);
    SysFreeString(ns);
    if (FAILED(hr) || !svc)
    {
        LOGW("WMI: ConnectServer(ROOT\\CIMV2) 失败");
        loc->Release();
        if (should_uninit) CoUninitialize();
        return di;
    }

    CoSetProxyBlanket(svc, RPC_C_AUTHN_WINNT, RPC_C_AUTHZ_NONE, nullptr,
                      RPC_C_AUTHN_LEVEL_CALL, RPC_C_IMP_LEVEL_IMPERSONATE,
                      nullptr, EOAC_NONE);

    // 回退链：顺序即语义，不许调整
    const struct { const wchar_t* src; const wchar_t* wql; } chain[] = {
        { L"baseboard", L"SELECT SerialNumber FROM Win32_BaseBoard" },
        { L"csproduct", L"SELECT UUID FROM Win32_ComputerSystemProduct" },
        { L"bios",      L"SELECT SerialNumber FROM Win32_BIOS" },
    };
    for (const auto& p : chain)
    {
        std::wstring v = trim_ws(wmi_query_first(svc, p.wql));
        if (!is_invalid_serial(v))
        {
            di.serial = v;
            di.source = p.src;
            break;
        }
    }

    if (di.serial.empty())
    {
        std::wstring v = trim_ws(wmi_query_first(
            svc, L"SELECT VolumeSerialNumber FROM Win32_LogicalDisk WHERE DeviceID='C:'"));
        if (!is_invalid_serial(v))
        {
            di.serial = v;
            di.source = L"volumec";
        }
    }

    svc->Release();
    loc->Release();
    if (should_uninit) CoUninitialize();

    return di;
}

} // namespace csbox
