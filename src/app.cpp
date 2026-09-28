// Window lifecycle, logical-pixel layout and UI interaction.
#include "app.h"
#include <shellapi.h>
#include <commdlg.h>
#include <windowsx.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include "base.h"
#include "device.h"

namespace csbox { namespace ui {
// 界面右上角显示的版本号；改这里要连同 resources\app.rc、resources\app.manifest、
// setup.iss 的 #define AppVersion 一起改
const wchar_t* VERSION = L"1.10";
const Col TEAM_COLS[] = {
    {L"玩家",118,0,false}, {L"封禁",80,0,false},
    {L"当前",44,1,false}, {L"最高",44,1,false},
    {L"赛季RT",46,2,true}, {L"场次",50,2,true},
    {L"近期RT",86,2,true}, {L"RWS",42,2,true},
    {L"ADR",44,2,true}, {L"K/D",44,2,true}
};
const int TEAM_N = 10, TEAM_W = 598;
const int TEAM_H = BAR + HDR + TEAM_ROWS * RH;
const Col DET_COLS[] = {
    {L"时间",140,0,false}, {L"地图",78,0,false},
    {L"结果",46,1,false}, {L"RT",52,2,true},
    {L"RWS",54,2,true}, {L"ADR",58,2,true},
    {L"K/D",54,2,true}, {L"赛前elo",84,2,true}
};
const int DET_N = 8, DET_W = 566;
namespace {
std::wstring W(const std::string& s) { return u8_to_w(s); }
COLORREF native_color(Rgb c) { return RGB((c >> 16) & 255, (c >> 8) & 255, c & 255); }
UINT window_dpi(HWND window)
{
    const auto fn = reinterpret_cast<UINT (WINAPI*)(HWND)>(
        GetProcAddress(GetModuleHandleW(L"user32.dll"), "GetDpiForWindow"));
    const UINT dpi = fn ? fn(window) : 96;
    return dpi ? dpi : 96;
}
void adjust_rect(RECT& rc, UINT dpi)
{
    const auto fn = reinterpret_cast<BOOL (WINAPI*)(LPRECT,DWORD,BOOL,DWORD,UINT)>(
        GetProcAddress(GetModuleHandleW(L"user32.dll"), "AdjustWindowRectExForDpi"));
    if (fn) fn(&rc, WS_OVERLAPPEDWINDOW, FALSE, 0, dpi);
    else AdjustWindowRectEx(&rc, WS_OVERLAPPEDWINDOW, FALSE, 0);
}
bool contains(const RECT& rc, int x, int y)
{
    return x >= rc.left && x < rc.right && y >= rc.top && y < rc.bottom;
}
}
App::App()
{
    hand_ = LoadCursor(nullptr, IDC_HAND);
    arrow_ = LoadCursor(nullptr, IDC_ARROW);
}
App::~App()
{
    stop_ = true;
    if (th_.joinable()) th_.join();
    if (hwnd_ && IsWindow(hwnd_)) DestroyWindow(hwnd_);
    if (edit_font_) DeleteObject(edit_font_);
    if (edit_brush_) DeleteObject(edit_brush_);
    bg_.reset();
    canvas_.reset();
    gdiplus_shutdown();
}
int App::pixels(int value) const { return MulDiv(value, (int)dpi_, 96); }
int App::logical(int value) const { return MulDiv(value, 96, (int)dpi_); }
void App::load_prefs()
{
    const theme::Pref p = theme::load_pref();
    prefs_.theme = p.theme;
    prefs_.bg_image = p.bg_image;
    prefs_.bg_fit = p.bg_fit.empty() ? "cover" : p.bg_fit;
    prefs_.bg_dim = std::clamp(p.bg_dim, 0, 100);
    prefs_.panel_tint = std::clamp(p.panel_tint, 0, 100);
    prefs_.glass = std::clamp(p.glass, 0, 90);
}
void App::save_prefs()
{
    theme::Pref p;
    p.theme = prefs_.theme; p.bg_image = prefs_.bg_image;
    p.bg_fit = prefs_.bg_fit; p.bg_dim = prefs_.bg_dim;
    p.panel_tint = prefs_.panel_tint; p.glass = prefs_.glass;
    if (!theme::save_pref(p)) set_toast(L"设置保存失败，请检查配置目录是否可写");
}
void App::reload_bg()
{
    panel_colors_.clear();
    bg_.reset();
    if (prefs_.bg_image.empty()) return;
    gd::Bitmap* image = nullptr;
    if (bg_load(W(prefs_.bg_image), &image)) bg_.reset(image);
    else set_toast(L"背景图片无法读取，请重新选择图片");
}
void App::apply_prefs()
{
    pal_ = theme::of(prefs_.theme);
    panel_colors_.clear();
    const int glass = settings_ ? 0 : prefs_.glass;
    LONG_PTR ex = GetWindowLongPtrW(hwnd_, GWL_EXSTYLE);
    if (glass > 0)
    {
        SetWindowLongPtrW(hwnd_, GWL_EXSTYLE, ex | WS_EX_LAYERED);
        const int alpha = std::clamp((int)std::lround(255.0 * (100-glass) / 100.0), 26, 255);
        SetLayeredWindowAttributes(hwnd_, 0, (BYTE)alpha, LWA_ALPHA);
    }
    else if (ex & WS_EX_LAYERED)
    {
        SetLayeredWindowAttributes(hwnd_, 0, 255, LWA_ALPHA);
        SetWindowLongPtrW(hwnd_, GWL_EXSTYLE, ex & ~WS_EX_LAYERED);
    }
    if (edit_brush_) DeleteObject(edit_brush_);
    edit_brush_ = CreateSolidBrush(native_color(pal_.PANEL_ALT));
    if (edit_) InvalidateRect(edit_, nullptr, TRUE);
    InvalidateRect(hwnd_, nullptr, FALSE);
}
void App::open_settings(bool on)
{
    if (settings_ == on) return;
    settings_ = on;
    pressed_ = hot_ = Hit::None;
    if (GetCapture() == hwnd_) ReleaseCapture();
    if (on) settings_offset_ = 0;
    wheel_delta_ = 0;
    layout();
    apply_prefs();
    focus_control(on ? Hit::LicInput : Hit::BtnSettings);
}
void App::set_toast(const std::wstring& s, int ms)
{
    toast_ = s;
    toast_at_ = monotonic_ms() + ms;
    if (hwnd_) InvalidateRect(hwnd_, nullptr, FALSE);
}
void App::load_lic()
{
    DeviceInfo di = detect_device();
    // 只认 v2 设备码（12 位）：v1 老卡已停用，不再为它准备第二套码。
    dev_v2_ = device_code_v2(w_to_u8(di.serial));
    dev_    = dev_v2_;

    std::wstring p = pwstat_dir() + L"\\license.json";
    auto t = read_text(p);
    if (!t || t->empty()) return;

    Json j = Json::parse(*t);
    if (j.is_null() || !j.is_object()) return;

    key_    = j["key"].as_str();
    act_at_ = j["activated_at"].as_str();

    if (!key_.empty())
    {
        // 旧版（v1，24 字符）卡密已停用：本地存着也不放行，顺手清掉，
        // 免得用户每次启动都看到一条「卡密无效」却不知道换哪去。
        License old = parse(key_);
        if (old.reason.find("已停用") != std::string::npos)
        {
            LOGW("本地存的是旧版卡密（v1），已停用，清除本地授权记录");
            lic_       = old;
            activated_ = false;
            key_.clear();
            act_at_.clear();
            dev_ = dev_v2_;
            save_lic();
            return;
        }

        // verify_local 内部会算出本机设备码并比对，不匹配时直接返回
        // ok=false + 中文原因，这里不用再判一次。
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
        // v1 老卡已停用，能走到这里的卡一定带时长（临时 40 分钟 / 月 / 年）
        if (lic_.minutes > 0)
            s += L" · " + W(duration_text(lic_.minutes));
        return s;
    }
    if (key_.empty()) return L"未激活";
    // 卡密被拒时把具体原因显示出来（例如「旧版卡密（v1）已停用」），
    // 只说「卡密无效」用户不知道该换什么卡
    if (!lic_.reason.empty()) return W(lic_.reason);
    return L"卡密无效";
}


void App::open_logs()
{
    const std::wstring dir = pwstat_dir() + L"\\logs";
    make_dirs(dir);
    if ((INT_PTR)ShellExecuteW(hwnd_, L"open", dir.c_str(), nullptr, nullptr, SW_SHOWNORMAL) <= 32)
        set_toast(L"无法打开日志目录");
}
bool App::init(HINSTANCE inst, int show)
{
    inst_ = inst;
    if (!gdiplus_init()) return false;
    load_prefs(); pal_ = theme::of(prefs_.theme);
    load_lic(); reload_bg();
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc); wc.lpfnWndProc = &App::WndProc;
    wc.hInstance = inst; wc.hCursor = arrow_;
    wc.hIcon = LoadIconW(inst, MAKEINTRESOURCEW(101)); wc.hIconSm = wc.hIcon;
    wc.lpszClassName = L"CSBoxMain";
    if (!RegisterClassExW(&wc))
    {
        LOGE("RegisterClassExW 失败：%s", w_to_u8(last_error_text()).c_str());
        return false;
    }
    hwnd_ = CreateWindowExW(0, wc.lpszClassName, L"CS Box",
        WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN, CW_USEDEFAULT, CW_USEDEFAULT,
        DEF_W, DEF_H, nullptr, nullptr, inst, this);
    if (!hwnd_)
    {
        LOGE("CreateWindowExW 失败：%s", w_to_u8(last_error_text()).c_str());
        return false;
    }
    dpi_ = window_dpi(hwnd_);
    RECT rc{0,0,pixels(DEF_W),pixels(DEF_H)};
    adjust_rect(rc, dpi_);
    MONITORINFO monitor{}; monitor.cbSize = sizeof(monitor);
    if (!GetMonitorInfoW(MonitorFromWindow(hwnd_, MONITOR_DEFAULTTONEAREST), &monitor))
        monitor.rcWork = {0,0,GetSystemMetrics(SM_CXSCREEN),GetSystemMetrics(SM_CYSCREEN)};
    const int width = std::min<int>(rc.right-rc.left, monitor.rcWork.right-monitor.rcWork.left);
    const int height = std::min<int>(rc.bottom-rc.top, monitor.rcWork.bottom-monitor.rcWork.top);
    SetWindowPos(hwnd_, nullptr, monitor.rcWork.left + (monitor.rcWork.right-monitor.rcWork.left-width)/2,
        monitor.rcWork.top + (monitor.rcWork.bottom-monitor.rcWork.top-height)/2,
        width, height, SWP_NOZORDER | SWP_NOACTIVATE);
    edit_ = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"",
        WS_CHILD | WS_TABSTOP | ES_AUTOHSCROLL, 0,0,0,0,hwnd_,
        reinterpret_cast<HMENU>(1001), inst_, nullptr);
    if (!edit_)
    {
        LOGE("创建卡密输入框失败：%s", w_to_u8(last_error_text()).c_str());
        return false;
    }
    SendMessageW(edit_, EM_SETLIMITTEXT, 64, 0);
    apply_prefs(); update_edit(); layout();
    const wchar_t* command = GetCommandLineW();
    if (command && std::wstring(command).find(L"--settings") != std::wstring::npos)
        open_settings(true);
    ShowWindow(hwnd_, show); UpdateWindow(hwnd_);
    SetTimer(hwnd_, 1, POLL_MS, nullptr);
    SetTimer(hwnd_, 2, REFRESH_MS, nullptr);
    SetTimer(hwnd_, 3, 200, nullptr);
    kick(true);
    return true;
}
int App::run()
{
    MSG msg{};
    int result;
    while ((result = GetMessageW(&msg, nullptr, 0, 0)) > 0)
    {
        if (msg.message == WM_KEYDOWN && (msg.hwnd == hwnd_ || msg.hwnd == edit_))
        {
            if (msg.wParam == VK_TAB || msg.wParam == VK_ESCAPE || msg.wParam == VK_RETURN ||
                (msg.hwnd == hwnd_ && msg.wParam == VK_SPACE))
            { on_key((int)msg.wParam); continue; }
            if (msg.hwnd == edit_ && msg.wParam == 'A' && (GetKeyState(VK_CONTROL) & 0x8000))
            { SendMessageW(edit_, EM_SETSEL, 0, -1); continue; }
        }
        if (msg.message == WM_MOUSEWHEEL && msg.hwnd == edit_)
        { dispatch(msg.message,msg.wParam,msg.lParam); continue; }
        TranslateMessage(&msg); DispatchMessageW(&msg);
    }
    return result == -1 ? 1 : (int)msg.wParam;
}
LRESULT CALLBACK App::WndProc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    App* self = reinterpret_cast<App*>(GetWindowLongPtrW(h, GWLP_USERDATA));
    if (m == WM_NCCREATE)
    {
        self = reinterpret_cast<App*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);
        SetWindowLongPtrW(h, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        self->hwnd_ = h;
    }
    return self ? self->dispatch(m,wp,lp) : DefWindowProcW(h,m,wp,lp);
}
void App::update_edit()
{
    if (!edit_) return;
    HFONT next = CreateFontW(-pixels(14),0,0,0,FW_NORMAL,FALSE,FALSE,FALSE,
        DEFAULT_CHARSET,OUT_DEFAULT_PRECIS,CLIP_DEFAULT_PRECIS,CLEARTYPE_QUALITY,
        DEFAULT_PITCH,L"Microsoft YaHei UI");
    if (next)
    {
        SendMessageW(edit_, WM_SETFONT, reinterpret_cast<WPARAM>(next), TRUE);
        if (edit_font_) DeleteObject(edit_font_);
        edit_font_ = next;
    }
}
void App::layout()
{
    RECT client{}; GetClientRect(hwnd_, &client);
    lay_.w = logical(client.right); lay_.h = logical(client.bottom);
    regs_.clear(); panel_colors_.clear();
    const int right = lay_.w-PADX;
    auto add = [&](RECT rc, Hit hit, int arg, const wchar_t* label = L"") {
        regs_.push_back({rc,hit,arg,label});
    };
    lay_.top = {PADX,12,right,56};
    lay_.procs = {PADX,60,right,78};
    lay_.info = {PADX,82,right,120};
    int bx = right;
    auto top = [&](Hit hit,const wchar_t* label) {
        add({bx-72,18,bx,48},hit,0,label); bx -= 80;
    };
    top(Hit::BtnSettings,L"设置"); top(Hit::BtnLogs,L"日志");
    top(Hit::BtnElevate,L"提权"); top(Hit::BtnRefresh,L"刷新");
    add({bx-190,18,bx-8,48},Hit::PanelSettings,0);
    auto ban_count = [](const std::vector<TRow>& rows) {
        return (int)std::count_if(rows.begin(),rows.end(),[](const TRow& r) {return r.ban_ok && !r.ban.empty();});
    };
    const int ban_room = std::max(1,(lay_.h-(132+TEAM_H+12+BAR+2+HDR+3*RH+38+8))/(BANLH+4));
    const int bans = std::min({TEAM_ROWS,ban_room,std::max(ban_count(snap_.mine),ban_count(snap_.foes))});
    const int team_height = TEAM_H + (bans ? 8+bans*(BANLH+4) : 0);
    const int tw = std::max(1,(lay_.w-2*PADX-GAP)/2);
    lay_.mine = {PADX,132,PADX+tw,132+team_height};
    lay_.foes = {PADX+tw+GAP,132,right,132+team_height};
    for (int side=0; side<2; ++side)
    {
        const RECT& t = side ? lay_.foes : lay_.mine;
        for (int i=0; i<TEAM_ROWS; ++i)
        {
            const int y = t.top+BAR+HDR+i*RH;
            add({t.left,y,t.right,y+RH},Hit::TeamRow,side*100+i);
        }
    }
    const int y = lay_.mine.bottom+12;
    lay_.dtitle = {PADX,y,right,y+BAR};
    lay_.dhead = {PADX,y+BAR+2,right,y+BAR+2+HDR};
    lay_.detail = {PADX,lay_.dhead.bottom,right,std::max<int>(lay_.dhead.bottom,lay_.h-38)};
    lay_.det_rows = std::max(0,(int)(lay_.detail.bottom-lay_.detail.top)/RH);
    lay_.status = {PADX,lay_.h-28,right,lay_.h-6};
    add({right-114,y,right-60,y+BAR},Hit::DetailUp,0,L"上一页");
    add({right-54,y,right,y+BAR},Hit::DetailDown,0,L"下一页");
    const TRow* row = selected_row();
    detail_offset_ = std::clamp(detail_offset_,0,row ? std::max(0,(int)row->recent.size()-lay_.det_rows) : 0);
    modal_start_ = regs_.size();
    if (settings_)
    {
        const int sw = std::min(680,lay_.w-24), sh = std::min(560,lay_.h-24);
        const int sx = (lay_.w-sw)/2, sy = (lay_.h-sh)/2;
        lay_.modal = {sx,sy,sx+sw,sy+sh};
        lay_.modal_body = {sx+16,sy+56,sx+sw-16,sy+sh-66};
        settings_max_ = std::max(0,414-(int)(lay_.modal_body.bottom-lay_.modal_body.top));
        settings_offset_ = std::clamp(settings_offset_,0,settings_max_);
        const int content_y = lay_.modal_body.top-settings_offset_;
        const int rx = sx+130, bw = (sw-162-24)/4;
        for (int i=0;i<6;++i) lay_.labels[i] = {sx+24,content_y+i*40,rx-12,content_y+i*40+32};
        auto control = [&](int row,int col,Hit hit,int arg,const wchar_t* label) {
            const int x=rx+col*(bw+8), yy=content_y+row*40;
            add({x,yy,x+bw,yy+32},hit,arg,label);
        };
        control(0,0,Hit::ThemeDark,0,L"深色"); control(0,1,Hit::ThemeLight,0,L"浅色");
        control(1,0,Hit::BgPick,0,L"选择图片"); control(1,1,Hit::BgClear,0,L"清除背景");
        const wchar_t* fits[]={L"填充",L"适应",L"平铺"};
        for(int i=0;i<3;++i) control(2,i,Hit::Fit,i,fits[i]);
        const wchar_t* dims[]={L"0%",L"25%",L"50%",L"75%"};
        const wchar_t* tints[]={L"0%",L"35%",L"65%",L"85%"};
        const wchar_t* glass[]={L"不透明",L"30%",L"60%",L"90%"};
        for(int i=0;i<4;++i) {control(3,i,Hit::Dim,i,dims[i]); control(4,i,Hit::Tint,i,tints[i]); control(5,i,Hit::Glass,i,glass[i]);}
        lay_.bg_path = {sx+24,content_y+240,sx+sw-24,content_y+262};
        lay_.license = {sx+24,content_y+272,sx+sw-24,content_y+296};
        lay_.device = {sx+24,content_y+300,sx+sw-24,content_y+324};
        add({rx,content_y+338,sx+sw-24,content_y+370},Hit::LicInput,0);
        const wchar_t* actions[]={L"激活",L"复制设备码",L"清除授权"};
        const Hit hits[]={Hit::LicActivate,Hit::LicCopy,Hit::LicClear};
        for(int i=0;i<3;++i) add({rx+i*(bw+8),content_y+382,rx+i*(bw+8)+bw,content_y+414},hits[i],0,actions[i]);
        lay_.notice = {sx+24,sy+sh-56,sx+sw-130,sy+sh-12};
        add({sx+sw-112,sy+sh-46,sx+sw-24,sy+sh-14},Hit::SetClose,0,L"完成");
    }
    if (edit_)
    {
        const Region* r = settings_ ? region(Hit::LicInput,0) : nullptr;
        const bool visible = r && r->rc.top >= lay_.modal_body.top && r->rc.bottom <= lay_.modal_body.bottom;
        if (visible) SetWindowPos(edit_,nullptr,pixels(r->rc.left),pixels(r->rc.top),
            pixels(r->rc.right)-pixels(r->rc.left),pixels(r->rc.bottom)-pixels(r->rc.top),SWP_NOZORDER|SWP_NOACTIVATE);
        if (!visible && GetFocus()==edit_) SetFocus(hwnd_);
        ShowWindow(edit_,visible ? SW_SHOWNA : SW_HIDE);
    }
}
Rgb App::panel_at(const RECT& rc, Rgb base) const
{
    if (!bg_ || prefs_.panel_tint<=0) return base;
    for (const auto& item:panel_colors_)
        if (EqualRect(&item.rc,&rc) && item.base==base) return item.color;
    const Rgb color=blend_safe(base,bg_avg(bg_.get(),rc,lay_.w,lay_.h,prefs_.bg_fit,base),prefs_.panel_tint/100.0);
    panel_colors_.push_back({rc,base,color});
    return color;
}
const Region* App::region(Hit hit,int arg) const
{
    for(const auto& r:regs_) if(r.hit==hit && r.arg==arg) return &r;
    return nullptr;
}
const TRow* App::selected_row() const
{
    if (sel_side_<0 || sel_row_<0) return nullptr;
    const auto& rows=sel_side_==0 ? snap_.mine : snap_.foes;
    return sel_row_<(int)rows.size() ? &rows[sel_row_] : nullptr;
}
void App::sync_selection()
{
    if(selected_id_.empty()) return;
    const auto& rows=sel_side_==0 ? snap_.mine : snap_.foes;
    for(size_t i=0;i<rows.size();++i) if(rows[i].uuid==selected_id_)
    {sel_row_=(int)i; return;}
    sel_side_=sel_row_=-1; selected_id_.clear(); detail_offset_=0;
}
bool App::enabled(Hit hit,int arg) const
{
    if(hit==Hit::None) return false;
    if(hit==Hit::BtnRefresh) return !busy_.load();
    if(hit==Hit::BgClear) return !prefs_.bg_image.empty();
    if(hit==Hit::LicClear) return !key_.empty();
    if(hit==Hit::TeamRow)
    {
        const auto& rows=arg/100==0 ? snap_.mine : snap_.foes;
        return arg%100<(int)rows.size();
    }
    const TRow* row=selected_row();
    if(hit==Hit::DetailUp) return row && (sel_side_==0 || activated_) && detail_offset_>0;
    if(hit==Hit::DetailDown) return row && (sel_side_==0 || activated_) && lay_.det_rows>0 && detail_offset_+lay_.det_rows<(int)row->recent.size();
    return true;
}
bool App::selected(Hit hit,int arg) const
{
    const int dims[]={0,25,50,75},tints[]={0,35,65,85},glass[]={0,30,60,90};
    switch(hit)
    {
    case Hit::ThemeDark:return prefs_.theme==theme::Name::Dark;
    case Hit::ThemeLight:return prefs_.theme==theme::Name::Light;
    case Hit::Fit:return prefs_.bg_fit==(arg==0?"cover":arg==1?"contain":"tile");
    case Hit::Dim:return prefs_.bg_dim==dims[arg];
    case Hit::Tint:return prefs_.panel_tint==tints[arg];
    case Hit::Glass:return prefs_.glass==glass[arg];
    default:return false;
    }
}
Hit App::pick(int x,int y,int* arg) const
{
    const size_t begin=settings_?modal_start_:0, end=settings_?regs_.size():modal_start_;
    if(arg) *arg=0;
    for(size_t i=begin;i<end;++i)
    {
        const auto& r=regs_[i];
        if(settings_ && r.hit!=Hit::SetClose && !contains(lay_.modal_body,x,y)) continue;
        if(contains(r.rc,x,y) && enabled(r.hit,r.arg)) {if(arg)*arg=r.arg; return r.hit;}
    }
    return Hit::None;
}
void App::invalidate(Hit hit,int arg)
{
    if(const auto* r=region(hit,arg))
    {
        RECT rc{pixels(r->rc.left)-2,pixels(r->rc.top)-2,pixels(r->rc.right)+2,pixels(r->rc.bottom)+2};
        InvalidateRect(hwnd_,&rc,FALSE);
    }
}
void App::focus_control(Hit hit,int arg)
{
    invalidate(focus_,focus_arg_); focus_=hit; focus_arg_=arg;
    if(settings_ && hit!=Hit::SetClose)
    {
        const Region* r=region(hit,arg);
        if(r)
        {
            if(r->rc.top<lay_.modal_body.top) settings_offset_-=lay_.modal_body.top-r->rc.top;
            else if(r->rc.bottom>lay_.modal_body.bottom) settings_offset_+=r->rc.bottom-lay_.modal_body.bottom;
            layout(); InvalidateRect(hwnd_,nullptr,FALSE);
        }
    }
    SetFocus(hit==Hit::LicInput && settings_ ? edit_:hwnd_);
    invalidate(hit,arg);
}
void App::focus_next(bool backwards)
{
    std::vector<const Region*> choices;
    const size_t begin=settings_?modal_start_:0,end=settings_?regs_.size():modal_start_;
    int current=-1;
    for(size_t i=begin;i<end;++i) if(enabled(regs_[i].hit,regs_[i].arg))
    {
        if(regs_[i].hit==focus_ && regs_[i].arg==focus_arg_) current=(int)choices.size();
        choices.push_back(&regs_[i]);
    }
    if(choices.empty()) return;
    const int count=(int)choices.size();
    const int next=current<0 ? (backwards?count-1:0) : (current+(backwards?-1:1)+count)%count;
    const Hit hit=choices[next]->hit; const int arg=choices[next]->arg;
    focus_control(hit,arg);
}
void App::on_move(int x,int y)
{
    TRACKMOUSEEVENT track{sizeof(track),TME_LEAVE,hwnd_,0}; TrackMouseEvent(&track);
    int arg=0; const Hit hit=pick(x,y,&arg);
    if(hit!=hot_ || arg!=hot_arg_)
    {
        invalidate(hot_,hot_arg_); hot_=hit; hot_arg_=arg; invalidate(hit,arg);
    }
    SetCursor(hit==Hit::None ? arrow_:hand_);
}
void App::on_click(int x,int y)
{
    int arg=0; const Hit hit=pick(x,y,&arg);
    if(hit!=Hit::None) activate(hit,arg);
}
void App::scroll_detail(int lines)
{
    if(settings_)
    {
        settings_offset_=std::clamp(settings_offset_+lines*20,0,settings_max_);
        layout(); InvalidateRect(hwnd_,nullptr,FALSE); return;
    }
    const TRow* row=selected_row();
    if(!row || (sel_side_==1 && !activated_)) return;
    detail_offset_=std::clamp(detail_offset_+lines,0,std::max(0,(int)row->recent.size()-lay_.det_rows));
    InvalidateRect(hwnd_,nullptr,FALSE);
}
void App::on_key(int vk)
{
    if(vk==VK_TAB) {focus_next((GetKeyState(VK_SHIFT)&0x8000)!=0); return;}
    if(vk==VK_ESCAPE) {if(settings_) open_settings(false); return;}
    if(vk==VK_RETURN || vk==VK_SPACE)
    {
        if(settings_ && GetFocus()==edit_) activate(Hit::LicActivate);
        else activate(focus_,focus_arg_);
        return;
    }
    if(vk==VK_F5 && !settings_) activate(Hit::BtnRefresh);
    if(vk==VK_PRIOR) scroll_detail(-std::max(1,lay_.det_rows));
    if(vk==VK_NEXT) scroll_detail(std::max(1,lay_.det_rows));
    if(vk==VK_UP) scroll_detail(-1);
    if(vk==VK_DOWN) scroll_detail(1);
}
void App::activate(Hit hit,int arg)
{
    if(!enabled(hit,arg)) return;
    // 所有入口都使用当前界面的命中列表，防止隐藏控件被键盘触发。
    const Region* target=region(hit,arg);
    if(!target) return;
    const size_t index=(size_t)(target-regs_.data());
    if(settings_ ? index<modal_start_ : index>=modal_start_) return;
    switch(hit)
    {
    case Hit::BtnRefresh: kick(true); break;
    case Hit::BtnElevate:
    {
        wchar_t path[32768]{};
        const DWORD n=GetModuleFileNameW(nullptr,path,32768);
        if(!n || n>=32768) {set_toast(L"无法取得程序路径"); break;}
        if((INT_PTR)ShellExecuteW(hwnd_,L"runas",path,nullptr,nullptr,SW_SHOWNORMAL)>32)
            PostMessageW(hwnd_,WM_CLOSE,0,0);
        else set_toast(L"未完成提权，当前窗口继续运行");
        break;
    }
    case Hit::BtnLogs: open_logs(); break;
    case Hit::BtnSettings:
    case Hit::PanelSettings: open_settings(true); break;
    case Hit::SetClose: open_settings(false); break;
    case Hit::ThemeDark:
    case Hit::ThemeLight:
        prefs_.theme=hit==Hit::ThemeDark?theme::Name::Dark:theme::Name::Light;
        save_prefs(); apply_prefs(); break;
    case Hit::BgPick:
    {
        // 动态加载系统对话框，沿用现有链接配置。
        HMODULE module=LoadLibraryExW(L"comdlg32.dll",nullptr,LOAD_LIBRARY_SEARCH_SYSTEM32);
        const auto choose=module ? reinterpret_cast<BOOL (WINAPI*)(LPOPENFILENAMEW)>(
            GetProcAddress(module,"GetOpenFileNameW")) : nullptr;
        wchar_t path[32768]{};
        OPENFILENAMEW dialog{};
        dialog.lStructSize=sizeof(dialog); dialog.hwndOwner=hwnd_;
        dialog.lpstrFilter=L"图片\0*.png;*.jpg;*.jpeg;*.bmp;*.gif\0所有文件\0*.*\0";
        dialog.lpstrFile=path; dialog.nMaxFile=32768;
        dialog.Flags=OFN_FILEMUSTEXIST|OFN_PATHMUSTEXIST|OFN_NOCHANGEDIR;
        if(choose && choose(&dialog))
        {
            gd::Bitmap* image=nullptr;
            if(bg_load(path,&image))
            {
                bg_.reset(image); prefs_.bg_image=w_to_u8(path);
                panel_colors_.clear(); save_prefs();
            }
            else set_toast(L"无法读取这张图片，已保留原背景");
        }
        else if(!choose) set_toast(L"无法打开图片选择窗口");
        if(module) FreeLibrary(module);
        break;
    }
    case Hit::BgClear:
        prefs_.bg_image.clear(); bg_.reset(); panel_colors_.clear(); save_prefs(); break;
    case Hit::Fit:
        prefs_.bg_fit=arg==0?"cover":arg==1?"contain":"tile";
        panel_colors_.clear(); save_prefs(); break;
    case Hit::Dim:
    {const int values[]={0,25,50,75}; prefs_.bg_dim=values[arg]; save_prefs(); break;}
    case Hit::Tint:
    {const int values[]={0,35,65,85}; prefs_.panel_tint=values[arg]; panel_colors_.clear(); save_prefs(); break;}
    case Hit::Glass:
    {const int values[]={0,30,60,90}; prefs_.glass=values[arg]; save_prefs(); apply_prefs(); break;}
    case Hit::LicInput: focus_control(hit); break;
    case Hit::LicActivate:
    {
        wchar_t input[65]{}; GetWindowTextW(edit_,input,65);
        const std::string key=w_to_u8(input);
        if(key.empty()) {set_toast(L"请先输入卡密"); break;}
        License value=verify_local(key);
        if(value.ok)
        {
            lic_=value; activated_=true; key_=key;
            if(!value.device_code.empty()) dev_=value.device_code;
            act_at_=fmt_local(now_unix()); save_lic();
            set_toast(L"激活成功："+lic_line());
            LOGI("卡密激活成功");
        }
        else
        {
            // 输入失败不覆盖先前仍有效的授权。
            set_toast(L"激活失败："+W(value.reason.empty()?"卡密或设备码不匹配":value.reason),4000);
        }
        break;
    }
    case Hit::LicCopy:
    {
        const std::wstring device=W(dev_);
        const size_t bytes=(device.size()+1)*sizeof(wchar_t);
        HGLOBAL memory=GlobalAlloc(GMEM_MOVEABLE,bytes);
        bool copied=false;
        if(memory)
        {
            void* data=GlobalLock(memory);
            if(data)
            {
                std::memcpy(data,device.c_str(),bytes); GlobalUnlock(memory);
                if(OpenClipboard(hwnd_))
                {
                    if(EmptyClipboard() && SetClipboardData(CF_UNICODETEXT,memory)) copied=true;
                    CloseClipboard();
                }
            }
            if(!copied) GlobalFree(memory);
        }
        set_toast(copied?L"设备码已复制":L"复制失败，请稍后重试");
        break;
    }
    case Hit::LicClear:
    {
        const std::wstring path=pwstat_dir()+L"\\license.json";
        if(!DeleteFileW(path.c_str()) && GetLastError()!=ERROR_FILE_NOT_FOUND)
        {set_toast(L"清除失败：无法删除本机授权文件"); break;}
        key_.clear(); act_at_.clear(); activated_=false; lic_=License{}; dev_=dev_v2_;
        SetWindowTextW(edit_,L""); set_toast(L"已清除本机授权"); break;
    }
    case Hit::TeamRow:
        sel_side_=arg/100; sel_row_=arg%100; detail_offset_=0;
        if(const TRow* row=selected_row()) selected_id_=row->uuid;
        break;
    case Hit::DetailUp: scroll_detail(-std::max(1,lay_.det_rows)); break;
    case Hit::DetailDown: scroll_detail(std::max(1,lay_.det_rows)); break;
    default:break;
    }
    InvalidateRect(hwnd_,nullptr,FALSE);
}
void App::kick(bool force)
{
    if (busy_.load() && !force) return;
    if (busy_.load()) return;
    busy_ = true;
    if (th_.joinable()) th_.join();
    th_ = std::thread([this] { work(); });
    InvalidateRect(hwnd_,nullptr,FALSE);
}
LRESULT App::dispatch(UINT msg,WPARAM wp,LPARAM lp)
{
    switch(msg)
    {
    case WM_PAINT:
    {
        PAINTSTRUCT ps{}; HDC dc=BeginPaint(hwnd_,&ps);
        RECT client{}; GetClientRect(hwnd_,&client);
        paint(dc,client.right,client.bottom);
        EndPaint(hwnd_,&ps); return 0;
    }
    case WM_ERASEBKGND:return 1;
    case WM_SIZE:
        if(wp!=SIZE_MINIMIZED) {layout(); InvalidateRect(hwnd_,nullptr,FALSE);}
        return 0;
    case WM_DPICHANGED:
    {
        dpi_=HIWORD(wp); if(!dpi_) dpi_=96;
        const RECT& rc=*reinterpret_cast<RECT*>(lp);
        update_edit();
        SetWindowPos(hwnd_,nullptr,rc.left,rc.top,rc.right-rc.left,rc.bottom-rc.top,SWP_NOZORDER|SWP_NOACTIVATE);
        layout(); InvalidateRect(hwnd_,nullptr,FALSE); return 0;
    }
    case WM_GETMINMAXINFO:
    {
        auto* info=reinterpret_cast<MINMAXINFO*>(lp);
        RECT rc{0,0,pixels(MIN_W),pixels(MIN_H)}; adjust_rect(rc,dpi_);
        MONITORINFO monitor{}; monitor.cbSize = sizeof(monitor);
        if(GetMonitorInfoW(MonitorFromWindow(hwnd_,MONITOR_DEFAULTTONEAREST),&monitor))
        {
            info->ptMinTrackSize.x=std::min(rc.right-rc.left,monitor.rcWork.right-monitor.rcWork.left);
            info->ptMinTrackSize.y=std::min(rc.bottom-rc.top,monitor.rcWork.bottom-monitor.rcWork.top);
        }
        else {info->ptMinTrackSize.x=rc.right-rc.left; info->ptMinTrackSize.y=rc.bottom-rc.top;}
        return 0;
    }
    case WM_MOUSEMOVE: on_move(logical(GET_X_LPARAM(lp)),logical(GET_Y_LPARAM(lp))); return 0;
    case WM_MOUSELEAVE: invalidate(hot_,hot_arg_); hot_=Hit::None; return 0;
    case WM_SETCURSOR:
        if(LOWORD(lp)==HTCLIENT)
        {
            POINT p{}; GetCursorPos(&p); ScreenToClient(hwnd_,&p);
            SetCursor(pick(logical(p.x),logical(p.y),nullptr)==Hit::None?arrow_:hand_); return TRUE;
        }
        break;
    case WM_LBUTTONDOWN:
    {
        const int x=logical(GET_X_LPARAM(lp)), y=logical(GET_Y_LPARAM(lp));
        pressed_=pick(x,y,&pressed_arg_);
        if(pressed_!=Hit::None)
        {focus_control(pressed_,pressed_arg_); SetCapture(hwnd_); invalidate(pressed_,pressed_arg_);}
        else {SetFocus(hwnd_); invalidate(focus_,focus_arg_); focus_=Hit::None;}
        return 0;
    }
    case WM_LBUTTONUP:
    {
        const Hit pressed=pressed_; const int arg=pressed_arg_;
        pressed_=Hit::None; if(GetCapture()==hwnd_) ReleaseCapture(); invalidate(pressed,arg);
        int released_arg=0;
        const int x=logical(GET_X_LPARAM(lp)), y=logical(GET_Y_LPARAM(lp));
        const Hit released=pick(x,y,&released_arg);
        if(pressed!=Hit::None && released==pressed && released_arg==arg) on_click(x,y);
        return 0;
    }
    case WM_CAPTURECHANGED: invalidate(pressed_,pressed_arg_); pressed_=Hit::None; return 0;
    case WM_MOUSEWHEEL:
    {
        POINT p{GET_X_LPARAM(lp),GET_Y_LPARAM(lp)}; ScreenToClient(hwnd_,&p);
        if(settings_ || contains(lay_.detail,logical(p.x),logical(p.y)))
        {
            wheel_delta_+=GET_WHEEL_DELTA_WPARAM(wp);
            const int steps=wheel_delta_/WHEEL_DELTA; wheel_delta_%=WHEEL_DELTA;
            if(steps) scroll_detail(-steps*3);
        }
        return 0;
    }
    case WM_KEYDOWN:on_key((int)wp); return 0;
    case WM_SETFOCUS:
    case WM_KILLFOCUS:invalidate(focus_,focus_arg_); return 0;
    case WM_COMMAND:
        if(reinterpret_cast<HWND>(lp)==edit_ && HIWORD(wp)==EN_SETFOCUS)
        {invalidate(focus_,focus_arg_); focus_=Hit::LicInput; focus_arg_=0;}
        return 0;
    case WM_CTLCOLOREDIT:
        if(reinterpret_cast<HWND>(lp)==edit_)
        {
            HDC dc=reinterpret_cast<HDC>(wp);
            SetTextColor(dc,native_color(pal_.TEXT)); SetBkColor(dc,native_color(pal_.PANEL_ALT));
            return reinterpret_cast<LRESULT>(edit_brush_);
        }
        break;
    case WM_TIMER:
        if(wp==1 || wp==2) kick(false);
        else if(wp==3 && !toast_.empty() && monotonic_ms()>=toast_at_)
        {toast_.clear(); InvalidateRect(hwnd_,nullptr,FALSE);}
        return 0;
    case WM_DATA:
    {
        // 保留按玩家身份的 UI 选择；数据接收函数本身不改动。
        const int side=sel_side_;
        on_incoming();
        if(!selected_id_.empty()) sel_side_=side;
        sync_selection();
        if(focus_==Hit::TeamRow)
        {
            if(sel_side_>=0 && sel_row_>=0) focus_arg_=sel_side_*100+sel_row_;
            else focus_=Hit::None;
        }
        layout();
        return 0;
    }
    case WM_DESTROY:
        stop_=true;
        KillTimer(hwnd_,1); KillTimer(hwnd_,2); KillTimer(hwnd_,3);
        PostQuitMessage(0); return 0;
    case WM_NCDESTROY:
    {
        const HWND window=hwnd_;
        SetWindowLongPtrW(window,GWLP_USERDATA,0);
        edit_=nullptr;
        return DefWindowProcW(window,msg,wp,lp);
    }
    }
    return DefWindowProcW(hwnd_,msg,wp,lp);
}
} } // namespace csbox::ui
