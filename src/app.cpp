// ---------------------------------------------------------------------------
//  CS Box C++ 版 · 生命周期 / 布局 / 交互 / 偏好 / 卡密
// ---------------------------------------------------------------------------
#include "app.h"

#include <shellapi.h>
#include <windowsx.h>

#include <algorithm>
#include <cmath>

#include "base.h"
#include "device.h"
#include "matchstate.h"
#include "pw5e.h"

namespace csbox {
namespace ui {

const wchar_t* VERSION = L"1.09";

// ------------------------------------------------------------------ 列实例

const Col TEAM_COLS[] = {
    { L"玩家",           118, 0, false },
    { L"封禁",            80, 0, false },
    { L"当前",            44, 1, false },
    { L"最高",            44, 1, false },
    { L"赛季RT",          46, 2, true  },
    { L"场次",            50, 2, true  },
    { L"最近10把平均rt",  86, 2, true  },
    { L"RWS",             42, 2, true  },
    { L"ADR",             44, 2, true  },
    { L"K/D",             44, 2, true  },
};
const int TEAM_N = 10;
const int TEAM_W = 118 + 80 + 44 + 44 + 46 + 50 + 86 + 42 + 44 + 44;
const int TEAM_H = BAR + HDR + TEAM_ROWS * RH;

const Col DET_COLS[] = {
    { L"时间",    140, 0, true  },
    { L"地图",     78, 0, false },
    { L"结果",     46, 1, false },
    { L"RT",       52, 2, true  },
    { L"RWS",      54, 2, true  },
    { L"ADR",      58, 2, true  },
    { L"K/D",      54, 2, true  },
    { L"赛前elo",  84, 2, true  },
};
const int DET_N = 8;
const int DET_W = 140 + 78 + 46 + 52 + 54 + 58 + 54 + 84;

// ===========================================================================
//  工具
// ===========================================================================

static std::wstring W(const std::string& s) { return u8_to_w(s); }

// ===========================================================================
//  构造 / 销毁
// ===========================================================================

App::App()
{
    hand_  = LoadCursor(nullptr, IDC_HAND);
    arrow_ = LoadCursor(nullptr, IDC_ARROW);
}

App::~App()
{
    stop_ = true;
    if (th_.joinable()) th_.join();
    bg_free(bg_);
    bg_ = nullptr;
}

// ===========================================================================
//  偏好
// ===========================================================================

void App::load_prefs()
{
    theme::Pref p = theme::load_pref();
    prefs_.theme      = p.theme;
    prefs_.bg_image   = p.bg_image;
    prefs_.bg_fit     = p.bg_fit.empty() ? "cover" : p.bg_fit;
    prefs_.bg_dim     = std::max(0, std::min(100, p.bg_dim));
    prefs_.panel_tint = std::max(0, std::min(100, p.panel_tint));
    prefs_.glass      = std::max(0, std::min(90, p.glass));
}

void App::save_prefs()
{
    theme::Pref p;
    p.theme      = prefs_.theme;
    p.bg_image   = prefs_.bg_image;
    p.bg_fit     = prefs_.bg_fit;
    p.bg_dim     = prefs_.bg_dim;
    p.panel_tint = prefs_.panel_tint;
    p.glass      = prefs_.glass;
    theme::save_pref(p);
}

void App::reload_bg()
{
    bg_free(bg_);
    bg_ = nullptr;
    if (prefs_.bg_image.empty()) return;

    gd::Bitmap* b = nullptr;
    if (bg_load(W(prefs_.bg_image), &b))
    {
        bg_ = b;
        LOGI("背景图已载入：%s", prefs_.bg_image.c_str());
    }
    else
    {
        // 读不出来就清掉配置，免得每帧重试
        LOGW("背景图读不出来，已清除：%s", prefs_.bg_image.c_str());
        prefs_.bg_image.clear();
        save_prefs();
    }
}

void App::apply_prefs()
{
    pal_ = theme::of(prefs_.theme);

    // 窗口级透明（glass）是 SetLayeredWindowAttributes 作用在整个 HWND 上的，
    // 设置面板一打开，面板本体、标题、按钮文字会跟着整窗一起变淡到看不清。
    // 所以面板打开期间强制不透明，关掉面板再回到用户选的档位。
    const int glass = settings_ ? 0 : prefs_.glass;

    LONG_PTR ex = GetWindowLongPtrW(hwnd_, GWL_EXSTYLE);
    if (glass > 0)
    {
        SetWindowLongPtrW(hwnd_, GWL_EXSTYLE, ex | WS_EX_LAYERED);
        int a = (int)std::lround(255.0 * (100 - glass) / 100.0);
        a = std::max(80, std::min(255, a));
        SetLayeredWindowAttributes(hwnd_, 0, (BYTE)a, LWA_ALPHA);
    }
    else if (ex & WS_EX_LAYERED)
    {
        SetLayeredWindowAttributes(hwnd_, 0, 255, LWA_ALPHA);
        SetWindowLongPtrW(hwnd_, GWL_EXSTYLE, ex & ~WS_EX_LAYERED);
    }

    reload_bg();
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void App::open_settings(bool on)
{
    if (settings_ == on) return;

    settings_ = on;
    layout();
    // 打开时把整窗强制不透明、关闭时恢复用户选的档位，都在这里统一处理。
    apply_prefs();
}

void App::set_toast(const std::wstring& s, int ms)
{
    toast_    = s;
    toast_at_ = now_unix_ms() + ms;
}

// ===========================================================================
//  卡密
// ===========================================================================

void App::load_lic()
{
    DeviceInfo di = detect_device();
    // 两代设备码格式并存：老卡密（v1）绑的是 8 位码，新卡密（v2）绑的是 12 位码。
    // 这里两个都算出来，界面按用户手上那张卡密的版本显示对应格式，
    // 免得拿旧卡密的人看到一串对不上的码。
    std::string sn = w_to_u8(di.serial);
    dev_v1_ = device_code_v1(sn);
    dev_v2_ = device_code_v2(sn);
    dev_    = dev_v2_;

    std::wstring p = pwstat_dir() + L"\\license.json";
    auto t = read_text(p);
    if (!t || t->empty()) return;

    Json j = Json::parse(*t);
    if (j.is_null() || !j.is_object()) return;

    key_    = j["key"].as_str();
    act_at_ = j["activated_at"].as_str();
    std::string saved_dev = j["device"].as_str();

    // 界面上的设备码按卡密自己的版本格式化，跟用户手上的卡密对得上。
    // 没卡密的场合退回 v2。
    if (!saved_dev.empty() && saved_dev.size() <= 9) dev_ = dev_v1_;

    if (!key_.empty())
    {
        // verify_local 内部会按卡密版本（v1/v2）算出对应的设备码并比对，
        // 不匹配时直接返回 ok=false + 中文原因，这里不用再判一次。
        lic_       = verify_local(key_);
        activated_ = lic_.ok;
        if (!lic_.device_code.empty())
            dev_ = lic_.device_code;      // 卡密认可的格式，展示这个
        if (!activated_)
            LOGW("本地卡密校验不过：%s", lic_.reason.c_str());
        else
            LOGI("授权通过：卡密版本 %s，设备码 %s，授权类型 %s",
                 version_name(lic_.version), lic_.device_code.c_str(),
                 kind_name(lic_.kind));
    }
}

void App::save_lic()
{
    Json j = Json::object();
    j["key"]          = Json(key_);
    j["device"]       = Json(dev_);
    j["activated_at"] = Json(act_at_);
    j["serial"]       = Json((int64_t)lic_.serial);

    std::wstring dir = pwstat_dir();
    make_dirs(dir);
    write_text_atomic(dir + L"\\license.json", j.dump(2));
}

std::wstring App::lic_line() const
{
    if (activated_)
    {
        std::wstring s = L"已激活";
        std::wstring k = W(std::string(kind_name(lic_.kind)));
        if (!k.empty()) s += L" · " + k;
        // v1 老卡没有时长概念（minutes = 0），不显示
        if (lic_.minutes > 0)
            s += L" · " + W(duration_text(lic_.minutes));
        return s;
    }
    if (key_.empty()) return L"未激活";
    return L"卡密无效";
}

void App::open_logs()
{
    std::wstring dir = pwstat_dir() + L"\\logs";
    make_dirs(dir);
    ShellExecuteW(nullptr, L"open", dir.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}

// ===========================================================================
//  创建
// ===========================================================================

bool App::init(HINSTANCE inst, int show)
{
    inst_ = inst;
    if (!gdiplus_init()) return false;

    load_prefs();
    pal_ = theme::of(prefs_.theme);
    load_lic();
    reload_bg();

    WNDCLASSEXW wc{};
    wc.cbSize        = sizeof(wc);
    wc.style         = CS_HREDRAW | CS_VREDRAW | CS_DBLCLKS;
    wc.lpfnWndProc   = &App::WndProc;
    wc.hInstance     = inst;
    wc.hCursor       = arrow_;
    wc.hbrBackground = nullptr;               // 全自绘
    wc.lpszClassName = L"CSBoxMain";
    if (!RegisterClassExW(&wc))
    {
        LOGE("RegisterClassExW 失败：%s", w_to_u8(last_error_text()).c_str());
        return false;
    }

    RECT rc{ 0, 0, DEF_W, DEF_H };
    AdjustWindowRectEx(&rc, WS_OVERLAPPEDWINDOW, FALSE, 0);

    hwnd_ = CreateWindowExW(0, L"CSBoxMain", L"CS Box",
                            WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN,
                            CW_USEDEFAULT, CW_USEDEFAULT,
                            rc.right - rc.left, rc.bottom - rc.top,
                            nullptr, nullptr, inst, this);
    if (!hwnd_)
    {
        LOGE("CreateWindowExW 失败：%s", w_to_u8(last_error_text()).c_str());
        return false;
    }

    apply_prefs();

    // 开发验证用：带上 --settings 就让窗口一启动就落在设置面板上。
    // 截图工具 shot.exe 只能抓初始窗口、点不了按钮，没有这个开关就没法
    // 自动验证设置面板的渲染路径；正式使用时不会带这个参数。
    {
        const wchar_t* cl = GetCommandLineW();
        LOGI("命令行：%s", cl ? w_to_u8(cl).c_str() : "(null)");
        if (cl && std::wstring(cl).find(L"--settings") != std::wstring::npos)
        {
            LOGI("检测到 --settings，直接打开设置面板");
            open_settings(true);
        }
    }

    ShowWindow(hwnd_, show);
    UpdateWindow(hwnd_);

    SetTimer(hwnd_, 1, POLL_MS, nullptr);
    SetTimer(hwnd_, 2, REFRESH_MS, nullptr);
    SetTimer(hwnd_, 3, 300, nullptr);

    kick(true);
    return true;
}

int App::run()
{
    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0)
    {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    return (int)msg.wParam;
}

LRESULT CALLBACK App::WndProc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    App* self = nullptr;
    if (m == WM_NCCREATE)
    {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
        self = reinterpret_cast<App*>(cs->lpCreateParams);
        SetWindowLongPtrW(h, GWLP_USERDATA, (LONG_PTR)self);
        if (self) self->hwnd_ = h;
    }
    else
    {
        self = reinterpret_cast<App*>(GetWindowLongPtrW(h, GWLP_USERDATA));
    }
    if (self) return self->dispatch(m, wp, lp);
    return DefWindowProcW(h, m, wp, lp);
}

// ===========================================================================
//  布局
// ===========================================================================

void App::layout()
{
    RECT cr{};
    GetClientRect(hwnd_, &cr);
    lay_.w = cr.right;
    lay_.h = cr.bottom;
    regs_.clear();
    mine_rc_.clear();
    foe_rc_.clear();
    det_rc_.clear();

    const int w = lay_.w, h = lay_.h;
    const int right = w - PADX;

    int y = 12;
    lay_.top = RECT{ PADX, y, right, y + 44 };
    y += 44 + 4;

    lay_.procs = RECT{ PADX, y, right, y + PROCS_H };
    y += PROCS_H + 4;

    lay_.info = RECT{ PADX, y, right, y + INFO_H };
    y += INFO_H + 10;

    const int tw = (w - PADX * 2 - GAP) / 2;
    lay_.mine = RECT{ PADX, y, PADX + tw, y + TEAM_H };
    lay_.foes = RECT{ PADX + tw + GAP, y, right, y + TEAM_H };
    y += TEAM_H + 10;

    const int bottom = h - 34;
    lay_.dtitle = RECT{ PADX, y, right, y + BAR };
    y += BAR + 2;
    lay_.dhead = RECT{ PADX, y, right, y + HDR };
    y += HDR;
    lay_.det_rows = std::max(0, (bottom - y) / RH);
    lay_.status  = RECT{ PADX, h - 30, right, h - 8 };

    // ---------------------------------------------------------- 顶栏按钮
    int bx = right;
    auto btn = [&](int bw, Hit hit, int arg) {
        bx -= bw;
        regs_.push_back({ RECT{ bx, 14, bx + bw, 42 }, hit, arg });
        bx -= 6;
    };
    btn(76, Hit::BtnSettings, 0);
    btn(76, Hit::BtnLogs, 0);
    btn(76, Hit::BtnElevate, 0);
    btn(76, Hit::BtnRefresh, 0);

    // 授权标记（点开设置）
    {
        RECT r{ bx - 210, 16, bx - 6, 40 };
        regs_.push_back({ r, Hit::PanelSettings, 0 });
    }

    // ---------------------------------------------------------- 表格行命中
    for (int side = 0; side < 2; ++side)
    {
        const RECT& t = (side == 0) ? lay_.mine : lay_.foes;
        for (int i = 0; i < TEAM_ROWS; ++i)
        {
            int ry = t.top + BAR + HDR + i * RH;
            RECT r{ t.left, ry, t.right, ry + RH };
            regs_.push_back({ r, Hit::TeamRow, side * 100 + i });
            if (side == 0) mine_rc_.push_back(r);
            else           foe_rc_.push_back(r);
        }
    }

    // ---------------------------------------------------------- 设置面板
    if (!settings_) return;

    const int sw = 580, sh = std::min(640, h - 80);
    const int sx = (w - sw) / 2, sy = (h - sh) / 2;
    regs_.push_back({ RECT{ sx, sy, sx + sw, sy + sh }, Hit::None, 0 });
    regs_.push_back({ RECT{ sx + sw - 108, sy + sh - 50, sx + sw - 28, sy + sh - 20 },
                      Hit::SetClose, 0 });

    const int lx = sx + 30, rx = sx + 168;
    const int bw = 92, bh = 30, gap = 8;
    int sy2 = sy + 74;

    auto row = [&](int n, Hit h, int base) {
        for (int i = 0; i < n; ++i)
            regs_.push_back({ RECT{ rx + i * (bw + gap), sy2,
                                    rx + i * (bw + gap) + bw, sy2 + bh }, h, base + i });
    };

    // 主题的两个按钮是两种不同的 hit（点击处理各走各的分支），不能像下面几行
    // 那样共用一个 hit 靠 arg 区分 —— 否则 ThemeLight 根本没被注册，
    // draw_settings 里 region(Hit::ThemeLight) 拿到 nullptr，直接解引用就闪退。
    regs_.push_back({ RECT{ rx, sy2, rx + bw, sy2 + bh }, Hit::ThemeDark,  0 });
    regs_.push_back({ RECT{ rx + bw + gap, sy2, rx + 2 * bw + gap, sy2 + bh }, Hit::ThemeLight, 0 });
    sy2 += bh + 16;
    row(2, Hit::BgPick, 0);      sy2 += bh + 16;   // 0=pick 1=clear
    row(3, Hit::Fit, 0);         sy2 += bh + 16;
    row(4, Hit::Dim, 0);         sy2 += bh + 16;
    row(4, Hit::Tint, 0);        sy2 += bh + 16;
    row(4, Hit::Glass, 0);       sy2 += bh + 22;

    regs_.push_back({ RECT{ rx, sy2, sx + sw - 30, sy2 + bh }, Hit::LicInput, 0 });
    sy2 += bh + 14;
    regs_.push_back({ RECT{ rx, sy2, rx + 104, sy2 + bh }, Hit::LicActivate, 0 });
    regs_.push_back({ RECT{ rx + 112, sy2, rx + 216, sy2 + bh }, Hit::LicCopy, 0 });
    regs_.push_back({ RECT{ rx + 224, sy2, rx + 320, sy2 + bh }, Hit::LicClear, 0 });
    (void)lx;
}

Rgb App::panel_at(const RECT& rc, Rgb base) const
{
    if (!bg_ || prefs_.panel_tint <= 0) return base;
    Rgb avg = bg_avg(bg_, rc, lay_.w, lay_.h, prefs_.bg_fit, base);
    return blend_safe(base, avg, prefs_.panel_tint / 100.0);
}

// ===========================================================================
//  交互
// ===========================================================================

Hit App::pick(int x, int y, int* arg) const
{
    // 后登记的优先（设置面板盖在上面）
    for (auto it = regs_.rbegin(); it != regs_.rend(); ++it)
    {
        if (it->hit == Hit::None) continue;
        if (x >= it->rc.left && x < it->rc.right && y >= it->rc.top && y < it->rc.bottom)
        {
            if (arg) *arg = it->arg;
            return it->hit;
        }
    }
    if (arg) *arg = 0;
    return Hit::None;
}

const Region* App::region(Hit h, int arg) const
{
    for (const Region& r : regs_)
        if (r.hit == h && r.arg == arg) return &r;
    return nullptr;
}

void App::on_move(int x, int y)
{
    int a = 0;
    Hit h = pick(x, y, &a);
    if (h == Hit::TeamRow)
    {
        SetCursor(hand_);
        if (hot_ != h || hot_arg_ != a) { hot_ = h; hot_arg_ = a; InvalidateRect(hwnd_, nullptr, FALSE); }
        return;
    }
    SetCursor(h == Hit::None ? arrow_ : hand_);
    if (hot_ != h || hot_arg_ != a)
    {
        hot_ = h;
        hot_arg_ = a;
        InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void App::on_click(int x, int y)
{
    int a = 0;
    Hit h = pick(x, y, &a);

    switch (h)
    {
    case Hit::BtnRefresh:
        kick(true);
        break;

    case Hit::BtnElevate:
        ShellExecuteW(nullptr, L"runas", L"cmd.exe",
                      L"/c net session >nul 2>&1", nullptr, SW_HIDE);
        set_toast(L"已请求提权，若弹窗请确认");
        break;

    case Hit::BtnLogs:
        open_logs();
        break;

    case Hit::BtnSettings:
    case Hit::PanelSettings:
        open_settings(true);
        break;

    case Hit::SetClose:
        open_settings(false);
        break;

    case Hit::ThemeDark:
        prefs_.theme = theme::Name::Dark;
        save_prefs();
        apply_prefs();
        layout();
        break;

    case Hit::ThemeLight:
        prefs_.theme = theme::Name::Light;
        save_prefs();
        apply_prefs();
        layout();
        break;

    case Hit::BgPick:
    {
        wchar_t buf[MAX_PATH] = L"";
        OPENFILENAMEW ofn{};
        ofn.lStructSize = sizeof(ofn);
        ofn.hwndOwner   = hwnd_;
        ofn.lpstrFilter = L"图片\0*.png;*.jpg;*.jpeg;*.bmp;*.gif\0所有文件\0*.*\0";
        ofn.lpstrFile   = buf;
        ofn.nMaxFile    = MAX_PATH;
        ofn.Flags       = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST;
        if (GetOpenFileNameW(&ofn))
        {
            prefs_.bg_image = w_to_u8(buf);
            save_prefs();
            reload_bg();
            InvalidateRect(hwnd_, nullptr, FALSE);
        }
        break;
    }

    case Hit::BgClear:
        prefs_.bg_image.clear();
        save_prefs();
        reload_bg();
        InvalidateRect(hwnd_, nullptr, FALSE);
        break;

    case Hit::Fit:
        prefs_.bg_fit = (a == 0) ? "cover" : (a == 1 ? "contain" : "tile");
        save_prefs();
        InvalidateRect(hwnd_, nullptr, FALSE);
        break;

    case Hit::Dim:
    {
        const int v[4] = { 0, 25, 50, 75 };
        prefs_.bg_dim = v[std::max(0, std::min(3, a))];
        save_prefs();
        InvalidateRect(hwnd_, nullptr, FALSE);
        break;
    }

    case Hit::Tint:
    {
        const int v[4] = { 0, 35, 65, 85 };
        prefs_.panel_tint = v[std::max(0, std::min(3, a))];
        save_prefs();
        InvalidateRect(hwnd_, nullptr, FALSE);
        break;
    }

    case Hit::Glass:
    {
        const int v[4] = { 0, 30, 60, 90 };
        prefs_.glass = v[std::max(0, std::min(3, a))];
        save_prefs();
        apply_prefs();
        break;
    }

    case Hit::LicInput:
        lic_focus_ = true;
        InvalidateRect(hwnd_, nullptr, FALSE);
        break;

    case Hit::LicActivate:
    {
        std::string k = w_to_u8(lic_buf_);
        if (k.empty()) { set_toast(L"请先输入卡密"); break; }

        License v = verify_local(k);
        if (v.ok)
        {
            lic_       = v;
            activated_ = true;
            key_       = k;
            act_at_    = fmt_local(now_unix());
            save_lic();
            set_toast(L"激活成功：" + lic_line());
            LOGI("卡密激活成功：%s", k.c_str());
        }
        else
        {
            activated_ = false;
            std::wstring why = v.reason.empty() ? L"卡密或设备码不匹配"
                                                : W(v.reason);
            set_toast(L"激活失败：" + why, 3600);
            LOGW("卡密激活失败：%s", v.reason.c_str());
        }
        InvalidateRect(hwnd_, nullptr, FALSE);
        break;
    }

    case Hit::LicCopy:
        if (OpenClipboard(hwnd_))
        {
            EmptyClipboard();
            std::wstring d = W(dev_);
            size_t n = (d.size() + 1) * sizeof(wchar_t);
            HGLOBAL hm = GlobalAlloc(GMEM_MOVEABLE, n);
            if (hm)
            {
                void* p = GlobalLock(hm);
                memcpy(p, d.c_str(), n);
                GlobalUnlock(hm);
                SetClipboardData(CF_UNICODETEXT, hm);
            }
            CloseClipboard();
            set_toast(L"设备码已复制：" + d);
        }
        break;

    case Hit::LicClear:
        key_.clear();
        act_at_.clear();
        activated_ = false;
        lic_ = License{};
        {
            std::wstring p = pwstat_dir() + L"\\license.json";
            DeleteFileW(p.c_str());
        }
        set_toast(L"已清除本机授权");
        InvalidateRect(hwnd_, nullptr, FALSE);
        break;

    case Hit::TeamRow:
    {
        int side = a / 100, row = a % 100;
        sel_side_ = side;
        sel_row_  = row;
        InvalidateRect(hwnd_, nullptr, FALSE);
        break;
    }

    default:
        break;
    }
}

void App::on_key(int vk)
{
    if (!lic_focus_) return;
    if (vk == VK_ESCAPE) { lic_focus_ = false; return; }
    if (vk == VK_RETURN) { on_click(0, 0); return; }
    if (vk == VK_BACK)
    {
        if (!lic_buf_.empty()) lic_buf_.pop_back();
        InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

// ===========================================================================
//  消息泵
// ===========================================================================

void App::kick(bool force)
{
    if (busy_.load() && !force) return;
    if (busy_.load()) return;
    busy_ = true;
    if (th_.joinable()) th_.join();
    th_ = std::thread([this] { work(); });
}

LRESULT App::dispatch(UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg)
    {
    case WM_PAINT:
    {
        PAINTSTRUCT ps{};
        HDC dc = BeginPaint(hwnd_, &ps);
        RECT cr{};
        GetClientRect(hwnd_, &cr);
        paint(dc, cr.right, cr.bottom);
        EndPaint(hwnd_, &ps);
        return 0;
    }

    case WM_ERASEBKGND:
        return 1;

    case WM_SIZE:
        layout();
        InvalidateRect(hwnd_, nullptr, FALSE);
        return 0;

    case WM_GETMINMAXINFO:
    {
        auto* mmi = reinterpret_cast<MINMAXINFO*>(lp);
        RECT rc{ 0, 0, MIN_W, MIN_H };
        AdjustWindowRectEx(&rc, WS_OVERLAPPEDWINDOW, FALSE, 0);
        mmi->ptMinTrackSize.x = rc.right - rc.left;
        mmi->ptMinTrackSize.y = rc.bottom - rc.top;
        return 0;
    }

    case WM_MOUSEMOVE:
        on_move(GET_X_LPARAM(lp), GET_Y_LPARAM(lp));
        return 0;

    case WM_LBUTTONDOWN:
        on_click(GET_X_LPARAM(lp), GET_Y_LPARAM(lp));
        return 0;

    case WM_CHAR:
        if (lic_focus_)
        {
            wchar_t c = (wchar_t)wp;
            if (c >= 32 && lic_buf_.size() < 64)
            {
                lic_buf_ += (wchar_t)towupper(c);
                InvalidateRect(hwnd_, nullptr, FALSE);
            }
        }
        return 0;

    case WM_KEYDOWN:
        on_key((int)wp);
        return 0;

    case WM_TIMER:
        if (wp == 1) kick(false);
        else if (wp == 2) kick(false);
        else if (wp == 3 && !toast_.empty() && now_unix_ms() > toast_at_)
        {
            toast_.clear();
            InvalidateRect(hwnd_, nullptr, FALSE);
        }
        return 0;

    case WM_DATA:
        on_incoming();
        return 0;

    case WM_DESTROY:
        stop_ = true;
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(hwnd_, msg, wp, lp);
}

// ---------------------------------------------------------------------------
}  // namespace ui
}  // namespace csbox
