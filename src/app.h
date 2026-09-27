// ---------------------------------------------------------------------------
//  CS Box C++ 版 · 主窗口声明
//
//  实现分三处，都只为了 App 这一个类服务：
//    app.cpp     生命周期、布局、交互、偏好、卡密
//    render.cpp  全部 GDI+ 绘制
//    data.cpp    后台拉数据（完美侧 / 5E 侧 / 封禁）
//    main.cpp    wWinMain，把窗口拉起来
// ---------------------------------------------------------------------------
#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <atomic>
#include <cstdint>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "json.h"
#include "license.h"
#include "pacdb.h"
#include "uikit.h"
#include "uitheme.h"

namespace csbox {
namespace ui {

// ===========================================================================
//  常量
// ===========================================================================

extern const wchar_t* VERSION;          // L"1.09"

constexpr int DEF_W = 1280, DEF_H = 860;
constexpr int MIN_W = 1020, MIN_H = 660;
constexpr int PADX  = 20, GAP = 12;

constexpr int TOP_H   = 56;      // 顶栏
constexpr int PROCS_H = 18;      // 进程状态行
constexpr int INFO_H  = 38;      // 比赛信息条
constexpr int BAR     = 26;      // 面板标题栏
constexpr int HDR     = 22;      // 表头
constexpr int RH      = 26;      // 数据行
constexpr int CPAD    = 6;
constexpr int BANLH   = 18;
constexpr int TEAM_ROWS = 5;

constexpr int REFRESH_MS = 15000;
constexpr int POLL_MS    = 8000;

constexpr UINT WM_DATA = WM_APP + 1;

// ------------------------------------------------------------------ 列定义

struct Col
{
    const wchar_t* head;
    int            w;
    int            align;      // 0 左 1 中 2 右
    bool           mono;
};

extern const Col TEAM_COLS[];
extern const int TEAM_N;       // 10
extern const int TEAM_W;       // 598
extern const int TEAM_H;       // 26 + 22 + 5*26

extern const Col DET_COLS[];
extern const int DET_N;        // 8
extern const int DET_W;        // 566

// ===========================================================================
//  偏好
// ===========================================================================

struct Prefs
{
    theme::Name theme      = theme::Name::Dark;
    std::string bg_image;
    std::string bg_fit     = "cover";
    int         bg_dim     = 0;
    int         panel_tint = 65;
    int         glass      = 0;
    int         recent_n   = 10;
};

// ===========================================================================
//  命中区
// ===========================================================================

enum class Hit
{
    None,
    BtnRefresh, BtnElevate, BtnLogs, BtnSettings,
    SetClose,
    ThemeDark, ThemeLight,
    BgPick, BgClear,
    Fit,            // arg: 0 cover / 1 contain / 2 tile
    Dim,            // arg: 0..3
    Tint,           // arg: 0..3
    Glass,          // arg: 0..3
    LicInput, LicActivate, LicCopy, LicClear,
    TeamRow,        // arg: side*100 + row
    PanelSettings, DetailUp, DetailDown,
};

struct Region
{
    RECT rc{};
    Hit  hit = Hit::None;
    int  arg = 0;
    std::wstring label;
};

// ===========================================================================
//  渲染数据
// ===========================================================================

struct TRow
{
    std::string       uuid;
    std::wstring      cells[10];
    std::wstring      ban;
    bool              ban_ok  = false;
    bool              ban_pac = false;
    Json              raw;
    std::vector<Json> recent;
};

struct Snap
{
    bool         valid    = false;
    std::string  mode;                    // "pw" / "5e"
    std::string  err;
    std::string  source;
    std::string  season;
    std::string  steamid;

    std::wstring headline = L"未检测到对局";
    std::wstring season_line;
    std::wstring procs;
    std::wstring status   = L"启动中…";
    int          status_kind = 0;         // 0 普通 1 警告 2 错误

    std::vector<TRow> mine, foes;

    std::map<std::string, BanRecord> bans;
    bool    bans_ok = false;
    int64_t at      = 0;
};

// ===========================================================================
//  App
// ===========================================================================

class App
{
public:
    App();
    ~App();

    bool init(HINSTANCE inst, int show);
    int  run();

private:
    static LRESULT CALLBACK WndProc(HWND, UINT, WPARAM, LPARAM);
    LRESULT dispatch(UINT msg, WPARAM wp, LPARAM lp);

