// ---------------------------------------------------------------------------
//  CS Box C++ 版 · 全部绘制
//
//  一帧的流程：离屏 Canvas -> 铺背景图 -> 逐个面板铺底色/跟色 -> 上文字
//  -> blit 到窗口 DC。整窗全自绘，没有一个子控件。
// ---------------------------------------------------------------------------
#include "app.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

#include "base.h"
#include "matchstate.h"
#include "pw5e.h"

namespace csbox {
namespace ui {

// ===========================================================================
//  局部工具
// ===========================================================================

static std::wstring W(const std::string& s) { return u8_to_w(s); }

static std::wstring num(double v, int digits)
{
    if (!(v == v) || v == 0.0) return L"-";
    char b[64];
    snprintf(b, sizeof(b), "%.*f", digits, v);
    return W(b);
}

static std::wstring inum(double v)
{
    if (!(v == v) || v <= 0) return L"-";
    char b[64];
    snprintf(b, sizeof(b), "%lld", (long long)llround(v));
    return W(b);
}

// 2026-09-25 15:49 - 16:21  ->  09-25 15:49
static std::wstring shortdate(const std::string& s)
{
    if (s.size() < 16) return W(s);
    size_t cut = s.find(" - ");
    std::string h = (cut == std::string::npos) ? s : s.substr(0, cut);
    return W(h.size() > 16 ? h.substr(5, 11) : h);
}

static std::wstring stars(size_t n) { return std::wstring(n ? n : 2, L'*'); }

static Align align_of(int a)
{
    return a == 0 ? A_LEFT : (a == 1 ? A_CENTER : A_RIGHT);
}

// ===========================================================================
//  按钮
// ===========================================================================

void App::button(gd::Graphics& g, const Region& rg, const std::wstring& label, bool on)
{
    bool hot = (hot_ == rg.hit && hot_arg_ == rg.arg);
    Rgb bg  = on ? pal_.ACCENT : (hot ? pal_.BTN_HOVER : pal_.BTN_BG);
    Rgb fg  = on ? pal_.BG     : pal_.BTN_FG;
    Rgb ed  = on ? pal_.ACCENT : pal_.BTN_EDGE;

    fill_round(g, rg.rc, 6, bg);
    stroke_round(g, rg.rc, 6, ed, 1.0f);
    text(g, label, rg.rc, fg, 12, false, A_CENTER);
}

// ===========================================================================
//  顶栏
// ===========================================================================

void App::draw_top(gd::Graphics& g)
{
    RECT r = lay_.top;

    // 标题
    RECT tr{ r.left, r.top, r.left + 200, r.bottom };
    text(g, L"CS Box", tr, pal_.TEXT, 22, true, A_LEFT);

    int tw = text_width(g, L"CS Box", 22, true);
    RECT vr{ r.left + tw + 10, r.top, r.left + tw + 110, r.bottom };
    text(g, std::wstring(L"V") + VERSION, vr, pal_.ACCENT, 12, false, A_LEFT);

    // 状态灯
    int dx = vr.right + 8;
    Rgb dot = busy_.load() ? pal_.GOLD : (fails_ >= 3 ? pal_.LOSE : pal_.WIN);
    fill_round(g, RECT{ dx, r.top + 15, dx + 10, r.top + 25 }, 5, dot);

    RECT sr{ dx + 16, r.top, dx + 220, r.bottom };
    std::wstring st = busy_.load() ? L"正在刷新…"
                    : (fails_ >= 3 ? L"接口连续失败" : L"就绪");
    text(g, st, sr, fails_ >= 3 ? pal_.LOSE : pal_.DIM, 12, false, A_LEFT);

    // 授权标记
    for (const Region& rg : regs_)
    {
        if (rg.hit != Hit::PanelSettings) continue;
        std::wstring s = lic_line();
        text(g, s, rg.rc, activated_ ? pal_.WIN : pal_.GOLD, 12, false, A_RIGHT);
    }

    // 按钮
    const struct { Hit h; const wchar_t* t; } BTNS[] = {
        { Hit::BtnRefresh, L"刷新" },
        { Hit::BtnElevate, L"提权" },
        { Hit::BtnLogs,    L"日志" },
        { Hit::BtnSettings,L"设置" },
    };
    for (const auto& b : BTNS)
    {
        const Region* rg = region(b.h, 0);
        if (rg) button(g, *rg, b.t, false);
    }
}

// ===========================================================================
//  队伍表
// ===========================================================================

void App::draw_team(gd::Graphics& g, const RECT& rc, const std::vector<TRow>& rows,
                    const std::wstring& title, Rgb accent, bool mask, int side)
{
    Rgb base = panel_at(rc, pal_.PANEL);

    fill_round(g, rc, 8, base);
    stroke_round(g, rc, 8, pal_.BORDER, 1.0f);

    // 标题栏
    vline(g, rc.left + 10, rc.top + 8, rc.top + BAR - 8, accent);
    RECT tr{ rc.left + 20, rc.top, rc.right - 14, rc.top + BAR };
    text(g, title, tr, accent, 13, true, A_LEFT);

    if (mask)
    {
        RECT mr{ rc.right - 140, rc.top, rc.right - 14, rc.top + BAR };
        text(g, L"未激活 · 对方已遮罩", mr, pal_.GOLD, 11, false, A_RIGHT);
    }

    const int x0 = rc.left;
    int y = rc.top + BAR;

    // 表头
    int cx = x0;
    for (int i = 0; i < TEAM_N; ++i)
    {
        RECT h{ cx + CPAD, y, cx + TEAM_COLS[i].w - CPAD, y + HDR };
        text(g, TEAM_COLS[i].head, h, pal_.DIM, 11, false, align_of(TEAM_COLS[i].align));
        cx += TEAM_COLS[i].w;
    }
    hline(g, x0, rc.right, y + HDR - 1, pal_.BORDER);
    y += HDR;

    // 数据行
    for (int i = 0; i < TEAM_ROWS; ++i)
    {
        RECT rr{ x0, y, rc.right, y + RH };
        bool sel = (sel_side_ == side && sel_row_ == i && !mask);

        if (sel)                  fill_rect(g, rr, pal_.TREE_SEL);
        else if (i % 2 == 1)      fill_rect(g, rr, pal_.PANEL_ALT);

        if (i < (int)rows.size())
        {
            const TRow& row = rows[i];
            cx = x0;
            for (int c = 0; c < TEAM_N; ++c)
            {
                RECT cr{ cx + CPAD, y, cx + TEAM_COLS[c].w - CPAD, y + RH };

                std::wstring v = row.cells[c];
                if (mask && c >= 2) v = stars(v.size());

                Rgb fg = pal_.TEXT;
                if (mask && c >= 2)             fg = pal_.DIM;
                else if (c == 0)                fg = pal_.TEXT;
                else if (c == 1)                fg = row.ban_pac ? pal_.LOSE
                                                              : (row.ban_ok ? pal_.GOLD : pal_.DIM);
                else if (c == 2 || c == 3)      fg = theme::rank_color(w_to_u8(row.cells[c]), prefs_.theme);
                else                            fg = pal_.TEXT;

                text(g, v, cr, fg, 12, c == 0, align_of(TEAM_COLS[c].align),
                     true, TEAM_COLS[c].mono);
                cx += TEAM_COLS[c].w;
            }
        }
        y += RH;
    }

    // 封禁横幅：贴在本队第一张有前科的玩家下面
    int by = y + 2;
    for (const TRow& row : rows)
    {
        if (!row.ban_ok || row.ban.empty()) continue;
        Rgb bg = row.ban_pac ? pal_.BAN_BG : pal_.BAN_BG_WARN;
        Rgb ed = row.ban_pac ? pal_.BAN_EDGE : pal_.BAN_EDGE_WARN;

        RECT br{ x0 + 4, by, rc.right - 4, by + BANLH };
        fill_round(g, br, 4, bg);
        stroke_round(g, br, 4, ed, 1.0f);
        RECT tx{ br.left + 8, br.top, br.right - 8, br.bottom };
        text(g, row.ban, tx, row.ban_pac ? pal_.LOSE : pal_.GOLD, 11, false, A_LEFT);
        by += BANLH + 4;
        if (by > rc.bottom + 40) break;
    }
}

void App::draw_teams(gd::Graphics& g)
{
    draw_team(g, lay_.mine, snap_.mine, L"己方", pal_.WIN, false, 0);
    draw_team(g, lay_.foes, snap_.foes, L"对方", pal_.LOSE, !activated_, 1);
}

// ===========================================================================
//  详情
// ===========================================================================

void App::draw_detail(gd::Graphics& g)
{
    const RECT& rc = lay_.dtitle;
    Rgb base = panel_at(rc, pal_.PANEL);
    fill_round(g, rc, 8, base);
    stroke_round(g, rc, 8, pal_.BORDER, 1.0f);

    const std::vector<TRow>* src = nullptr;
    const TRow* row = nullptr;
    if (sel_side_ == 0 && sel_row_ >= 0 && sel_row_ < (int)snap_.mine.size())
    {
        src = &snap_.mine;
        row = &snap_.mine[sel_row_];
    }
    else if (sel_side_ == 1 && sel_row_ >= 0 && sel_row_ < (int)snap_.foes.size())
    {
        src = &snap_.foes;
        row = &snap_.foes[sel_row_];
    }
    (void)src;

    std::wstring title;
    if (row) title = row->cells[0] + L" · 最近 " + std::to_wstring(row->recent.size()) + L" 把";
    else     title = L"对局明细 · 点上方玩家查看";

    vline(g, rc.left + 10, rc.top + 8, rc.bottom - 8, pal_.ACCENT);
    RECT tr{ rc.left + 20, rc.top, rc.right - 14, rc.bottom };
    text(g, title, tr, row ? pal_.ACCENT : pal_.DIM, 13, true, A_LEFT);

    // 表头
    {
        const RECT& hc = lay_.dhead;
        int cx = hc.left;
        for (int i = 0; i < DET_N; ++i)
        {
            RECT h{ cx + CPAD, hc.top, cx + DET_COLS[i].w - CPAD, hc.bottom };
            text(g, DET_COLS[i].head, h, pal_.DIM, 11, false, align_of(DET_COLS[i].align));
            cx += DET_COLS[i].w;
        }
        hline(g, hc.left, lay_.w - PADX, hc.bottom - 1, pal_.BORDER);
    }

    if (!row) return;
    if (sel_side_ == 1 && !activated_) return;

    int y = lay_.dhead.bottom;
    for (int i = 0; i < (int)row->recent.size() && i < lay_.det_rows; ++i)
    {
        const Json& gm = row->recent[i];
        RECT rr{ lay_.dhead.left, y, lay_.w - PADX, y + RH };
        if (i % 2 == 1) fill_rect(g, rr, pal_.PANEL_ALT);

        bool win = gm["is_win"].as_bool(false);

        std::wstring cells[DET_N];
        cells[0] = shortdate(gm["date"].as_str());
        cells[1] = W(gm["map"].as_str());
        cells[2] = win ? L"胜" : L"负";
        cells[3] = num(gm["rating"].as_double(), 2);
        cells[4] = num(gm["rws"].as_double(), 2);
        cells[5] = num(gm["adr"].as_double(), 1);
        {
            int k = (int)gm["kill"].as_int(), d = (int)gm["death"].as_int();
            if (d > 0)
            {
                char b[32];
                snprintf(b, sizeof(b), "%.2f", (double)k / d);
                cells[6] = W(b);
            }
            else cells[6] = L"-";
        }
        cells[7] = inum(gm["level_info"]["level_elo"].as_double());

        int cx = lay_.dhead.left;
        for (int c = 0; c < DET_N; ++c)
        {
            RECT cr{ cx + CPAD, y, cx + DET_COLS[c].w - CPAD, y + RH };
            Rgb fg = pal_.TEXT;
            if (c == 2) fg = win ? pal_.WIN : pal_.LOSE;
            else if (c >= 3) fg = pal_.DIM;
            text(g, cells[c], cr, fg, 12, c == 0, align_of(DET_COLS[c].align),
                 true, DET_COLS[c].mono);
            cx += DET_COLS[c].w;
        }
        det_rc_.push_back(rr);
        y += RH;
    }
}

// ===========================================================================
//  底栏 / toast
// ===========================================================================

void App::draw_status(gd::Graphics& g)
{
    std::wstring s = snap_.status;
    if (!snap_.procs.empty()) s = snap_.procs + L"   ·   " + s;

    Rgb fg = pal_.DIM;
    if (snap_.status_kind == 1) fg = pal_.GOLD;
    else if (snap_.status_kind == 2) fg = pal_.LOSE;

    text(g, s, lay_.status, fg, 11, false, A_LEFT);

    RECT r{ lay_.w / 2, lay_.status.top, lay_.w - PADX, lay_.status.bottom };
    std::wstring src = snap_.err.empty() ? W(snap_.source) : W(snap_.err);
    if (!src.empty())
        text(g, src, r, snap_.err.empty() ? pal_.DIM : pal_.LOSE, 11, false, A_RIGHT);
}

void App::draw_toast(gd::Graphics& g)
{
    if (toast_.empty()) return;
    if (now_unix_ms() > toast_at_) { toast_.clear(); return; }

    int w = text_width(g, toast_, 12) + 48;
    w = std::min(w, lay_.w - 80);
    int x = (lay_.w - w) / 2;
    RECT rc{ x, lay_.h - 104, x + w, lay_.h - 66 };

    fill_round(g, rc, 8, pal_.PANEL_ALT);
    stroke_round(g, rc, 8, pal_.ACCENT, 1.0f);
    text(g, toast_, rc, pal_.TEXT, 12, false, A_CENTER);
}

// ===========================================================================
//  设置面板
// ===========================================================================

void App::draw_settings(gd::Graphics& g) {
    int cw = canvas_.width(), ch = canvas_.height();
    if (cw < 100 || ch < 100) return;

    // ----------------------------------------------------------
    // 1. 遮罩：LockBits 整个 canvas 位图，填充为纯黑色不透明。
    //    走纯位图操作，不依赖 GDI+ Graphics 的 FillPath/Clear。
    // ----------------------------------------------------------
    {
        Gdiplus::Bitmap* src = canvas_.raw();
        Gdiplus::BitmapData bd;
        Gdiplus::Rect full(0, 0, cw, ch);
        Gdiplus::Status st = src->LockBits(&full,
            Gdiplus::ImageLockModeRead | Gdiplus::ImageLockModeWrite,
            PixelFormat32bppARGB, &bd);
        if (st == Gdiplus::Ok) {
            BYTE* row = static_cast<BYTE*>(bd.Scan0);
            for (int y = 0; y < ch; ++y) {
                BYTE* px = row + y * bd.Stride;
                for (int x = 0; x < cw; ++x) {
                    px[0] = 0;  // B = 0 (黑色)
                    px[1] = 0;  // G = 0 (黑色)
                    px[2] = 0;  // R = 0 (黑色)
                    px[3] = 255;  // A = 255 (完全不透明)
                    px += 4;
                }
            }
            src->UnlockBits(&bd);
        }
    }

    // ----------------------------------------------------------
    // 2. 面板体：新建独立 Bitmap，画圆角矩形 + 文字 + 按钮，
    //    再用 DrawImage 贴到 canvas 上。绕开 FillPath 在
    //    画布原生 Graphics 上无响应的魔咒。
    // ----------------------------------------------------------
    int pw = 560, ph = 460;
    int px0 = (cw - pw) / 2, py0 = (ch - ph) / 2;
    gd::Bitmap panel(pw, ph, PixelFormat32bppARGB);
    {
        gd::Graphics pg(&panel);
        pg.SetSmoothingMode(gd::SmoothingModeAntiAlias);
        pg.SetTextRenderingHint(gd::TextRenderingHintClearTypeGridFit);

        // 圆角面板底 - 纯黑色
        fill_round(pg, RECT{0, 0, pw, ph}, 14, 0x000000);

        // 标题
        RECT tr{28, 14, pw - 28, 52};
        text(pg, L"设置", tr, pal_.TEXT, 18, true, A_LEFT);
        tr.top += 52; tr.bottom += 52;

        // 卡密
        text(pg, L"卡密:", RECT{28, tr.top, 108, tr.bottom}, pal_.DIM, 13, false, A_LEFT);
        text(pg, lic_line(), RECT{112, tr.top, pw - 28, tr.bottom}, pal_.TEXT, 13, false, A_LEFT);
        tr.top += 32; tr.bottom += 32;

        // 设备码
        {
            std::wstring dev = u8_to_w(dev_);
            text(pg, L"设备码:", RECT{28, tr.top, 108, tr.bottom}, pal_.DIM, 13, false, A_LEFT);
            text(pg, dev, RECT{112, tr.top, pw - 28, tr.bottom}, pal_.TEXT, 13, false, A_LEFT);
        }
        tr.top += 32; tr.bottom += 32;

        // 主题
        {
            text(pg, L"主题:", RECT{28, tr.top, 108, tr.bottom}, pal_.DIM, 13, false, A_LEFT);
            text(pg, theme::display(prefs_.theme), RECT{112, tr.top, pw - 28, tr.bottom}, pal_.TEXT, 13, false, A_LEFT);
        }

        // 关闭按钮
        RECT bc{pw - 56, 10, pw - 14, 44};
        text(pg, L"✕", bc, pal_.DIM, 16, true, A_CENTER);

        // 保存按钮
        fill_round(pg, RECT{20, ph - 60, pw - 20, ph - 20}, 8, pal_.BTN_BG);
        text(pg, L"保存", RECT{20, ph - 60, pw - 20, ph - 20}, pal_.BTN_FG, 14, true, A_CENTER);
    }

    // 3. 贴面板到画布
    g.DrawImage(&panel, gd::Rect(px0, py0, pw, ph), 0, 0, pw, ph, gd::UnitPixel);
}

// ===========================================================================
//  一帧
// ===========================================================================

void App::paint(HDC dc, int w, int h)
{
    if (w <= 0 || h <= 0) return;
    if (!canvas_.ensure(w, h)) return;

    // Graphics 每帧现建，不缓存在 Canvas 里。
    // 缓存的那份曾经出现过"画上去的东西不落盘"的怪事：同一个位图，
    // 另起一个 Graphics 绑上去立刻生效，缓存的那个却毫无反应。
    // 每帧重建的成本可以忽略，换来的是绑定关系永远是当场确认的。
    gd::Graphics g(canvas_.raw());
    g.Clear(rgb(pal_.BG));
    g.SetSmoothingMode(gd::SmoothingModeAntiAlias);
    g.SetTextRenderingHint(gd::TextRenderingHintClearTypeGridFit);
    g.SetPixelOffsetMode(gd::PixelOffsetModeHalf);
    g.SetCompositingMode(gd::CompositingModeSourceOver);

    // 背景
    bg_draw(g, bg_, w, h, prefs_.bg_fit, prefs_.bg_dim, pal_.BG);

    // 开发用：逐段探针。分段 probe 才能看出是"哪一段之后的绘制没落地"。
    static const bool trace = [] {
        const wchar_t* cl = GetCommandLineW();
        return cl && std::wstring(cl).find(L"--trace") != std::wstring::npos;
    }();
    static int tn = 0;
    const bool t = trace && (++tn <= 3);
    auto tp = [&](const char* tag, int x, int y) {
        if (!t) return;
        gd::Color c;
        canvas_.probe(x, y, &c);
        LOGI("[trace %d] %s (%d,%d) R=%d G=%d B=%d", tn, tag, x, y,
             (int)c.GetR(), (int)c.GetG(), (int)c.GetB());
    };
    tp("背景后", 640, 430);
    tp("背景后", 2, 2);
    tp("背景后", 640, 75);

    // 信息条
    {
        const RECT& rc = lay_.info;
        Rgb base = panel_at(rc, pal_.PANEL_ALT);
        fill_round(g, rc, 8, base);
        stroke_round(g, rc, 8, pal_.BORDER, 1.0f);

        RECT hr{ rc.left + 14, rc.top, rc.right - 280, rc.bottom };
        text(g, snap_.headline, hr, snap_.headline == L"未检测到对局" ? pal_.DIM : pal_.TEXT,
             14, true, A_LEFT);

        std::wstring right = snap_.season_line;
        if (right.empty()) right = W(snap_.season);
        RECT rr{ rc.right - 274, rc.top, rc.right - 14, rc.bottom };
        text(g, right, rr, pal_.DIM, 11, false, A_RIGHT);
    }

    // 进程行
    if (!snap_.procs.empty())
        text(g, snap_.procs, lay_.procs, pal_.DIM, 11, false, A_LEFT);

    draw_top(g);
    tp("draw_top 后", 640, 430);
    draw_teams(g);
    draw_detail(g);
    draw_status(g);
    draw_toast(g);
    tp("主界面后", 640, 430);
    tp("主界面后", 2, 2);
    tp("主界面后", 640, 75);
    
    if (settings_) { static int ss = 0; if (ss++ < 3) { std::wstring pn = L"D:\\ds\\_shots\\canvas_" + std::to_wstring(ss) + L".png"; canvas_.save_png(pn.c_str()); } }if (settings_) draw_settings(g);
    tp("设置后", 640, 430);
    tp("设置后", 2, 2);
    tp("设置后", 640, 75);

    canvas_.blit(dc);

    // 开发用：--dump 时把画布本身落盘。PrintWindow 抓的是 DWM 的合成结果，
    // 窗口没提交新帧时它会给出旧内容，排查渲染问题时不做数。
    {
        static const bool want = [] {
            const wchar_t* cl = GetCommandLineW();
            return cl && std::wstring(cl).find(L"--dump") != std::wstring::npos;
        }();
        static int n = 0;
        if (want && ++n == 5)
        {
            const bool okp = canvas_.save_png(L"D:\\ds\\_shots\\canvas_dump.png");
            LOGI("画布落盘 %s（%dx%d）", okp ? "成功" : "失败", canvas_.width(), canvas_.height());
        }
    }
}

// ---------------------------------------------------------------------------
}  // namespace ui
}  // namespace csbox