    // ---------------------------------------------------------- 布局
    struct Lay
    {
        int  w = DEF_W, h = DEF_H;
        RECT top{}, procs{}, info{}, mine{}, foes{}, dtitle{}, dhead{}, status{};
        RECT detail{}, modal{}, modal_body{}, labels[6]{}, bg_path{}, license{}, device{}, notice{};
        int  det_rows = 0;
    };
    void layout();
    Rgb  panel_at(const RECT& rc, Rgb base) const;

    // ---------------------------------------------------------- 绘制
    void paint(HDC dc, int w, int h);
    void draw_top(gd::Graphics& g);
    void draw_teams(gd::Graphics& g);
    void draw_team(gd::Graphics& g, const RECT& rc, const std::vector<TRow>& rows,
                   const std::wstring& title, Rgb accent, bool mask, int side);
    void draw_detail(gd::Graphics& g);
    void draw_status(gd::Graphics& g);
    void draw_settings(gd::Graphics& g);
    void draw_toast(gd::Graphics& g);
    void button(gd::Graphics& g, const Region& rg, const std::wstring& label, bool on);

    // ---------------------------------------------------------- 交互
    void on_move(int x, int y);
    void on_click(int x, int y);
    void on_key(int vk);
    void activate(Hit hit, int arg = 0);
    bool enabled(Hit hit, int arg = 0) const;
    bool selected(Hit hit, int arg) const;
    void focus_control(Hit hit, int arg = 0);
    void focus_next(bool backwards);
    void scroll_detail(int lines);
    const TRow* selected_row() const;
    void sync_selection();
    void update_edit();
    int pixels(int logical) const;
    int logical(int physical) const;
    void invalidate(Hit hit, int arg = 0);
    Hit  pick(int x, int y, int* arg) const;
    const Region* region(Hit h, int arg) const;

    // ---------------------------------------------------------- 数据
    void kick(bool force);
    void work();
    void on_incoming();
    Snap build();
    Snap build_pw();
    Snap build_5e();
    void attach_bans(Snap& s);

    // ---------------------------------------------------------- 卡密
    void load_lic();
    void save_lic();
    std::wstring lic_line() const;

    // ---------------------------------------------------------- 偏好
    void load_prefs();
    void save_prefs();
    void apply_prefs();
    void reload_bg();
    void open_settings(bool on);
    void set_toast(const std::wstring& s, int ms = 2800);

    void open_logs();

    // ---------------------------------------------------------- 成员
    HINSTANCE inst_  = nullptr;
    HWND      hwnd_  = nullptr;
    HCURSOR   hand_  = nullptr;
    HCURSOR   arrow_ = nullptr;
    Lay       lay_;

    Prefs               prefs_;
    theme::Palette      pal_{};
    std::vector<Region> regs_;

    size_t modal_start_ = 0;
    UINT dpi_ = 96;
    HWND edit_ = nullptr;
    HFONT edit_font_ = nullptr;
    HBRUSH edit_brush_ = nullptr;
    Hit focus_ = Hit::None, pressed_ = Hit::None;
    int focus_arg_ = 0, pressed_arg_ = 0;
    int detail_offset_ = 0, wheel_delta_ = 0;
    int settings_offset_ = 0, settings_max_ = 0;
    std::string selected_id_;
    struct PanelColor { RECT rc; Rgb base, color; };
    mutable std::vector<PanelColor> panel_colors_;

    Canvas      canvas_;
    std::unique_ptr<gd::Bitmap> bg_;

    Snap       snap_;
    std::mutex mu_;
    Snap       incoming_;
    bool       has_incoming_ = false;

    std::atomic<bool> busy_{ false };
    std::atomic<bool> stop_{ false };
    std::thread       th_;

    bool settings_ = false;
    Hit  hot_      = Hit::None;
    int  hot_arg_  = 0;

    int  sel_side_ = -1;
    int  sel_row_  = -1;

    License      lic_{};
    bool         activated_ = false;
    std::string  key_;
    std::string  dev_;          // 展示用的设备码（v2 格式）
    std::string  dev_v1_;       // v1 格式设备码，老卡密按它比对
    std::string  dev_v2_;       // v2 格式设备码
    std::string  act_at_;

    std::wstring toast_;
    int64_t      toast_at_ = 0;
    int          fails_ = 0;
};

}  // namespace ui
}  // namespace csbox
